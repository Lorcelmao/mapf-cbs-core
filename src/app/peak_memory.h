#pragma once

#include <cstdint>

namespace mapf {

// Largest amount of physical memory this process has used so far, in bytes
// (peak working set on Windows, peak resident set size on Linux and macOS).
// Returns 0 when the platform cannot report it.
std::uint64_t peak_memory_bytes();

// Current physical memory used by this process, in bytes (working set on
// Windows, resident pages from /proc/self/statm on Linux, peak fallback on
// macOS and other POSIX platforms). Returns 0 when unavailable.
std::uint64_t current_memory_bytes();

}  // namespace mapf
