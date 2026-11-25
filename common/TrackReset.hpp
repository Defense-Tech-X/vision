#pragma once

#include <cstdint>

// Vision-client creates this mapping and polls request on every frame.
// A requester increments request. The client redetects points, then stores
// that value in applied.
inline constexpr uint32_t kTrackResetMagic = 0x31525456; // 'VTR1'
inline constexpr uint32_t kTrackResetVersion = 1;
inline constexpr wchar_t kTrackResetMappingName[] = L"Local\\VisionTrackReset.v1";

struct TrackResetMapping {
    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t reserved = 0;
    uint64_t request = 0;
    uint64_t applied = 0;
};
