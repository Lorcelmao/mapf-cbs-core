#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/types.h"
#include "lowlevel/mdd.h"

// Conflict detection, selection hook, and MDD-based cardinality classification.
// Semantics follow docs/mapf-spec.md sections 4 and 6.
//
// Attribution note: in the group division of work (V5), conflict prioritization
// policy design and ablation belong to TV3 (mapf_conflict). `ConflictSelector`
// lets the top-level group repo plug TV3's `select_conflict()` directly into
// `solve_cbs()` without editing cbs.cpp; `default_select_conflict()` is the
// built-in selector matching TV3's tie-break order so mapf-cbs-core builds and
// verifies standalone.

namespace mapf {

// Shared per-agent paths stored on each constraint-tree node to avoid copying
// O(k * T) path elements on every node expansion.
using PathList = std::vector<std::shared_ptr<const Path>>;

enum class ConflictType { Vertex, Edge };

// Conflict between two distinct agents (always normalized so a1 < a2).
// Every timestep is an arrival time:
// - Vertex: both agents occupy v1 at timestep t (v2 = -1).
// - Edge: a1 moves v1 -> v2 and a2 moves v2 -> v1, arriving at t (t >= 1, v1 != v2).
struct Conflict {
    int a1 = -1;
    int a2 = -1;
    ConflictType type = ConflictType::Vertex;
    int v1 = -1;
    int v2 = -1;
    int t = -1;
};

bool operator==(const Conflict& a, const Conflict& b);
bool operator!=(const Conflict& a, const Conflict& b);

// Total order for deterministic tie-breaking:
// (t, a1, a2, Vertex before Edge, v1, v2). Matches TV3's earlier().
bool earlier(const Conflict& a, const Conflict& b);

enum class ConflictPolicy { First, Earliest, CardinalFirst };

// Parses "first", "earliest" or "cardinal"; throws std::invalid_argument otherwise.
ConflictPolicy parse_conflict_policy(const std::string& name);
std::string conflict_policy_name(ConflictPolicy policy);

enum class Cardinality { Cardinal, SemiCardinal, NonCardinal };

using CardinalityFn = std::function<Cardinality(const Conflict&)>;

struct SelectionStats {
    std::uint64_t conflicts_seen = 0;
    std::uint64_t classified = 0;
    std::uint64_t cardinal = 0;
    std::uint64_t semi_cardinal = 0;
    std::uint64_t non_cardinal = 0;
};

// Hook invoked by solve_cbs() at each expanded constraint-tree node.
using ConflictSelector = std::function<std::optional<Conflict>(
    const PathList& paths, ConflictPolicy policy, const CardinalityFn& classify,
    SelectionStats* stats)>;

// Cell occupied by `path` at `timestep` under stay-at-target semantics.
// Returns -1 for an empty path or a negative timestep.
int location_at(const Path& path, int timestep);

// Earliest conflict (under earlier()) between agent a1 and agent a2, or nullopt.
// Normalizes agent indices so the returned conflict always satisfies c.a1 < c.a2.
std::optional<Conflict> first_conflict_between(const Path& p1, const Path& p2, int a1, int a2);

// Every vertex and edge conflict across all pairs (i < j) and timesteps.
std::vector<Conflict> detect_all_conflicts(const PathList& paths);

// Number of unordered agent pairs (i < j) that have at least one conflict.
int count_conflicting_pairs(const PathList& paths);

// Number of agents j != `agent` that have at least one conflict with `agent`.
int count_conflicting_pairs_with(const PathList& paths, int agent);

// Built-in conflict selector for standalone mapf-cbs-core builds.
// Throws std::invalid_argument when policy == CardinalFirst and !classify.
//
// CardinalFirst scans strictly in earlier() order and returns immediately on
// the first Cardinal conflict, yielding the exact same chosen conflict as
// classifying all conflicts exhaustively while avoiding redundant MDD builds.
std::optional<Conflict> default_select_conflict(const PathList& paths, ConflictPolicy policy,
                                                const CardinalityFn& classify = {},
                                                SelectionStats* stats = nullptr);

// True when every walk in `mdd` is forced through conflict `c` for `agent`
// (which must be c.a1 or c.a2; throws std::invalid_argument otherwise).
// Respects stay-at-target when c.t > mdd.cost().
bool mdd_forces(const Mdd& mdd, const Conflict& c, int agent);

Cardinality classify_conflict_with_mdds(const Conflict& c, const Mdd& mdd_a1, const Mdd& mdd_a2);

// True when agents a1 < a2 have at least one conflict that `classify` reports as
// Cardinal. Returns at the first one found.
bool has_cardinal_conflict(const Path& p1, const Path& p2, int a1, int a2,
                           const CardinalityFn& classify);

// Constraint that keeps agent a1 (side 0) or a2 (side 1) out of conflict `c`.
Constraint split_constraint(const Conflict& conflict, int side);

}  // namespace mapf
