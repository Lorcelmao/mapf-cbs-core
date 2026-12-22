#include "cbs/pair_cost.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <queue>
#include <utility>

#include "cbs/conflict.h"
#include "lowlevel/constraint_table.h"
#include "lowlevel/mdd.h"
#include "lowlevel/space_time_astar.h"

namespace mapf {

PairCostResult pair_cost_increase(const Instance& instance,
                                  const std::vector<HeuristicTable>& heuristics,
                                  const std::shared_ptr<CTNode>& node, int a1, int a2,
                                  std::uint64_t max_expansions, Deadline deadline) {
    // Inside this search the agents are numbered 0 and 1; `ids` maps them back so
    // that constraints of both trees share one chain.
    const std::array<int, 2> ids{a1, a2};
    const auto path_cost = [](const Path& path) { return static_cast<int>(path.size()) - 1; };

    auto root = std::make_shared<CTNode>();
    root->parent = node;
    for (const int id : ids) {
        root->paths.push_back(node->paths[static_cast<std::size_t>(id)]);
        root->mdds.push_back(node->mdds[static_cast<std::size_t>(id)]);
        root->cost += path_cost(*root->paths.back());
    }
    const int root_cost = root->cost;

    std::priority_queue<std::shared_ptr<CTNode>, std::vector<std::shared_ptr<CTNode>>,
                        LowerNodePriority>
        open;
    open.push(std::move(root));
    std::uint64_t next_id = 1;
    std::uint64_t expansions = 0;
    int bound = root_cost;
    bool timed_out = false;

    while (!open.empty()) {
        const std::shared_ptr<CTNode> current = open.top();
        open.pop();
        bound = std::max(bound, current->cost);

        const CardinalityFn classify = [&](const Conflict& c) {
            for (std::size_t side = 0; side < 2; ++side) {
                if (current->mdds[side] == nullptr) {
                    if (std::chrono::steady_clock::now() >= deadline) {
                        timed_out = true;
                        return Cardinality::Cardinal;
                    }
                    const Agent& agent = instance.agents[static_cast<std::size_t>(ids[side])];
                    current->mdds[side] = std::make_shared<const Mdd>(build_mdd(
                        instance.grid, heuristics[static_cast<std::size_t>(ids[side])], agent.start,
                        build_constraint_table(*current, ids[side], agent.goal),
                        path_cost(*current->paths[side])));
                }
            }
            return classify_conflict_with_mdds(c, *current->mdds[0], *current->mdds[1]);
        };
        const std::optional<Conflict> conflict =
            default_select_conflict(current->paths, ConflictPolicy::CardinalFirst, classify);
        if (timed_out) {
            return {0, true};
        }
        if (!conflict.has_value()) {
            return {bound - root_cost, false};
        }
        if (expansions >= max_expansions) {
            // A cardinal conflict makes both children of `current` dearer.
            int proven = current->cost + (classify(*conflict) == Cardinality::Cardinal ? 1 : 0);
            if (!open.empty()) {
                proven = std::min(proven, open.top()->cost);
            }
            return {std::max(bound, proven) - root_cost, false};
        }
        ++expansions;

        for (int side = 0; side < 2; ++side) {
            const auto idx = static_cast<std::size_t>(side);
            const auto id = static_cast<std::size_t>(ids[idx]);
            const Agent& agent = instance.agents[id];
            auto child = std::make_shared<CTNode>();
            child->parent = current;
            child->constraint = split_constraint(*conflict, side);
            child->constraint->agent = ids[idx];
            SearchResult found =
                find_path(instance.grid, heuristics[id], agent.start,
                          build_constraint_table(*child, ids[idx], agent.goal), deadline);
            if (found.status == SearchStatus::Timeout) {
                return {0, true};
            }
            if (found.status == SearchStatus::NoPath) {
                continue;
            }
            child->paths = current->paths;
            child->mdds = current->mdds;
            child->cost = current->cost - path_cost(*current->paths[idx]) + found.cost;
            child->paths[idx] = std::make_shared<const Path>(std::move(found.path));
            child->mdds[idx].reset();
            child->conflicting_pairs = count_conflicting_pairs(child->paths);
            child->id = next_id++;
            open.push(std::move(child));
        }
    }
    // The pair alone has no solution, so neither does `node`; the last bound holds.
    return {bound - root_cost, false};
}

std::vector<int> pair_key(const CTNode& node, int a1, int a2) {
    std::vector<std::array<int, 5>> constraints;
    for (const CTNode* cur = &node; cur != nullptr; cur = cur->parent.get()) {
        if (cur->constraint.has_value() &&
            (cur->constraint->agent == a1 || cur->constraint->agent == a2)) {
            const Constraint& c = *cur->constraint;
            constraints.push_back({c.agent, static_cast<int>(c.type), c.from, c.to, c.timestep});
        }
    }
    std::sort(constraints.begin(), constraints.end());
    std::vector<int> key{a1, a2};
    key.reserve(2 + 5 * constraints.size());
    for (const auto& c : constraints) {
        key.insert(key.end(), c.begin(), c.end());
    }
    return key;
}

std::size_t PairKeyHash::operator()(const std::vector<int>& key) const {
    // FNV-1a over the integers of the key.
    std::uint64_t hash = 14695981039346656037ULL;
    for (const int value : key) {
        hash = (hash ^ static_cast<std::uint32_t>(value)) * 1099511628211ULL;
    }
    return static_cast<std::size_t>(hash ^ (hash >> 32));
}

}  // namespace mapf
