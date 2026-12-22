#include <doctest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cbs/cbs.h"
#include "cbs/conflict.h"
#include "cbs/high_level_heuristic.h"
#include "core/grid.h"
#include "core/instance.h"

// Regression instances whose optimal sum-of-costs (SOC*) was verified
// independently by TV4's joint-state oracle (er1608/multi_agent_path @ 7aac0ed)
// across all three conflict policies (first, earliest, cardinal) from the
// Phase 4 cross-check (164 instances, 492 policy runs, 0 mismatches).

namespace mapf {
namespace {

struct OracleCase {
    const char* name;
    std::vector<std::string> rows;
    std::vector<std::pair<int, int>> starts;
    std::vector<std::pair<int, int>> goals;
    int optimal_soc;
};

Instance to_instance(const OracleCase& tc) {
    Grid grid = grid_from_rows(tc.rows);
    std::vector<Agent> agents;
    agents.reserve(tc.starts.size());
    for (std::size_t i = 0; i < tc.starts.size(); ++i) {
        agents.push_back(Agent{grid.cell(tc.starts[i].first, tc.starts[i].second),
                               grid.cell(tc.goals[i].first, tc.goals[i].second)});
    }
    return Instance{std::move(grid), std::move(agents)};
}

}  // namespace

TEST_CASE("CBS matches TV4 joint-state oracle SOC* across hard small fixtures") {
    const std::vector<OracleCase> fixtures = {
        {"tv4_tiny", {"...", "..."}, {{0, 0}, {1, 2}}, {{0, 2}, {1, 0}}, 4},
        {"tv4_leave_goal", {"...", "@.@"}, {{0, 1}, {0, 0}}, {{0, 1}, {0, 2}}, 4},
        {"g2_113", {".@.@@", ".@..@", ".@@..", "....@"}, {{0, 0}, {2, 0}, {3, 3}}, {{2, 4}, {1, 2}, {2, 0}}, 28},
        {"g3_156", {".@@@@", ".@.@@", "....."}, {{2, 3}, {1, 0}}, {{0, 0}, {2, 0}}, 15},
        {"g2_108", {".@..", ".@..", "...@", "@.@."}, {{2, 0}, {2, 2}, {0, 3}}, {{1, 2}, {2, 0}, {2, 1}}, 17},
        {"g3_140", {"....", ".@.."}, {{0, 2}, {1, 2}, {1, 0}}, {{0, 2}, {0, 3}, {1, 3}}, 13},
        {"g3_120", {"@.@.", "...."}, {{0, 3}, {1, 0}}, {{1, 1}, {0, 3}}, 12},
        {"g2_068", {"...@@", ".@...", ".@@..", ".@@.@"}, {{3, 3}, {1, 3}, {0, 0}}, {{3, 3}, {0, 2}, {1, 4}}, 12},
        {"g2_088", {"..@..", "..@@.", "@.@..", "@@.@."}, {{2, 3}, {0, 4}, {1, 1}}, {{0, 4}, {2, 4}, {0, 1}}, 10},
        {"g2_095", {"....@", ".@...", "..@..", "@@@.@"}, {{0, 2}, {1, 2}, {3, 3}}, {{0, 3}, {0, 0}, {2, 1}}, 17},
        {"tv1_tiny", {".....", ".@@..", "..@..", "....@"}, {{0, 0}, {1, 3}, {2, 1}}, {{0, 4}, {3, 0}, {3, 3}}, 16},
        {"g3_153", {".....", "@@..."}, {{0, 1}, {0, 2}, {1, 2}}, {{1, 4}, {0, 3}, {0, 0}}, 11},
        {"g2_086", {".@.@", ".@..", "....", "...."}, {{3, 2}, {1, 2}, {0, 0}}, {{2, 1}, {1, 0}, {1, 2}}, 14},
        {"g3_129", {"....", "@..@"}, {{1, 2}, {0, 0}, {0, 3}}, {{0, 3}, {0, 2}, {0, 0}}, 10},
        {"g1_059", {".@@", "...", ".@."}, {{1, 1}, {2, 0}}, {{1, 0}, {1, 2}}, 7},
        {"g1_038", {"....", "@...", "..@."}, {{2, 1}, {0, 3}}, {{1, 1}, {2, 1}}, 8},
        {"g1_046", {"..@", "@..", "..."}, {{2, 1}, {1, 2}}, {{2, 1}, {2, 0}}, 6},
        {"g2_073", {"@....", ".....", "@..@.", "..@@."}, {{2, 2}, {1, 1}, {3, 1}}, {{1, 2}, {0, 1}, {3, 4}}, 12},
        {"g3_154", {".....", "@...@"}, {{1, 3}, {1, 2}, {0, 4}}, {{1, 3}, {0, 3}, {0, 1}}, 7},
        {"g2_077", {"....", "....", "..@.", "@..."}, {{0, 0}, {2, 1}, {1, 2}}, {{3, 1}, {0, 0}, {2, 1}}, 11},
        {"g2_078", {"..@@.", ".....", "@.@..", "..@.@"}, {{3, 0}, {2, 4}, {0, 0}}, {{0, 1}, {1, 3}, {2, 1}}, 11},
        {"g2_110", {"...@", "..@.", "....", "...@"}, {{1, 1}, {2, 3}, {2, 2}}, {{3, 2}, {0, 1}, {1, 0}}, 12},
    };

    for (const OracleCase& tc : fixtures) {
        CAPTURE(tc.name);
        const Instance inst = to_instance(tc);
        for (const ConflictPolicy policy :
             {ConflictPolicy::First, ConflictPolicy::Earliest, ConflictPolicy::CardinalFirst}) {
            CAPTURE(conflict_policy_name(policy));
            for (const HighLevelHeuristic heuristic :
                 {HighLevelHeuristic::None, HighLevelHeuristic::CardinalGraph,
                  HighLevelHeuristic::WeightedDependencyGraph}) {
                CAPTURE(high_level_heuristic_name(heuristic));
                CbsOptions opt;
                opt.policy = policy;
                opt.heuristic = heuristic;
                opt.timeout_s = 5.0;
                const SolveResult res = solve_cbs(inst, opt);
                REQUIRE(res.status == SolveStatus::Solved);
                REQUIRE(res.soc.has_value());
                CHECK(*res.soc == tc.optimal_soc);
                CHECK(res.lb_certified == tc.optimal_soc);
                CHECK(res.lb_source == "optimal");
                CHECK(res.runtime_s < opt.timeout_s);
                CHECK(res.ll_calls == inst.agents.size() + 2ULL * (res.hl_expanded - 1ULL));
                PathList list;
                list.reserve(res.paths.size());
                for (const Path& p : res.paths) {
                    list.push_back(std::make_shared<const Path>(p));
                }
                CHECK(detect_all_conflicts(list).empty());
            }
        }
    }
}

}  // namespace mapf
