#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

struct SliderNumber {
    size_t start = std::string::npos;
    size_t length = 0;
    double value = 0;
    char decimal = '.';

    bool found() const { return start != std::string::npos; }
};

// Finds the first number in a readout such as "-6 dB", "−2,5" or "26 %".
inline SliderNumber findSliderNumber(const std::string& text) {
    SliderNumber number;
    size_t digit = 0;
    const auto isDigit = [&](size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
    while (digit < text.size() && !isDigit(digit)) ++digit;
    if (digit == text.size()) return number;

    size_t start = digit;
    if (start > 0 && (text[start - 1] == '.' || text[start - 1] == ',')) --start;
    const size_t mantissa = start;
    bool negative = false;
    if (start >= 1 && text[start - 1] == '-') {
        // The hyphen in "EQ-6" joins a name and is not a sign.
        negative = start == 1 || !std::isalnum(static_cast<unsigned char>(text[start - 2]));
        if (negative) --start;
    } else if (start >= 3 && text.compare(start - 3, 3, "\xE2\x88\x92") == 0) { // Unicode minus
        negative = true;
        start -= 3;
    }

    std::string digits;
    size_t end = mantissa;
    bool hasDecimal = false;
    for (; end < text.size(); ++end) {
        if (isDigit(end)) {
            digits += text[end];
        } else if (!hasDecimal && (text[end] == '.' || text[end] == ',') && isDigit(end + 1)) {
            hasDecimal = true;
            number.decimal = text[end];
            digits += '.';
        } else {
            break;
        }
    }
    number.start = start;
    number.length = end - start;
    number.value = std::strtod(digits.c_str(), nullptr) * (negative ? -1 : 1);
    return number;
}

inline bool startsWithSliderNumber(const std::string& text) {
    return findSliderNumber(text).start == 0;
}

inline float sliderLevelForValue(double value, double min, double max) {
    if (!(max > min)) return static_cast<float>(std::clamp(value > 1 ? value / 100 : value, 0.0, 1.0));
    return static_cast<float>(std::clamp((value - min) / (max - min), 0.0, 1.0));
}

// Macro Deck sends "level" as a 0..1 fraction. Other properties can use the configured range.
inline float sliderLevelForProperty(const std::string& property, double value, double min, double max) {
    if (property == "level" && value <= 1) return static_cast<float>(std::clamp(value, 0.0, 1.0));
    if (property == "percent") return static_cast<float>(std::clamp(value > 1 ? value / 100 : value, 0.0, 1.0));
    if (min >= 0 && value >= 0 && value <= 1) return static_cast<float>(value);
    return sliderLevelForValue(value, min, max);
}

inline bool sliderShowsPercent(double min, double max) {
    return min == 0 && (max == 1 || max == 100);
}

inline int sliderPercent(float level) {
    return static_cast<int>(std::lround(std::clamp(level, 0.0f, 1.0f) * 100));
}

// Formats a position in the slider's own units and keeps the unit text from the last readout.
inline std::string sliderTextForLevel(float level, double min, double max, double step, const std::string& previous) {
    if (sliderShowsPercent(min, max) || !(max > min)) return std::to_string(sliderPercent(level)) + " %";
    double value = min + std::clamp(level, 0.0f, 1.0f) * (max - min);
    if (step > 0) value = std::clamp(min + std::round((value - min) / step) * step, min, max);
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    std::string text = buffer;
    text.erase(text.find_last_not_of('0') + 1);
    if (text.back() == '.') text.pop_back();
    if (text == "-0") text = "0";

    const auto number = findSliderNumber(previous);
    if (!number.found()) return text;
    if (const auto point = text.find('.'); point != std::string::npos) text[point] = number.decimal;
    return previous.substr(0, number.start) + text + previous.substr(number.start + number.length);
}

// Moves by about 5% of the range and lands on the slider's own steps.
inline float nudgeSliderLevel(float level, int direction, double levelStep) {
    const double step = levelStep > 0 && levelStep < 1 ? levelStep : 0.05;
    const double jump = std::max(1.0, std::round(0.05 / step));
    return static_cast<float>(std::clamp((std::round(level / step) + direction * jump) * step, 0.0, 1.0));
}
