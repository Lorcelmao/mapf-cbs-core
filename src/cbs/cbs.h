#pragma once

#include <cstdint>
#include <functional>

#include "cbs/conflict.h"
#include "cbs/ct_node.h"
#include "cbs/high_level_heuristic.h"
#include "core/instance.h"
#include "core/solve_result.h"

namespace mapf {

// Optional CBS Bypass eligibility hook, invoked only when a replanned child has
// the exact same sum-of-costs as `parent`. To preserve optimality and progress,
// the callback should require strictly fewer conflicts and verify all parent CT
// constraints (see satisfies_constraints). Returning true replaces the split
// with a copy of `parent` carrying `candidate_paths` while preserving `parent`'s
// constraint chain intact (never adopting the child's newly added constraint).
using BypassEvaluator = std::function<bool(const CTNode& parent, const PathList& candidate_paths,
                                           int candidate_conflicts)>;

struct CbsOptions {
    ConflictPolicy policy = ConflictPolicy::First;
    // Orders OPEN by cost + h. Independent of `policy`; never changes the optimal cost.
    HighLevelHeuristic heuristic = HighLevelHeuristic::None;
    // WDG only: expansions allowed per two-agent search before its bound is used.
    // Chosen on the scen-even development scenarios, where larger values expand the
    // same high-level nodes but take longer.
    std::uint64_t pair_search_limit = 128;
    double timeout_s = 60.0;
    // Default standalone high-level safety caps; 0 disables the respective cap.
    std::uint64_t max_hl_generated = 50'000'000ULL;
    std::uint64_t max_memory_bytes = 12ULL * 1024ULL * 1024ULL * 1024ULL;
    // Optional conflict selection hook; empty uses default_select_conflict.
    ConflictSelector selector;
    // Optional Bypass hook (e.g. wrapping TV4's evaluate_bypass); empty disables Bypass.
    BypassEvaluator bypass;
};

// Optimal Conflict-Based Search minimizing sum-of-costs (docs/mapf-spec.md).
// Complete on solvable instances (given sufficient time and memory); on
// unsolvable instances with cyclic swaps it terminates via timeout or
// resource_limit. Guarantees runtime_s < options.timeout_s whenever status is
// SolveStatus::Solved.
SolveResult solve_cbs(const Instance& instance, const CbsOptions& options = {});

}  // namespace mapf
