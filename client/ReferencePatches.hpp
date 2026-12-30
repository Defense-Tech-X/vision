#pragma once

#include "common/SharedPoints.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <opencv2/core.hpp>

// The surroundings of every point in one remembered picture. A point followed from frame to frame
// slips a little on each of them, and over a minute the slips add up to pixels; compared with its
// remembered patch it does not.
class ReferencePatches {
public:
    explicit ReferencePatches(int windowSize) : windowSize_(windowSize) {}

    void take(const cv::Mat& picture, const std::vector<TrackId>& ids, const std::vector<cv::Point2f>& points);
    void clear();

    // Puts each point where its patch is found in the picture near the given place. A point whose
    // patch is not recognised there stays as it is. Returns how many were found.
    size_t align(const cv::Mat& picture, const std::vector<TrackId>& ids, std::vector<cv::Point2f>& points) const;

private:
    int windowSize_;
    std::vector<cv::Mat> pyramid_;
    std::unordered_map<TrackId, cv::Point2f> places_;
};
