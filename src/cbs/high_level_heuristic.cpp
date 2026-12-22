#include "cbs/high_level_heuristic.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace mapf {
namespace {

constexpr std::uint64_t kCoverStepBudget = 100'000ULL;

// Branch and bound over one connected component. A search state is the weight
// each pair still lacks; raising x_v by r lowers the need of every pair at v.
class ComponentCover {
public:
    explicit ComponentCover(std::vector<PairWeight> pairs) : pairs_(std::move(pairs)) {
        // Heavy pairs first makes the greedy matching a stronger bound.
        std::stable_sort(pairs_.begin(), pairs_.end(), [](const PairWeight& a, const PairWeight& b) {
            return a.weight > b.weight;
        });
        for (const PairWeight& p : pairs_) {
            num_vertices_ = std::max(num_vertices_, p.a2 + 1);
        }
    }

    int solve() {
        std::vector<int> need;
        need.reserve(pairs_.size());
        for (const PairWeight& p : pairs_) {
            need.push_back(p.weight);
        }
        const int fallback = matching_bound(need);
        search(std::move(need), 0);
        return steps_ > kCoverStepBudget ? fallback : best_;
    }

private:
    // Weight of a greedy matching. Its pairs share no agent, so their needs add up.
    int matching_bound(const std::vector<int>& need) const {
        std::vector<bool> used(static_cast<std::size_t>(num_vertices_), false);
        int total = 0;
        for (std::size_t e = 0; e < pairs_.size(); ++e) {
            const auto u = static_cast<std::size_t>(pairs_[e].a1);
            const auto v = static_cast<std::size_t>(pairs_[e].a2);
            if (need[e] > 0 && !used[u] && !used[v]) {
                used[u] = true;
                used[v] = true;
                total += need[e];
            }
        }
        return total;
    }

    void raise(std::vector<int>& need, int vertex, int amount) const {
        for (std::size_t e = 0; e < pairs_.size(); ++e) {
            if (pairs_[e].a1 == vertex || pairs_[e].a2 == vertex) {
                need[e] = std::max(0, need[e] - amount);
            }
        }
    }

    void search(std::vector<int> need, int taken) {
        if (++steps_ > kCoverStepBudget || taken + matching_bound(need) >= best_) {
            return;
        }
        std::vector<int> degree(static_cast<std::size_t>(num_vertices_), 0);
        for (std::size_t e = 0; e < pairs_.size(); ++e) {
            if (need[e] > 0) {
                ++degree[static_cast<std::size_t>(pairs_[e].a1)];
                ++degree[static_cast<std::size_t>(pairs_[e].a2)];
            }
        }
        const auto widest = std::max_element(degree.begin(), degree.end());
        if (*widest == 0) {
            best_ = taken;
            return;
        }
        for (std::size_t e = 0; e < pairs_.size(); ++e) {
            if (need[e] == 0) {
                continue;
            }
            const bool leaf1 = degree[static_cast<std::size_t>(pairs_[e].a1)] == 1;
            const bool leaf2 = degree[static_cast<std::size_t>(pairs_[e].a2)] == 1;
            if (leaf1 || leaf2) {
                // Moving a leaf's share to its only neighbour never costs more.
                const int amount = need[e];
                raise(need, leaf1 ? pairs_[e].a2 : pairs_[e].a1, amount);
                search(std::move(need), taken + amount);
                return;
            }
        }
        const int vertex = static_cast<int>(widest - degree.begin());
        int max_need = 0;
        for (std::size_t e = 0; e < pairs_.size(); ++e) {
            if (pairs_[e].a1 == vertex || pairs_[e].a2 == vertex) {
                max_need = std::max(max_need, need[e]);
            }
        }
        for (int amount = max_need; amount >= 0; --amount) {
            // Fix x_vertex = amount: its neighbours must supply whatever is left.
            std::vector<int> next = need;
            raise(next, vertex, amount);
            int cost = amount;
            for (std::size_t e = 0; e < pairs_.size(); ++e) {
                if (next[e] > 0 && (pairs_[e].a1 == vertex || pairs_[e].a2 == vertex)) {
                    const int rest = next[e];
                    raise(next, pairs_[e].a1 == vertex ? pairs_[e].a2 : pairs_[e].a1, rest);
                    cost += rest;
                }
            }
            search(std::move(next), taken + cost);
        }
    }

    std::vector<PairWeight> pairs_;
    int num_vertices_ = 0;
    int best_ = std::numeric_limits<int>::max();
    std::uint64_t steps_ = 0;
};

}  // namespace

HighLevelHeuristic parse_high_level_heuristic(const std::string& name) {
    if (name == "none") {
        return HighLevelHeuristic::None;
    }
    if (name == "cg") {
        return HighLevelHeuristic::CardinalGraph;
    }
    if (name == "wdg") {
        return HighLevelHeuristic::WeightedDependencyGraph;
    }
    throw std::invalid_argument("unknown high-level heuristic '" + name + "'");
}

std::string high_level_heuristic_name(HighLevelHeuristic heuristic) {
    switch (heuristic) {
        case HighLevelHeuristic::None:
            return "none";
        case HighLevelHeuristic::CardinalGraph:
            return "cg";
        case HighLevelHeuristic::WeightedDependencyGraph:
            return "wdg";
    }
    throw std::invalid_argument("invalid high-level heuristic value");
}

int min_weighted_vertex_cover(const std::vector<PairWeight>& pairs) {
    int num_vertices = 0;
    for (const PairWeight& p : pairs) {
        if (p.a1 < 0 || p.a1 >= p.a2 || p.weight < 1) {
            throw std::invalid_argument("pair must satisfy 0 <= a1 < a2 and weight >= 1");
        }
        num_vertices = std::max(num_vertices, p.a2 + 1);
    }

    // Union-find splits the pairs into connected components.
    std::vector<int> root(static_cast<std::size_t>(num_vertices));
    std::iota(root.begin(), root.end(), 0);
    const auto find_root = [&root](int v) {
        while (root[static_cast<std::size_t>(v)] != v) {
            v = root[static_cast<std::size_t>(v)];
        }
        return v;
    };
    for (const PairWeight& p : pairs) {
        root[static_cast<std::size_t>(find_root(p.a1))] = find_root(p.a2);
    }
    std::vector<std::vector<PairWeight>> components(static_cast<std::size_t>(num_vertices));
    for (const PairWeight& p : pairs) {
        components[static_cast<std::size_t>(find_root(p.a1))].push_back(p);
    }

    int total = 0;
    for (std::vector<PairWeight>& component : components) {
        if (!component.empty()) {
            total += ComponentCover(std::move(component)).solve();
        }
    }
    return total;
}

}  // namespace mapf
