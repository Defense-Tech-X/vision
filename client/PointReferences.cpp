#include "PointReferences.hpp"

#include "CameraTurn.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

namespace {

inline constexpr uint64_t kKeepEveryUs = 700000;
inline constexpr size_t kMaxKept = 4;
// As long as the plant waits for a point to come back before the anchor (TakeoffScene).
inline constexpr uint64_t kForgetAfterUs = 2000000;
inline constexpr int kPyramidLevels = 2;
// How far a followed point may have slipped between two frames, and how far a lost one may be from
// the place the turn of the camera puts it: near things shift when the camera moves.
inline constexpr float kMaxSlipPx = 2.0f;
inline constexpr float kSearchPx = 8.0f;
// Followed back to its reference, a lost point must come out where it was.
inline constexpr float kReturnPx = 0.5f;
// Mean difference of the surroundings from those of the reference, gray levels.
inline constexpr float kMaxPatchError = 20.0f;
// A followed point that is not recognised this many times running takes a newer reference: the drone
// has moved, and near things look different.
inline constexpr int kMissesToRenew = 15;

float distance(cv::Point2f a, cv::Point2f b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

} // namespace

PointReferences::PointReferences(int windowSize, double focalPx, cv::Size matrix)
    : windowSize_(windowSize), focalPx_(focalPx), matrix_(matrix) {}

void PointReferences::clear() {
    kept_.clear();
    references_.clear();
    anchored_ = false;
}

void PointReferences::correct(
    uint64_t timestampUs, const cv::Mat& picture, std::vector<TrackId>& ids, std::vector<cv::Point2f>& points) {
    std::unordered_map<TrackId, cv::Point2f> followed;
    followed.reserve(ids.size());
    for (size_t i = 0; i < ids.size(); ++i) {
        followed[ids[i]] = points[i];
    }
    if (!kept_.empty()) {
        std::vector<cv::Mat> pyramid;
        cv::buildOpticalFlowPyramid(picture, pyramid, cv::Size(windowSize_, windowSize_), kPyramidLevels);
        for (const KeptPicture& kept : kept_) {
            correctBy(kept, pyramid, followed);
        }
        for (size_t i = 0; i < ids.size(); ++i) {
            points[i] = followed.at(ids[i]);
            followed.erase(ids[i]);
        }
        for (const auto& [id, place] : followed) {
            ids.push_back(id);
            points.push_back(place);
        }
    }
    for (const TrackId id : ids) {
        if (const auto reference = references_.find(id); reference != references_.end()) {
            reference->second.lastSeenUs = timestampUs;
        }
    }
    if (!anchored_ && (kept_.empty() || timestampUs - kept_.back().timestampUs >= kKeepEveryUs)) {
        forgetLongLost(timestampUs);
        if (kept_.size() >= kMaxKept) {
            releaseOldest();
        }
        keep(timestampUs, picture, ids, points);
    }
}

void PointReferences::anchor(
    const cv::Mat& picture, const std::vector<TrackId>& ids, const std::vector<cv::Point2f>& points) {
    for (const TrackId id : ids) {
        references_.erase(id);
    }
    keep(0, picture, ids, points);
    anchored_ = true;
}

void PointReferences::keep(
    uint64_t timestampUs, const cv::Mat& picture, const std::vector<TrackId>& ids, const std::vector<cv::Point2f>& points) {
    KeptPicture kept{ timestampUs, picture.clone(), {} };
    for (size_t i = 0; i < ids.size(); ++i) {
        kept.places[ids[i]] = points[i];
        if (!wellInside(points[i])) {
            continue;
        }
        const auto reference = references_.find(ids[i]);
        if (reference == references_.end() || reference->second.missed >= kMissesToRenew) {
            references_[ids[i]] = { timestampUs, 0, timestampUs };
        }
    }
    kept_.push_back(std::move(kept));
    dropUnused();
}

void PointReferences::forgetLongLost(uint64_t timestampUs) {
    std::erase_if(references_, [&](const auto& entry) { return timestampUs - entry.second.lastSeenUs > kForgetAfterUs; });
}

void PointReferences::releaseOldest() {
    const uint64_t oldest = kept_.front().timestampUs;
    std::erase_if(references_, [&](const auto& entry) { return entry.second.timestampUs == oldest; });
    kept_.pop_front();
}

void PointReferences::dropUnused() {
    const uint64_t newest = kept_.back().timestampUs;
    std::erase_if(kept_, [&](const KeptPicture& kept) {
        return kept.timestampUs != newest && std::none_of(references_.begin(), references_.end(), [&](const auto& entry) {
            return entry.second.timestampUs == kept.timestampUs;
        });
    });
}

void PointReferences::correctBy(
    const KeptPicture& kept, const std::vector<cv::Mat>& pyramid, std::unordered_map<TrackId, cv::Point2f>& followed) {
    std::vector<cv::Point2f> before;
    std::vector<cv::Point2f> now;
    for (const auto& [id, place] : kept.places) {
        if (const auto same = followed.find(id); same != followed.end()) {
            before.push_back(place);
            now.push_back(same->second);
        }
    }
    CameraTurn turn(focalPx_, { matrix_.width / 2.0f, matrix_.height / 2.0f });
    if (!turn.measure(before, now)) {
        return;
    }

    std::vector<TrackId> ids;
    std::vector<cv::Point2f> from;
    std::vector<cv::Point2f> to;
    std::vector<bool> lost;
    for (const auto& [id, reference] : references_) {
        if (reference.timestampUs != kept.timestampUs) {
            continue;
        }
        const cv::Point2f redrawn = turn.now(kept.places.at(id));
        const auto same = followed.find(id);
        if (!wellInside(redrawn)) {
            continue;
        }
        ids.push_back(id);
        from.push_back(redrawn);
        lost.push_back(same == followed.end());
        to.push_back(lost.back() ? redrawn : same->second);
    }
    if (ids.empty()) {
        return;
    }

    cv::Mat redrawn;
    cv::warpPerspective(kept.picture, redrawn, turn.redrawing(), matrix_, cv::INTER_LINEAR, cv::BORDER_CONSTANT);
    const cv::Size window(windowSize_, windowSize_);
    const cv::TermCriteria until(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 20, 0.01);
    std::vector<cv::Mat> redrawnPyramid;
    cv::buildOpticalFlowPyramid(redrawn, redrawnPyramid, window, kPyramidLevels);
    const std::vector<cv::Point2f> expected = to;
    std::vector<cv::Point2f> back = from;
    std::vector<uint8_t> seen;
    std::vector<uint8_t> returned;
    std::vector<float> error;
    std::vector<float> backError;
    cv::calcOpticalFlowPyrLK(
        redrawnPyramid, pyramid, from, to, seen, error, window, kPyramidLevels, until, cv::OPTFLOW_USE_INITIAL_FLOW);
    cv::calcOpticalFlowPyrLK(
        pyramid, redrawnPyramid, to, back, returned, backError, window, kPyramidLevels, until, cv::OPTFLOW_USE_INITIAL_FLOW);
    for (size_t i = 0; i < ids.size(); ++i) {
        const bool recognised = seen[i] != 0 && returned[i] != 0 && error[i] <= kMaxPatchError &&
            distance(back[i], from[i]) <= kReturnPx && distance(to[i], expected[i]) <= (lost[i] ? kSearchPx : kMaxSlipPx) &&
            wellInside(to[i]);
        if (recognised) {
            followed[ids[i]] = to[i];
            references_[ids[i]].missed = 0;
        } else if (!lost[i]) {
            references_[ids[i]].missed += 1;
        }
    }
}

bool PointReferences::wellInside(cv::Point2f place) const {
    const float margin = windowSize_ / 2.0f + 1.0f;
    return place.x >= margin && place.y >= margin && place.x <= matrix_.width - margin && place.y <= matrix_.height - margin;
}
