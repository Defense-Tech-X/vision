#pragma once

#include <cstddef>
#include <cstdint>

inline constexpr uint32_t kSharedPointsMagic = 0x31505356; // 'VSP1'
inline constexpr uint32_t kSharedPointsVersion = 5;
inline constexpr uint32_t kPointSlotCount = 3;
inline constexpr uint32_t kMaxTrackedPoints = 200;
// Name includes schema version so an older mapping cannot attach undersized.
inline constexpr wchar_t kPointsMappingName[] = L"Local\\VisionPoints.v5";

using TrackId = uint64_t;

struct TrackedPoint {
    // A point that has left the picture may come back with its id.
    TrackId id = 0;
    float x = 0.0f;
    float y = 0.0f;
    // Lucas-Kanade patch residual for this frame. A fresh detection has 0.
    float trackError = 0.0f;
};

struct PointSlot {
    uint64_t seqlock;
    uint64_t sequence;
    uint64_t captureTimestampUs;
    uint32_t count;
    uint32_t reserved0;
    TrackedPoint points[kMaxTrackedPoints];
};

struct SharedPointsHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t maxPoints;
    uint32_t latestSlot;
    uint32_t matrixWidth;
    uint32_t matrixHeight;
    uint64_t latestSequence;
    uint64_t publishedTotal;
    PointSlot slots[kPointSlotCount];
};

static_assert(offsetof(SharedPointsHeader, latestSequence) == 24);
static_assert(offsetof(SharedPointsHeader, slots) == 40);
static_assert(offsetof(TrackedPoint, trackError) == 16);
static_assert(sizeof(TrackedPoint) == 24);
static_assert(sizeof(PointSlot) == 32 + sizeof(TrackedPoint) * kMaxTrackedPoints);
