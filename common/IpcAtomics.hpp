#pragma once

#include <cstdint>

#include <windows.h>

inline uint64_t loadU64(uint64_t& value) {
    return static_cast<uint64_t>(InterlockedCompareExchange64(
        reinterpret_cast<volatile LONG64*>(&value),
        0,
        0));
}

inline void storeU64(uint64_t& value, uint64_t next) {
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(&value), static_cast<LONG64>(next));
}

inline uint64_t incrementU64(uint64_t& value) {
    return static_cast<uint64_t>(InterlockedIncrement64(reinterpret_cast<volatile LONG64*>(&value)));
}

inline uint32_t loadU32(uint32_t& value) {
    return static_cast<uint32_t>(InterlockedCompareExchange(
        reinterpret_cast<volatile LONG*>(&value),
        0,
        0));
}

inline void storeU32(uint32_t& value, uint32_t next) {
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&value), static_cast<LONG>(next));
}

inline uint64_t seqlockBegin(uint64_t& seqlock) {
    const uint64_t current = loadU64(seqlock);
    const uint64_t even = (current & 1ull) != 0 ? current + 1ull : current;
    const uint64_t odd = even + 1ull;
    storeU64(seqlock, odd);
    return odd;
}

inline void seqlockPublish(uint64_t& seqlock, uint64_t odd) {
    storeU64(seqlock, odd + 1ull);
}
