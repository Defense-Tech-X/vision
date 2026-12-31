#include "VisionSettings.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include <windows.h>

namespace {

std::wstring moduleDirectory() {
    wchar_t modulePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, modulePath, MAX_PATH) == 0) {
        throw std::runtime_error("GetModuleFileNameW failed");
    }
    std::wstring path(modulePath);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        throw std::runtime_error("cannot resolve vision-settings path");
    }
    return path.substr(0, slash);
}

std::wstring trim(std::wstring text) {
    const auto begin = text.find_first_not_of(L" \t\r\n");
    if (begin == std::wstring::npos) {
        return {};
    }
    const auto end = text.find_last_not_of(L" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

bool tryOpen(const std::wstring& path, std::wifstream& in) {
    in.open(path);
    return in.is_open();
}

uint32_t parseUint(const std::wstring& value, const char* key) {
    try {
        const unsigned long parsed = std::stoul(value);
        return static_cast<uint32_t>(parsed);
    } catch (const std::exception&) {
        throw std::runtime_error(std::string("invalid ") + key + " in vision-settings");
    }
}

double parsePositive(const std::wstring& value, const char* key) {
    double parsed = 0.0;
    std::wistringstream in(value);
    if (!(in >> parsed) || !(parsed > 0.0)) {
        throw std::runtime_error(std::string("invalid ") + key + " in vision-settings");
    }
    return parsed;
}

MatrixRect parseRect(const std::wstring& value) {
    MatrixRect rect;
    wchar_t commas[3]{};
    std::wistringstream in(value);
    in >> rect.x >> commas[0] >> rect.y >> commas[1] >> rect.width >> commas[2] >> rect.height;
    if (!in || commas[0] != L',' || commas[1] != L',' || commas[2] != L',') {
        throw std::runtime_error("hud_rect in vision-settings must be x,y,width,height");
    }
    return rect;
}

} // namespace

VisionSettings VisionSettings::load() {
    const std::wstring candidates[] = {
        moduleDirectory() + L"\\vision-settings",
        L"vision-settings",
    };

    std::wifstream in;
    std::wstring usedPath;
    for (const auto& path : candidates) {
        in.clear();
        if (tryOpen(path, in)) {
            usedPath = path;
            break;
        }
    }
    if (!in.is_open()) {
        throw std::runtime_error(
            "vision-settings not found next to the executable or in the current directory");
    }

    VisionSettings settings;
    bool sawRoiX = false;
    bool sawRoiY = false;
    bool sawRoiWidth = false;
    bool sawRoiHeight = false;
    bool sawMatrixWidth = false;
    bool sawMatrixHeight = false;
    std::wstring line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line.front() == L'#') {
            continue;
        }
        const auto eq = line.find(L'=');
        if (eq == std::wstring::npos) {
            throw std::runtime_error("vision-settings line must be key=value");
        }
        const std::wstring key = trim(line.substr(0, eq));
        const std::wstring value = trim(line.substr(eq + 1));
        if (key == L"adapter") {
            settings.adapter = parseUint(value, "adapter");
        } else if (key == L"output") {
            settings.output = parseUint(value, "output");
        } else if (key == L"roi_x") {
            settings.roiX = parseUint(value, "roi_x");
            sawRoiX = true;
        } else if (key == L"roi_y") {
            settings.roiY = parseUint(value, "roi_y");
            sawRoiY = true;
        } else if (key == L"roi_width") {
            settings.roiWidth = parseUint(value, "roi_width");
            sawRoiWidth = true;
        } else if (key == L"roi_height") {
            settings.roiHeight = parseUint(value, "roi_height");
            sawRoiHeight = true;
        } else if (key == L"matrix_width") {
            settings.matrixWidth = parseUint(value, "matrix_width");
            sawMatrixWidth = true;
        } else if (key == L"matrix_height") {
            settings.matrixHeight = parseUint(value, "matrix_height");
            sawMatrixHeight = true;
        } else if (key == L"focal_px") {
            settings.focalPx = parsePositive(value, "focal_px");
        } else if (key == L"hud_rect") {
            settings.hudRects.push_back(parseRect(value));
        } else {
            throw std::runtime_error("unknown key in vision-settings");
        }
    }

    if (!sawRoiX || !sawRoiY || !sawRoiWidth || !sawRoiHeight) {
        throw std::runtime_error("vision-settings requires roi_x, roi_y, roi_width and roi_height");
    }
    if (settings.roiWidth == 0 || settings.roiHeight == 0) {
        throw std::runtime_error("roi_width and roi_height must be greater than zero");
    }
    if (!sawMatrixWidth || !sawMatrixHeight) {
        throw std::runtime_error("vision-settings requires matrix_width and matrix_height");
    }
    if (!(settings.focalPx > 0.0)) {
        throw std::runtime_error("vision-settings requires focal_px");
    }
    if (settings.matrixWidth == 0 || settings.matrixHeight == 0) {
        throw std::runtime_error("matrix_width and matrix_height must be greater than zero");
    }

    std::printf(
        "settings %ls adapter=%u output=%u roi=%u,%u %ux%u matrix=%ux%u hud=%zu\n",
        usedPath.c_str(),
        settings.adapter,
        settings.output,
        settings.roiX,
        settings.roiY,
        settings.roiWidth,
        settings.roiHeight,
        settings.matrixWidth,
        settings.matrixHeight,
        settings.hudRects.size());
    return settings;
}
