#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "cbs/ct_node.h"
#include "core/instance.h"
#include "core/types.h"
#include "lowlevel/heuristic_table.h"

namespace mapf {

struct PairCostResult {
    int increase = 0;        // lower bound, exact unless the expansion limit was hit
    bool timed_out = false;  // the deadline passed; `increase` must be ignored
};

// Cost the agents a1 < a2 must add to their current paths at `node` before they
// can avoid each other, ignoring every other agent but keeping all constraints
// of `node`. Solved by a two-agent CBS whose tree hangs below `node`.
//
// After `max_expansions` expansions it returns the best bound proven so far,
// which is still at least 1 when the pair has a cardinal conflict. Requires
// `node` to hold optimal paths under its constraints and one MDD slot per agent.
PairCostResult pair_cost_increase(const Instance& instance,
                                  const std::vector<HeuristicTable>& heuristics,
                                  const std::shared_ptr<CTNode>& node, int a1, int a2,
                                  std::uint64_t max_expansions, Deadline deadline);

// Identifies a two-agent subproblem: both agent ids and every constraint `node`
// places on them, in an order that does not depend on when they were added.
// Different branches of the tree often share a subproblem, so results are reusable.
std::vector<int> pair_key(const CTNode& node, int a1, int a2);

struct PairKeyHash {
    std::size_t operator()(const std::vector<int>& key) const;
};

}  // namespace mapf
