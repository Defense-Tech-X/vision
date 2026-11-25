#pragma once

#include <cstdint>

// Shared observation of the hold reference. Vision publishes samples.
// Task writes the lock command and reads samples.
// y = [dx/W, dy/H, log(scale), unwrapped angle], image X right, Y down.
// Hold steps throttle from the sign of dy/H on a valid sample.
// A negative dy/dt of that component adds throttle before dy/H crosses zero.
// Degraded and lost samples do not move throttle. The other components stay in the log.

inline constexpr uint32_t kObservationMagic = 0x314F5356; // 'VSO1'
inline constexpr uint32_t kObservationVersion = 1;
inline constexpr uint32_t kObservationMaxPoints = 100;
inline constexpr uint32_t kKeyframePathBytes = 512;
inline constexpr wchar_t kObservationMappingName[] = L"Local\\VisionObservation";
inline constexpr wchar_t kHoldTelemetryMappingName[] = L"Local\\HoldTelemetry";

inline constexpr float kFbRejectPx = 1.0f;
inline constexpr float kMinInlierRatio = 0.5f;
inline constexpr float kMaxMedianResidualPx = 1.5f;
inline constexpr float kMaxP95ResidualPx = 3.0f;
inline constexpr float kMinCoverage = 0.25f;
inline constexpr float kRansacReprojPx = 3.0f;
inline constexpr float kMinPatchEigen = 1.0e-4f;
inline constexpr uint64_t kObservationFreshUs = 500000;
inline constexpr float kDerivativeTauUs = 200000.0f;

inline constexpr uint32_t kReasonTooFewPoints = 1u << 0;
inline constexpr uint32_t kReasonLowCoverage = 1u << 1;
inline constexpr uint32_t kReasonLkFail = 1u << 2;
inline constexpr uint32_t kReasonHighFb = 1u << 3;
inline constexpr uint32_t kReasonBadPatch = 1u << 4;
inline constexpr uint32_t kReasonAffineFail = 1u << 5;
inline constexpr uint32_t kReasonLowInliers = 1u << 6;
inline constexpr uint32_t kReasonHighResidual = 1u << 7;
inline constexpr uint32_t kReasonStaleTimeout = 1u << 8;
inline constexpr uint32_t kReasonGeometry = 1u << 9;
inline constexpr uint32_t kReasonKeyframeIo = 1u << 10;

enum class ObservationStatus : uint32_t {
    Idle = 0,
    Valid = 1,
    Degraded = 2,
    Lost = 3,
};

struct ObservationPoint {
    int32_t id = 0;
    float x = 0.0f;
    float y = 0.0f;
};

struct ObservationCommand {
    uint64_t seqlock = 0;
    uint64_t sessionId = 0;
    uint32_t lockRequest = 0;
    uint32_t pathLength = 0;
    char keyframePath[kKeyframePathBytes] = {};
};

struct ObservationSample {
    uint64_t seqlock = 0;
    uint64_t sequence = 0;
    uint64_t captureTimestampUs = 0;
    uint64_t sessionId = 0;
    uint32_t status = 0;
    uint32_t stale = 0;
    uint64_t staleAgeUs = 0;
    uint32_t reason = 0;
    uint32_t locked = 0;
    float y[4] = {};
    float dyDt[4] = {};
    float centerShiftX = 0.0f;
    float centerShiftY = 0.0f;
    float medianLkEigen = 0.0f;
    uint32_t referenceCount = 0;
    uint32_t matchedCount = 0;
    uint32_t inlierCount = 0;
    float inlierRatio = 0.0f;
    float medianFbPx = 0.0f;
    float medianResidualPx = 0.0f;
    float p95ResidualPx = 0.0f;
    float coverage = 0.0f;
    uint32_t rejectLk = 0;
    uint32_t rejectPatch = 0;
    uint32_t rejectFb = 0;
    uint32_t pointCount = 0;
    ObservationPoint points[kObservationMaxPoints] = {};
};

struct ObservationMapping {
    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t schemaBytes = 0;
    uint32_t matrixWidth = 0;
    uint32_t matrixHeight = 0;
    ObservationCommand command;
    ObservationSample latest;
};

struct HoldTelemetrySnapshot {
    uint64_t seqlock = 0;
    uint32_t schemaBytes = 0;
    uint32_t locked = 0;
    uint32_t status = 0;
    uint32_t stale = 0;
    uint32_t reason = 0;
    uint64_t sessionId = 0;
    uint64_t frameSequence = 0;
    uint64_t captureTimestampUs = 0;
    uint64_t commandTimestampUs = 0;
    uint64_t staleAgeUs = 0;
    float y[4] = {};
    float dyDt[4] = {};
    float centerShiftX = 0.0f;
    float centerShiftY = 0.0f;
    float medianLkEigen = 0.0f;
    uint32_t referenceCount = 0;
    uint32_t matchedCount = 0;
    uint32_t inlierCount = 0;
    float inlierRatio = 0.0f;
    float medianFbPx = 0.0f;
    float medianResidualPx = 0.0f;
    float p95ResidualPx = 0.0f;
    float coverage = 0.0f;
    uint32_t droppedLogs = 0;
    uint16_t throttle = 0;
    uint16_t yaw = 0;
    uint16_t pitch = 0;
    uint16_t roll = 0;
    char phase[16] = {};
};
