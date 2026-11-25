#include "ReferenceTracker.hpp"

#include "FeatureTrackingService.hpp"
#include "common/IpcAtomics.hpp"
#include "common/SharedPoints.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

#include <opencv2/imgproc.hpp>
#include <opencv2/video/tracking.hpp>

#include <wincodec.h>

namespace {

constexpr int kGridCols = 8;
constexpr int kGridRows = 5;

float medianOf(std::vector<float>& values) {
    if (values.empty()) {
        return 0.0f;
    }
    const size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid), values.end());
    if ((values.size() % 2) == 1) {
        return values[mid];
    }
    const float upper = values[mid];
    std::nth_element(
        values.begin(),
        values.begin() + static_cast<std::ptrdiff_t>(mid - 1),
        values.begin() + static_cast<std::ptrdiff_t>(mid));
    return 0.5f * (values[mid - 1] + upper);
}

float percentile95(std::vector<float> values) {
    if (values.empty()) {
        return 0.0f;
    }
    std::sort(values.begin(), values.end());
    const size_t index = (values.size() - 1) * 95 / 100;
    return values[index];
}

cv::Point2f mapPoint(const cv::Mat& model, cv::Point2f point) {
    if (model.empty()) {
        return point;
    }
    const double* row0 = model.ptr<double>(0);
    const double* row1 = model.ptr<double>(1);
    return cv::Point2f(
        static_cast<float>(row0[0] * point.x + row0[1] * point.y + row0[2]),
        static_cast<float>(row1[0] * point.x + row1[1] * point.y + row1[2]));
}

bool inside(cv::Point2f point, int width, int height) {
    return point.x >= 0.0f && point.y >= 0.0f &&
        point.x < static_cast<float>(width) && point.y < static_cast<float>(height);
}

bool solveSimilarity(
    const std::vector<cv::Point2f>& from,
    const std::vector<cv::Point2f>& to,
    const std::vector<int>& used,
    cv::Mat& model) {
    if (used.size() < 2) {
        return false;
    }
    double ata[4][4] = {};
    double atb[4] = {};
    for (int index : used) {
        const double x = from[static_cast<size_t>(index)].x;
        const double y = from[static_cast<size_t>(index)].y;
        const double xp = to[static_cast<size_t>(index)].x;
        const double yp = to[static_cast<size_t>(index)].y;
        const double row0[4] = { x, -y, 1.0, 0.0 };
        const double row1[4] = { y, x, 0.0, 1.0 };
        for (int col = 0; col < 4; ++col) {
            atb[col] += row0[col] * xp + row1[col] * yp;
            for (int row = 0; row < 4; ++row) {
                ata[col][row] += row0[col] * row0[row] + row1[col] * row1[row];
            }
        }
    }
    std::vector<double> matrix(16);
    std::vector<double> rhs(4);
    for (int row = 0; row < 4; ++row) {
        rhs[static_cast<size_t>(row)] = atb[row];
        for (int col = 0; col < 4; ++col) {
            matrix[static_cast<size_t>(row * 4 + col)] = ata[row][col];
        }
    }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        double best = std::fabs(matrix[static_cast<size_t>(col * 4 + col)]);
        for (int row = col + 1; row < 4; ++row) {
            const double value = std::fabs(matrix[static_cast<size_t>(row * 4 + col)]);
            if (value > best) {
                best = value;
                pivot = row;
            }
        }
        if (best < 1.0e-12) {
            return false;
        }
        if (pivot != col) {
            for (int k = col; k < 4; ++k) {
                std::swap(matrix[static_cast<size_t>(col * 4 + k)], matrix[static_cast<size_t>(pivot * 4 + k)]);
            }
            std::swap(rhs[static_cast<size_t>(col)], rhs[static_cast<size_t>(pivot)]);
        }
        const double scale = matrix[static_cast<size_t>(col * 4 + col)];
        for (int k = col; k < 4; ++k) {
            matrix[static_cast<size_t>(col * 4 + k)] /= scale;
        }
        rhs[static_cast<size_t>(col)] /= scale;
        for (int row = 0; row < 4; ++row) {
            if (row == col) {
                continue;
            }
            const double factor = matrix[static_cast<size_t>(row * 4 + col)];
            for (int k = col; k < 4; ++k) {
                matrix[static_cast<size_t>(row * 4 + k)] -= factor * matrix[static_cast<size_t>(col * 4 + k)];
            }
            rhs[static_cast<size_t>(row)] -= factor * rhs[static_cast<size_t>(col)];
        }
    }
    model = cv::Mat::zeros(2, 3, CV_64F);
    model.at<double>(0, 0) = rhs[0];
    model.at<double>(0, 1) = -rhs[1];
    model.at<double>(0, 2) = rhs[2];
    model.at<double>(1, 0) = rhs[1];
    model.at<double>(1, 1) = rhs[0];
    model.at<double>(1, 2) = rhs[3];
    return true;
}

