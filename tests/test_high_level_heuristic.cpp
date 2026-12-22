#include <doctest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numeric>
#include <random>
#include <stdexcept>
#include <vector>

#include "cbs/cbs.h"
#include "cbs/conflict.h"
#include "cbs/high_level_heuristic.h"
#include "cbs/pair_cost.h"
#include "core/grid.h"
#include "core/instance.h"
#include "lowlevel/constraint_table.h"
#include "lowlevel/heuristic_table.h"
#include "lowlevel/space_time_astar.h"

namespace mapf {
namespace {

// Smallest total over every assignment x_i in [0, max_weight].
int brute_force_cover(int n, int max_weight, const std::vector<PairWeight>& pairs) {
    std::vector<int> x(static_cast<std::size_t>(n), 0);
    int best = n * max_weight;
    for (;;) {
        const bool covers = std::all_of(pairs.begin(), pairs.end(), [&](const PairWeight& p) {
            return x[static_cast<std::size_t>(p.a1)] + x[static_cast<std::size_t>(p.a2)] >= p.weight;
        });
        if (covers) {
            best = std::min(best, std::accumulate(x.begin(), x.end(), 0));
        }
        std::size_t i = 0;
        while (i < x.size() && x[i] == max_weight) {
            x[i++] = 0;
        }
        if (i == x.size()) {
            return best;
        }
        ++x[i];
    }
}

Instance make_random_instance(std::mt19937& rng, int side, int k, double obstacle_p) {
    std::uniform_real_distribution<double> dist(0.0, 1.0);
    for (;;) {
        std::vector<std::uint8_t> passable(static_cast<std::size_t>(side * side), 1);
        std::vector<int> cells;
        for (int i = 0; i < side * side; ++i) {
            if (dist(rng) < obstacle_p) {
                passable[static_cast<std::size_t>(i)] = 0;
            } else {
                cells.push_back(i);
            }
        }
        if (static_cast<int>(cells.size()) < k) {
            continue;
        }
        std::vector<int> goals = cells;
        std::shuffle(cells.begin(), cells.end(), rng);
        std::shuffle(goals.begin(), goals.end(), rng);
        std::vector<Agent> agents;
        for (std::size_t i = 0; i < static_cast<std::size_t>(k); ++i) {
            agents.push_back(Agent{cells[i], goals[i]});
        }
        return Instance{Grid(side, side, std::move(passable)), std::move(agents)};
    }
}

SolveResult run(const Instance& instance, ConflictPolicy policy, HighLevelHeuristic heuristic,
                std::uint64_t max_nodes) {
    CbsOptions options;
    options.policy = policy;
    options.heuristic = heuristic;
    options.max_hl_generated = max_nodes;
    return solve_cbs(instance, options);
}

}  // namespace

TEST_CASE("high-level heuristic names round-trip and unknown names are rejected") {
    for (const char* name : {"none", "cg", "wdg"}) {
        CHECK(high_level_heuristic_name(parse_high_level_heuristic(name)) == name);
    }
    CHECK_THROWS_AS(parse_high_level_heuristic("dg"), std::invalid_argument);
}

TEST_CASE("min_weighted_vertex_cover handles known graphs") {
    CHECK(min_weighted_vertex_cover({}) == 0);
    CHECK(min_weighted_vertex_cover({{0, 1, 1}}) == 1);
    CHECK(min_weighted_vertex_cover({{0, 1, 1}, {0, 2, 1}, {0, 3, 1}}) == 1);
    CHECK(min_weighted_vertex_cover({{0, 1, 1}, {1, 2, 1}, {0, 2, 1}}) == 2);
    CHECK(min_weighted_vertex_cover({{0, 1, 2}, {1, 2, 2}, {0, 2, 2}}) == 3);
    CHECK(min_weighted_vertex_cover({{0, 1, 4}, {5, 9, 3}}) == 7);
    CHECK(min_weighted_vertex_cover({{0, 1, 5}, {1, 2, 2}}) == 5);
    CHECK_THROWS_AS(min_weighted_vertex_cover({{1, 1, 1}}), std::invalid_argument);
    CHECK_THROWS_AS(min_weighted_vertex_cover({{0, 1, 0}}), std::invalid_argument);
}

TEST_CASE("min_weighted_vertex_cover equals exhaustive search on random graphs") {
    std::mt19937 rng(20261223);
    for (int iter = 0; iter < 300; ++iter) {
        const int max_weight = 1 + static_cast<int>(rng() % 3);
        const int n = 2 + static_cast<int>(rng() % (max_weight == 1 ? 8 : 5));
        const unsigned percent = 5 + static_cast<unsigned>(rng() % 90);
        std::vector<PairWeight> pairs;
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                if (rng() % 100 < percent) {
                    const int weight =
                        1 + static_cast<int>(rng() % static_cast<unsigned>(max_weight));
                    pairs.push_back(PairWeight{i, j, weight});
                }
            }
        }
        std::shuffle(pairs.begin(), pairs.end(), rng);
        CHECK(min_weighted_vertex_cover(pairs) == brute_force_cover(n, max_weight, pairs));
    }
}

