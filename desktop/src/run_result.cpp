// Run formatting helpers.
#include "run_result.h"

#include <cctype>
#include <cmath>
#include <cstdio>

std::string FormatLapTime(float seconds) {
    const int minutes = static_cast<int>(seconds / 60.0F);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d:%06.3f", minutes, seconds - minutes * 60.0F);
    return buffer;
}

std::string FormatDelta(float seconds) {
    char buffer[32];
    const float rounded = std::round(seconds * 100.0F) / 100.0F;
    if (std::fabs(rounded) < 0.005F) {
        std::snprintf(buffer, sizeof(buffer), "\xC2\xB1" "0.00 s");
    } else if (rounded > 0.0F) {
        std::snprintf(buffer, sizeof(buffer), "+%.2f s", rounded);
    } else {
        std::snprintf(buffer, sizeof(buffer), "\xE2\x88\x92%.2f s", -rounded);
    }
    return buffer;
}


std::string FileSlug(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        } else if (!out.empty() && out.back() != '_') {
            out += '_';
        }
    }
    while (!out.empty() && out.back() == '_') {
        out.pop_back();
    }
    return out.empty() ? "export" : out;
}