cv::Mat fitSimilarityRansac(
    const std::vector<cv::Point2f>& from,
    const std::vector<cv::Point2f>& to,
    std::vector<unsigned char>& inliers) {
    inliers.assign(from.size(), 0);
    if (from.size() < 2 || from.size() != to.size()) {
        return {};
    }
    cv::RNG rng(1664525);
    cv::Mat best;
    size_t bestCount = 0;
    std::vector<int> sample(2);
    for (int iteration = 0; iteration < 200; ++iteration) {
        sample[0] = static_cast<int>(rng.uniform(0, static_cast<int>(from.size())));
        do {
            sample[1] = static_cast<int>(rng.uniform(0, static_cast<int>(from.size())));
        } while (sample[1] == sample[0]);
        cv::Mat candidate;
        if (!solveSimilarity(from, to, sample, candidate)) {
            continue;
        }
        size_t count = 0;
        for (size_t index = 0; index < from.size(); ++index) {
            if (cv::norm(mapPoint(candidate, from[index]) - to[index]) <= kRansacReprojPx) {
                ++count;
            }
        }
        if (count > bestCount) {
            bestCount = count;
            best = candidate;
        }
    }
    if (best.empty() || bestCount < 2) {
        return {};
    }
    std::vector<int> consensus;
    consensus.reserve(bestCount);
    for (size_t index = 0; index < from.size(); ++index) {
        if (cv::norm(mapPoint(best, from[index]) - to[index]) <= kRansacReprojPx) {
            consensus.push_back(static_cast<int>(index));
            inliers[index] = 1;
        }
    }
    cv::Mat refined;
    if (solveSimilarity(from, to, consensus, refined)) {
        best = refined;
        std::fill(inliers.begin(), inliers.end(), 0);
        for (size_t index = 0; index < from.size(); ++index) {
            if (cv::norm(mapPoint(best, from[index]) - to[index]) <= kRansacReprojPx) {
                inliers[index] = 1;
            }
        }
    }
    return best;
}

bool writeGrayPng(const char* path, const cv::Mat& gray) {
    const HRESULT started = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(started) && started != RPC_E_CHANGED_MODE) {
        return false;
    }
    IWICImagingFactory* factory = nullptr;
    HRESULT result = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory));
    if (FAILED(result)) {
        if (started == S_OK) {
            CoUninitialize();
        }
        return false;
    }
    wchar_t wide[kKeyframePathBytes];
    const int converted = MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, kKeyframePathBytes);
    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    bool wrote = false;
    if (converted > 0 &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(wide, GENERIC_WRITE)) &&
        SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream, WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) &&
        SUCCEEDED(frame->Initialize(nullptr))) {
        WICPixelFormatGUID format = GUID_WICPixelFormat8bppGray;
        wrote = SUCCEEDED(frame->SetSize(static_cast<UINT>(gray.cols), static_cast<UINT>(gray.rows))) &&
            SUCCEEDED(frame->SetPixelFormat(&format)) &&
            IsEqualGUID(format, GUID_WICPixelFormat8bppGray) &&
            SUCCEEDED(frame->WritePixels(
                static_cast<UINT>(gray.rows),
                static_cast<UINT>(gray.cols),
                static_cast<UINT>(gray.cols * gray.rows),
                gray.data)) &&
            SUCCEEDED(frame->Commit()) &&
            SUCCEEDED(encoder->Commit());
    }
    if (frame) {
        frame->Release();
    }
    if (encoder) {
        encoder->Release();
    }
    if (stream) {
        stream->Release();
    }
    factory->Release();
    if (started == S_OK) {
        CoUninitialize();
    }
    return wrote;
}

