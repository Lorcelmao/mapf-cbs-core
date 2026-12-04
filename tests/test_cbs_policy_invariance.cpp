#include <doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "cbs/cbs.h"
#include "cbs/conflict.h"
#include "cbs/ct_node.h"
#include "core/grid.h"
#include "core/instance.h"

namespace mapf {
namespace {

std::string test_data(const std::string& rel) {
    return std::string(MAPF_TEST_DATA_DIR) + "/" + rel;
}

Instance make_random_instance(std::mt19937& rng, int height, int width, int k, double obstacle_p) {
    std::uniform_real_distribution<double> dist(0.0, 1.0);
    std::vector<std::uint8_t> passable(static_cast<std::size_t>(height * width), 1);
    std::vector<int> free_cells;
    for (int i = 0; i < height * width; ++i) {
        if (dist(rng) < obstacle_p) {
            passable[static_cast<std::size_t>(i)] = 0;
        } else {
            free_cells.push_back(i);
        }
    }
    if (static_cast<int>(free_cells.size()) < k) {
        return make_random_instance(rng, height, width, k, 0.0);
    }
    std::vector<int> starts = free_cells;
    std::vector<int> goals = free_cells;
    std::shuffle(starts.begin(), starts.end(), rng);
    std::shuffle(goals.begin(), goals.end(), rng);
    std::vector<Agent> agents;
    agents.reserve(static_cast<std::size_t>(k));
    for (int i = 0; i < k; ++i) {
        agents.push_back(Agent{starts[static_cast<std::size_t>(i)], goals[static_cast<std::size_t>(i)]});
    }
    return Instance{Grid(height, width, std::move(passable)), std::move(agents)};
}

}  // namespace

TEST_CASE("First, Earliest and CardinalFirst yield identical SOC on tiny and MovingAI instances") {
    const std::vector<Instance> cases = {
        load_instance(test_data("tiny.map"), test_data("tiny.scen"), 3),
        load_instance(test_data("movingai/random-32-32-20.map"),
                      test_data("movingai/random-32-32-20-random-1.scen"), 5),
        load_instance(test_data("movingai/random-32-32-20.map"),
                      test_data("movingai/random-32-32-20-random-1.scen"), 8),
    };

    for (const Instance& inst : cases) {
        CbsOptions opt;
        opt.timeout_s = 5.0;
        opt.policy = ConflictPolicy::First;
        const SolveResult r_first = solve_cbs(inst, opt);
        opt.policy = ConflictPolicy::Earliest;
        const SolveResult r_earliest = solve_cbs(inst, opt);
        opt.policy = ConflictPolicy::CardinalFirst;
        const SolveResult r_cardinal = solve_cbs(inst, opt);

        REQUIRE(r_first.status == SolveStatus::Solved);
        REQUIRE(r_earliest.status == SolveStatus::Solved);
        REQUIRE(r_cardinal.status == SolveStatus::Solved);
        CHECK(*r_first.soc == *r_earliest.soc);
        CHECK(*r_first.soc == *r_cardinal.soc);
    }
}

TEST_CASE("all three policies agree on SOC across 20 random small instances") {
    std::mt19937 rng(123456u);
    int solved_all = 0;
    for (int trial = 0; trial < 20; ++trial) {
        const Instance inst = make_random_instance(rng, 4, 4, 3, 0.2);
        CbsOptions opt;
        opt.timeout_s = 0.5;
        opt.policy = ConflictPolicy::First;
        const SolveResult r1 = solve_cbs(inst, opt);
        opt.policy = ConflictPolicy::Earliest;
        const SolveResult r2 = solve_cbs(inst, opt);
        opt.policy = ConflictPolicy::CardinalFirst;
        const SolveResult r3 = solve_cbs(inst, opt);

        if (r1.status == SolveStatus::Solved && r2.status == SolveStatus::Solved) {
            CHECK(*r1.soc == *r2.soc);
        }
        if (r1.status == SolveStatus::Solved && r3.status == SolveStatus::Solved) {
            CHECK(*r1.soc == *r3.soc);
            ++solved_all;
        }
    }
    CHECK(solved_all >= 10);
}

TEST_CASE("custom ConflictSelector hook is called once per expanded node and preserves SOC*") {
    const Instance inst = load_instance(test_data("tiny.map"), test_data("tiny.scen"), 3);
    const SolveResult baseline = solve_cbs(inst);
    REQUIRE(baseline.status == SolveStatus::Solved);

    std::uint64_t hook_calls = 0;
    CbsOptions opt;
    // Choose the latest conflict instead of earliest/first.
    opt.selector = [&](const PathList& paths, ConflictPolicy, const CardinalityFn&,
                       SelectionStats*) -> std::optional<Conflict> {
        ++hook_calls;
        const std::vector<Conflict> all = detect_all_conflicts(paths);
        if (all.empty()) {
            return std::nullopt;
        }
        Conflict latest = all.front();
        for (const Conflict& c : all) {
            if (earlier(latest, c)) {
                latest = c;
            }
        }
        return latest;
    };

    const SolveResult custom = solve_cbs(inst, opt);
    REQUIRE(custom.status == SolveStatus::Solved);
    CHECK(*custom.soc == *baseline.soc);
    CHECK(hook_calls == custom.hl_expanded);
}

TEST_CASE("custom BypassEvaluator preserves parent constraint chain and SOC*") {
    // 2x3 open grid matching TV4 bypass fixture: two agents can bypass a single
    // conflict at equal SOC without branching.
    const Grid g = grid_from_rows({"...", "..."});
    const Instance inst{g, {{g.cell(0, 0), g.cell(1, 2)}, {g.cell(0, 2), g.cell(1, 0)}}};
    const SolveResult baseline = solve_cbs(inst);
    REQUIRE(baseline.status == SolveStatus::Solved);

    int accepted = 0;
    bool checked_parent_chain = true;
    CbsOptions opt;
    opt.policy = ConflictPolicy::Earliest;
    opt.bypass = [&](const CTNode& parent, const PathList& candidate, int candidate_conflicts) {
        if (!satisfies_constraints(parent, candidate)) {
            checked_parent_chain = false;
            return false;
        }
        if (candidate_conflicts < parent.conflicting_pairs) {
            ++accepted;
            return true;
        }
        return false;
    };

    const SolveResult with_bypass = solve_cbs(inst, opt);
    REQUIRE(with_bypass.status == SolveStatus::Solved);
    CHECK(checked_parent_chain);
    CHECK(accepted >= 1);
    CHECK(*with_bypass.soc == *baseline.soc);
    CHECK(with_bypass.ll_calls <= inst.agents.size() + 2ULL * (with_bypass.hl_expanded - 1ULL));

    // Confirm on a small MovingAI case that Bypass keeps optimal SOC as well.
    const Instance ma = load_instance(test_data("movingai/random-32-32-20.map"),
                                      test_data("movingai/random-32-32-20-random-1.scen"), 8);
    const SolveResult ma_base = solve_cbs(ma);
    const SolveResult ma_bp = solve_cbs(ma, opt);
    REQUIRE(ma_base.status == SolveStatus::Solved);
    REQUIRE(ma_bp.status == SolveStatus::Solved);
    CHECK(*ma_bp.soc == *ma_base.soc);
}

}  // namespace mapf
