#include "FeatureTrackingService.hpp"

#include "SharedPointsWriter.hpp"
#include "common/IpcAtomics.hpp"
#include "common/TrackReset.hpp"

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
    openTrackReset();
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
        kMinDistance);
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
        if (!pointInMatrix(nextPoints[i], matrixWidth_, matrixHeight_)) {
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

    const bool detected = consumeTrackReset() || !havePrev_;
    if (detected) {
        detect(curr);
    } else {
        track(prev, curr);
    }
    if (pendingReset_ != 0) {
        acknowledgeTrackReset();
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
    closeTrackReset();
}

void FeatureTrackingService::openTrackReset() {
    SetLastError(0);
    resetMapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(sizeof(TrackResetMapping)),
        kTrackResetMappingName);
    if (!resetMapping_) {
        std::fprintf(stderr, "FeatureTrackingService: track reset mapping failed\n");
        return;
    }
    const DWORD already = GetLastError();
    resetHeader_ = static_cast<TrackResetMapping*>(MapViewOfFile(
        resetMapping_,
        FILE_MAP_ALL_ACCESS,
        0,
        0,
        sizeof(TrackResetMapping)));
    if (!resetHeader_) {
        CloseHandle(resetMapping_);
        resetMapping_ = nullptr;
        std::fprintf(stderr, "FeatureTrackingService: track reset view failed\n");
        return;
    }
    if (already == ERROR_ALREADY_EXISTS) {
        if (resetHeader_->magic != kTrackResetMagic || resetHeader_->version != kTrackResetVersion) {
            std::fprintf(stderr, "FeatureTrackingService: track reset schema mismatch\n");
            closeTrackReset();
        }
        return;
    }
    std::memset(resetHeader_, 0, sizeof(TrackResetMapping));
    resetHeader_->magic = kTrackResetMagic;
    resetHeader_->version = kTrackResetVersion;
}

bool FeatureTrackingService::consumeTrackReset() {
    if (!resetHeader_) {
        return false;
    }
    const uint64_t request = loadU64(resetHeader_->request);
    if (request == loadU64(resetHeader_->applied)) {
        return false;
    }
    pendingReset_ = request;
    std::printf("track reset requested=%llu\n", static_cast<unsigned long long>(request));
    std::fflush(stdout);
    return true;
}

void FeatureTrackingService::acknowledgeTrackReset() {
    if (!resetHeader_ || pendingReset_ == 0) {
        return;
    }
    storeU64(resetHeader_->applied, pendingReset_);
    std::printf(
        "track reset applied=%llu points=%u\n",
        static_cast<unsigned long long>(pendingReset_),
        static_cast<unsigned>(points_.size()));
    std::fflush(stdout);
    pendingReset_ = 0;
}

void FeatureTrackingService::closeTrackReset() {
    if (resetHeader_) {
        UnmapViewOfFile(resetHeader_);
        resetHeader_ = nullptr;
    }
    if (resetMapping_) {
        CloseHandle(resetMapping_);
        resetMapping_ = nullptr;
    }
}
