#include "FeatureTrackingService.hpp"
#include "ReferenceTracker.hpp"
#include "SharedFrameReader.hpp"
#include "SharedPointsWriter.hpp"

#include "common/VisionSettings.hpp"

#include <atomic>
#include <cstdio>
#include <exception>
#include <thread>

#include <timeapi.h>
#include <windows.h>

namespace {

std::atomic<bool> gStop{ false };

struct JoinOnExit {
    std::thread& thread;
    std::atomic<bool>& run;
    ~JoinOnExit() {
        run.store(false);
        if (thread.joinable()) {
            thread.join();
        }
    }
};

BOOL WINAPI onConsoleCtrl(DWORD) {
    gStop.store(true);
    return TRUE;
}

} // namespace

struct OneMillisecondTimer {
    OneMillisecondTimer() { timeBeginPeriod(1); }
    ~OneMillisecondTimer() { timeEndPeriod(1); }
};

int main() {
    [[maybe_unused]] const OneMillisecondTimer timerResolution;
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);

    VisionSettings settings;
    try {
        settings = VisionSettings::load();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        return 1;
    }

    SharedFrameReader reader;
    SharedPointsWriter points;
    FeatureTrackingService tracker(reader, points, settings);
    ReferenceTracker reference(settings);
    int exitCode = 0;

    try {
        reader.setup(settings.matrixWidth, settings.matrixHeight);
        points.setup(settings);
        tracker.setup();
        reference.setup();

        LARGE_INTEGER freq{};
        LARGE_INTEGER lastStats{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&lastStats);

        std::atomic<bool> run{ true };
        {
            std::thread referenceThread([&] {
                while (run.load() && !gStop.load() && !reference.failed()) {
                    if (!reference.loop()) {
                        Sleep(1);
                    }
                }
                run.store(false);
            });
            const JoinOnExit joinReference{ referenceThread, run };

            while (run.load() && !gStop.load() && !reader.failed() && !points.failed()) {
                const bool tracked = tracker.loop();

                LARGE_INTEGER now{};
                QueryPerformanceCounter(&now);
                const double elapsed =
                    static_cast<double>(now.QuadPart - lastStats.QuadPart) / static_cast<double>(freq.QuadPart);
                if (elapsed >= 1.0) {
                    const uint64_t processed = tracker.intervalProcessed();
                    const double processedFps = static_cast<double>(processed) / elapsed;
                    const double processingMs = processed == 0
                        ? 0.0
                        : tracker.intervalProcessingMs() / static_cast<double>(processed);
                    std::printf(
                        "processed_fps=%.1f | detected=%llu | tracked=%llu | points=%u | processing_ms=%.1f | seq=%llu\n",
                        processedFps,
                        static_cast<unsigned long long>(tracker.intervalDetected()),
                        static_cast<unsigned long long>(tracker.intervalTracked()),
                        tracker.lastPointCount(),
                        processingMs,
                        static_cast<unsigned long long>(tracker.lastSequence()));
                    std::fflush(stdout);
                    tracker.resetIntervalCounters();
                    lastStats = now;
                }

                if (!tracked) {
                    Sleep(1);
                }
            }
        }

        if (reader.failed() || points.failed() || reference.failed()) {
            exitCode = 1;
        }
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        exitCode = 1;
    }

    reference.shutdown();
    tracker.shutdown();
    points.shutdown();
    reader.shutdown();
    return exitCode;
}
