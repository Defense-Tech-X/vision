#include "CameraTurn.hpp"

#include <cmath>
#include <limits>

namespace {

// The second pass leaves out the points the first one puts farther off than this: near things that
// the way of the camera has shifted.
inline constexpr double kAgreesPx = 4.0;

} // namespace

bool CameraTurn::measure(const std::vector<cv::Point2f>& before, const std::vector<cv::Point2f>& now) {
    for (int pass = 0; pass < 2; ++pass) {
        cv::Matx33d together = cv::Matx33d::zeros();
        size_t used = 0;
        for (size_t i = 0; i < before.size(); ++i) {
            if (pass > 0) {
                const cv::Point2f left = now[i] - this->now(before[i]);
                if (!(std::hypot(left.x, left.y) <= kAgreesPx)) {
                    continue;
                }
            }
            together += rayTo(now[i]) * rayTo(before[i]).t();
            ++used;
        }
        if (used < kMinPoints) {
            return pass > 0;
        }
        cv::Matx33d u;
        cv::Matx33d vt;
        cv::Matx31d w;
        cv::SVD::compute(together, w, u, vt);
        const double hand = cv::determinant(u * vt) < 0.0 ? -1.0 : 1.0;
        turn_ = u * cv::Matx33d(1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, hand) * vt;
    }
    return true;
}

cv::Point2f CameraTurn::now(cv::Point2f before) const {
    const cv::Vec3d ray = turn_ * rayTo(before);
    if (ray[2] <= 0.0) {
        const float nowhere = std::numeric_limits<float>::quiet_NaN();
        return { nowhere, nowhere };
    }
    return {
        static_cast<float>(center_.x + focalPx_ * ray[0] / ray[2]),
        static_cast<float>(center_.y + focalPx_ * ray[1] / ray[2]),
    };
}

cv::Matx33d CameraTurn::redrawing() const {
    const cv::Matx33d draw(focalPx_, 0.0, center_.x, 0.0, focalPx_, center_.y, 0.0, 0.0, 1.0);
    return draw * turn_ * draw.inv();
}

cv::Vec3d CameraTurn::rayTo(cv::Point2f place) const {
    return cv::normalize(cv::Vec3d((place.x - center_.x) / focalPx_, (place.y - center_.y) / focalPx_, 1.0));
}
