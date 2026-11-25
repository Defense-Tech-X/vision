#include "SharedPointsWriter.hpp"

#include "common/IpcAtomics.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

void SharedPointsWriter::fail(const char* message) {
    failed_ = true;
    std::fprintf(stderr, "SharedPointsWriter: %s\n", message);
}

void SharedPointsWriter::setup(const VisionSettings& settings) {
    SetLastError(0);
    mapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        static_cast<DWORD>(sizeof(SharedPointsHeader)),
        kPointsMappingName);
    if (!mapping_) {
        throw std::runtime_error("CreateFileMappingW VisionPoints failed");
    }
    const DWORD already = GetLastError();

    header_ = static_cast<SharedPointsHeader*>(MapViewOfFile(
        mapping_,
        FILE_MAP_ALL_ACCESS,
        0,
        0,
        sizeof(SharedPointsHeader)));
    if (!header_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
        throw std::runtime_error(
            "MapViewOfFile VisionPoints failed (stale smaller mapping? stop other clients)");
    }

    if (already == ERROR_ALREADY_EXISTS) {
        if (header_->magic != kSharedPointsMagic || header_->version != kSharedPointsVersion ||
            header_->maxPoints != kMaxTrackedPoints) {
            UnmapViewOfFile(header_);
            header_ = nullptr;
            CloseHandle(mapping_);
            mapping_ = nullptr;
            throw std::runtime_error(
                "VisionPoints mapping schema mismatch; stop observer/vision-client and retry");
        }
        header_->matrixWidth = settings.matrixWidth;
        header_->matrixHeight = settings.matrixHeight;
        return;
    }

    std::memset(header_, 0, sizeof(SharedPointsHeader));
    header_->magic = kSharedPointsMagic;
    header_->version = kSharedPointsVersion;
    header_->maxPoints = kMaxTrackedPoints;
    header_->matrixWidth = settings.matrixWidth;
    header_->matrixHeight = settings.matrixHeight;
}

bool SharedPointsWriter::publish(
    uint64_t sequence,
    uint64_t timestampUs,
    const TrackedPoint* points,
    uint32_t count) {
    if (failed_ || !header_) {
        return false;
    }
    if (sequence == 0 || sequence <= publishedSequence_) {
        return false;
    }
    if (count > kMaxTrackedPoints) {
        count = kMaxTrackedPoints;
    }
    if (count > 0 && points == nullptr) {
        fail("tracked points pointer is null");
        return false;
    }

    PointSlot& slot = header_->slots[nextSlot_];
    const uint64_t odd = seqlockBegin(slot.seqlock);
    slot.sequence = sequence;
    slot.captureTimestampUs = timestampUs;
    slot.count = count;
    if (count > 0) {
        std::memcpy(slot.points, points, sizeof(TrackedPoint) * count);
    }
    seqlockPublish(slot.seqlock, odd);

    storeU32(header_->latestSlot, nextSlot_);
    storeU64(header_->latestSequence, sequence);
    incrementU64(header_->publishedTotal);
    publishedSequence_ = sequence;
    nextSlot_ = (nextSlot_ + 1u) % kPointSlotCount;
    return true;
}

void SharedPointsWriter::shutdown() {
    if (header_) {
        UnmapViewOfFile(header_);
        header_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
}
