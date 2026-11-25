#include "DxgiCaptureService.hpp"
#include "SharedFrameWriter.hpp"

#include "common/VisionSettings.hpp"

#include <atomic>
#include <cstdio>
#include <exception>

#include <objbase.h>
#include <timeapi.h>
#include <windows.h>

namespace {

std::atomic<bool> gStop{ false };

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

    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(co)) {
        std::fprintf(stderr, "CoInitializeEx failed (hr=0x%08lX)\n", static_cast<unsigned long>(co));
        return 1;
    }

    VisionSettings settings;
    try {
        settings = VisionSettings::load();
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        CoUninitialize();
        return 1;
    }

    SharedFrameWriter writer;
    DxgiCaptureService capture(
        settings.adapter,
        settings.output,
        settings.roiX,
        settings.roiY,
        settings.roiWidth,
        settings.roiHeight,
        settings.matrixWidth,
        settings.matrixHeight);
    int exitCode = 0;

    try {
        writer.setup(settings.matrixWidth, settings.matrixHeight);
        capture.setup();

        LARGE_INTEGER freq{};
        LARGE_INTEGER lastStats{};
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&lastStats);
        uint64_t lastConsumed = 0;

        while (!gStop.load() && !capture.failed() && !writer.failed()) {
            const bool acquired = capture.loop();

            Gray8Frame frame;
            if (capture.consumeFrame(frame)) {
                writer.tryPublish(frame);
            }

            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const double elapsed =
                static_cast<double>(now.QuadPart - lastStats.QuadPart) / static_cast<double>(freq.QuadPart);
            if (elapsed >= 1.0) {
                const uint64_t consumed = writer.snapshotConsumedTotal();
                const double captureFps = static_cast<double>(capture.intervalCaptured()) / elapsed;
                const double publishFps = static_cast<double>(writer.intervalPublished()) / elapsed;
                const double consumedFps = static_cast<double>(consumed - lastConsumed) / elapsed;
                std::printf(
                    "capture_fps=%.1f | publish_fps=%.1f | consumed_fps=%.1f\n",
                    captureFps,
                    publishFps,
                    consumedFps);
                std::printf(
                    "captured_total=%llu | published_total=%llu | consumed_total=%llu\n",
                    static_cast<unsigned long long>(capture.capturedTotal()),
                    static_cast<unsigned long long>(writer.publishedTotal()),
                    static_cast<unsigned long long>(consumed));
                std::printf(
                    "roi %ux%u -> %ux%u Gray8 | staging_busy=%llu\n",
                    capture.captureWidth(),
                    capture.captureHeight(),
                    capture.matrixWidth(),
                    capture.matrixHeight(),
                    static_cast<unsigned long long>(capture.stagingBusyTotal()));
                std::fflush(stdout);

                lastConsumed = consumed;
                capture.resetIntervalCounters();
                writer.resetIntervalCounters();
                lastStats = now;
            }

            if (!acquired) {
                Sleep(1);
            }
        }

        if (capture.failed() || writer.failed()) {
            exitCode = 1;
        }
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        exitCode = 1;
    }

    capture.shutdown();
    writer.shutdown();
    CoUninitialize();
    return exitCode;
}
