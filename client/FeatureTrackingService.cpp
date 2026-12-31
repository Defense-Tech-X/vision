#include "FeatureTrackingService.hpp"

#include "SharedPointsWriter.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>

#include <windows.h>

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

FeatureTrackingService::FeatureTrackingService(
    SharedFrameReader& reader,
    SharedPointsWriter& points,
    const VisionSettings& settings)
    : reader_(reader),
      pointsWriter_(points),
      hud_(settings, kLkWindowSize),
      references_(
          kLkWindowSize,
          settings.focalPx,
          cv::Size(static_cast<int>(settings.matrixWidth), static_cast<int>(settings.matrixHeight))),
      matrixWidth_(settings.matrixWidth),
      matrixHeight_(settings.matrixHeight) {}

void FeatureTrackingService::setup() {
    const size_t matrixBytes = static_cast<size_t>(matrixWidth_) * matrixHeight_;
    prevPixels_.assign(matrixBytes, 0);
    currPixels_.assign(matrixBytes, 0);
    points_.reserve(kMaxTrackedPoints);
    pointIds_.reserve(kMaxTrackedPoints);
    pointErrors_.reserve(kMaxTrackedPoints);
    publishPoints_.reserve(kMaxTrackedPoints);
    requests_.open();
}

void FeatureTrackingService::resetIntervalCounters() {
    intervalProcessed_ = 0;
    intervalDetected_ = 0;
    intervalTracked_ = 0;
    intervalProcessingMs_ = 0;
}

bool FeatureTrackingService::pointInMatrix(cv::Point2f point, uint32_t width, uint32_t height) {
    return std::isfinite(point.x) && std::isfinite(point.y) &&
        point.x >= 0.0f && point.y >= 0.0f &&
        point.x < static_cast<float>(width) &&
        point.y < static_cast<float>(height);
}

void FeatureTrackingService::addPoints(const std::vector<cv::Point2f>& detectedPoints) {
    for (const cv::Point2f& point : detectedPoints) {
        if (points_.size() >= kMaxTrackedPoints) {
            break;
        }
        points_.push_back(point);
        pointIds_.push_back(nextTrackId_++);
        pointErrors_.push_back(0.0f);
    }
}

void FeatureTrackingService::detect(const cv::Mat& frame) {
    points_.clear();
    pointIds_.clear();
    pointErrors_.clear();
    std::vector<cv::Point2f> detected;
    cv::goodFeaturesToTrack(
        frame,
        detected,
        static_cast<int>(kMaxTrackedPoints),
        kQualityLevel,
        kMinDistance,
        hud_.clearArea());
    addPoints(detected);
}

void FeatureTrackingService::track(const cv::Mat& prevFrame, const cv::Mat& currFrame) {
    if (points_.empty()) {
        return;
    }
    std::vector<cv::Point2f> nextPoints;
    std::vector<uint8_t> status;
    std::vector<float> error;
    cv::calcOpticalFlowPyrLK(
        prevFrame,
        currFrame,
        points_,
        nextPoints,
        status,
        error,
        cv::Size(kLkWindowSize, kLkWindowSize),
        kLkMaxLevel,
        cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 20, 0.03));

    std::vector<cv::Point2f> keptPoints;
    std::vector<TrackId> keptIds;
    std::vector<float> keptErrors;
    keptPoints.reserve(nextPoints.size());
    keptIds.reserve(nextPoints.size());
    keptErrors.reserve(nextPoints.size());
    for (size_t i = 0; i < nextPoints.size(); ++i) {
        if (i >= status.size() || status[i] == 0) {
            continue;
        }
        if (!pointInMatrix(nextPoints[i], matrixWidth_, matrixHeight_) || hud_.covers(nextPoints[i])) {
            continue;
        }
        keptPoints.push_back(nextPoints[i]);
        keptIds.push_back(pointIds_[i]);
        const float residual = i < error.size() && std::isfinite(error[i]) ? std::max(error[i], 0.0f) : 0.0f;
        keptErrors.push_back(residual);
    }
    points_ = std::move(keptPoints);
    pointIds_ = std::move(keptIds);
    pointErrors_ = std::move(keptErrors);
}

