#pragma once

#include "common/VisionSettings.hpp"

#include <opencv2/core.hpp>

// The simulator draws its HUD over the scene, and it stays still when the scene moves. A point is
// taken only where its whole tracking window is clear of the HUD.
class HudMask {
public:
    HudMask(const VisionSettings& settings, int trackingWindowSize);

    // Non-zero where points may be taken.
    const cv::Mat& clearArea() const { return clear_; }
    bool covers(cv::Point2f point) const;

private:
    cv::Mat clear_;
};
