#pragma once

#include <cstdint>

// Vision-client creates this mapping and looks at it on every frame. A requester increments
// `asked`; the client does the work on its next frame and stores that value in `applied`.
inline constexpr uint32_t kTrackRequestsMagic = 0x31525456; // 'VTR1'
inline constexpr uint32_t kTrackRequestsVersion = 2;
inline constexpr wchar_t kTrackRequestsMappingName[] = L"Local\\VisionTrackRequests.v2";

struct TrackRequest {
    uint64_t asked = 0;
    uint64_t applied = 0;
};

struct TrackRequestsMapping {
    uint32_t magic = 0;
    uint32_t version = 0;
    // Forget the points and detect new ones.
    TrackRequest reset;
    // The next picture becomes the reference: until the next reset each point is placed against
    // its patch of this picture, not only against the previous frame.
    TrackRequest anchor;
};
