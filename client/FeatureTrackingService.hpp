#pragma once

#include "HudMask.hpp"
#include "PointReferences.hpp"
#include "SharedFrameReader.hpp"
#include "TrackRequestsServer.hpp"
#include "common/SharedPoints.hpp"
#include "common/VisionSettings.hpp"

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

class SharedPointsWriter;

inline constexpr int kMinTrackedPoints = 20;
inline constexpr double kQualityLevel = 0.01;
inline constexpr double kMinDistance = 5.0;
inline constexpr int kLkWindowSize = 15;
inline constexpr int kLkMaxLevel = 2;
inline constexpr int kProcessingDelayMs = 0;

class FeatureTrackingService {
public:
    FeatureTrackingService(
        SharedFrameReader& reader,
        SharedPointsWriter& points,
        const VisionSettings& settings);

    void setup();
    bool loop();
    void shutdown();

    uint64_t intervalProcessed() const { return intervalProcessed_; }
    uint64_t intervalDetected() const { return intervalDetected_; }
    uint64_t intervalTracked() const { return intervalTracked_; }
    double intervalProcessingMs() const { return intervalProcessingMs_; }
    uint32_t lastPointCount() const { return lastPointCount_; }
    uint64_t lastSequence() const { return lastSequence_; }
    void resetIntervalCounters();

private:
    void detect(const cv::Mat& frame);
    void track(const cv::Mat& prevFrame, const cv::Mat& currFrame);
    void addPoints(const std::vector<cv::Point2f>& detectedPoints);
    void correctByReferences(uint64_t timestampUs, const cv::Mat& frame);
    void rememberCurrent();
    static bool pointInMatrix(cv::Point2f point, uint32_t width, uint32_t height);

    SharedFrameReader& reader_;
    SharedPointsWriter& pointsWriter_;
    HudMask hud_;
    PointReferences references_;
    TrackRequestsServer requests_;
    uint32_t matrixWidth_ = 0;
    uint32_t matrixHeight_ = 0;
    std::vector<uint8_t> prevPixels_;
    std::vector<uint8_t> currPixels_;
    std::vector<cv::Point2f> points_;
    std::vector<TrackId> pointIds_;
    std::vector<float> pointErrors_;
    TrackId nextTrackId_ = 1;
    std::vector<TrackedPoint> publishPoints_;
    bool havePrev_ = false;
    uint64_t intervalProcessed_ = 0;
    uint64_t intervalDetected_ = 0;
    uint64_t intervalTracked_ = 0;
    double intervalProcessingMs_ = 0;
    uint32_t lastPointCount_ = 0;
    uint64_t lastSequence_ = 0;
};
