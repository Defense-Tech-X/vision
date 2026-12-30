#include "TrackRequestsServer.hpp"

#include "common/IpcAtomics.hpp"

#include <cstdio>

void TrackRequestsServer::open() {
    SetLastError(0);
    mapping_ = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, static_cast<DWORD>(sizeof(TrackRequestsMapping)), kTrackRequestsMappingName);
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    header_ = mapping_ == nullptr
        ? nullptr
        : static_cast<TrackRequestsMapping*>(MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(TrackRequestsMapping)));
    if (header_ == nullptr) {
        std::fprintf(stderr, "TrackRequestsServer: the mapping is not available\n");
        close();
        return;
    }
    if (!existed) {
        *header_ = TrackRequestsMapping{};
        header_->magic = kTrackRequestsMagic;
        header_->version = kTrackRequestsVersion;
    } else if (header_->magic != kTrackRequestsMagic || header_->version != kTrackRequestsVersion) {
        std::fprintf(stderr, "TrackRequestsServer: schema mismatch\n");
        close();
    }
}

void TrackRequestsServer::close() {
    if (header_ != nullptr) {
        UnmapViewOfFile(header_);
        header_ = nullptr;
    }
    if (mapping_ != nullptr) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
}

// A request that comes while the work is being done is served by it: both ask for the present picture.
bool TrackRequestsServer::pending(TrackRequest& request) {
    return loadU64(request.asked) != loadU64(request.applied);
}

void TrackRequestsServer::done(TrackRequest& request) {
    storeU64(request.applied, loadU64(request.asked));
}
