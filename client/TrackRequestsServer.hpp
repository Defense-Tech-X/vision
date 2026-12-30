#pragma once

#include "common/TrackRequests.hpp"

#include <cstdint>

#include <windows.h>

// The client's side of TrackRequestsMapping. Without the mapping nothing is ever asked.
class TrackRequestsServer {
public:
    ~TrackRequestsServer() { close(); }

    void open();
    void close();

    bool resetAsked() const { return header_ != nullptr && pending(header_->reset); }
    bool anchorAsked() const { return header_ != nullptr && pending(header_->anchor); }
    void resetDone() { done(header_->reset); }
    void anchorDone() { done(header_->anchor); }

private:
    static bool pending(TrackRequest& request);
    static void done(TrackRequest& request);

    HANDLE mapping_ = nullptr;
    TrackRequestsMapping* header_ = nullptr;
};
