#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <string_view>

namespace Tracking
{
    constexpr float pi = std::numbers::pi_v<float>;
    constexpr float fullTurn = 2.0F * pi;
    constexpr float radiansPerDegree = pi / 180.0F;
    constexpr unsigned maxDistance = 2048;

    enum class Mode { Opening, Full, Timed, Point };
    enum class TurnEnd { Duration, Finish };

    inline bool PreferAttackClip(bool atEnd, float elapsed, bool annotated,
                                 bool currentAtEnd, float currentElapsed, bool currentAnnotated)
    {
        if (atEnd != currentAtEnd) {
            return !atEnd;
        }
        if (elapsed != currentElapsed) {
            return elapsed < currentElapsed;
        }
        return annotated && !currentAnnotated;
    }

    inline bool IsAttackClipEnd(bool atEnd, bool frameworkMelee, float localTime,
                                float startTime, float endTime)
    {
        // BFCO can report atEnd for one update at the start of a live clip.
        return atEnd && (!frameworkMelee || localTime > startTime + 0.001F ||
                         endTime <= startTime + 0.001F);
    }

    inline bool AttackWindowExpired(double gameTime, double lastSeen)
    {
        return gameTime - lastSeen > 30.0;
    }

    inline bool IsFadingAttackClip(float incomingAge, float previousAge, float frameDelta,
                                   bool nativeDrawStarted)
    {
        return !nativeDrawStarted && incomingAge > previousAge + frameDelta + 0.05F;
    }

    inline float GameTimeAtClipBoundary(float elapsed, float previousObservation, float localTime,
                                        float previousLocalTime, float boundary)
    {
        const float step = localTime - previousLocalTime;
        if (step <= 0.0F) {
            return elapsed;
        }
        const float fraction = (std::clamp)((boundary - previousLocalTime) / step, 0.0F, 1.0F);
        return std::lerp(previousObservation, elapsed, fraction);
    }

    inline bool ReachedGoal(float yaw, float startYaw, float goal)
    {
        return std::abs(std::remainder(yaw - startYaw - goal, fullTurn)) < 0.001F;
    }

    inline float ResolveFrameDelta(float actorDelta, float gameDelta)
    {
        if (std::isfinite(actorDelta) && actorDelta > 0.0F) {
            return actorDelta;
        }
        return std::isfinite(gameDelta) && gameDelta > 0.0F ? gameDelta : 0.0F;
    }

    inline bool StartsWithAscii(std::string_view text, std::string_view lower)
    {
        if (text.size() < lower.size()) {
            return false;
        }
        for (std::size_t i = 0; i < lower.size(); ++i) {
            const char ch = text[i];
            if ((ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch) != lower[i]) {
                return false;
            }
        }
        return true;
    }

    inline bool IsNumberedAttack(std::string_view text, std::string_view lowerPrefix, bool file)
    {
        if (!StartsWithAscii(text, lowerPrefix)) {
            return false;
        }
        text.remove_prefix(lowerPrefix.size());
        const auto suffix = text.find_first_not_of("0123456789");
        if (text.empty() || suffix == 0) {
            return false;
        }
        if (suffix == text.npos) {
            return !file;
        }
        text.remove_prefix(suffix);
        if (file) {
            return text.size() == 4 && StartsWithAscii(text, ".hkx");
        }
        return text == "h" || text == "H";
    }

    inline bool IsFrameworkMeleeClip(std::string_view node, std::string_view animation)
    {
        constexpr std::string_view nodePrefixes[]{
            "bfco_attack_clip", "bfco_attackpower_clip", "bfco_attackpowera_clip",
            "bfco_attackpowerb_clip", "bfco_attackpowerl_clip", "bfco_attackpowerr_clip",
            "bfco_npcattackpowerdiy_clip"
        };
        const auto separator = animation.find_last_of("\\/");
        if (separator != animation.npos) {
            animation.remove_prefix(separator + 1);
        }
        constexpr std::string_view filePrefixes[]{
            "bfco_attack", "bfco_powerattack", "mco_attack", "mco_powerattack"
        };
        return std::ranges::any_of(nodePrefixes, [node](auto prefix) {
            return IsNumberedAttack(node, prefix, false);
        }) || std::ranges::any_of(filePrefixes, [animation](auto prefix) {
            return IsNumberedAttack(animation, prefix, true);
        });
    }

