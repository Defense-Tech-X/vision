#pragma once

#include <cstdint>

struct VisionSettings {
    uint32_t adapter = 0;
    uint32_t output = 0;
    uint32_t roiX = 0;
    uint32_t roiY = 0;
    uint32_t roiWidth = 0;
    uint32_t roiHeight = 0;
    uint32_t matrixWidth = 320;
    uint32_t matrixHeight = 180;

    static VisionSettings load();
};
