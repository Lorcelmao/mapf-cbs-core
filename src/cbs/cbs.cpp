#include "cbs/cbs.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <queue>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "app/peak_memory.h"
#include "cbs/high_level_heuristic.h"
#include "cbs/pair_cost.h"
#include "lowlevel/constraint_table.h"
#include "lowlevel/heuristic_table.h"
#include "lowlevel/mdd.h"
#include "lowlevel/space_time_astar.h"

namespace mapf {
namespace {

using Clock = std::chrono::steady_clock;

constexpr double kMaxTimeoutSeconds = 1e9;
constexpr std::uint64_t kMemoryCheckMask = 255ULL;

Deadline compute_deadline(Clock::time_point started, double timeout_s) {
    const double clamped = std::min(timeout_s, kMaxTimeoutSeconds);
    return started +
           std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(clamped));
}

int path_cost(const Path& path) {
    return path.empty() ? 0 : static_cast<int>(path.size()) - 1;
}

int checked_int(std::int64_t value, const char* label) {
    if (value < 0 || value > std::numeric_limits<int>::max()) {
        throw std::overflow_error(std::string(label) + " overflows int");
    }
    return static_cast<int>(value);
}

}  // namespace

SolveResult solve_cbs(const Instance& instance, const CbsOptions& options) {
    if (instance.agents.empty()) {
        throw std::invalid_argument("instance must contain at least one agent");
    }
    if (!std::isfinite(options.timeout_s) || options.timeout_s <= 0.0) {
        throw std::invalid_argument("timeout_s must be finite and positive");
    }
    const Grid& grid = instance.grid;
    const int num_agents = static_cast<int>(instance.agents.size());
    std::unordered_set<int> seen_starts;
    std::unordered_set<int> seen_goals;
    seen_starts.reserve(instance.agents.size());
    seen_goals.reserve(instance.agents.size());
    bool duplicate_goal = false;
    for (int i = 0; i < num_agents; ++i) {
        const Agent& a = instance.agents[static_cast<std::size_t>(i)];
        if (a.start < 0 || a.start >= grid.size() || !grid.passable(a.start)) {
            throw std::invalid_argument("agent " + std::to_string(i) + " start is not passable");
        }
        if (a.goal < 0 || a.goal >= grid.size() || !grid.passable(a.goal)) {
            throw std::invalid_argument("agent " + std::to_string(i) + " goal is not passable");
        }
        if (!seen_starts.insert(a.start).second) {
            throw std::invalid_argument("two agents share the same start cell");
        }
        if (!seen_goals.insert(a.goal).second) {
            duplicate_goal = true;
        }
    }

    const Clock::time_point started = Clock::now();
    const Deadline deadline = compute_deadline(started, options.timeout_s);
    const bool use_cardinal = options.policy == ConflictPolicy::CardinalFirst;
    const bool use_wdg = options.heuristic == HighLevelHeuristic::WeightedDependencyGraph;
    const bool use_heuristic = options.heuristic != HighLevelHeuristic::None;
    const bool use_mdds = use_cardinal || use_heuristic;
    const ConflictSelector& selector =
        options.selector ? options.selector : ConflictSelector(default_select_conflict);

    SolveResult result;
    Clock::duration lowlevel_dur{0};
    Clock::duration detect_dur{0};
    Clock::duration heuristic_dur{0};

    const auto stamp_timings = [&](Clock::time_point finished_at) {
        const Clock::duration total_dur =
            finished_at >= started ? (finished_at - started) : Clock::duration{0};
        result.runtime_s = std::chrono::duration<double>(total_dur).count();
        result.runtime_lowlevel_s = std::chrono::duration<double>(lowlevel_dur).count();
        result.runtime_detect_s = std::chrono::duration<double>(detect_dur).count();
        result.runtime_heuristic_s = std::chrono::duration<double>(heuristic_dur).count();
    };

    const auto finish_bounded = [&](SolveStatus status, std::string reason,
                                    std::optional<int> frontier_lb, bool consistent,
                                    Clock::time_point finished_at = Clock::now()) {
        result.status = status;
        result.error = std::move(reason);
        result.lb_frontier = frontier_lb;
        result.frontier_consistent = consistent;
        if (result.lb_independent.has_value()) {
            const int indep = *result.lb_independent;
            if (frontier_lb.has_value() && consistent && *frontier_lb > indep) {
                result.lb_certified = *frontier_lb;
                result.lb_source = "frontier";
            } else {
                result.lb_certified = indep;
                result.lb_source = "independent";
            }
        }
        stamp_timings(finished_at);
        return result;
    };

    const auto finish_no_solution = [&](std::string reason) {
        result.status = SolveStatus::NoSolution;
        result.error = std::move(reason);
        result.lb_frontier.reset();
        result.frontier_consistent.reset();
        if (result.lb_independent.has_value()) {
            result.lb_certified = *result.lb_independent;
            result.lb_source = "independent";
        }
        stamp_timings(Clock::now());
        return result;
    };

    if (duplicate_goal) {
        return finish_no_solution("two agents share the same goal cell under stay-at-target");
    }

    using OpenQueue =
        std::priority_queue<std::shared_ptr<CTNode>, std::vector<std::shared_ptr<CTNode>>,
                            LowerNodePriority>;
    OpenQueue open;
    std::optional<int> active_lb;

    try {
        // Build per-agent static BFS heuristics once and establish lb_independent.
        std::vector<HeuristicTable> heuristics;
        heuristics.reserve(instance.agents.size());
        std::int64_t indep_sum = 0;
        for (int i = 0; i < num_agents; ++i) {
            if (Clock::now() >= deadline) {
                return finish_bounded(SolveStatus::Timeout, "", std::nullopt, false);
            }
            const Agent& a = instance.agents[static_cast<std::size_t>(i)];
            heuristics.emplace_back(grid, a.goal);
            if (!heuristics.back().reachable(a.start)) {
                return finish_no_solution("agent " + std::to_string(i) + " cannot reach its goal");
            }
            indep_sum += heuristics.back().distance(a.start);
        }
        result.lb_independent = checked_int(indep_sum, "lb_independent");
        result.lb_certified = result.lb_independent;
        result.lb_source = "independent";

        if (Clock::now() >= deadline) {
            return finish_bounded(SolveStatus::Timeout, "", std::nullopt, false);
        }

        // Root CT node: unconstrained optimal path for every agent.
        auto root = std::make_shared<CTNode>();
        root->paths.resize(instance.agents.size());
        if (use_mdds) {
            root->mdds.resize(instance.agents.size());
        }
        std::int64_t root_cost = 0;
        for (int i = 0; i < num_agents; ++i) {
            const Agent& a = instance.agents[static_cast<std::size_t>(i)];
            const ConstraintTable empty_constraints(i, a.goal);
            const Clock::time_point ll_begin = Clock::now();
            SearchResult ll =
                find_path(grid, heuristics[static_cast<std::size_t>(i)], a.start, empty_constraints,
                          deadline);
            lowlevel_dur += Clock::now() - ll_begin;
            ++result.ll_calls;
            result.ll_expanded += ll.expanded;
            result.ll_generated += ll.generated;
            if (ll.status == SearchStatus::Timeout) {
                return finish_bounded(SolveStatus::Timeout, "", std::nullopt, false);
            }
            if (ll.status == SearchStatus::NoPath) {
                return finish_no_solution("agent " + std::to_string(i) + " cannot reach its goal");
            }
            root_cost += ll.cost;
            root->paths[static_cast<std::size_t>(i)] =
                std::make_shared<const Path>(std::move(ll.path));
        }
        root->cost = checked_int(root_cost, "root cost");
        {
            const Clock::time_point det_begin = Clock::now();
            root->conflicting_pairs = count_conflicting_pairs(root->paths);
            detect_dur += Clock::now() - det_begin;
        }
        root->id = 0;
        open.push(std::move(root));
        result.hl_generated = 1;
        std::uint64_t next_id = 1;
        SelectionStats sel_stats;

        // Optimal MDD of `agent` at `node`, built on first use. Once the deadline has
        // passed it sets `timed_out` and returns nullptr instead of building.
        const auto get_mdd = [&](CTNode& node, int agent, bool& timed_out) -> const Mdd* {
            const auto idx = static_cast<std::size_t>(agent);
            auto& slot = node.mdds[idx];
            if (slot == nullptr) {
                if (Clock::now() >= deadline) {
                    timed_out = true;
                    return nullptr;
                }
                const Agent& a = instance.agents[idx];
                const ConstraintTable ct = build_constraint_table(node, agent, a.goal);
                slot = std::make_shared<const Mdd>(
                    build_mdd(grid, heuristics[idx], a.start, ct, path_cost(*node.paths[idx])));
            }
            return slot.get();
        };

        // Classifier for conflicts of `node`. After a timeout it answers Cardinal, which
        // ends the caller's scan early; the caller must then discard the result.
        const auto make_classifier = [&](CTNode& node, bool& timed_out) -> CardinalityFn {
            return [&](const Conflict& c) {
                if (timed_out) {
                    return Cardinality::Cardinal;
                }
                if (c.a1 < 0 || c.a2 < 0 || c.a1 >= num_agents || c.a2 >= num_agents ||
                    c.a1 == c.a2) {
                    throw std::invalid_argument(
                        "conflict selector passed invalid agent index to classify");
                }
                const Mdd* m1 = get_mdd(node, c.a1, timed_out);
                const Mdd* m2 = timed_out ? nullptr : get_mdd(node, c.a2, timed_out);
                if (m1 == nullptr || m2 == nullptr) {
                    return Cardinality::Cardinal;
                }
                return classify_conflict_with_mdds(c, *m1, *m2);
            };
        };

        std::unordered_map<std::vector<int>, int, PairKeyHash> pair_cache;

        // Completes `node->pair_weights` and returns the heuristic value. Only pairs of
        // the replanned agent can differ from the parent, except at the root.
        const auto evaluate_heuristic = [&](const std::shared_ptr<CTNode>& node, bool& timed_out) {
            const CardinalityFn classify = make_classifier(*node, timed_out);
            const auto pair_weight = [&](int a1, int a2) {
                const Path& p1 = *node->paths[static_cast<std::size_t>(a1)];
                const Path& p2 = *node->paths[static_cast<std::size_t>(a2)];
                if (!use_wdg) {
                    return has_cardinal_conflict(p1, p2, a1, a2, classify) ? 1 : 0;
                }
                // Optimal paths that already avoid each other need no increase.
                if (!first_conflict_between(p1, p2, a1, a2).has_value()) {
                    return 0;
                }
                std::vector<int> key = pair_key(*node, a1, a2);
                if (const auto known = pair_cache.find(key); known != pair_cache.end()) {
                    return known->second;
                }
                if (get_mdd(*node, a1, timed_out) == nullptr ||
                    get_mdd(*node, a2, timed_out) == nullptr) {
                    return 0;
                }
                ++result.hl_pair_searches;
                const PairCostResult pair = pair_cost_increase(
                    instance, heuristics, node, a1, a2, options.pair_search_limit, deadline);
                if (pair.timed_out) {
                    timed_out = true;
                    return 0;
                }
                pair_cache.emplace(std::move(key), pair.increase);
                return pair.increase;
            };
            const auto scan_pair = [&](int i, int j) {
                const int a1 = std::min(i, j);
                const int a2 = std::max(i, j);
                const int weight = pair_weight(a1, a2);
                if (weight > 0) {
                    node->pair_weights.push_back(PairWeight{a1, a2, weight});
                }
            };
            if (node->constraint.has_value()) {
                const int agent = node->constraint->agent;
                for (int j = 0; j < num_agents && !timed_out; ++j) {
                    if (j != agent) {
                        scan_pair(agent, j);
                    }
                }
            } else {
                for (int i = 0; i < num_agents && !timed_out; ++i) {
                    for (int j = i + 1; j < num_agents && !timed_out; ++j) {
                        scan_pair(i, j);
                    }
                }
            }
            return timed_out ? 0 : min_weighted_vertex_cover(node->pair_weights);
        };

        while (!open.empty()) {
            const int top_bound = open.top()->cost + open.top()->h;
            const int frontier_cost =
                active_lb.has_value() ? std::max(*active_lb, top_bound) : top_bound;
            active_lb = frontier_cost;

            const Clock::time_point now = Clock::now();
            if (now >= deadline) {
                open = OpenQueue{};
                return finish_bounded(SolveStatus::Timeout, "", frontier_cost, true, now);
            }
            if (options.max_hl_generated > 0 && result.hl_generated >= options.max_hl_generated) {
                open = OpenQueue{};
                return finish_bounded(
                    SolveStatus::ResourceLimit,
                    "high-level node limit reached (" + std::to_string(options.max_hl_generated) +
                        ")",
                    frontier_cost, true, now);
            }
            if ((result.hl_expanded & kMemoryCheckMask) == 0 && options.max_memory_bytes > 0) {
                const std::uint64_t used = current_memory_bytes();
                if (used > options.max_memory_bytes) {
                    const Clock::time_point cap_at = Clock::now();
                    open = OpenQueue{};
                    return finish_bounded(
                        SolveStatus::ResourceLimit,
                        "memory limit reached (" +
                            std::to_string(options.max_memory_bytes / (1024ULL * 1024ULL)) +
                            " MiB)",
                        frontier_cost, true, cap_at);
                }
            }

            std::shared_ptr<CTNode> node = open.top();
            open.pop();

            bool detect_timed_out = false;
            if (use_heuristic && !node->h_evaluated) {
                // Evaluated when first popped, so nodes never reached cost nothing. A
                // node whose bound rises goes back to OPEN without being expanded.
                const Clock::time_point h_begin = Clock::now();
                const int h = evaluate_heuristic(node, detect_timed_out);
                const Clock::duration spent = Clock::now() - h_begin;
                heuristic_dur += spent;
                detect_dur += spent;
                ++result.hl_heuristic_evals;
                node->h_evaluated = true;
                if (!detect_timed_out && h > node->h) {
                    node->h = h;
                    open.push(std::move(node));
                    continue;
                }
            }

            std::optional<Conflict> conflict;
            if (!detect_timed_out) {
                ++result.hl_expanded;
                const Clock::time_point det_begin = Clock::now();
                conflict = selector(node->paths, options.policy,
                                    use_cardinal ? make_classifier(*node, detect_timed_out)
                                                 : CardinalityFn{},
                                    &sel_stats);
                detect_dur += Clock::now() - det_begin;
            }
            if (detect_timed_out) {
                const Clock::time_point stop_at = Clock::now();
                node.reset();
                open = OpenQueue{};
                return finish_bounded(SolveStatus::Timeout, "", frontier_cost, true, stop_at);
            }

            if (!conflict.has_value()) {
                const Clock::time_point finished_at = Clock::now();
                const double elapsed_s =
                    std::chrono::duration<double>(finished_at - started).count();
                // Keep status == Solved strictly within timeout_s to match TV4's
                // analyze_results.py (runtime < timeout).
                if (finished_at >= deadline || elapsed_s >= options.timeout_s) {
                    node.reset();
                    open = OpenQueue{};
                    return finish_bounded(SolveStatus::Timeout, "", frontier_cost, true,
                                          finished_at);
                }
                result.status = SolveStatus::Solved;
                result.paths.reserve(instance.agents.size());
                int makespan = 0;
                for (const auto& p : node->paths) {
                    makespan = std::max(makespan, path_cost(*p));
                    result.paths.push_back(*p);
                }
                result.soc = node->cost;
                result.makespan = makespan;
                result.lb_frontier = node->cost;
                result.lb_certified = node->cost;
                result.lb_source = "optimal";
                result.frontier_consistent = true;
                stamp_timings(finished_at);
                node.reset();
                open = OpenQueue{};
                return result;
            }

            {
                const Conflict& c = *conflict;
                const bool agents_ok =
                    c.a1 >= 0 && c.a2 >= 0 && c.a1 < num_agents && c.a2 < num_agents && c.a1 < c.a2;
                const bool cells_ok =
                    c.type == ConflictType::Vertex
                        ? (c.t >= 0 && c.v1 >= 0 && c.v1 < grid.size())
                        : (c.t >= 1 && c.v1 >= 0 && c.v1 < grid.size() && c.v2 >= 0 &&
                           c.v2 < grid.size() && c.v1 != c.v2);
                if (!agents_ok || !cells_ok) {
                    throw std::invalid_argument("conflict selector returned invalid conflict");
                }
            }

            std::array<std::shared_ptr<CTNode>, 2> pending;
            int pending_count = 0;
            bool bypass_adopted = false;

            for (int side = 0; side < 2; ++side) {
                const Constraint con = split_constraint(*conflict, side);
                const int agent = con.agent;
                const auto idx = static_cast<std::size_t>(agent);
                const Agent& a = instance.agents[idx];

                auto child = std::make_shared<CTNode>();
                child->parent = node;
                child->constraint = con;

                const ConstraintTable ct = build_constraint_table(*child, agent, a.goal);
                const Clock::time_point ll_begin = Clock::now();
                SearchResult ll = find_path(grid, heuristics[idx], a.start, ct, deadline);
                lowlevel_dur += Clock::now() - ll_begin;
                ++result.ll_calls;
                result.ll_expanded += ll.expanded;
                result.ll_generated += ll.generated;

                if (ll.status == SearchStatus::Timeout) {
                    const Clock::time_point stop_at = Clock::now();
                    child.reset();
                    pending = {};
                    node.reset();
                    open = OpenQueue{};
                    return finish_bounded(SolveStatus::Timeout, "", frontier_cost, true, stop_at);
                }
                if (ll.status == SearchStatus::NoPath) {
                    continue;
                }

                const int old_cost = path_cost(*node->paths[idx]);
                if (ll.cost < old_cost) {
                    throw std::logic_error("low-level search returned cost below parent cost");
                }
                child->cost = checked_int(static_cast<std::int64_t>(node->cost) - old_cost + ll.cost,
                                          "child cost");
                child->paths = node->paths;
                {
                    const Clock::time_point det_begin = Clock::now();
                    const int old_pairs = count_conflicting_pairs_with(node->paths, agent);
                    child->paths[idx] = std::make_shared<const Path>(std::move(ll.path));
                    const int new_pairs = count_conflicting_pairs_with(child->paths, agent);
                    child->conflicting_pairs = node->conflicting_pairs - old_pairs + new_pairs;
                    detect_dur += Clock::now() - det_begin;
                }

                if (options.bypass && child->cost == node->cost &&
                    options.bypass(*node, child->paths, child->conflicting_pairs)) {
                    // Preserve the parent's constraint chain intact; never adopt the
                    // child's newly added constraint while discarding its sibling.
                    auto replacement = std::make_shared<CTNode>(*node);
                    replacement->paths = std::move(child->paths);
                    replacement->conflicting_pairs = child->conflicting_pairs;
                    replacement->id = next_id++;
                    open.push(std::move(replacement));
                    ++result.hl_generated;
                    bypass_adopted = true;
                    break;
                }

                if (use_mdds) {
                    child->mdds = node->mdds;
                    child->mdds[idx].reset();
                }
                if (use_heuristic) {
                    for (const PairWeight& pair : node->pair_weights) {
                        if (pair.a1 != agent && pair.a2 != agent) {
                            child->pair_weights.push_back(pair);
                        }
                    }
                    // A bound proven for the parent also holds for its children.
                    child->h = std::max(0, node->cost + node->h - child->cost);
                }
                child->id = next_id++;
                pending[static_cast<std::size_t>(pending_count++)] = std::move(child);
            }

            if (!bypass_adopted) {
                for (int i = 0; i < pending_count; ++i) {
                    open.push(std::move(pending[static_cast<std::size_t>(i)]));
                    ++result.hl_generated;
                }
            }
            // Expanded interior nodes remain reachable via child->parent only for their
            // constraint chain; release path and MDD pointer tables immediately.
            PathList{}.swap(node->paths);
            std::vector<std::shared_ptr<const Mdd>>{}.swap(node->mdds);
            std::vector<PairWeight>{}.swap(node->pair_weights);
        }
    } catch (const std::bad_alloc&) {
        const Clock::time_point oom_at = Clock::now();
        open = OpenQueue{};
        return finish_bounded(SolveStatus::ResourceLimit, "out of memory", active_lb,
                              active_lb.has_value(), oom_at);
    }

    return finish_no_solution("constraint tree exhausted; no conflict-free solution exists");
}

}  // namespace mapf
