#ifndef LOG_H
#define LOG_H

#include <cstdio>

#define LOG_TAG "AKALANA"
#define ALOG(...) do { std::fprintf(stderr, "[" LOG_TAG "] " __VA_ARGS__); std::fprintf(stderr, "\n"); } while (0)

#endif // LOG_H