void FeatureTrackingService::correctByReferences(uint64_t timestampUs, const cv::Mat& frame) {
    references_.correct(timestampUs, frame, pointIds_, points_);
    pointErrors_.resize(points_.size(), 0.0f);
    size_t kept = 0;
    for (size_t i = 0; i < points_.size() && kept < kMaxTrackedPoints; ++i) {
        if (hud_.covers(points_[i])) {
            continue;
        }
        points_[kept] = points_[i];
        pointIds_[kept] = pointIds_[i];
        pointErrors_[kept] = pointErrors_[i];
        ++kept;
    }
    points_.resize(kept);
    pointIds_.resize(kept);
    pointErrors_.resize(kept);
}

void FeatureTrackingService::rememberCurrent() {
    std::memcpy(prevPixels_.data(), currPixels_.data(), currPixels_.size());
    havePrev_ = true;
}

bool FeatureTrackingService::loop() {
    if (reader_.failed()) {
        return false;
    }

    Gray8Frame frame;
    if (!reader_.tryCopyNew(frame)) {
        return false;
    }
    if (frame.width != matrixWidth_ || frame.height != matrixHeight_ ||
        frame.pixels.size() != static_cast<size_t>(matrixWidth_) * matrixHeight_) {
        return true;
    }

    LARGE_INTEGER freq{};
    LARGE_INTEGER t0{};
    LARGE_INTEGER t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    std::memcpy(currPixels_.data(), frame.pixels.data(), currPixels_.size());
    const cv::Mat curr(
        static_cast<int>(matrixHeight_),
        static_cast<int>(matrixWidth_),
        CV_8UC1,
        currPixels_.data());
    const cv::Mat prev(
        static_cast<int>(matrixHeight_),
        static_cast<int>(matrixWidth_),
        CV_8UC1,
        prevPixels_.data());

    const bool resetAsked = requests_.resetAsked();
    const bool detected = resetAsked || !havePrev_;
    if (detected) {
        references_.clear();
        detect(curr);
    } else {
        track(prev, curr);
    }
    correctByReferences(frame.captureTimestampUs, curr);
    if (resetAsked) {
        requests_.resetDone();
        std::printf("track reset: points=%zu\n", points_.size());
    }
    if (requests_.anchorAsked()) {
        references_.anchor(curr, pointIds_, points_);
        requests_.anchorDone();
        std::printf("reference picture taken: points=%zu\n", points_.size());
    }

    publishPoints_.clear();
    publishPoints_.reserve(points_.size());
    for (size_t i = 0; i < points_.size(); ++i) {
        const float residual = i < pointErrors_.size() ? pointErrors_[i] : 0.0f;
        publishPoints_.push_back(TrackedPoint{ pointIds_[i], points_[i].x, points_[i].y, residual });
    }
    pointsWriter_.publish(
        frame.sequence,
        frame.captureTimestampUs,
        publishPoints_.data(),
        static_cast<uint32_t>(publishPoints_.size()));

    QueryPerformanceCounter(&t1);
    const double processingMs =
        ((t1.QuadPart - t0.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart);
    ++intervalProcessed_;
    if (detected) {
        ++intervalDetected_;
    } else {
        ++intervalTracked_;
    }
    intervalProcessingMs_ += processingMs;
    lastPointCount_ = static_cast<uint32_t>(points_.size());
    lastSequence_ = frame.sequence;
    rememberCurrent();

    if (kProcessingDelayMs > 0) {
        Sleep(kProcessingDelayMs);
    }
    return true;
}

void FeatureTrackingService::shutdown() {
    points_.clear();
    pointIds_.clear();
    pointErrors_.clear();
    publishPoints_.clear();
    havePrev_ = false;
    references_.clear();
    requests_.close();
}