TEST_CASE("min_weighted_vertex_cover stays a lower bound when the step budget runs out") {
    // A connected random graph too large to finish exactly within the budget, so the
    // matching bound applies: with unit weights it cannot exceed half the vertices.
    std::mt19937 rng(7);
    std::vector<PairWeight> pairs;
    const int n = 160;
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            if (j == i + 1 || rng() % 100 < 6) {
                pairs.push_back(PairWeight{i, j, 1});
            }
        }
    }
    const int bound = min_weighted_vertex_cover(pairs);
    CHECK(bound >= 1);
    CHECK(bound <= n / 2);
    CHECK(bound == min_weighted_vertex_cover(pairs));
}

TEST_CASE("pair_cost_increase matches the two-agent optimum and stays below it when cut short") {
    std::mt19937 rng(515);
    int dependent = 0;
    for (int iter = 0; iter < 400; ++iter) {
        const Instance instance = make_random_instance(rng, 5, 2, 0.2);
        const SolveResult exact =
            run(instance, ConflictPolicy::CardinalFirst, HighLevelHeuristic::None, 5'000);
        if (exact.status != SolveStatus::Solved) {
            continue;
        }
        const Deadline deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        const int optimum = exact.soc.value() - exact.lb_independent.value();
        auto node = std::make_shared<CTNode>();
        std::vector<HeuristicTable> heuristics;
        for (int i = 0; i < 2; ++i) {
            const Agent& agent = instance.agents[static_cast<std::size_t>(i)];
            heuristics.emplace_back(instance.grid, agent.goal);
            node->paths.push_back(std::make_shared<const Path>(
                find_path(instance.grid, heuristics.back(), agent.start,
                          ConstraintTable(i, agent.goal), deadline)
                    .path));
        }
        node->mdds.resize(2);
        int previous = 0;
        for (const std::uint64_t limit : {0ULL, 1ULL, 3ULL, 10ULL, 5'000ULL}) {
            const PairCostResult pair =
                pair_cost_increase(instance, heuristics, node, 0, 1, limit, deadline);
            CHECK_FALSE(pair.timed_out);
            CHECK(pair.increase <= optimum);
            CHECK(pair.increase >= previous);
            previous = pair.increase;
        }
        CHECK(previous == optimum);
        dependent += optimum > 0 ? 1 : 0;
    }
    CHECK(dependent > 30);
}

TEST_CASE("CG and WDG keep the optimal cost of plain CBS under every conflict policy") {
    std::mt19937 rng(4242);
    int solved = 0;
    for (int iter = 0; iter < 120; ++iter) {
        const int side = 4 + static_cast<int>(rng() % 3);
        const int k = 2 + static_cast<int>(rng() % 5);
        const Instance instance = make_random_instance(rng, side, k, 0.15);
        for (const ConflictPolicy policy :
             {ConflictPolicy::First, ConflictPolicy::Earliest, ConflictPolicy::CardinalFirst}) {
            const SolveResult plain = run(instance, policy, HighLevelHeuristic::None, 1'000);
            for (const HighLevelHeuristic heuristic :
                 {HighLevelHeuristic::CardinalGraph, HighLevelHeuristic::WeightedDependencyGraph}) {
                const SolveResult guided = run(instance, policy, heuristic, 1'000);
                if (plain.status == SolveStatus::Solved &&
                    guided.status == SolveStatus::Solved) {
                    ++solved;
                    CHECK(guided.soc == plain.soc);
                    PathList paths;
                    for (const Path& p : guided.paths) {
                        paths.push_back(std::make_shared<const Path>(p));
                    }
                    CHECK(detect_all_conflicts(paths).empty());
                }
                // An unfinished run must still report a valid lower bound.
                if (plain.status == SolveStatus::Solved &&
                    guided.status == SolveStatus::ResourceLimit) {
                    CHECK(guided.lb_certified.value() <= plain.soc.value());
                }
                CHECK((plain.status == SolveStatus::NoSolution) ==
                      (guided.status == SolveStatus::NoSolution));
            }
        }
    }
    CHECK(solved > 500);
}

TEST_CASE("guided frontier bounds never exceed the optimal cost when stopped early") {
    std::mt19937 rng(99);
    int interrupted = 0;
    for (int iter = 0; iter < 150; ++iter) {
        const Instance instance = make_random_instance(rng, 5, 6, 0.1);
        const SolveResult full =
            run(instance, ConflictPolicy::CardinalFirst, HighLevelHeuristic::None, 50'000);
        if (full.status != SolveStatus::Solved) {
            continue;
        }
        for (const std::uint64_t cap : {2, 4, 8, 16, 32}) {
            for (const HighLevelHeuristic heuristic :
                 {HighLevelHeuristic::CardinalGraph, HighLevelHeuristic::WeightedDependencyGraph}) {
                const SolveResult part = run(instance, ConflictPolicy::CardinalFirst, heuristic, cap);
                if (part.status == SolveStatus::ResourceLimit) {
                    ++interrupted;
                    CHECK(part.lb_certified.value() <= full.soc.value());
                }
            }
        }
    }
    CHECK(interrupted > 20);
}

}  // namespace mapf