const char* reasonText(uint32_t reason) {
    if ((reason & kReasonTooFewPoints) != 0) {
        return "too_few_points";
    }
    if ((reason & kReasonLowCoverage) != 0) {
        return "low_coverage";
    }
    if ((reason & kReasonKeyframeIo) != 0) {
        return "keyframe_io";
    }
    if ((reason & kReasonGeometry) != 0) {
        return "geometry_changed";
    }
    if ((reason & kReasonAffineFail) != 0) {
        return "affine_fail";
    }
    if ((reason & kReasonLowInliers) != 0) {
        return "low_inliers";
    }
    if ((reason & kReasonHighResidual) != 0) {
        return "high_residual";
    }
    if ((reason & kReasonHighFb) != 0) {
        return "high_fb";
    }
    if ((reason & kReasonBadPatch) != 0) {
        return "bad_patch";
    }
    if ((reason & kReasonLkFail) != 0) {
        return "lk_fail";
    }
    if ((reason & kReasonStaleTimeout) != 0) {
        return "stale_timeout";
    }
    return "";
}

} // namespace

ReferenceTracker::ReferenceTracker(const VisionSettings& settings)
    : settings_(settings) {}

void ReferenceTracker::fail(const char* message) {
    failed_ = true;
    std::fprintf(stderr, "ReferenceTracker: %s\n", message);
}

void ReferenceTracker::setup() {
    reader_.setup(settings_.matrixWidth, settings_.matrixHeight);
    SetLastError(0);
    mapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(sizeof(ObservationMapping)),
        kObservationMappingName);
    if (!mapping_) {
        throw std::runtime_error("CreateFileMappingW Local\\VisionObservation failed");
    }
    header_ = static_cast<ObservationMapping*>(MapViewOfFile(
        mapping_,
        FILE_MAP_ALL_ACCESS,
        0,
        0,
        sizeof(ObservationMapping)));
    if (!header_) {
        throw std::runtime_error("MapViewOfFile Local\\VisionObservation failed");
    }
    std::memset(header_, 0, sizeof(ObservationMapping));
    header_->magic = kObservationMagic;
    header_->version = kObservationVersion;
    header_->schemaBytes = static_cast<uint32_t>(sizeof(ObservationMapping));
    header_->matrixWidth = settings_.matrixWidth;
    header_->matrixHeight = settings_.matrixHeight;
    model_ = cv::Mat::eye(2, 3, CV_64F);
}

void ReferenceTracker::shutdown() {
    points_.clear();
    keyframe_.release();
    previous_.release();
    model_.release();
    reader_.shutdown();
    if (header_) {
        UnmapViewOfFile(header_);
        header_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
}

bool ReferenceTracker::readCommand(ObservationCommand& command) {
    if (header_ == nullptr) {
        return false;
    }
    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint64_t first = loadU64(header_->command.seqlock);
        if ((first & 1ull) != 0) {
            continue;
        }
        command = header_->command;
        const uint64_t second = loadU64(header_->command.seqlock);
        if (first == second) {
            return command.lockRequest != 0;
        }
    }
    return false;
}

void ReferenceTracker::publish(const ObservationSample& sample) {
    if (header_ == nullptr) {
        return;
    }
    ObservationSample& slot = header_->latest;
    const uint64_t odd = seqlockBegin(slot.seqlock);
    const uint64_t preserved = slot.seqlock;
    slot = sample;
    slot.seqlock = preserved;
    seqlockPublish(slot.seqlock, odd);
}

