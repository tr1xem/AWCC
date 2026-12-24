#pragma once
#include <cstdio>

// Reports every failed check and lets the test carry on.
inline int failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);        \
        }                                                                      \
    } while (false)
