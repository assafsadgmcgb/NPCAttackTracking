#pragma once

#include "TrackingMath.h"

#include <array>
#include <filesystem>
#include <string>

namespace TrackingConfig
{
    constexpr int defaultOverlayKey = 66;
    constexpr wchar_t section[] = L"Tracking";

    struct Values
    {
        bool enabled = true;
        int speed = 180;
        int angle = 180;
        std::optional<float> right;
        std::optional<float> left;
        int mode = 0;
        float openingSeconds = 0.20F;
        int turnEnd = 0;
        float turnSeconds = 0.25F;
        int distance = 500;
        int height = 100;
        int overlayKey = defaultOverlayKey;

        Tracking::Settings Resolve() const
        {
            Tracking::Settings settings;
            settings.enabled = enabled;
            settings.turn.speed = static_cast<float>(speed) * Tracking::radiansPerDegree;
            settings.turn.end = turnEnd == 0 ? Tracking::TurnEnd::Finish : Tracking::TurnEnd::Duration;
            settings.turn.seconds = turnSeconds;
            settings.sector = Tracking::SymmetricSector(static_cast<float>(angle));
            if (right) {
                settings.sector.right = (*right / 180.0F) * Tracking::pi;
            }
            if (left) {
                settings.sector.left = (*left / 180.0F) * Tracking::pi;
            }
            settings.mode = mode == 0 ? Tracking::Mode::Opening : Tracking::Mode::Full;
            settings.openingDetectionSeconds = openingSeconds;
            settings.range = static_cast<float>(distance);
            settings.height = static_cast<float>(height);
            return settings;
        }

        bool operator==(const Values&) const = default;
    };

    inline Values Read(const std::filesystem::path& file)
    {
        Values values;
        if (file.empty()) {
            return values;
        }
        const auto read = [&file](const wchar_t* key, int fallback, int minimum, int maximum,
            const wchar_t* category = section) {
            const UINT value = GetPrivateProfileIntW(category, key, fallback, file.c_str());
            return value >= static_cast<UINT>(minimum) && value <= static_cast<UINT>(maximum) ?
                static_cast<int>(value) : fallback;
        };
        const auto number = [&file](const wchar_t* key, float minimum, float maximum) -> std::optional<float> {
            std::array<wchar_t, 32> text{};
            const auto length = GetPrivateProfileStringW(section, key, L"", text.data(),
                static_cast<DWORD>(text.size()), file.c_str());
            if (length == 0 || length == text.size() - 1) {
                return std::nullopt;
            }
            wchar_t* end = nullptr;
            const float parsed = std::wcstof(text.data(), &end);
            if (end != text.data() + length || !std::isfinite(parsed) || parsed < minimum || parsed > maximum) {
                return std::nullopt;
            }
            return parsed;
        };
        const auto matches = [&file](const wchar_t* key, std::wstring_view expected) {
            std::array<wchar_t, 32> text{};
            GetPrivateProfileStringW(section, key, L"", text.data(), static_cast<DWORD>(text.size()), file.c_str());
            return std::wstring_view(text.data()) == expected;
        };
        values.enabled = read(L"Enabled", 1, 0, 1) != 0;
        values.speed = read(L"DegreesPerSecond", values.speed, 0, 720);
        values.angle = read(L"TrackingAngleDegrees", values.angle, 0, 360);
        values.right = number(L"TrackingRightDegrees", 0.0F, 180.0F);
        values.left = number(L"TrackingLeftDegrees", -180.0F, 0.0F);
        values.mode = matches(L"TrackingMode", L"full") ? 1 : 0;
        values.openingSeconds = number(L"OpeningDetectionSeconds", 0.0F, 10.0F).value_or(values.openingSeconds);
        values.turnEnd = matches(L"TrackingTurnEnd", L"duration") ? 1 : 0;
        values.turnSeconds = number(L"TrackingTurnSeconds", 0.0F,
            (std::numeric_limits<float>::max)()).value_or(values.turnSeconds);
        values.distance = read(L"MaxDistance", values.distance, 1, Tracking::maxDistance);
        values.height = read(L"MaxHeightDifference", values.height, 1, 1024);
        values.overlayKey = read(L"OverlayHotkey", values.overlayKey, 0, 255, L"Debug");
        return values;
    }

    inline bool Save(const std::filesystem::path& file, const Values& value, const Values& saved)
    {
        if (file.empty()) {
            return false;
        }
        const auto write = [&file](const wchar_t* key, const wchar_t* text, const wchar_t* category = section) {
            return WritePrivateProfileStringW(category, key, text, file.c_str()) != FALSE;
        };
        const auto format = [](auto number) {
            std::array<char, 32> text{};
            const auto result = std::to_chars(text.data(), text.data() + text.size(), number);
            return std::wstring(text.data(), result.ptr);
        };
        const auto number = [&write, &format](const wchar_t* key, auto next, auto previous,
            const wchar_t* category = section) {
            return next == previous || write(key, format(next).c_str(), category);
        };
        const auto side = [&write, &format](const wchar_t* key, std::optional<float> next, std::optional<float> previous) {
            return next == previous || write(key, next ? format(*next).c_str() : nullptr);
        };
        return number(L"Enabled", static_cast<int>(value.enabled), static_cast<int>(saved.enabled)) &&
            number(L"DegreesPerSecond", value.speed, saved.speed) &&
            number(L"TrackingAngleDegrees", value.angle, saved.angle) &&
            side(L"TrackingRightDegrees", value.right, saved.right) &&
            side(L"TrackingLeftDegrees", value.left, saved.left) &&
            (value.mode == saved.mode || write(L"TrackingMode", value.mode == 0 ? L"opening" : L"full")) &&
            number(L"OpeningDetectionSeconds", value.openingSeconds, saved.openingSeconds) &&
            (value.turnEnd == saved.turnEnd || write(L"TrackingTurnEnd", value.turnEnd == 0 ? L"finish" : L"duration")) &&
            number(L"TrackingTurnSeconds", value.turnSeconds, saved.turnSeconds) &&
            number(L"MaxDistance", value.distance, saved.distance) &&
            number(L"MaxHeightDifference", value.height, saved.height) &&
            number(L"OverlayHotkey", value.overlayKey, saved.overlayKey, L"Debug");
    }
}
