#pragma once
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <memory>
#include <cstdio>
#include <climits>
#include <limits>
#include <initializer_list>

namespace memory_fixture {
struct State { int allocations = 0, frees = 0, copies = 0; size_t requested = 0; bool deny = false; };
inline State state;
inline int failures = 0;
inline void reset() { state = State{}; }
inline void* allocate(size_t size) {
    ++state.allocations; state.requested = size;
    // A regression must never accidentally allocate a large test buffer.
    if (state.deny || size > 4096) return nullptr;
    return std::malloc(size);
}
inline void release(void* p) { if (p) ++state.frees; std::free(p); }
inline void* copy(void* to, const void* from, size_t count) {
    ++state.copies;
    return std::memcpy(to, from, count);
}
inline void check(bool condition, const char* expression, int line) {
    if (!condition) { std::fprintf(stderr, "line %d: %s\n", line, expression); ++failures; }
}
}
#define CHECK(expression) memory_fixture::check(!!(expression), #expression, __LINE__)
