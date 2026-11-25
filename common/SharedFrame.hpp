#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

inline constexpr uint32_t kSharedFrameMagic = 0x31465356; // 'VSF1'
inline constexpr uint32_t kSharedFrameVersion = 1;
inline constexpr uint32_t kFrameSlotCount = 3;
inline constexpr wchar_t kFrameMappingName[] = L"Local\\VisionFrame";

struct SharedFrameHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t payloadBytes;
    uint32_t latestSlot;
    uint32_t reserved0;
    uint64_t latestSequence;
    uint64_t publishedTotal;
    uint64_t consumedTotal;
};

struct FrameSlotHeader {
    uint64_t seqlock;
    uint64_t sequence;
    uint64_t captureTimestampUs;
};

static_assert(sizeof(SharedFrameHeader) == 56);
static_assert(offsetof(SharedFrameHeader, latestSequence) == 32);
static_assert(sizeof(FrameSlotHeader) == 24);

struct Gray8Frame {
    uint64_t sequence = 0;
    uint64_t captureTimestampUs = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;
};

inline uint32_t frameSlotStride(uint32_t payloadBytes) {
    const uint64_t raw = sizeof(FrameSlotHeader) + static_cast<uint64_t>(payloadBytes);
    return static_cast<uint32_t>((raw + 7ull) & ~7ull);
}

inline size_t frameMappingBytes(uint32_t payloadBytes) {
    return sizeof(SharedFrameHeader) +
        static_cast<size_t>(frameSlotStride(payloadBytes)) * kFrameSlotCount;
}

inline FrameSlotHeader* frameSlotAt(SharedFrameHeader* header, uint32_t index) {
    auto* base = reinterpret_cast<uint8_t*>(header) + sizeof(SharedFrameHeader);
    return reinterpret_cast<FrameSlotHeader*>(
        base + static_cast<size_t>(index) * frameSlotStride(header->payloadBytes));
}

inline uint8_t* frameSlotPixels(FrameSlotHeader* slot) {
    return reinterpret_cast<uint8_t*>(slot) + sizeof(FrameSlotHeader);
}
