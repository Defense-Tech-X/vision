#pragma once

#include "SharedFrameReader.hpp"
#include "common/Observation.hpp"
#include "common/VisionSettings.hpp"

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

class ReferenceTracker {
public:
    explicit ReferenceTracker(const VisionSettings& settings);
    void setup();
    bool loop();
    void shutdown();
    bool failed() const { return failed_; }

private:
    struct TrackPoint {
        cv::Point2f origin;
        cv::Point2f guess;
    };

    void fail(const char* message);
    bool readCommand(ObservationCommand& command);
    void publish(const ObservationSample& sample);
    bool tryLock(const Gray8Frame& frame, const ObservationCommand& command);
    void track(const Gray8Frame& frame);
    bool detectGrid(const cv::Mat& gray, std::vector<TrackPoint>& points, float& coverage) const;
    static float coverageOf(const std::vector<cv::Point2f>& points, float width, float height);
    cv::Point2f mapOrigin(cv::Point2f origin) const;
    void rememberValid(uint64_t timeUs, const float y[4], float alpha);
    void fillStale(ObservationSample& sample, uint64_t timeUs, uint32_t reason) const;
    void fillPoints(ObservationSample& sample) const;
    void buildPyramid(const cv::Mat& image, std::vector<cv::Mat>& pyramid) const;

    VisionSettings settings_;
    SharedFrameReader reader_;
    HANDLE mapping_ = nullptr;
    ObservationMapping* header_ = nullptr;
    cv::Mat keyframe_;
    cv::Mat previous_;
    cv::Mat model_;
    std::vector<cv::Mat> keyframePyramid_;
    std::vector<cv::Mat> previousPyramid_;
    std::vector<cv::Mat> currentPyramid_;
    std::vector<TrackPoint> points_;
    bool locked_ = false;
    bool haveValid_ = false;
    bool failed_ = false;
    uint64_t sessionId_ = 0;
    uint64_t lastValidUs_ = 0;
    uint32_t rejectLk_ = 0;
    uint32_t rejectPatch_ = 0;
    uint32_t rejectFb_ = 0;
    uint32_t lastPrintedReason_ = 0;
    float lastY_[4] = {};
    float lastDyDt_[4] = {};
    float lastAlpha_ = 0.0f;
    char keyframePath_[kKeyframePathBytes] = {};
};
