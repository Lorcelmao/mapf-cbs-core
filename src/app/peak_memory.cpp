#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#endif

#include "app/peak_memory.h"

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <cstdio>
#include <sys/resource.h>
#include <unistd.h>
#elif defined(__APPLE__) || defined(__unix__)
#include <sys/resource.h>
#endif

namespace mapf {

std::uint64_t peak_memory_bytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters,
                             static_cast<DWORD>(sizeof(counters))) == 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(counters.PeakWorkingSetSize);
#elif defined(__APPLE__)
    struct rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0;
    }
    // ru_maxrss is already reported in bytes on Apple platforms.
    return static_cast<std::uint64_t>(usage.ru_maxrss);
#elif defined(__unix__) || defined(__linux__)
    struct rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
        return 0;
    }
    // ru_maxrss is reported in kilobytes on Linux and other POSIX systems.
    return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024u;
#else
    return 0;
#endif
}

std::uint64_t current_memory_bytes() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters,
                             static_cast<DWORD>(sizeof(counters))) == 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(counters.WorkingSetSize);
#elif defined(__linux__)
    std::FILE* file = std::fopen("/proc/self/statm", "r");
    if (file == nullptr) {
        return 0;
    }
    unsigned long long total_pages = 0;
    unsigned long long resident_pages = 0;
    const int fields = std::fscanf(file, "%llu %llu", &total_pages, &resident_pages);
    std::fclose(file);
    if (fields != 2) {
        return 0;
    }
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(resident_pages) * static_cast<std::uint64_t>(page_size);
#elif defined(__APPLE__) || defined(__unix__)
    return peak_memory_bytes();
#else
    return 0;
#endif
}

}  // namespace mapf