    struct TurnPolicy
    {
        TurnEnd end = TurnEnd::Finish;
        float seconds = 0.25F;
        float speed = 180.0F * radiansPerDegree;
    };

    struct Sector
    {
        float right = pi / 2.0F;
        float left = -pi / 2.0F;
    };

    struct Settings
    {
        bool enabled = true;
        TurnPolicy turn;
        Sector sector;
        Mode mode = Mode::Opening;
        float openingDetectionSeconds = 0.2F;
        float range = 500.0F;
        float height = 100.0F;
    };

    struct Rule
    {
        std::optional<Sector> sector;
        std::optional<Mode> mode;
        float duration = 0.0F;
    };

    struct TimedSample
    {
        Sector sector;
        bool continuous;
        float endTime;
        std::optional<float> pointTime;
    };

    inline std::optional<Mode> ReadMode(std::string_view text)
    {
        if (text == "opening") {
            return Mode::Opening;
        }
        if (text == "full") {
            return Mode::Full;
        }
        if (text == "timed") {
            return Mode::Timed;
        }
        return std::nullopt;
    }

    inline std::string_view NextToken(std::string_view& text)
    {
        constexpr std::string_view whitespace = " \t\r\n";
        const auto start = text.find_first_not_of(whitespace);
        if (start == text.npos) {
            text = {};
            return {};
        }
        text.remove_prefix(start);
        const auto token = text.substr(0, text.find_first_of(whitespace));
        text.remove_prefix(token.size());
        return token;
    }

