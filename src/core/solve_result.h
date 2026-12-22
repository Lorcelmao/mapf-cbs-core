#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/types.h"

namespace mapf {

enum class SolveStatus {
    Solved,         // conflict-free paths for all agents were found
    Timeout,        // the time limit passed first
    NoSolution,     // proven unsolvable, e.g. unreachable goal or exhausted CT
    ResourceLimit,  // high-level node or memory cap reached
    Error           // the run failed; see SolveResult::error
};

// Outcome of one multi-agent solver run. Every solver (CBS, ECBS) fills the
// same structure so the executable can report them uniformly.
struct SolveResult {
    SolveStatus status = SolveStatus::Error;
    // Human-readable reason when status is Error, NoSolution, or ResourceLimit, else empty.
    std::string error;

    // One path per agent, in agent order. Empty unless status is Solved.
    std::vector<Path> paths;
    std::optional<int> soc;
    std::optional<int> makespan;

    // Lower bounds on the optimal sum-of-costs. Unset when not computed.
    std::optional<int> lb_independent;  // sum of single-agent shortest paths
    std::optional<int> lb_frontier;     // smallest bound on the search frontier
    std::optional<int> lb_certified;    // best bound known to be valid
    // Which bound lb_certified is: "optimal", "independent", "frontier", or empty.
    std::string lb_source;
    std::optional<bool> frontier_consistent;

    std::uint64_t hl_expanded = 0;   // constraint-tree nodes expanded
    std::uint64_t hl_generated = 0;  // constraint-tree nodes generated
    std::uint64_t hl_heuristic_evals = 0;  // nodes whose high-level h was computed
    // Two-agent searches run by WDG. Their low-level calls are not part of ll_*.
    std::uint64_t hl_pair_searches = 0;
    std::uint64_t ll_calls = 0;      // low-level searches run
    std::uint64_t ll_expanded = 0;   // low-level states expanded, all calls
    std::uint64_t ll_generated = 0;  // low-level states generated, all calls

    double runtime_s = 0.0;           // whole solve
    double runtime_lowlevel_s = 0.0;  // inside low-level searches
    double runtime_detect_s = 0.0;    // inside conflict detection
    // Evaluating the high-level heuristic; already included in runtime_detect_s.
    double runtime_heuristic_s = 0.0;
};

}  // namespace mapf
