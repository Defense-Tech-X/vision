#include "client/SharedFrameReader.hpp"
#include "common/VisionSettings.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>

#include <windows.h>

namespace {

inline constexpr uint64_t kFrameEveryUs = 250000;

void film(const char* path, double seconds) {
    const VisionSettings settings = VisionSettings::load();
    SharedFrameReader reader;
    reader.setup(settings.matrixWidth, settings.matrixHeight);
    std::ofstream out(path, std::ios::binary);
    Gray8Frame frame;
    uint64_t lastUs = 0;
    int frames = 0;
    const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(seconds * 1000.0);
    while (GetTickCount64() < until && !reader.failed()) {
        if (reader.tryCopyNew(frame) && frame.captureTimestampUs - lastUs >= kFrameEveryUs) {
            lastUs = frame.captureTimestampUs;
            out.write(reinterpret_cast<const char*>(&frame.captureTimestampUs), sizeof(frame.captureTimestampUs));
            out.write(reinterpret_cast<const char*>(frame.pixels.data()), static_cast<std::streamsize>(frame.pixels.size()));
            ++frames;
        }
        Sleep(5);
    }
    reader.shutdown();
    std::printf("%d frames of %ux%u in %s\n", frames, settings.matrixWidth, settings.matrixHeight, path);
}

} // namespace

// Films what vision sees, 4 frames a second: the capture time in us as uint64, then the Gray8 matrix.
// analysis/film_check.py compares the flight's own estimate with it.
int main(int argc, char** argv) {
    if (argc != 3) {
        std::printf("Usage: vision-film <file> <seconds>\n");
        return 1;
    }
    try {
        film(argv[1], std::atof(argv[2]));
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        return 1;
    }
}
