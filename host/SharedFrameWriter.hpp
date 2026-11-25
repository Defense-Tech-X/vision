#pragma once

#include "common/SharedFrame.hpp"

#include <cstdint>

#include <windows.h>

class SharedFrameWriter {
public:
    void setup(uint32_t width, uint32_t height);
    void loop();
    void shutdown();

    bool tryPublish(const Gray8Frame& frame);
    uint64_t snapshotConsumedTotal();
    bool failed() const { return failed_; }

    uint64_t publishedTotal() const { return publishedTotal_; }
    uint64_t intervalPublished() const { return intervalPublished_; }
    void resetIntervalCounters() { intervalPublished_ = 0; }

private:
    void fail(const char* message);

    HANDLE mapping_ = nullptr;
    SharedFrameHeader* header_ = nullptr;
    uint32_t payloadBytes_ = 0;
    uint32_t nextSlot_ = 0;
    uint64_t publishedSequence_ = 0;
    uint64_t publishedTotal_ = 0;
    uint64_t intervalPublished_ = 0;
    uint64_t lastConsumedTotal_ = 0;
    bool failed_ = false;
};