void ReferenceTracker::fillPoints(ObservationSample& sample) const {
    sample.pointCount = static_cast<uint32_t>(points_.size());
    sample.referenceCount = sample.pointCount;
    for (size_t index = 0; index < points_.size() && index < kObservationMaxPoints; ++index) {
        sample.points[index].id = static_cast<int32_t>(index);
        sample.points[index].x = points_[index].origin.x;
        sample.points[index].y = points_[index].origin.y;
    }
}

float ReferenceTracker::coverageOf(const std::vector<cv::Point2f>& points, float width, float height) {
    if (points.size() < 3 || width <= 0.0f || height <= 0.0f) {
        return 0.0f;
    }
    std::vector<cv::Point2f> hull;
    cv::convexHull(points, hull);
    const float area = std::fabs(static_cast<float>(cv::contourArea(hull)));
    return area / (width * height);
}

bool ReferenceTracker::detectGrid(const cv::Mat& gray, std::vector<TrackPoint>& points, float& coverage) const {
    points.clear();
    const int width = gray.cols;
    const int height = gray.rows;
    const int quota = std::max(1, static_cast<int>(kMaxTrackedPoints) / (kGridCols * kGridRows));
    for (int row = 0; row < kGridRows; ++row) {
        for (int col = 0; col < kGridCols; ++col) {
            const int x0 = col * width / kGridCols;
            const int x1 = (col + 1) * width / kGridCols;
            const int y0 = row * height / kGridRows;
            const int y1 = (row + 1) * height / kGridRows;
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            std::vector<cv::Point2f> found;
            cv::goodFeaturesToTrack(
                gray(cv::Rect(x0, y0, x1 - x0, y1 - y0)),
                found,
                quota,
                kQualityLevel,
                kMinDistance);
            for (const cv::Point2f& local : found) {
                if (points.size() >= kMaxTrackedPoints) {
                    break;
                }
                TrackPoint point;
                point.origin = local + cv::Point2f(static_cast<float>(x0), static_cast<float>(y0));
                point.guess = point.origin;
                points.push_back(point);
            }
        }
    }
    std::vector<cv::Point2f> origins;
    origins.reserve(points.size());
    for (const TrackPoint& point : points) {
        origins.push_back(point.origin);
    }
    coverage = coverageOf(origins, static_cast<float>(width), static_cast<float>(height));
    return points.size() >= static_cast<size_t>(kMinTrackedPoints) && coverage >= kMinCoverage;
}

cv::Point2f ReferenceTracker::mapOrigin(cv::Point2f origin) const {
    return mapPoint(model_, origin);
}

void ReferenceTracker::rememberValid(uint64_t timeUs, const float y[4], float alpha) {
    if (haveValid_ && timeUs > lastValidUs_) {
        const float dtUs = static_cast<float>(timeUs - lastValidUs_);
        const float blend = dtUs / (kDerivativeTauUs + dtUs);
        for (int index = 0; index < 4; ++index) {
            const float rate = (y[index] - lastY_[index]) * (1000000.0f / dtUs);
            lastDyDt_[index] += blend * (rate - lastDyDt_[index]);
        }
    }
    for (int index = 0; index < 4; ++index) {
        lastY_[index] = y[index];
    }
    lastAlpha_ = alpha;
    lastValidUs_ = timeUs;
    haveValid_ = true;
}

void ReferenceTracker::fillStale(ObservationSample& sample, uint64_t timeUs, uint32_t reason) const {
    sample.locked = 1;
    sample.sessionId = sessionId_;
    sample.reason = reason;
    fillPoints(sample);
    sample.rejectLk = rejectLk_;
    sample.rejectPatch = rejectPatch_;
    sample.rejectFb = rejectFb_;
    if (!haveValid_) {
        sample.status = static_cast<uint32_t>(ObservationStatus::Degraded);
        return;
    }
    const uint64_t age = timeUs > lastValidUs_ ? timeUs - lastValidUs_ : 0;
    for (int index = 0; index < 4; ++index) {
        sample.y[index] = lastY_[index];
        sample.dyDt[index] = lastDyDt_[index];
    }
    sample.stale = 1;
    sample.staleAgeUs = age;
    if (age > kObservationFreshUs) {
        sample.status = static_cast<uint32_t>(ObservationStatus::Lost);
        sample.reason |= kReasonStaleTimeout;
    } else {
        sample.status = static_cast<uint32_t>(ObservationStatus::Degraded);
    }
}

