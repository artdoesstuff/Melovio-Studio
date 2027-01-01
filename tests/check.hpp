#pragma once

#include <cstdio>

/// Returns 1 from the calling function when `expr` is false. Works in every build type, unlike assert().
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "CHECK FAILED (%s:%d): %s\n", __FILE__, __LINE__, #expr); \
    return 1; } } while (0)

#define RUN(test) do { if (test() != 0) return 1; std::printf("ok  %s\n", #test); std::fflush(stdout); } while (0)
