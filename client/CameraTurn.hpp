#pragma once

#include <vector>

#include <opencv2/core.hpp>

// How the camera has turned between two pictures, seen by the points they share. Good for foretelling
// where a point will be drawn while the camera has turned a lot and moved a little.
class CameraTurn {
public:
    // focalPx and center of the pinhole that draws the pictures.
    CameraTurn(double focalPx, cv::Point2f center) : focalPx_(focalPx), center_(center) {}

    // False when the pictures share too few points.
    bool measure(const std::vector<cv::Point2f>& before, const std::vector<cv::Point2f>& now);

    // Where a point of the first picture is in the second one. NaN when it is behind the camera.
    cv::Point2f now(cv::Point2f before) const;

    // The same for a whole picture: maps places of the first one to places of the second one.
    cv::Matx33d redrawing() const;

    static constexpr size_t kMinPoints = 6;

private:
    cv::Vec3d rayTo(cv::Point2f place) const;

    double focalPx_;
    cv::Point2f center_;
    cv::Matx33d turn_ = cv::Matx33d::eye();
};
