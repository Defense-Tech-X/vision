#include "SharedFrameWriter.hpp"

#include "common/IpcAtomics.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

void SharedFrameWriter::fail(const char* message) {
    failed_ = true;
    std::fprintf(stderr, "SharedFrameWriter: %s\n", message);
}

void SharedFrameWriter::setup(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) {
        throw std::runtime_error("recognition matrix size is zero");
    }
    const uint64_t payload64 = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (payload64 > 0xffffffffull) {
        throw std::runtime_error("recognition matrix is too large");
    }
    payloadBytes_ = static_cast<uint32_t>(payload64);
    const size_t bytes = frameMappingBytes(payloadBytes_);

    SetLastError(0);
    mapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        static_cast<DWORD>(bytes >> 32),
        static_cast<DWORD>(bytes & 0xffffffffu),
        kFrameMappingName);
    if (!mapping_) {
        throw std::runtime_error("CreateFileMappingW Local\\VisionFrame failed");
    }
    const bool alreadyExisted = GetLastError() == ERROR_ALREADY_EXISTS;

    header_ = static_cast<SharedFrameHeader*>(MapViewOfFile(
        mapping_,
        FILE_MAP_ALL_ACCESS,
        0,
        0,
        bytes));
    if (!header_) {
        if (alreadyExisted) {
            throw std::runtime_error(
                "Local\\VisionFrame already exists with a different size. Close the previous vision-host.");
        }
        throw std::runtime_error("MapViewOfFile Local\\VisionFrame failed");
    }

    std::memset(header_, 0, bytes);
    header_->magic = kSharedFrameMagic;
    header_->version = kSharedFrameVersion;
    header_->width = width;
    header_->height = height;
    header_->stride = width;
    header_->payloadBytes = payloadBytes_;
}

void SharedFrameWriter::loop() {}

bool SharedFrameWriter::tryPublish(const Gray8Frame& frame) {
    if (failed_ || !header_) {
        return false;
    }
    if (frame.sequence == 0 || frame.sequence <= publishedSequence_) {
        return false;
    }
    if (frame.pixels.size() != payloadBytes_) {
        fail("frame payload size does not match vision-settings");
        return false;
    }
    if (nextSlot_ >= kFrameSlotCount) {
        fail("frame slot index is out of range");
        return false;
    }

    FrameSlotHeader* slot = frameSlotAt(header_, nextSlot_);
    const uint64_t odd = seqlockBegin(slot->seqlock);
    slot->sequence = frame.sequence;
    slot->captureTimestampUs = frame.captureTimestampUs;
    std::memcpy(frameSlotPixels(slot), frame.pixels.data(), payloadBytes_);
    seqlockPublish(slot->seqlock, odd);

    storeU32(header_->latestSlot, nextSlot_);
    storeU64(header_->latestSequence, frame.sequence);
    publishedTotal_ = incrementU64(header_->publishedTotal);
    ++intervalPublished_;
    publishedSequence_ = frame.sequence;
    nextSlot_ = (nextSlot_ + 1u) % kFrameSlotCount;
    return true;
}

uint64_t SharedFrameWriter::snapshotConsumedTotal() {
    if (failed_ || !header_) {
        return lastConsumedTotal_;
    }
    lastConsumedTotal_ = loadU64(header_->consumedTotal);
    return lastConsumedTotal_;
}

void SharedFrameWriter::shutdown() {
    if (header_) {
        UnmapViewOfFile(header_);
        header_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
}
