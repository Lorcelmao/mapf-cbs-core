#include <doctest.h>

#include <memory>

#include "cbs/cbs.h"
#include "cbs/conflict.h"
#include "core/grid.h"
#include "core/instance.h"

namespace mapf {
namespace {

void check_conflict_free(const SolveResult& res) {
    REQUIRE(res.status == SolveStatus::Solved);
    PathList list;
    for (const Path& p : res.paths) {
        list.push_back(std::make_shared<const Path>(p));
    }
    CHECK(detect_all_conflicts(list).empty());
}

}  // namespace

// Covers all five goal scenarios required by V5 section 9.

TEST_CASE("wait before reaching goal counts toward SOC") {
    // A: (0,0)->(0,1) dist 1, B: (0,1)->(0,2) dist 1 -> following succeeds at cost 2.
    // Now A: (0,0)->(0,2) dist 2, B: (1,1)->(0,1) dist 1. Wait at (1,1) vs passing:
    // At t=1 both reach (0,1); B waits 1 step before entering its goal (0,1) -> cost 2.
    const Grid g = grid_from_rows({"...", "@.@"});
    const Instance inst{g, {{g.cell(0, 0), g.cell(0, 2)}, {g.cell(1, 1), g.cell(0, 1)}}};

    const SolveResult res = solve_cbs(inst);
    check_conflict_free(res);
    CHECK(*res.soc == 4);  // A = 2, B = 2 (1 wait + 1 move into goal)
}

TEST_CASE("infinite wait after final goal arrival does not add to SOC") {
    // A arrives at t=1 and stays forever; B walks 4 steps without touching A.
    const Grid g = grid_from_rows({".....", "....."});
    const Instance inst{g, {{g.cell(0, 0), g.cell(0, 1)}, {g.cell(1, 0), g.cell(1, 4)}}};

    const SolveResult res = solve_cbs(inst);
    check_conflict_free(res);
    CHECK(*res.soc == 5);
    CHECK(res.paths[0].size() == 2);  // T_0 = 1, no trailing waits stored
    CHECK(res.paths[1].size() == 5);  // T_1 = 4
}

TEST_CASE("agent starting on its goal must leave to let another pass then return") {
    // Matches TV4 oracle_tests.cpp: ... / #.#, A (0,1)->(0,1), B (0,0)->(0,2).
    // A steps into pocket (1,1) at t=1, returns to (0,1) at t=2 (cost 2); B = 2 -> SOC* = 4.
    const Grid g = grid_from_rows({"...", "@.@"});
    const Instance inst{g, {{g.cell(0, 1), g.cell(0, 1)}, {g.cell(0, 0), g.cell(0, 2)}}};

    for (const ConflictPolicy policy :
         {ConflictPolicy::First, ConflictPolicy::Earliest, ConflictPolicy::CardinalFirst}) {
        CbsOptions opt;
        opt.policy = policy;
        const SolveResult res = solve_cbs(inst, opt);
        check_conflict_free(res);
        CHECK(*res.soc == 4);
        CHECK(res.paths[0] == Path{g.cell(0, 1), g.cell(1, 1), g.cell(0, 1)});
        CHECK(res.paths[1] == Path{g.cell(0, 0), g.cell(0, 1), g.cell(0, 2)});
    }
}

TEST_CASE("agent arriving early at goal receives future goal constraint when another passes") {
    // Grid: "...." / "@@.@". A: (0,1)->(0,2) dist 1; B: (0,0)->(0,3) dist 3.
    // A arrives at (0,2) at t=1, B enters (0,2) at t=2 -> vertex conflict at A's goal.
    // A steps into pocket (1,2) at t=2 and returns at t=3 (cost 3); B = 3 -> SOC* = 6.
    const Grid g = grid_from_rows({"....", "@@.@"});
    const Instance inst{g, {{g.cell(0, 1), g.cell(0, 2)}, {g.cell(0, 0), g.cell(0, 3)}}};

    for (const ConflictPolicy policy :
         {ConflictPolicy::First, ConflictPolicy::Earliest, ConflictPolicy::CardinalFirst}) {
        CbsOptions opt;
        opt.policy = policy;
        const SolveResult res = solve_cbs(inst, opt);
        check_conflict_free(res);
        CHECK(*res.soc == 6);
        CHECK(res.paths[0].size() == 4);
        CHECK(res.paths[0][2] == g.cell(1, 2));
        CHECK(res.paths[0][3] == g.cell(0, 2));
    }
}

TEST_CASE("agent goal may coincide with another agent start") {
    // A: (0,0)->(0,1), B: (0,1)->(0,2). Following lets both move at t=1 -> SOC* = 2.
    const Grid g = grid_from_rows({"..."});
    const Instance inst{g, {{0, 1}, {1, 2}}};

    const SolveResult res = solve_cbs(inst);
    check_conflict_free(res);
    CHECK(*res.soc == 2);
}

TEST_CASE("agent holding goal forces another agent to detour when no pocket exists") {
    // A holds (0,1) permanently (no pocket next to A except B's detour row).
    // Grid: "..." / "..." , A: (0,1)->(0,1), B: (0,0)->(0,2).
    // Either A yields (cost 2 + 2 = 4) or B detours (cost 0 + 4 = 4) -> SOC* = 4.
    const Grid g = grid_from_rows({"...", "..."});
    const Instance inst{g, {{g.cell(0, 1), g.cell(0, 1)}, {g.cell(0, 0), g.cell(0, 2)}}};

    const SolveResult res = solve_cbs(inst);
    check_conflict_free(res);
    CHECK(*res.soc == 4);
}

}  // namespace mapf
