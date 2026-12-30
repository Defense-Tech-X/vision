#include "HudMask.hpp"

HudMask::HudMask(const VisionSettings& settings, int trackingWindowSize)
    : clear_(static_cast<int>(settings.matrixHeight), static_cast<int>(settings.matrixWidth), CV_8UC1, cv::Scalar(255)) {
    const int margin = trackingWindowSize / 2 + 1;
    const cv::Rect matrix(0, 0, clear_.cols, clear_.rows);
    for (const MatrixRect& hud : settings.hudRects) {
        const cv::Rect grown(
            static_cast<int>(hud.x) - margin,
            static_cast<int>(hud.y) - margin,
            static_cast<int>(hud.width) + 2 * margin,
            static_cast<int>(hud.height) + 2 * margin);
        clear_(grown & matrix).setTo(0);
    }
}

bool HudMask::covers(cv::Point2f point) const {
    return clear_.at<uint8_t>(static_cast<int>(point.y), static_cast<int>(point.x)) == 0;
}
