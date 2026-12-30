#include "ReferencePatches.hpp"

#include <cmath>

#include <opencv2/video/tracking.hpp>

namespace {

inline constexpr int kPyramidLevels = 1;
// Between two frames a point slips by a fraction of a pixel; farther off it is another place.
inline constexpr float kMaxCorrectionPx = 2.0f;
// Mean difference of the patch from the remembered one, gray levels.
inline constexpr float kMaxPatchError = 20.0f;

} // namespace

void ReferencePatches::take(
    const cv::Mat& picture, const std::vector<TrackId>& ids, const std::vector<cv::Point2f>& points) {
    // The pyramid must not share the pixels: the caller reuses the picture's buffer.
    cv::buildOpticalFlowPyramid(
        picture, pyramid_, cv::Size(windowSize_, windowSize_), kPyramidLevels, true, cv::BORDER_REFLECT_101, cv::BORDER_CONSTANT, false);
    places_.clear();
    for (size_t i = 0; i < ids.size(); ++i) {
        places_[ids[i]] = points[i];
    }
}

void ReferencePatches::clear() {
    pyramid_.clear();
    places_.clear();
}

size_t ReferencePatches::align(
    const cv::Mat& picture, const std::vector<TrackId>& ids, std::vector<cv::Point2f>& points) const {
    if (places_.empty()) {
        return 0;
    }
    std::vector<size_t> known;
    std::vector<cv::Point2f> remembered;
    std::vector<cv::Point2f> found;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (const auto place = places_.find(ids[i]); place != places_.end()) {
            known.push_back(i);
            remembered.push_back(place->second);
            found.push_back(points[i]);
        }
    }
    if (known.empty()) {
        return 0;
    }
    std::vector<uint8_t> status;
    std::vector<float> error;
    cv::calcOpticalFlowPyrLK(
        pyramid_,
        picture,
        remembered,
        found,
        status,
        error,
        cv::Size(windowSize_, windowSize_),
        kPyramidLevels,
        cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 20, 0.01),
        cv::OPTFLOW_USE_INITIAL_FLOW);
    size_t aligned = 0;
    for (size_t k = 0; k < known.size(); ++k) {
        cv::Point2f& point = points[known[k]];
        const cv::Point2f correction = found[k] - point;
        if (status[k] == 0 || error[k] > kMaxPatchError || std::hypot(correction.x, correction.y) > kMaxCorrectionPx) {
            continue;
        }
        point = found[k];
        ++aligned;
    }
    return aligned;
}