void ReferenceTracker::buildPyramid(const cv::Mat& image, std::vector<cv::Mat>& pyramid) const {
    pyramid.clear();
    if (image.empty()) {
        return;
    }
    cv::buildOpticalFlowPyramid(
        image,
        pyramid,
        cv::Size(kLkWindowSize, kLkWindowSize),
        kLkMaxLevel,
        true,
        cv::BORDER_REFLECT_101,
        cv::BORDER_CONSTANT,
        false);
}

bool ReferenceTracker::tryLock(const Gray8Frame& frame, const ObservationCommand& command) {
    if (frame.width != settings_.matrixWidth || frame.height != settings_.matrixHeight) {
        ObservationSample sample;
        sample.sequence = frame.sequence;
        sample.captureTimestampUs = frame.captureTimestampUs;
        sample.sessionId = command.sessionId;
        sample.reason = kReasonGeometry;
        sample.status = static_cast<uint32_t>(ObservationStatus::Lost);
        publish(sample);
        return false;
    }

    cv::Mat gray(
        static_cast<int>(frame.height),
        static_cast<int>(frame.width),
        CV_8UC1,
        const_cast<uint8_t*>(frame.pixels.data()));
    std::vector<TrackPoint> detected;
    float coverage = 0.0f;
    uint32_t reason = 0;
    if (!detectGrid(gray, detected, coverage)) {
        reason = detected.size() < static_cast<size_t>(kMinTrackedPoints) ? kReasonTooFewPoints : kReasonLowCoverage;
        if (detected.size() < static_cast<size_t>(kMinTrackedPoints) && coverage < kMinCoverage) {
            reason = kReasonTooFewPoints | kReasonLowCoverage;
        }
    }

    uint32_t fileWarning = 0;
    if (reason == 0 && command.pathLength > 0) {
        const std::string path(command.keyframePath, command.keyframePath + command.pathLength);
        if (!writeGrayPng(path.c_str(), gray)) {
            fileWarning = kReasonKeyframeIo;
        }
    }

    ObservationSample sample;
    sample.sequence = frame.sequence;
    sample.captureTimestampUs = frame.captureTimestampUs;
    sample.sessionId = command.sessionId;
    sample.coverage = coverage;
    sample.referenceCount = static_cast<uint32_t>(detected.size());
    sample.pointCount = sample.referenceCount;
    for (size_t index = 0; index < detected.size() && index < kObservationMaxPoints; ++index) {
        sample.points[index].id = static_cast<int32_t>(index);
        sample.points[index].x = detected[index].origin.x;
        sample.points[index].y = detected[index].origin.y;
    }

    if (reason != 0) {
        sample.reason = reason;
        sample.status = static_cast<uint32_t>(ObservationStatus::Idle);
        publish(sample);
        if (reason != lastPrintedReason_) {
            std::fprintf(
                stderr,
                "reference lock rejected: %s points=%u coverage=%.3f\n",
                reasonText(reason),
                sample.referenceCount,
                coverage);
            lastPrintedReason_ = reason;
        }
        return false;
    }

    keyframe_ = gray.clone();
    previous_ = keyframe_.clone();
    buildPyramid(keyframe_, keyframePyramid_);
    buildPyramid(previous_, previousPyramid_);
    points_ = std::move(detected);
    model_ = cv::Mat::eye(2, 3, CV_64F);
    locked_ = true;
    sessionId_ = command.sessionId;
    std::memcpy(keyframePath_, command.keyframePath, kKeyframePathBytes);
    haveValid_ = true;
    lastValidUs_ = frame.captureTimestampUs;
    lastAlpha_ = 0.0f;
    for (int index = 0; index < 4; ++index) {
        lastY_[index] = 0.0f;
        lastDyDt_[index] = 0.0f;
    }

    sample.locked = 1;
    sample.status = static_cast<uint32_t>(ObservationStatus::Valid);
    sample.reason = fileWarning;
    sample.matchedCount = sample.referenceCount;
    sample.inlierCount = sample.referenceCount;
    sample.inlierRatio = 1.0f;
    fillPoints(sample);
    publish(sample);
    std::fprintf(
        stderr,
        "reference locked points=%u coverage=%.3f%s\n",
        sample.referenceCount,
        coverage,
        fileWarning != 0 ? " keyframe_io" : "");
    return true;
}

