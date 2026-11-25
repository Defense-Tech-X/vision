#include "SharedFrameReader.hpp"

#include "common/IpcAtomics.hpp"

#include <cstdio>
#include <cstring>
#include <stdexcept>

void SharedFrameReader::fail(const char* message) {
    failed_ = true;
    std::fprintf(stderr, "SharedFrameReader: %s\n", message);
}

void SharedFrameReader::setup(uint32_t width, uint32_t height) {
    if (width == 0 || height == 0) {
        throw std::runtime_error("recognition matrix size is zero");
    }
    const uint64_t payload64 = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);
    if (payload64 > 0xffffffffull) {
        throw std::runtime_error("recognition matrix is too large");
    }
    payloadBytes_ = static_cast<uint32_t>(payload64);
    const size_t bytes = frameMappingBytes(payloadBytes_);

    mapping_ = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kFrameMappingName);
    if (!mapping_) {
        throw std::runtime_error(
            "Shared memory Local\\VisionFrame is not available. Start vision-host.exe first.");
    }

    header_ = static_cast<SharedFrameHeader*>(MapViewOfFile(
        mapping_,
        FILE_MAP_READ | FILE_MAP_WRITE,
        0,
        0,
        bytes));
    if (!header_) {
        throw std::runtime_error(
            "MapViewOfFile Local\\VisionFrame failed. The host matrix size may differ from vision-settings.");
    }
    if (header_->magic != kSharedFrameMagic || header_->version != kSharedFrameVersion) {
        throw std::runtime_error("shared frame magic/version mismatch");
    }
    if (header_->width != width || header_->height != height ||
        header_->stride != width || header_->payloadBytes != payloadBytes_) {
        throw std::runtime_error("shared frame layout does not match vision-settings");
    }
}

void SharedFrameReader::loop() {}

bool SharedFrameReader::tryCopyNew(Gray8Frame& out) {
    if (failed_ || !header_) {
        return false;
    }

    for (int attempt = 0; attempt < 8; ++attempt) {
        const uint64_t seqA = loadU64(header_->latestSequence);
        if (seqA == 0 || seqA == lastSequence_) {
            return false;
        }
        const uint32_t slotIndex = loadU32(header_->latestSlot);
        const uint64_t seqB = loadU64(header_->latestSequence);
        if (seqA != seqB) {
            continue;
        }
        if (slotIndex >= kFrameSlotCount) {
            fail("latest frame slot is out of range");
            return false;
        }

        FrameSlotHeader* slot = frameSlotAt(header_, slotIndex);
        const uint64_t lock1 = loadU64(slot->seqlock);
        if ((lock1 & 1ull) != 0) {
            continue;
        }
        const uint64_t sequence = slot->sequence;
        const uint64_t timestamp = slot->captureTimestampUs;
        if (out.pixels.size() != payloadBytes_) {
            out.pixels.resize(payloadBytes_);
        }
        std::memcpy(out.pixels.data(), frameSlotPixels(slot), payloadBytes_);
        const uint64_t lock2 = loadU64(slot->seqlock);
        const uint64_t seqC = loadU64(header_->latestSequence);
        if (lock1 != lock2 || sequence != seqA || seqC != seqA) {
            continue;
        }

        out.sequence = sequence;
        out.captureTimestampUs = timestamp;
        out.width = header_->width;
        out.height = header_->height;
        lastSequence_ = sequence;
        incrementU64(header_->consumedTotal);
        return true;
    }
    return false;
}

void SharedFrameReader::shutdown() {
    if (header_) {
        UnmapViewOfFile(header_);
        header_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
}
