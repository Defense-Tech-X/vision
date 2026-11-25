#pragma once

#include "common/SharedPoints.hpp"
#include "common/VisionSettings.hpp"

#include <cstdint>

#include <windows.h>

class SharedPointsWriter {
public:
    void setup(const VisionSettings& settings);
    void shutdown();

    bool publish(uint64_t sequence, uint64_t timestampUs, const TrackedPoint* points, uint32_t count);
    bool failed() const { return failed_; }

private:
    void fail(const char* message);

    HANDLE mapping_ = nullptr;
    SharedPointsHeader* header_ = nullptr;
    uint32_t nextSlot_ = 0;
    uint64_t publishedSequence_ = 0;
    bool failed_ = false;
};
