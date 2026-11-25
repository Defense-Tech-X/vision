#pragma once

#include "common/SharedFrame.hpp"

#include <cstdint>

#include <windows.h>

class SharedFrameReader {
public:
    void setup(uint32_t width, uint32_t height);
    void loop();
    void shutdown();

    bool tryCopyNew(Gray8Frame& out);
    bool failed() const { return failed_; }

private:
    void fail(const char* message);

    HANDLE mapping_ = nullptr;
    SharedFrameHeader* header_ = nullptr;
    uint32_t payloadBytes_ = 0;
    uint64_t lastSequence_ = 0;
    bool failed_ = false;
};