    inline std::optional<float> ReadNumber(std::string_view token)
    {
        if (token.starts_with('+')) {
            token.remove_prefix(1);
            if (token.starts_with('-')) {
                return std::nullopt;
            }
        }
        if (token.empty()) {
            return std::nullopt;
        }
        float value{};
        const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), value);
        if (error != std::errc{} || end != token.data() + token.size() || !std::isfinite(value)) {
            return std::nullopt;
        }
        return value;
    }

    inline Sector SymmetricSector(float totalDegrees)
    {
        const float halfWidth = (totalDegrees / 360.0F) * pi;
        return { halfWidth, -halfWidth };
    }

    inline bool ShouldSampleOpening(bool sampled, float elapsed, float duration)
    {
        return !sampled || elapsed < duration;
    }

    inline std::optional<Rule> ReadAnnotation(std::string_view text)
    {
        if (NextToken(text) != "NPCAttackTracking") {
            return std::nullopt;
        }
        auto token = NextToken(text);
        if (token.empty()) {
            return std::nullopt;
        }

        Rule rule;
        if (const auto right = ReadNumber(token)) {
            token = NextToken(text);
            if (token.empty()) {
                // A single angle remains readable for HKX files authored for 0.2.
                if (*right < 0.0F || *right > 360.0F) {
                    return std::nullopt;
                }
                rule.sector = SymmetricSector(*right);
                return rule;
            }
            const auto left = ReadNumber(token);
            if (!left || *right < 0.0F || *right > 180.0F || *left < -180.0F || *left > 0.0F) {
                return std::nullopt;
            }
            rule.sector = Sector{ (*right / 180.0F) * pi, (*left / 180.0F) * pi };
            token = NextToken(text);
        }
        if (!token.empty()) {
            rule.mode = ReadMode(token);
            if (!rule.mode) {
                return std::nullopt;
            }
            if (*rule.mode == Mode::Timed) {
                const auto duration = ReadNumber(NextToken(text));
                if (!duration || *duration <= 0.0F) {
                    return std::nullopt;
                }
                rule.duration = *duration;
            }
        }
        return NextToken(text).empty() ? std::optional(rule) : std::nullopt;
    }

    struct ClipRules
    {
        Rule base;
        bool hasTimed = false;
        std::optional<Rule> active;
        std::optional<Rule> crossed;
        bool hasPoints = false;
        std::optional<Sector> point;
        float sectorTime = std::numeric_limits<float>::infinity();
        float modeTime = std::numeric_limits<float>::infinity();
        float activeTime = -std::numeric_limits<float>::infinity();
        float crossedTime = -std::numeric_limits<float>::infinity();
        float pointTime = -std::numeric_limits<float>::infinity();
        std::optional<TurnEnd> turnEnd;
        float turnSeconds = 0.0F;
        std::optional<float> speed;
        std::optional<float> distance;
        float turnTime = std::numeric_limits<float>::infinity();
        float speedTime = std::numeric_limits<float>::infinity();
        float distanceTime = std::numeric_limits<float>::infinity();

        TurnPolicy ResolveTurn(TurnPolicy defaults) const
        {
            if (turnEnd) {
                defaults.end = *turnEnd;
                defaults.seconds = turnSeconds;
            }
            if (speed) {
                defaults.speed = *speed;
            }
            return defaults;
        }

        bool Add(std::string_view text, float start, float localTime,
                 std::optional<float> previousLocalTime = std::nullopt)
        {
            if (!std::isfinite(start) || start < 0.0F) {
                return false;
            }
            auto args = text;
            const auto keyword = NextToken(args);
            if (keyword == "NPCAttackTrackingTurn" || keyword == "NPCAttackTrackingSpeed" ||
                keyword == "NPCAttackTrackingDistance") {
                const auto value = NextToken(args);
                if (value.empty() || !NextToken(args).empty()) {
                    return false;
                }
                const auto number = ReadNumber(value);
                if (keyword == "NPCAttackTrackingSpeed") {
                    if (!number || *number < 0.0F || *number > 360.0F) {
                        return false;
                    }
                    const bool selectedReached = speedTime <= localTime;
                    // Use the earliest speed until the first annotation is reached.
                    const bool preferSpeed = start <= localTime ?
                        !selectedReached || start > speedTime : !selectedReached && start < speedTime;
                    if (preferSpeed) {
                        speed = *number * radiansPerDegree;
                        speedTime = start;
                    }
                } else if (keyword == "NPCAttackTrackingDistance") {
                    if (!number || *number < 1.0F || *number > maxDistance) {
                        return false;
                    }
                    if (start < distanceTime) {
                        distance = *number;
                        distanceTime = start;
                    }
                } else {
                    if (value != "finish" && (!number || *number < 0.0F)) {
                        return false;
                    }
                    if (start < turnTime) {
                        turnEnd = value == "finish" ? TurnEnd::Finish : TurnEnd::Duration;
                        turnSeconds = number.value_or(0.0F);
                        turnTime = start;
                    }
                }
                return true;
            }
            const auto rule = ReadAnnotation(text);
            if (!rule) {
                return false;
            }
            if (!rule->mode && rule->sector) {
                hasPoints = true;
                if (localTime >= start && start >= pointTime) {
                    point = rule->sector;
                    pointTime = start;
                }
                return true;
            }
            if (rule->mode == Mode::Timed) {
                hasTimed = true;
                const float end = start + rule->duration;
                if (localTime >= start && localTime < end && start >= activeTime) {
                    active = rule;
                    activeTime = start;
                } else if (previousLocalTime && *previousLocalTime < start && localTime >= end &&
                           start >= crossedTime) {
                    crossed = rule;
                    crossedTime = start;
                }
                return true;
            }
            if (rule->sector && start < sectorTime) {
                base.sector = rule->sector;
                sectorTime = start;
            }
            if (rule->mode && start < modeTime) {
                base.mode = rule->mode;
                modeTime = start;
            }
            return true;
        }

        bool HasNewPoint(float lastPointTime) const
        {
            return point.has_value() && pointTime > lastPointTime;
        }

        std::optional<TimedSample> ResolveTimed(float lastPointTime, Sector fallback) const
        {
            const bool newPoint = HasNewPoint(lastPointTime);
            if (active) {
                return TimedSample{ newPoint ? *point : active->sector.value_or(fallback), true,
                    activeTime + active->duration, newPoint ? std::optional(pointTime) : std::nullopt };
            }
            if (newPoint) {
                return TimedSample{ *point, false, pointTime, pointTime };
            }
            if (crossed) {
                return TimedSample{ crossed->sector.value_or(fallback), false,
                    crossedTime + crossed->duration, std::nullopt };
            }
            return std::nullopt;
        }
    };

    struct TurnPlan
    {
        std::optional<float> goal;
        Sector sector;
        bool detecting = false;
        float endOfDetection = 0.0F;
        float durationSpent = 0.0F;

        void Advance(bool sample, bool continuous, std::optional<float> newGoal, Sector newSector,
                     float elapsed, float detectionEnd)
        {
            if (sample) {
                goal = newGoal;
                sector = newSector;
                endOfDetection = continuous ? elapsed : detectionEnd;
                durationSpent = 0.0F;
            } else if (detecting) {
                endOfDetection = detectionEnd;
            }
            detecting = continuous;
        }

        float TurnDelta(float elapsed, float delta, const TurnPolicy& policy) const
        {
            if (!goal || !std::isfinite(delta) || delta <= 0.0F || policy.speed <= 0.0F) {
                return 0.0F;
            }
            if (detecting || policy.end == TurnEnd::Finish) {
                return delta;
            }
            const float used = (std::max)(durationSpent, elapsed - endOfDetection);
            return (std::clamp)(policy.seconds - used, 0.0F, delta);
        }

        float TakeTurnDelta(float elapsed, float delta, const TurnPolicy& policy)
        {
            const float budget = TurnDelta(elapsed, delta, policy);
            if (!detecting && policy.end == TurnEnd::Duration && budget > 0.0F) {
                durationSpent = (std::max)(durationSpent, elapsed - endOfDetection) + budget;
            }
            return budget;
        }
    };

    inline std::optional<float> GoalOffset(float startYaw, Sector sector, float x, float y, float z,
                                           float range, float height)
    {
        if (sector.left == sector.right || !std::isfinite(x) || !std::isfinite(y) ||
            !std::isfinite(z) || std::abs(z) > height) {
            return std::nullopt;
        }
        const float distanceSquared = x * x + y * y;
        if (distanceSquared < 1.0F || distanceSquared > range * range) {
            return std::nullopt;
        }
        const float offset = std::remainder(std::atan2(x, y) - startYaw, fullTurn);
        if (offset < sector.left || offset > sector.right) {
            const float rightDistance = std::abs(std::remainder(offset - sector.right, fullTurn));
            const float leftDistance = std::abs(std::remainder(offset - sector.left, fullTurn));
            if (rightDistance == leftDistance) {
                return offset < 0.0F ? sector.left : sector.right;
            }
            return rightDistance < leftDistance ? sector.right : sector.left;
        }
        return offset;
    }

    inline float GetTurn(float yaw, float startYaw, Sector sector, float goal, float delta, float speed)
    {
        if (!std::isfinite(delta) || delta <= 0.0F) {
            return 0.0F;
        }
        const float offset = std::remainder(yaw - startYaw, fullTurn);
        const bool fullCircle = sector.right == pi && sector.left == -pi;
        const bool outside = offset < sector.left - 0.001F || offset > sector.right + 0.001F;
        const float error = fullCircle || outside ? std::remainder(goal - offset, fullTurn) : goal - offset;
        if (std::abs(error) < 0.001F) {
            return 0.0F;
        }
        const float step = speed * (std::min)(delta, 0.05F);
        return (std::clamp)(error, -step, step);
    }
}
