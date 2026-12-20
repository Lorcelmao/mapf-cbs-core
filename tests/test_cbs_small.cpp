#include <doctest.h>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <vector>

#include "cbs/cbs.h"
#include "cbs/conflict.h"
#include "cbs/ct_node.h"
#include "core/grid.h"
#include "core/instance.h"

namespace mapf {
namespace {

void check_valid_solution(const Instance& inst, const SolveResult& res) {
    REQUIRE(res.status == SolveStatus::Solved);
    REQUIRE(res.soc.has_value());
    REQUIRE(res.makespan.has_value());
    REQUIRE(res.paths.size() == inst.agents.size());

    int soc = 0;
    int makespan = 0;
    PathList list;
    list.reserve(res.paths.size());
    for (std::size_t i = 0; i < res.paths.size(); ++i) {
        const Path& p = res.paths[i];
        REQUIRE_FALSE(p.empty());
        CHECK(p.front() == inst.agents[i].start);
        CHECK(p.back() == inst.agents[i].goal);
        // Normal form: no trailing wait at the goal (docs/mapf-spec.md section 3).
        if (p.size() > 1) {
            CHECK(p[p.size() - 2] != inst.agents[i].goal);
        }
        for (std::size_t t = 0; t < p.size(); ++t) {
            REQUIRE(p[t] >= 0);
            REQUIRE(p[t] < inst.grid.size());
            CHECK(inst.grid.passable(p[t]));
            if (t > 0) {
                const int dr = std::abs(inst.grid.row(p[t]) - inst.grid.row(p[t - 1]));
                const int dc = std::abs(inst.grid.col(p[t]) - inst.grid.col(p[t - 1]));
                CHECK(dr + dc <= 1);
            }
        }
        const int cost = static_cast<int>(p.size()) - 1;
        soc += cost;
        if (cost > makespan) {
            makespan = cost;
        }
        list.push_back(std::make_shared<const Path>(p));
    }
    CHECK(detect_all_conflicts(list).empty());
    CHECK(*res.soc == soc);
    CHECK(*res.makespan == makespan);
    REQUIRE(res.lb_independent.has_value());
    REQUIRE(res.lb_frontier.has_value());
    REQUIRE(res.lb_certified.has_value());
    CHECK(*res.lb_independent <= *res.soc);
    CHECK(*res.lb_frontier == *res.soc);
    CHECK(*res.lb_certified == *res.soc);
    CHECK(res.lb_source == "optimal");
    CHECK(res.frontier_consistent == true);
    CHECK(res.ll_calls == inst.agents.size() + 2ULL * (res.hl_expanded - 1ULL));
    CHECK(res.runtime_lowlevel_s + res.runtime_detect_s <= res.runtime_s + 1e-9);
}

}  // namespace

TEST_CASE("non-conflicting agents finish at the root node") {
    const Grid g = grid_from_rows({"...", "...", "..."});
    const Instance inst{g, {{g.cell(0, 0), g.cell(0, 2)}, {g.cell(2, 0), g.cell(2, 2)}}};

    const SolveResult res = solve_cbs(inst);
    check_valid_solution(inst, res);
    CHECK(*res.soc == 4);
    CHECK(*res.makespan == 2);
    CHECK(res.hl_expanded == 1);
    CHECK(res.hl_generated == 1);
    CHECK(res.ll_calls == 2);
}

TEST_CASE("single stationary agent has zero SOC and makespan") {
    const Grid g = grid_from_rows({"."});
    const Instance inst{g, {{0, 0}}};

    const SolveResult res = solve_cbs(inst);
    check_valid_solution(inst, res);
    CHECK(*res.soc == 0);
    CHECK(*res.makespan == 0);
    CHECK(res.paths[0] == Path{0});
}

TEST_CASE("corridor with middle pocket swaps two agents with SOC 7") {
    // Hand-solved: one agent steps into pocket (1,1) (cost 4); the other waits
    // once at its start then passes using following moves (cost 3). SOC* = 7.
    const Grid g = grid_from_rows({"...", "@.@"});
    const Instance inst{g, {{g.cell(0, 0), g.cell(0, 2)}, {g.cell(0, 2), g.cell(0, 0)}}};

    const SolveResult res = solve_cbs(inst);
    check_valid_solution(inst, res);
    CHECK(*res.soc == 7);
    CHECK(*res.makespan == 4);
    CHECK(*res.lb_independent == 4);
}

TEST_CASE("crossing agents on 3x3 grid achieve SOC 5") {
    // A: (1,0)->(1,2) dist 2; B: (0,1)->(2,1) dist 2; collide at (1,1) at t=1.
    // One waits one step -> SOC* = 5.
    const Grid g = grid_from_rows({"...", "...", "..."});
    const Instance inst{g, {{g.cell(1, 0), g.cell(1, 2)}, {g.cell(0, 1), g.cell(2, 1)}}};

    const SolveResult res = solve_cbs(inst);
    check_valid_solution(inst, res);
    CHECK(*res.soc == 5);
    CHECK(*res.makespan == 3);
}

TEST_CASE("adjacent swap on 2x2 open grid achieves SOC 4") {
    // Hand-solved: one detours around the opposite row (cost 3) while the other
    // goes directly (cost 1) -> SOC* = 4 (or both go around for 4).
    const Grid g = grid_from_rows({"..", ".."});
    const Instance inst{g, {{g.cell(0, 0), g.cell(0, 1)}, {g.cell(0, 1), g.cell(0, 0)}}};

    const SolveResult res = solve_cbs(inst);
    check_valid_solution(inst, res);
    CHECK(*res.soc == 4);
}

TEST_CASE("three agents passing through a narrow crossroad") {
    // Plus-shaped intersection: A top->bottom, B left->right, C right->left.
    const Grid g = grid_from_rows({"@.@","...", "@.@"});
    const Instance inst{
        g,
        {{g.cell(0, 1), g.cell(2, 1)},
         {g.cell(1, 0), g.cell(1, 2)},
         {g.cell(1, 2), g.cell(1, 0)}},
    };
    const SolveResult res = solve_cbs(inst);
    check_valid_solution(inst, res);
    CHECK(*res.soc >= *res.lb_independent);
    CHECK(*res.lb_independent == 6);
}

TEST_CASE("unreachable goal returns NoSolution without running low-level search") {
    const Grid g = grid_from_rows({".@."});
    const Instance inst{g, {{0, 2}}};

    const SolveResult res = solve_cbs(inst);
    CHECK(res.status == SolveStatus::NoSolution);
    CHECK(res.error.find("cannot reach its goal") != std::string::npos);
    CHECK(res.ll_calls == 0);
    CHECK_FALSE(res.soc.has_value());
}

TEST_CASE("closed 1x2 corridor swap stops cleanly on timeout with consistent frontier LB") {
    const Grid g = grid_from_rows({".."});
    const Instance inst{g, {{0, 1}, {1, 0}}};
    CbsOptions opt;
    opt.timeout_s = 0.05;
    opt.max_hl_generated = 0;
    opt.max_memory_bytes = 0;

    const auto t0 = std::chrono::steady_clock::now();
    const SolveResult res = solve_cbs(inst, opt);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    CHECK(res.status == SolveStatus::Timeout);
    CHECK(wall < 0.5);
    REQUIRE(res.lb_independent.has_value());
    CHECK(*res.lb_independent == 2);
    REQUIRE(res.lb_frontier.has_value());
    CHECK(*res.lb_frontier >= *res.lb_independent);
    CHECK(res.frontier_consistent == true);
    REQUIRE(res.lb_certified.has_value());
    CHECK(*res.lb_certified == *res.lb_frontier);
}

TEST_CASE("node cap triggers ResourceLimit with consistent frontier LB") {
    const Grid g = grid_from_rows({".."});
    const Instance inst{g, {{0, 1}, {1, 0}}};
    CbsOptions opt;
    opt.timeout_s = 5.0;
    opt.max_hl_generated = 5;
    opt.max_memory_bytes = 0;

    const SolveResult res = solve_cbs(inst, opt);
    CHECK(res.status == SolveStatus::ResourceLimit);
    CHECK(res.hl_generated >= 5);
    CHECK(res.error.find("node limit") != std::string::npos);
    CHECK(res.frontier_consistent == true);
    REQUIRE(res.lb_independent.has_value());
    REQUIRE(res.lb_frontier.has_value());
    REQUIRE(res.lb_certified.has_value());
    CHECK(*res.lb_independent <= *res.lb_frontier);
    CHECK(*res.lb_certified >= *res.lb_frontier);
}

TEST_CASE("tiny timeout expiring before root completes marks frontier_consistent false") {
    const Grid g = grid_from_rows({"...", "...", "..."});
    const Instance inst{g, {{0, 8}, {2, 6}}};
    CbsOptions opt;
    opt.timeout_s = 1e-12;

    const SolveResult res = solve_cbs(inst, opt);
    CHECK(res.status == SolveStatus::Timeout);
    CHECK(res.frontier_consistent == false);
    CHECK_FALSE(res.lb_frontier.has_value());
    if (res.lb_independent.has_value()) {
        CHECK(res.lb_certified == res.lb_independent);
        CHECK(res.lb_source == "independent");
    } else {
        CHECK_FALSE(res.lb_certified.has_value());
        CHECK(res.lb_source.empty());
    }
}

TEST_CASE("solve_cbs is deterministic across repeated calls") {
    const Grid g = grid_from_rows({"...", "@.@", "..."});
    const Instance inst{
        g,
        {{g.cell(0, 0), g.cell(2, 2)},
         {g.cell(2, 0), g.cell(0, 2)},
         {g.cell(0, 2), g.cell(2, 0)}},
    };
    CbsOptions opt;
    opt.policy = ConflictPolicy::CardinalFirst;

    const SolveResult a = solve_cbs(inst, opt);
    const SolveResult b = solve_cbs(inst, opt);
    check_valid_solution(inst, a);
    CHECK(a.soc == b.soc);
    CHECK(a.paths == b.paths);
    CHECK(a.hl_expanded == b.hl_expanded);
    CHECK(a.hl_generated == b.hl_generated);
    CHECK(a.ll_expanded == b.ll_expanded);
}

TEST_CASE("solve_cbs rejects invalid inputs") {
    const Grid g = grid_from_rows({".."});
    CHECK_THROWS_AS(solve_cbs(Instance{g, {}}), std::invalid_argument);
    CbsOptions bad;
    bad.timeout_s = 0.0;
    CHECK_THROWS_AS(solve_cbs(Instance{g, {{0, 1}}}, bad), std::invalid_argument);
    CHECK_THROWS_AS(solve_cbs(Instance{g, {{0, 1}, {0, 0}}}), std::invalid_argument);

    // Duplicate goals are unsolvable under stay-at-target.
    const SolveResult dup_goal = solve_cbs(Instance{g, {{0, 1}, {1, 1}}});
    CHECK(dup_goal.status == SolveStatus::NoSolution);

    // Custom selector returning out-of-range agent indices is rejected cleanly.
    CbsOptions bad_sel;
    bad_sel.selector = [](const PathList&, ConflictPolicy, const CardinalityFn&,
                          SelectionStats*) -> std::optional<Conflict> {
        return Conflict{0, 5, ConflictType::Vertex, 0, -1, 0};
    };
    CHECK_THROWS_AS(solve_cbs(Instance{g, {{0, 1}, {1, 0}}}, bad_sel), std::invalid_argument);
}

TEST_CASE("destroying a chain of 100000 CTNodes does not overflow the stack") {
    auto head = std::make_shared<CTNode>();
    for (int i = 0; i < 100000; ++i) {
        auto next = std::make_shared<CTNode>();
        next->parent = std::move(head);
        next->constraint = Constraint{0, ConstraintType::Vertex, -1, 0, i};
        head = std::move(next);
    }
    head.reset();
    CHECK(head.get() == nullptr);
}

}  // namespace mapf
