#include "cbs/conflict.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <tuple>

namespace mapf {
namespace {

int pair_horizon(const Path& p1, const Path& p2) {
    return static_cast<int>(std::max(p1.size(), p2.size()));
}

// Checks timestep `t` for pair (a1, a2) with a1 < a2 and non-empty paths.
// Vertex conflicts are checked before edge-swap conflicts.
std::optional<Conflict> conflict_at(const Path& p1, const Path& p2, int a1, int a2, int t) {
    const int x1 = location_at(p1, t);
    const int x2 = location_at(p2, t);
    if (x1 == x2) {
        return Conflict{a1, a2, ConflictType::Vertex, x1, -1, t};
    }
    if (t >= 1) {
        const int y1 = location_at(p1, t - 1);
        const int y2 = location_at(p2, t - 1);
        if (y1 == x2 && y2 == x1 && y1 != x1) {
            return Conflict{a1, a2, ConflictType::Edge, y1, x1, t};
        }
    }
    return std::nullopt;
}

int max_horizon(const PathList& paths) {
    int limit = 0;
    for (const auto& path : paths) {
        if (path != nullptr) {
            limit = std::max(limit, static_cast<int>(path->size()));
        }
    }
    return limit;
}

bool has_path(const PathList& paths, int agent) {
    const auto index = static_cast<std::size_t>(agent);
    return paths[index] != nullptr && !paths[index]->empty();
}

}  // namespace

bool operator==(const Conflict& a, const Conflict& b) {
    return a.a1 == b.a1 && a.a2 == b.a2 && a.type == b.type && a.v1 == b.v1 && a.v2 == b.v2 &&
           a.t == b.t;
}

bool operator!=(const Conflict& a, const Conflict& b) {
    return !(a == b);
}

bool earlier(const Conflict& a, const Conflict& b) {
    const int type_a = a.type == ConflictType::Vertex ? 0 : 1;
    const int type_b = b.type == ConflictType::Vertex ? 0 : 1;
    return std::tie(a.t, a.a1, a.a2, type_a, a.v1, a.v2) <
           std::tie(b.t, b.a1, b.a2, type_b, b.v1, b.v2);
}

ConflictPolicy parse_conflict_policy(const std::string& name) {
    if (name == "first") {
        return ConflictPolicy::First;
    }
    if (name == "earliest") {
        return ConflictPolicy::Earliest;
    }
    if (name == "cardinal") {
        return ConflictPolicy::CardinalFirst;
    }
    throw std::invalid_argument("unknown conflict policy '" + name + "'");
}

std::string conflict_policy_name(ConflictPolicy policy) {
    switch (policy) {
        case ConflictPolicy::First:
            return "first";
        case ConflictPolicy::Earliest:
            return "earliest";
        case ConflictPolicy::CardinalFirst:
            return "cardinal";
    }
    throw std::invalid_argument("invalid conflict policy value");
}

int location_at(const Path& path, int timestep) {
    if (path.empty() || timestep < 0) {
        return -1;
    }
    const auto index = static_cast<std::size_t>(timestep);
    return index < path.size() ? path[index] : path.back();
}

std::optional<Conflict> first_conflict_between(const Path& p1, const Path& p2, int a1, int a2) {
    if (a1 == a2) {
        return std::nullopt;
    }
    if (a1 > a2) {
        return first_conflict_between(p2, p1, a2, a1);
    }
    if (p1.empty() || p2.empty()) {
        return std::nullopt;
    }
    const int horizon = pair_horizon(p1, p2);
    for (int t = 0; t < horizon; ++t) {
        if (auto c = conflict_at(p1, p2, a1, a2, t)) {
            return c;
        }
    }
    return std::nullopt;
}

std::vector<Conflict> detect_all_conflicts(const PathList& paths) {
    std::vector<Conflict> out;
    const int k = static_cast<int>(paths.size());
    for (int i = 0; i < k; ++i) {
        if (!has_path(paths, i)) {
            continue;
        }
        const Path& p1 = *paths[static_cast<std::size_t>(i)];
        for (int j = i + 1; j < k; ++j) {
            if (!has_path(paths, j)) {
                continue;
            }
            const Path& p2 = *paths[static_cast<std::size_t>(j)];
            const int horizon = pair_horizon(p1, p2);
            for (int t = 0; t < horizon; ++t) {
                if (auto c = conflict_at(p1, p2, i, j, t)) {
                    out.push_back(*c);
                }
            }
        }
    }
    return out;
}

int count_conflicting_pairs(const PathList& paths) {
    int count = 0;
    const int k = static_cast<int>(paths.size());
    for (int i = 0; i < k; ++i) {
        if (!has_path(paths, i)) {
            continue;
        }
        const Path& p1 = *paths[static_cast<std::size_t>(i)];
        for (int j = i + 1; j < k; ++j) {
            if (!has_path(paths, j)) {
                continue;
            }
            if (first_conflict_between(p1, *paths[static_cast<std::size_t>(j)], i, j).has_value()) {
                ++count;
            }
        }
    }
    return count;
}

int count_conflicting_pairs_with(const PathList& paths, int agent) {
    const int k = static_cast<int>(paths.size());
    if (agent < 0 || agent >= k || !has_path(paths, agent)) {
        return 0;
    }
    const Path& target = *paths[static_cast<std::size_t>(agent)];
    int count = 0;
    for (int j = 0; j < k; ++j) {
        if (j == agent || !has_path(paths, j)) {
            continue;
        }
        if (first_conflict_between(target, *paths[static_cast<std::size_t>(j)], agent, j)
                .has_value()) {
            ++count;
        }
    }
    return count;
}

std::optional<Conflict> default_select_conflict(const PathList& paths, ConflictPolicy policy,
                                                const CardinalityFn& classify,
                                                SelectionStats* stats) {
    const int k = static_cast<int>(paths.size());

    if (policy == ConflictPolicy::First) {
        for (int i = 0; i < k; ++i) {
            if (!has_path(paths, i)) {
                continue;
            }
            const Path& p1 = *paths[static_cast<std::size_t>(i)];
            for (int j = i + 1; j < k; ++j) {
                if (!has_path(paths, j)) {
                    continue;
                }
                if (auto c =
                        first_conflict_between(p1, *paths[static_cast<std::size_t>(j)], i, j)) {
                    if (stats != nullptr) {
                        ++stats->conflicts_seen;
                    }
                    return c;
                }
            }
        }
        return std::nullopt;
    }

    const int horizon_limit = max_horizon(paths);

    if (policy == ConflictPolicy::Earliest) {
        // Scanning (t, i, j) with Vertex checked before Edge guarantees the
        // first hit is the minimum under earlier().
        for (int t = 0; t < horizon_limit; ++t) {
            for (int i = 0; i < k; ++i) {
                if (!has_path(paths, i)) {
                    continue;
                }
                const Path& p1 = *paths[static_cast<std::size_t>(i)];
                for (int j = i + 1; j < k; ++j) {
                    if (!has_path(paths, j)) {
                        continue;
                    }
                    const Path& p2 = *paths[static_cast<std::size_t>(j)];
                    if (t >= pair_horizon(p1, p2)) {
                        continue;
                    }
                    if (auto c = conflict_at(p1, p2, i, j, t)) {
                        if (stats != nullptr) {
                            ++stats->conflicts_seen;
                        }
                        return c;
                    }
                }
            }
        }
        return std::nullopt;
    }

    if (policy != ConflictPolicy::CardinalFirst) {
        throw std::invalid_argument("invalid conflict policy value");
    }
    if (!classify) {
        throw std::invalid_argument("CardinalFirst conflict selection requires a classify callback");
    }

    std::optional<Conflict> best;
    int best_rank = 3;
    for (int t = 0; t < horizon_limit; ++t) {
        for (int i = 0; i < k; ++i) {
            if (!has_path(paths, i)) {
                continue;
            }
            const Path& p1 = *paths[static_cast<std::size_t>(i)];
            for (int j = i + 1; j < k; ++j) {
                if (!has_path(paths, j)) {
                    continue;
                }
                const Path& p2 = *paths[static_cast<std::size_t>(j)];
                if (t >= pair_horizon(p1, p2)) {
                    continue;
                }
                auto c = conflict_at(p1, p2, i, j, t);
                if (!c.has_value()) {
                    continue;
                }
                const Cardinality card = classify(*c);
                if (stats != nullptr) {
                    ++stats->conflicts_seen;
                    ++stats->classified;
                    if (card == Cardinality::Cardinal) {
                        ++stats->cardinal;
                    } else if (card == Cardinality::SemiCardinal) {
                        ++stats->semi_cardinal;
                    } else {
                        ++stats->non_cardinal;
                    }
                }
                if (card == Cardinality::Cardinal) {
                    // Visiting strictly in earlier() order makes the first
                    // Cardinal conflict globally minimal under (rank, earlier).
                    return c;
                }
                const int rank = card == Cardinality::SemiCardinal ? 1 : 2;
                if (rank < best_rank) {
                    best = c;
                    best_rank = rank;
                }
            }
        }
    }
    return best;
}

bool mdd_forces(const Mdd& mdd, const Conflict& c, int agent) {
    if (agent != c.a1 && agent != c.a2) {
        throw std::invalid_argument("agent is not part of the conflict");
    }
    if (mdd.empty() || c.t < 0) {
        return false;
    }
    const auto singleton_at = [&](int timestep, int cell) {
        if (timestep < 0) {
            return false;
        }
        const int clamped = std::min(timestep, mdd.cost());
        const auto& layer = mdd.layers[static_cast<std::size_t>(clamped)];
        return layer.size() == 1 && layer[0] == cell;
    };
    if (c.type == ConflictType::Vertex) {
        return singleton_at(c.t, c.v1);
    }
    // Edge swap: agents stop moving after reaching their goal at mdd.cost().
    if (c.t == 0 || c.t > mdd.cost()) {
        return false;
    }
    const int from = agent == c.a1 ? c.v1 : c.v2;
    const int to = agent == c.a1 ? c.v2 : c.v1;
    return singleton_at(c.t - 1, from) && singleton_at(c.t, to);
}

Cardinality classify_conflict_with_mdds(const Conflict& c, const Mdd& mdd_a1, const Mdd& mdd_a2) {
    const bool forced_a1 = mdd_forces(mdd_a1, c, c.a1);
    const bool forced_a2 = mdd_forces(mdd_a2, c, c.a2);
    if (forced_a1 && forced_a2) {
        return Cardinality::Cardinal;
    }
    if (forced_a1 || forced_a2) {
        return Cardinality::SemiCardinal;
    }
    return Cardinality::NonCardinal;
}

bool has_cardinal_conflict(const Path& p1, const Path& p2, int a1, int a2,
                           const CardinalityFn& classify) {
    const int horizon = pair_horizon(p1, p2);
    for (int t = 0; t < horizon; ++t) {
        const auto c = conflict_at(p1, p2, a1, a2, t);
        if (c.has_value() && classify(*c) == Cardinality::Cardinal) {
            return true;
        }
    }
    return false;
}

Constraint split_constraint(const Conflict& conflict, int side) {
    const int agent = side == 0 ? conflict.a1 : conflict.a2;
    if (conflict.type == ConflictType::Vertex) {
        return Constraint{agent, ConstraintType::Vertex, -1, conflict.v1, conflict.t};
    }
    const int from = side == 0 ? conflict.v1 : conflict.v2;
    const int to = side == 0 ? conflict.v2 : conflict.v1;
    return Constraint{agent, ConstraintType::Edge, from, to, conflict.t};
}

}  // namespace mapf
