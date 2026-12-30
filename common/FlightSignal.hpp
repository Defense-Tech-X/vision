#pragma once

#include <cstddef>
#include <cstdint>

// Calibrate tells observers that a flight is under way: it stores flightId, then increments
// started when the flight begins and ended when it is over, the throttle down or cut.
// A flight is under way while started != ended. Observers open the mapping read-only.
inline constexpr uint32_t kFlightSignalMagic = 0x31534c46; // 'FLS1'
inline constexpr uint32_t kFlightSignalVersion = 1;
inline constexpr wchar_t kFlightSignalMappingName[] = L"Local\\FlightSignal.v1";

struct FlightSignalMapping {
    uint32_t magic;
    uint32_t version;
    uint64_t flightId;
    uint64_t started;
    uint64_t ended;
};

static_assert(offsetof(FlightSignalMapping, flightId) == 8);
static_assert(offsetof(FlightSignalMapping, started) == 16);
static_assert(offsetof(FlightSignalMapping, ended) == 24);
static_assert(sizeof(FlightSignalMapping) == 32);
