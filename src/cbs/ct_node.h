#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "cbs/conflict.h"
#include "cbs/high_level_heuristic.h"
#include "core/types.h"
#include "lowlevel/constraint_table.h"
#include "lowlevel/mdd.h"

namespace mapf {

// One node of the CBS constraint tree. Shares unchanged agent paths (and lazy
// optimal MDDs when conflicts are classified) with its parent via shared_ptr.
struct CTNode {
    std::shared_ptr<CTNode> parent;
    std::optional<Constraint> constraint;  // empty at the root
    PathList paths;
    std::vector<std::shared_ptr<const Mdd>> mdds;  // allocated only when classifying conflicts
    // Agent pairs that must grow in cost. Until h_evaluated is set, only the pairs
    // inherited from the parent that do not involve the replanned agent.
    std::vector<PairWeight> pair_weights;
    int cost = 0;
    int h = 0;  // admissible estimate of the remaining cost increase
    bool h_evaluated = false;
    int conflicting_pairs = 0;
    std::uint64_t id = 0;

    CTNode() = default;
    CTNode(const CTNode&) = default;
    CTNode& operator=(const CTNode&) = default;
    CTNode(CTNode&&) noexcept = default;
    CTNode& operator=(CTNode&&) noexcept = default;

    // Release singly-owned ancestor nodes iteratively so deep constraint trees
    // never overflow the call stack when pruned or torn down on timeout.
    ~CTNode() {
        auto cur = std::move(parent);
        while (cur && cur.use_count() == 1) {
            auto next = std::move(cur->parent);
            cur = std::move(next);
        }
    }
};

// Min-heap comparator for OPEN: smallest cost + h, fewest conflicting pairs, oldest id.
struct LowerNodePriority {
    bool operator()(const std::shared_ptr<CTNode>& a, const std::shared_ptr<CTNode>& b) const {
        const int fa = a->cost + a->h;
        const int fb = b->cost + b->h;
        return std::tie(fa, a->conflicting_pairs, a->id) >
               std::tie(fb, b->conflicting_pairs, b->id);
    }
};

// Reconstructs the constraint table of `agent` along the path from the root to `node`.
inline ConstraintTable build_constraint_table(const CTNode& node, int agent, int goal) {
    ConstraintTable table(agent, goal);
    for (const CTNode* cur = &node; cur != nullptr; cur = cur->parent.get()) {
        if (cur->constraint.has_value()) {
            table.add(*cur->constraint);
        }
    }
    return table;
}

// True when every constraint on `node`'s ancestor chain holds for `paths`
// (used by unit tests and optional TV4 BypassEvaluator adapters).
inline bool satisfies_constraints(const CTNode& node, const PathList& paths) {
    for (const CTNode* cur = &node; cur != nullptr; cur = cur->parent.get()) {
        if (!cur->constraint.has_value()) {
            continue;
        }
        const Constraint& c = *cur->constraint;
        const auto index = static_cast<std::size_t>(c.agent);
        if (c.agent < 0 || index >= paths.size() || paths[index] == nullptr ||
            paths[index]->empty()) {
            return false;
        }
        const Path& p = *paths[index];
        if (c.type == ConstraintType::Vertex) {
            if (location_at(p, c.timestep) == c.to) {
                return false;
            }
        } else {
            if (c.timestep >= 1 && location_at(p, c.timestep - 1) == c.from &&
                location_at(p, c.timestep) == c.to) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace mapf
