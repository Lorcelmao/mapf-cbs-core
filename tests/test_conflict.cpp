#include <doctest.h>

#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "cbs/conflict.h"
#include "core/grid.h"
#include "lowlevel/constraint_table.h"
#include "lowlevel/heuristic_table.h"
#include "lowlevel/mdd.h"

namespace mapf {
namespace {

PathList make_paths(const std::vector<Path>& raw) {
    PathList out;
    out.reserve(raw.size());
    for (const Path& p : raw) {
        out.push_back(std::make_shared<const Path>(p));
    }
    return out;
}

std::optional<Conflict> exhaustive_cardinal_select(const PathList& paths,
                                                   const CardinalityFn& classify) {
    const std::vector<Conflict> all = detect_all_conflicts(paths);
    std::optional<Conflict> best;
    int best_rank = 3;
    for (const Conflict& c : all) {
        const Cardinality card = classify(c);
        const int rank = card == Cardinality::Cardinal       ? 0
                         : card == Cardinality::SemiCardinal ? 1
                                                             : 2;
        if (!best.has_value() || rank < best_rank || (rank == best_rank && earlier(c, *best))) {
            best = c;
            best_rank = rank;
        }
    }
    return best;
}

}  // namespace

TEST_CASE("conflict policy parsing and formatting round-trip") {
    CHECK(parse_conflict_policy("first") == ConflictPolicy::First);
    CHECK(parse_conflict_policy("earliest") == ConflictPolicy::Earliest);
    CHECK(parse_conflict_policy("cardinal") == ConflictPolicy::CardinalFirst);
    CHECK(conflict_policy_name(ConflictPolicy::First) == "first");
    CHECK(conflict_policy_name(ConflictPolicy::Earliest) == "earliest");
    CHECK(conflict_policy_name(ConflictPolicy::CardinalFirst) == "cardinal");
    CHECK_THROWS_AS(parse_conflict_policy("latest"), std::invalid_argument);
}

TEST_CASE("location_at handles bounds and stay-at-target") {
    const Path empty;
    CHECK(location_at(empty, 0) == -1);

    const Path p = {10, 11, 15};
    CHECK(location_at(p, -1) == -1);
    CHECK(location_at(p, 0) == 10);
    CHECK(location_at(p, 1) == 11);
    CHECK(location_at(p, 2) == 15);
    CHECK(location_at(p, 100) == 15);
}

TEST_CASE("detects vertex, edge-swap and stay-at-target goal conflicts") {
    // Vertex conflict at t = 1.
    const auto v = first_conflict_between({0, 1, 2}, {4, 1, 5}, 0, 1);
    REQUIRE(v.has_value());
    CHECK(*v == Conflict{0, 1, ConflictType::Vertex, 1, -1, 1});

    // Edge-swap conflict at arrival time t = 1, even when agent order is reversed.
    const auto e = first_conflict_between({1, 0}, {0, 1}, 3, 1);
    REQUIRE(e.has_value());
    CHECK(*e == Conflict{1, 3, ConflictType::Edge, 0, 1, 1});

    // Vertex conflict at t = 0.
    const auto t0 = first_conflict_between({7}, {7, 8}, 0, 2);
    REQUIRE(t0.has_value());
    CHECK(*t0 == Conflict{0, 2, ConflictType::Vertex, 7, -1, 0});

    // Stay-at-target: agent 0 reaches goal 2 at t = 1; agent 1 enters 2 at t = 4.
    const auto goal_hit = first_conflict_between({0, 2}, {5, 6, 7, 8, 2, 9}, 0, 1);
    REQUIRE(goal_hit.has_value());
    CHECK(*goal_hit == Conflict{0, 1, ConflictType::Vertex, 2, -1, 4});
}

TEST_CASE("following moves and independent waits are not conflicts") {
    // Agent 0 leaves cell 1 at t = 1 while agent 1 enters cell 1 at t = 1.
    CHECK_FALSE(first_conflict_between({1, 2, 3}, {0, 1, 2}, 0, 1).has_value());
    // Both agents wait on distinct cells.
    CHECK_FALSE(first_conflict_between({0, 0, 0}, {5, 5, 5}, 0, 1).has_value());
    // Agent 1 visits cell 0 strictly after agent 0 leaves it.
    CHECK_FALSE(first_conflict_between({0, 1}, {2, 2, 0}, 0, 1).has_value());
    // An agent never conflicts with itself.
    CHECK_FALSE(first_conflict_between({0, 1, 2}, {0, 1, 2}, 1, 1).has_value());
}

TEST_CASE("earlier defines the documented total order") {
    const Conflict c_t1{0, 1, ConflictType::Vertex, 5, -1, 1};
    const Conflict c_t2{0, 1, ConflictType::Vertex, 5, -1, 2};
    const Conflict c_a02{0, 2, ConflictType::Vertex, 5, -1, 1};
    const Conflict c_a12{1, 2, ConflictType::Vertex, 5, -1, 1};
    const Conflict c_edge{0, 1, ConflictType::Edge, 1, 2, 1};
    const Conflict c_v9{0, 1, ConflictType::Vertex, 9, -1, 1};

    CHECK(earlier(c_t1, c_t2));
    CHECK(earlier(c_t1, c_a02));
    CHECK(earlier(c_a02, c_a12));
    CHECK(earlier(c_t1, c_edge));
    CHECK(earlier(c_t1, c_v9));
    CHECK_FALSE(earlier(c_t1, c_t1));
}

TEST_CASE("First and Earliest choose different conflicts when pair order disagrees with time") {
    // Pair (0, 1) conflicts at t = 3 (cell 30); pair (1, 2) conflicts at t = 1 (cell 11).
    const PathList paths = make_paths({
        {0, 1, 2, 30},
        {10, 11, 12, 30},
        {20, 11, 22, 23},
    });

    SelectionStats s_first;
    const auto first = default_select_conflict(paths, ConflictPolicy::First, {}, &s_first);
    REQUIRE(first.has_value());
    CHECK(*first == Conflict{0, 1, ConflictType::Vertex, 30, -1, 3});
    CHECK(s_first.conflicts_seen == 1);

    SelectionStats s_earliest;
    const auto earliest = default_select_conflict(paths, ConflictPolicy::Earliest, {}, &s_earliest);
    REQUIRE(earliest.has_value());
    CHECK(*earliest == Conflict{1, 2, ConflictType::Vertex, 11, -1, 1});
    CHECK(s_earliest.conflicts_seen == 1);
}

TEST_CASE("CardinalFirst ranks Cardinal > SemiCardinal > NonCardinal and requires classify") {
    const PathList paths = make_paths({
        {0, 5, 6, 7},
        {1, 5, 8, 9},
        {2, 3, 6, 9},
    });
    CHECK_THROWS_AS(default_select_conflict(paths, ConflictPolicy::CardinalFirst),
                    std::invalid_argument);

    // Three conflicts: (0,1,v=5,t=1), (0,2,v=6,t=2), (1,2,v=9,t=3).
    // Mark (0,2,t=2) as Cardinal and (0,1,t=1) as SemiCardinal.
    auto classify = [](const Conflict& c) {
        if (c.a1 == 0 && c.a2 == 2 && c.t == 2) {
            return Cardinality::Cardinal;
        }
        if (c.a1 == 0 && c.a2 == 1 && c.t == 1) {
            return Cardinality::SemiCardinal;
        }
        return Cardinality::NonCardinal;
    };
    SelectionStats stats;
    const auto chosen =
        default_select_conflict(paths, ConflictPolicy::CardinalFirst, classify, &stats);
    REQUIRE(chosen.has_value());
    CHECK(*chosen == Conflict{0, 2, ConflictType::Vertex, 6, -1, 2});
    // Short-circuited right at t = 2 without classifying t = 3.
    CHECK(stats.classified == 2);
    CHECK(stats.cardinal == 1);
    CHECK(stats.semi_cardinal == 1);
    CHECK(stats.non_cardinal == 0);
}

TEST_CASE("short-circuit CardinalFirst matches exhaustive classification on 200 random sets") {
    std::mt19937 rng(20261204u);
    for (int trial = 0; trial < 200; ++trial) {
        const int k = 2 + static_cast<int>(rng() % 5);
        std::vector<Path> raw(static_cast<std::size_t>(k));
        for (int a = 0; a < k; ++a) {
            const int len = 1 + static_cast<int>(rng() % 10);
            raw[static_cast<std::size_t>(a)].resize(static_cast<std::size_t>(len));
            for (int t = 0; t < len; ++t) {
                raw[static_cast<std::size_t>(a)][static_cast<std::size_t>(t)] =
                    static_cast<int>(rng() % 6);
            }
        }
        const PathList paths = make_paths(raw);

        using Key = std::tuple<int, int, int, int, int, int>;
        std::map<Key, Cardinality> table;
        for (const Conflict& c : detect_all_conflicts(paths)) {
            const int r = static_cast<int>(rng() % 10);
            const Cardinality card = r < 2   ? Cardinality::Cardinal
                                     : r < 6 ? Cardinality::SemiCardinal
                                             : Cardinality::NonCardinal;
            table.emplace(Key{c.t, c.a1, c.a2, c.type == ConflictType::Vertex ? 0 : 1, c.v1, c.v2},
                          card);
        }
        auto classify = [&](const Conflict& c) {
            return table.at(
                Key{c.t, c.a1, c.a2, c.type == ConflictType::Vertex ? 0 : 1, c.v1, c.v2});
        };

        const auto fast = default_select_conflict(paths, ConflictPolicy::CardinalFirst, classify);
        const auto slow = exhaustive_cardinal_select(paths, classify);
        CHECK(fast == slow);
    }
}

TEST_CASE("mdd_forces handles singletons, branches, stay-at-target and edges") {
    // 1x3 corridor: unique optimal path 0 -> 1 -> 2.
    const Grid corridor = grid_from_rows({"..."});
    const HeuristicTable h0(corridor, 2);
    const ConstraintTable c0(0, 2);
    const Mdd m_corridor = build_mdd(corridor, h0, 0, c0, 2);
    REQUIRE_FALSE(m_corridor.empty());

    const Conflict mid{0, 1, ConflictType::Vertex, 1, -1, 1};
    CHECK(mdd_forces(m_corridor, mid, 0));
    CHECK_THROWS_AS(mdd_forces(m_corridor, mid, 2), std::invalid_argument);

    // Stay-at-target at t > mdd.cost(): goal cell (2) is forced forever; non-goal is not.
    CHECK(mdd_forces(m_corridor, Conflict{0, 1, ConflictType::Vertex, 2, -1, 7}, 0));
    CHECK_FALSE(mdd_forces(m_corridor, Conflict{0, 1, ConflictType::Vertex, 1, -1, 7}, 0));

    // Edge forced within cost, never forced after cost.
    CHECK(mdd_forces(m_corridor, Conflict{0, 1, ConflictType::Edge, 0, 1, 1}, 0));
    CHECK(mdd_forces(m_corridor, Conflict{1, 0, ConflictType::Edge, 1, 0, 1}, 0));
    CHECK_FALSE(mdd_forces(m_corridor, Conflict{0, 1, ConflictType::Edge, 1, 2, 3}, 0));

    // Empty 2x2 grid: 0 -> 3 (cost 2) has two optimal paths (via 1 or via 2).
    const Grid box = grid_from_rows({"..", ".."});
    const HeuristicTable hb(box, 3);
    const ConstraintTable cb(1, 3);
    const Mdd m_box = build_mdd(box, hb, 0, cb, 2);
    REQUIRE_FALSE(m_box.empty());
    CHECK(m_box.width(1) == 2);

    // Neither cell 1 nor edge 0->1 is forced because of the alternative path via 2.
    CHECK_FALSE(mdd_forces(m_box, Conflict{0, 1, ConflictType::Vertex, 1, -1, 1}, 1));
    CHECK_FALSE(mdd_forces(m_box, Conflict{0, 1, ConflictType::Edge, 1, 0, 1}, 1));
    CHECK_FALSE(mdd_forces(m_box, Conflict{0, 1, ConflictType::Edge, 3, 1, 2}, 1));

    // Cardinal vs SemiCardinal vs NonCardinal combination.
    CHECK(classify_conflict_with_mdds(mid, m_corridor, m_box) == Cardinality::SemiCardinal);
    CHECK(classify_conflict_with_mdds(Conflict{0, 1, ConflictType::Vertex, 1, -1, 1}, m_corridor,
                                      m_corridor) == Cardinality::Cardinal);
    CHECK(classify_conflict_with_mdds(Conflict{0, 1, ConflictType::Vertex, 1, -1, 1}, m_box,
                                      m_box) == Cardinality::NonCardinal);

    // Empty MDD never forces.
    const Mdd empty_mdd;
    CHECK_FALSE(mdd_forces(empty_mdd, mid, 0));
}

TEST_CASE("incremental count_conflicting_pairs_with agrees with full recount on 100 random edits") {
    std::mt19937 rng(424242u);
    for (int trial = 0; trial < 100; ++trial) {
        const int k = 2 + static_cast<int>(rng() % 6);
        auto rand_path = [&]() {
            const int len = 1 + static_cast<int>(rng() % 8);
            Path p(static_cast<std::size_t>(len));
            for (int t = 0; t < len; ++t) {
                p[static_cast<std::size_t>(t)] = static_cast<int>(rng() % 5);
            }
            return std::make_shared<const Path>(std::move(p));
        };
        PathList paths(static_cast<std::size_t>(k));
        for (int a = 0; a < k; ++a) {
            paths[static_cast<std::size_t>(a)] = rand_path();
        }
        const int before = count_conflicting_pairs(paths);
        const int agent = static_cast<int>(rng() % static_cast<unsigned>(k));
        const int old_with = count_conflicting_pairs_with(paths, agent);
        paths[static_cast<std::size_t>(agent)] = rand_path();
        const int new_with = count_conflicting_pairs_with(paths, agent);
        const int after = count_conflicting_pairs(paths);
        CHECK(after == before - old_with + new_with);
    }
}

}  // namespace mapf