void ReferenceTracker::track(const Gray8Frame& frame) {
    ObservationSample sample;
    sample.sequence = frame.sequence;
    sample.captureTimestampUs = frame.captureTimestampUs;
    sample.sessionId = sessionId_;
    fillPoints(sample);
    sample.rejectLk = rejectLk_;
    sample.rejectPatch = rejectPatch_;
    sample.rejectFb = rejectFb_;

    if (static_cast<int>(frame.width) != keyframe_.cols || static_cast<int>(frame.height) != keyframe_.rows) {
        fillStale(sample, frame.captureTimestampUs, kReasonGeometry);
        sample.status = static_cast<uint32_t>(ObservationStatus::Lost);
        sample.reason |= kReasonGeometry;
        publish(sample);
        return;
    }

    cv::Mat current(
        keyframe_.rows,
        keyframe_.cols,
        CV_8UC1,
        const_cast<uint8_t*>(frame.pixels.data()));
    buildPyramid(current, currentPyramid_);

    const int count = static_cast<int>(points_.size());
    std::vector<cv::Point2f> origins(static_cast<size_t>(count));
    std::vector<cv::Point2f> initial(static_cast<size_t>(count));
    for (int index = 0; index < count; ++index) {
        origins[static_cast<size_t>(index)] = points_[static_cast<size_t>(index)].origin;
        initial[static_cast<size_t>(index)] = points_[static_cast<size_t>(index)].guess;
    }

    if (!previous_.empty()) {
        std::vector<cv::Point2f> forecast;
        std::vector<uint8_t> forecastStatus;
        std::vector<float> forecastError;
        const bool forecastPyramid = !previousPyramid_.empty() && !currentPyramid_.empty();
        cv::calcOpticalFlowPyrLK(
            forecastPyramid ? cv::InputArray(previousPyramid_) : cv::InputArray(previous_),
            forecastPyramid ? cv::InputArray(currentPyramid_) : cv::InputArray(current),
            initial,
            forecast,
            forecastStatus,
            forecastError,
            cv::Size(kLkWindowSize, kLkWindowSize),
            kLkMaxLevel,
            cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 20, 0.03));
        for (int index = 0; index < count; ++index) {
            if (index < static_cast<int>(forecastStatus.size()) && forecastStatus[static_cast<size_t>(index)] != 0 &&
                inside(forecast[static_cast<size_t>(index)], current.cols, current.rows)) {
                initial[static_cast<size_t>(index)] = forecast[static_cast<size_t>(index)];
            }
        }
    }

    std::vector<cv::Point2f> tracked = initial;
    std::vector<uint8_t> status;
    std::vector<float> eigen;
    const bool forwardPyramid = !keyframePyramid_.empty() && !currentPyramid_.empty();
    cv::calcOpticalFlowPyrLK(
        forwardPyramid ? cv::InputArray(keyframePyramid_) : cv::InputArray(keyframe_),
        forwardPyramid ? cv::InputArray(currentPyramid_) : cv::InputArray(current),
        origins,
        tracked,
        status,
        eigen,
        cv::Size(kLkWindowSize, kLkWindowSize),
        kLkMaxLevel,
        cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 20, 0.03),
        cv::OPTFLOW_LK_GET_MIN_EIGENVALS | cv::OPTFLOW_USE_INITIAL_FLOW);

    std::vector<cv::Point2f> backwardInput;
    std::vector<int> backwardIndex;
    backwardInput.reserve(points_.size());
    for (int index = 0; index < count; ++index) {
        const bool lkOk = index < static_cast<int>(status.size()) && status[static_cast<size_t>(index)] != 0;
        const bool eigenOk = index < static_cast<int>(eigen.size()) && eigen[static_cast<size_t>(index)] >= kMinPatchEigen;
        const bool inFrame = index < static_cast<int>(tracked.size()) && inside(tracked[static_cast<size_t>(index)], current.cols, current.rows);
        if (!lkOk) {
            ++rejectLk_;
            continue;
        }
        if (!eigenOk || !inFrame) {
            ++rejectPatch_;
            continue;
        }
        backwardInput.push_back(tracked[static_cast<size_t>(index)]);
        backwardIndex.push_back(index);
    }

    std::vector<float> lkEigen;
    lkEigen.reserve(backwardIndex.size());
    for (int index : backwardIndex) {
        lkEigen.push_back(eigen[static_cast<size_t>(index)]);
    }
    sample.medianLkEigen = medianOf(lkEigen);

    std::vector<cv::Point2f> backwardOutput(backwardInput.size());
    std::vector<uint8_t> backwardStatus;
    std::vector<float> backwardError;
    if (!backwardInput.empty()) {
        for (size_t index = 0; index < backwardIndex.size(); ++index) {
            backwardOutput[index] = origins[static_cast<size_t>(backwardIndex[index])];
        }
        const bool backwardPyramid = !currentPyramid_.empty() && !keyframePyramid_.empty();
        cv::calcOpticalFlowPyrLK(
            backwardPyramid ? cv::InputArray(currentPyramid_) : cv::InputArray(current),
            backwardPyramid ? cv::InputArray(keyframePyramid_) : cv::InputArray(keyframe_),
            backwardInput,
            backwardOutput,
            backwardStatus,
            backwardError,
            cv::Size(kLkWindowSize, kLkWindowSize),
            kLkMaxLevel,
            cv::TermCriteria(cv::TermCriteria::COUNT | cv::TermCriteria::EPS, 20, 0.03),
            cv::OPTFLOW_USE_INITIAL_FLOW);
    }

    std::vector<cv::Point2f> matchedFrom;
    std::vector<cv::Point2f> matchedTo;
    std::vector<int> matchedIds;
    std::vector<float> fbValues;
    matchedFrom.reserve(backwardIndex.size());
    for (size_t index = 0; index < backwardIndex.size(); ++index) {
        const int pointIndex = backwardIndex[index];
        float fb = kFbRejectPx + 1.0f;
        if (index < backwardStatus.size() && backwardStatus[index] != 0) {
            fb = static_cast<float>(cv::norm(backwardOutput[index] - origins[static_cast<size_t>(pointIndex)]));
        }
        fbValues.push_back(fb);
        if (fb > kFbRejectPx) {
            ++rejectFb_;
            continue;
        }
        matchedFrom.push_back(origins[static_cast<size_t>(pointIndex)]);
        matchedTo.push_back(tracked[static_cast<size_t>(pointIndex)]);
        matchedIds.push_back(pointIndex);
    }
    sample.medianFbPx = medianOf(fbValues);
    sample.matchedCount = static_cast<uint32_t>(matchedFrom.size());
    sample.rejectLk = rejectLk_;
    sample.rejectPatch = rejectPatch_;
    sample.rejectFb = rejectFb_;

    uint32_t reason = 0;
    std::vector<unsigned char> inliers;
    cv::Mat affine;
    if (matchedFrom.size() < 2) {
        reason |= kReasonAffineFail;
    } else {
        affine = fitSimilarityRansac(matchedFrom, matchedTo, inliers);
        if (affine.empty()) {
            reason |= kReasonAffineFail;
        }
    }

    std::vector<float> residuals;
    std::vector<cv::Point2f> inlierOrigins;
    std::vector<char> inlierMark(points_.size(), 0);
    if (reason == 0) {
        for (size_t index = 0; index < matchedIds.size(); ++index) {
            if (index >= inliers.size() || inliers[index] == 0) {
                continue;
            }
            const cv::Point2f mapped = mapPoint(affine, matchedFrom[index]);
            residuals.push_back(static_cast<float>(cv::norm(mapped - matchedTo[index])));
            inlierOrigins.push_back(matchedFrom[index]);
            inlierMark[static_cast<size_t>(matchedIds[index])] = 1;
        }
        sample.inlierCount = static_cast<uint32_t>(inlierOrigins.size());
        sample.inlierRatio = matchedFrom.empty()
            ? 0.0f
            : static_cast<float>(inlierOrigins.size()) / static_cast<float>(matchedFrom.size());
        sample.medianResidualPx = medianOf(residuals);
        sample.p95ResidualPx = percentile95(residuals);
        sample.coverage = coverageOf(
            inlierOrigins,
            static_cast<float>(keyframe_.cols),
            static_cast<float>(keyframe_.rows));
        if (sample.inlierRatio < kMinInlierRatio) {
            reason |= kReasonLowInliers;
        }
        if (sample.medianResidualPx > kMaxMedianResidualPx || sample.p95ResidualPx > kMaxP95ResidualPx) {
            reason |= kReasonHighResidual;
        }
        if (sample.coverage < kMinCoverage) {
            reason |= kReasonLowCoverage;
        }
    }

    if (reason == 0) {
        model_ = affine;
        const cv::Point2f center(
            0.5f * static_cast<float>(keyframe_.cols),
            0.5f * static_cast<float>(keyframe_.rows));
        const cv::Point2f mapped = mapPoint(model_, center);
        const float dx = mapped.x - center.x;
        const float dy = mapped.y - center.y;
        const double a = model_.at<double>(0, 0);
        const double q = model_.at<double>(1, 0);
        const float scale = static_cast<float>(std::hypot(a, q));
        if (scale <= 1.0e-6f) {
            fillStale(sample, frame.captureTimestampUs, kReasonAffineFail);
            publish(sample);
            previous_ = current.clone();
            return;
        }
        const float alphaNow = static_cast<float>(std::atan2(q, a));
        float alpha = alphaNow;
        if (haveValid_) {
            float delta = alphaNow - lastAlpha_;
            constexpr float kPi = 3.14159265f;
            while (delta > kPi) {
                delta -= 2.0f * kPi;
            }
            while (delta < -kPi) {
                delta += 2.0f * kPi;
            }
            alpha = lastAlpha_ + delta;
        }
        float y[4] = {
            dx / static_cast<float>(keyframe_.cols),
            dy / static_cast<float>(keyframe_.rows),
            std::log(scale),
            alpha,
        };
        rememberValid(frame.captureTimestampUs, y, alpha);
        for (int index = 0; index < 4; ++index) {
            sample.y[index] = y[index];
            sample.dyDt[index] = lastDyDt_[index];
        }
        sample.centerShiftX = dx;
        sample.centerShiftY = dy;
        sample.status = static_cast<uint32_t>(ObservationStatus::Valid);
        sample.locked = 1;
        sample.stale = 0;
        for (int index = 0; index < count; ++index) {
            if (inlierMark[static_cast<size_t>(index)] != 0) {
                points_[static_cast<size_t>(index)].guess = tracked[static_cast<size_t>(index)];
            } else {
                points_[static_cast<size_t>(index)].guess = mapOrigin(points_[static_cast<size_t>(index)].origin);
            }
        }
    } else {
        for (int index = 0; index < count; ++index) {
            points_[static_cast<size_t>(index)].guess = initial[static_cast<size_t>(index)];
        }
        fillStale(sample, frame.captureTimestampUs, reason);
    }

    publish(sample);
    previous_ = current.clone();
    if (!currentPyramid_.empty()) {
        previousPyramid_.swap(currentPyramid_);
    }
}

bool ReferenceTracker::loop() {
    if (failed_) {
        return false;
    }
    ObservationCommand command;
    const bool lockRequested = readCommand(command);
    Gray8Frame frame;
    if (!reader_.tryCopyNew(frame)) {
        return false;
    }
    if (!locked_) {
        if (lockRequested) {
            tryLock(frame, command);
        }
        return true;
    }
    track(frame);
    return true;
}
