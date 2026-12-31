#pragma once

#include "common/SharedPoints.hpp"

#include <cstdint>
#include <deque>
#include <unordered_map>
#include <vector>

#include <opencv2/core.hpp>

// Keeps the points from slipping and finds those again that have left the picture.
//
// A point followed from frame to frame slips a little on each of them, the more the camera turns, and
// a drone that leans against a gust loses sight of the ground for a moment and with it most of its
// points. So every point has a reference: its surroundings in an earlier picture. How the camera has
// turned since is told by all the points together; that picture is redrawn as the turned camera would
// see it, and the point is put where its surroundings are found.
//
// Every kept picture is redrawn on every frame, so there are few of them: before the anchor a point
// lost for long is forgotten, and the points of the oldest picture move on to the newest.
class PointReferences {
public:
    PointReferences(int windowSize, double focalPx, cv::Size matrix);

    void clear();

    // The followed points of a picture, put right in place; points found again are added.
    void correct(
        uint64_t timestampUs, const cv::Mat& picture, std::vector<TrackId>& ids, std::vector<cv::Point2f>& points);

    // This picture is the reference of all its points for good.
    void anchor(const cv::Mat& picture, const std::vector<TrackId>& ids, const std::vector<cv::Point2f>& points);

private:
    struct KeptPicture {
        uint64_t timestampUs = 0;
        cv::Mat picture;
        std::unordered_map<TrackId, cv::Point2f> places;
    };
    struct Reference {
        // Of the kept picture; 0 for the anchored one.
        uint64_t timestampUs = 0;
        int missed = 0;
        uint64_t lastSeenUs = 0;
    };

    void keep(uint64_t timestampUs, const cv::Mat& picture, const std::vector<TrackId>& ids, const std::vector<cv::Point2f>& points);
    void correctBy(
        const KeptPicture& kept,
        const std::vector<cv::Mat>& pyramid,
        std::unordered_map<TrackId, cv::Point2f>& followed);
    void forgetLongLost(uint64_t timestampUs);
    void releaseOldest();
    void dropUnused();
    bool wellInside(cv::Point2f place) const;

    int windowSize_;
    double focalPx_;
    cv::Size matrix_;
    std::deque<KeptPicture> kept_;
    std::unordered_map<TrackId, Reference> references_;
    bool anchored_ = false;
};
