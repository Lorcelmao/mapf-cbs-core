#pragma once

#include <string>
#include <vector>

namespace mapf {

// Admissible estimate of how much the cost of a constraint-tree node must still
// grow before a conflict-free solution can exist below it.
enum class HighLevelHeuristic {
    None,                    // h = 0, plain CBS
    CardinalGraph,           // CG: every cardinal pair needs at least one extra step
    WeightedDependencyGraph  // WDG: every pair needs its own optimal cost increase
};

// Parses "none", "cg" or "wdg"; throws std::invalid_argument otherwise.
HighLevelHeuristic parse_high_level_heuristic(const std::string& name);
std::string high_level_heuristic_name(HighLevelHeuristic heuristic);

// Agents a1 < a2 whose combined cost must grow by at least `weight` >= 1.
struct PairWeight {
    int a1 = -1;
    int a2 = -1;
    int weight = 0;
};

// Smallest sum of x_i over non-negative integers with x_a1 + x_a2 >= weight for
// every pair. With all weights equal to 1 this is the minimum vertex cover.
//
// The cost increases of the agents in any solution satisfy every one of these
// inequalities, so the value never overestimates the remaining cost increase.
//
// Each connected component is solved exactly by branch and bound. A component
// that exceeds a fixed step budget contributes the weight of a matching instead,
// which is still a lower bound. The budget counts steps rather than time, so
// equal inputs always give equal results. Pairs must not repeat.
int min_weighted_vertex_cover(const std::vector<PairWeight>& pairs);

}  // namespace mapf
