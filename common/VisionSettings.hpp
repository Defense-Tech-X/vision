#pragma once

#include <cstdint>
#include <vector>

struct MatrixRect {
    uint32_t x = 0;
    uint32_t y = 0;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct VisionSettings {
    uint32_t adapter = 0;
    uint32_t output = 0;
    uint32_t roiX = 0;
    uint32_t roiY = 0;
    uint32_t roiWidth = 0;
    uint32_t roiHeight = 0;
    uint32_t matrixWidth = 320;
    uint32_t matrixHeight = 180;
    // Focal length of the camera that draws the scene, matrix pixels.
    double focalPx = 0.0;
    // Simulator text and buttons drawn over the scene, matrix pixels.
    std::vector<MatrixRect> hudRects;

    static VisionSettings load();
};
