#include "TrackingMath.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <spdlog/sinks/basic_file_sink.h>

#include "TrackingMenu.h"
#include "TrueHUDAPI.h"

#include <array>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace
{
    constexpr char pluginName[] = "NPCAttackTracking";
    constexpr REL::Version runtime{ 1, 5, 97, 0 };
    constexpr auto updateSlot = 0xAD;
    constexpr REL::ID stockUpdate{ 39375 };

    Tracking::Settings settings;
    std::atomic_uint overlayKey = TrackingConfig::defaultOverlayKey;
    std::filesystem::path settingsPath;
    TrackingConfig::Values initialSettings;
    TRUEHUD_API::IVTrueHUD3* overlayHud = nullptr;
    std::atomic_bool overlayEnabled = false;
    using Update = void (*)(RE::PlayerCharacter*, float);
    Update previousUpdate = nullptr;
    std::atomic_bool loggedTurn = false;
    std::atomic_bool loggedAnnotation = false;
    std::atomic_bool loggedUpdate = false;
    std::atomic_bool loggedFrameworkAttack = false;
    std::atomic_bool loggedFirstSample = false;
    std::atomic_bool loggedNonzeroAim = false;
    std::atomic_uint remainingAimLogs{ 12 };
    std::atomic_uint remainingWindowLogs{ 16 };
    std::atomic_uint remainingFrameLogs{ 180 };
    std::atomic_uint lastGameFrame{};

    struct AttackClip
    {
        const RE::hkbClipGenerator* generator = nullptr;
        const RE::hkaAnimation* animation = nullptr;
        float elapsed = 0.0F;
        float localTime = 0.0F;
        float startTime = 0.0F;
        float endTime = 0.0F;
        bool atEnd = false;
        bool annotated = false;
        bool frameworkMelee = false;
        Tracking::ClipRules rules;
        RE::BSFixedString name;

        bool Ended() const
        {
            return Tracking::IsAttackClipEnd(atEnd, frameworkMelee, localTime, startTime, endTime);
        }
    };

    using Phase = RE::ATTACK_STATE_ENUM;
    struct AttackWindow
    {
        AttackClip clip;
        float startYaw = 0.0F;
        Phase phase = Phase::kNone;
        double lastSeen = 0.0;
        float elapsed = 0.0F;
        bool openingSampled = false;
        float openingStart = 0.0F;
        bool ended = false;
        float localStep = 0.0F;
        float clipObservedAt = 0.0F;
        float clipObservationInterval = 0.0F;
        float timedEnd = 0.0F;
        float lastPointTime = -std::numeric_limits<float>::infinity();
        Tracking::TurnPlan turn;
        unsigned samples = 0;
        bool lastSampleAccepted = false;
        unsigned turnFrames = 0;
        float totalApplied = 0.0F;
        std::optional<float> lastAppliedYaw;
        std::optional<float> lastLockedYaw;
        std::optional<float> previousFrameDrift;
        float finalYaw = 0.0F;
        float maxYawDrift = 0.0F;
    };
    std::mutex windowsMutex;
    std::unordered_map<RE::FormID, AttackWindow> windows;
    double gameTime = 0.0;
    double nextPrune = 0.0;

    namespace RootMotion
    {
        using Sample = bool (*)(RE::TESObjectREFR*, float, RE::NiPoint3*, RE::NiPoint3*, bool*);
        using MakeBasis = RE::NiMatrix3* (*)(const RE::NiMatrix3*, RE::NiMatrix3*, const RE::NiMatrix3*);
        REL::Relocation<Sample> sample;
        REL::Relocation<MakeBasis> makeBasis;
        thread_local std::optional<float> trackedYaw;

        bool SampleForMovement(RE::TESObjectREFR* reference, float step, RE::NiPoint3* translation,
                               RE::NiPoint3* rotation, bool* atEnd)
        {
            trackedYaw.reset();
            const bool active = sample(reference, step, translation, rotation, atEnd);
            if (!active || !reference || reference->IsPlayerRef() ||
                (translation->x == 0.0F && translation->y == 0.0F)) {
                return active;
            }
            if (auto* actor = reference->As<RE::Actor>()) {
                const std::scoped_lock lock(windowsMutex);
                const auto it = windows.find(actor->GetFormID());
                if (it != windows.end() && !it->second.ended && it->second.turnFrames != 0) {
                    trackedYaw = actor->GetAngleZ();
                }
            }
            return active;
        }

        RE::NiMatrix3* BasisForMovement(const RE::NiMatrix3* agentBasis, RE::NiMatrix3* result,
                                       const RE::NiMatrix3* controllerBasis)
        {
            auto* basis = makeBasis(agentBasis, result, controllerBasis);
            const auto yaw = std::exchange(trackedYaw, std::nullopt);
            if (!yaw || !std::isfinite(*yaw)) {
                return basis;
            }
            // The controller can hold its original basis throughout an animation-driven attack.
            // Rotate the world-space XY result and keep the sampled local and vertical motion.
            const float forwardX = basis->entry[0][1];
            const float forwardY = basis->entry[1][1];
            if (std::hypot(forwardX, forwardY) > 1e-4F) {
                const float correction = *yaw - std::atan2(forwardX, forwardY);
                const float sine = std::sin(correction);
                const float cosine = std::cos(correction);
                for (std::size_t i = 0; i < 3; ++i) {
                    const float x = basis->entry[0][i];
                    const float y = basis->entry[1][i];
                    basis->entry[0][i] = cosine * x + sine * y;
                    basis->entry[1][i] = -sine * x + cosine * y;
                }
            }
            return basis;
        }

        std::uintptr_t DirectCallTarget(std::uintptr_t address)
        {
            if (*reinterpret_cast<const std::uint8_t*>(address) != 0xE8) {
                return 0;
            }
            std::int32_t offset;
            std::memcpy(&offset, reinterpret_cast<const void*>(address + 1), sizeof(offset));
            return address + 5 + offset;
        }

        const char* BlockCancelFixVersion(std::uintptr_t target)
        {
            const auto blockCancelFix = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"BlockCancelFix.dll"));
            if (!blockCancelFix || !target) {
                return nullptr;
            }
            // Both verified Block Cancel Fix releases use a CommonLib call into a JMP [RIP] stub.
            constexpr std::array<std::uint8_t, 6> trampoline{ 0xFF, 0x25, 0, 0, 0, 0 };
            MEMORY_BASIC_INFORMATION page{};
            constexpr auto stubSize = trampoline.size() + sizeof(std::uintptr_t);
            if (!VirtualQuery(reinterpret_cast<const void*>(target), &page, sizeof(page)) ||
                page.State != MEM_COMMIT || (page.Protect & (PAGE_NOACCESS | PAGE_GUARD)) ||
                reinterpret_cast<std::uintptr_t>(page.BaseAddress) + page.RegionSize - target < stubSize ||
                std::memcmp(reinterpret_cast<const void*>(target), trampoline.data(), trampoline.size()) != 0) {
                return nullptr;
            }
            std::uintptr_t thunk;
            std::memcpy(&thunk, reinterpret_cast<const void*>(target + trampoline.size()), sizeof(thunk));
            if (thunk == blockCancelFix + 0x1420) {
                return "1.1.1";
            }
            if (thunk == blockCancelFix + 0x11A0) {
                return "2.1";
            }
            return nullptr;
        }

        bool Install()
        {
            const auto base = REL::Module::get().base();
            const auto sampleCall = base + 0x7021F1;
            const auto basisCall = base + 0x111B51B;
            const auto sampleTarget = DirectCallTarget(sampleCall);
            const auto basisTarget = DirectCallTarget(basisCall);
            const auto* blockCancelFix = BlockCancelFixVersion(sampleTarget);
            if ((!blockCancelFix && sampleTarget != base + 0x4E6360) || basisTarget != base + 0x185E80) {
                spdlog::warn("NPC movement call targets: sample {:#x}, basis {:#x}.", sampleTarget, basisTarget);
                return false;
            }
            sample = REL::Relocation<Sample>{ sampleTarget };
            makeBasis = REL::Relocation<MakeBasis>{ base + 0x185E80 };
            SKSE::AllocTrampoline(64);
            auto& trampoline = SKSE::GetTrampoline();
            trampoline.write_call<5>(sampleCall, &SampleForMovement);
            trampoline.write_call<5>(basisCall, &BasisForMovement);
            if (blockCancelFix) {
                spdlog::info("Chained Block Cancel Fix {} motion sampling.", blockCancelFix);
            }
            return true;
        }
    }

    class OverlayInput final : public RE::BSTEventSink<RE::InputEvent*>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events,
            RE::BSTEventSource<RE::InputEvent*>*) override
        {
            const auto* player = RE::PlayerCharacter::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            if (!events || !player || !player->Is3DLoaded() || !ui || ui->GameIsPaused() ||
                ui->IsMenuOpen(RE::Console::MENU_NAME)) {
                return RE::BSEventNotifyControl::kContinue;
            }

            const auto hotkey = overlayKey.load(std::memory_order_relaxed);
            if (hotkey == 0) {
                return RE::BSEventNotifyControl::kContinue;
            }
            for (const auto* event = *events; event; event = event->next) {
                const auto* button = event->AsButtonEvent();
                if (button && event->GetDevice() == RE::INPUT_DEVICE::kKeyboard &&
                    button->GetIDCode() == hotkey && button->IsDown()) {
                    if (overlayHud) {
                        const bool enabled = !overlayEnabled.load(std::memory_order_relaxed);
                        overlayEnabled.store(enabled, std::memory_order_relaxed);
                        RE::SendHUDMessage::ShowHUDMessage(enabled ?
                            "NPC tracking: ON (blue: facing, orange: goal)" : "NPC tracking: OFF");
                        spdlog::info("Direction overlay: {}", enabled ? "on" : "off");
                    } else {
                        RE::SendHUDMessage::ShowHUDMessage("NPC tracking overlay requires TrueHUD.");
                    }
                    break;
                }
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };
    OverlayInput overlayInput;

    void DrawTrackingDirections(const RE::Actor& actor, const AttackWindow& window)
    {
        auto draw = [&](float yaw, float height, float length, std::uint32_t color) {
            const auto start = actor.GetPosition() + RE::NiPoint3{ 0.0F, 0.0F, height };
            const auto end = start + RE::NiPoint3{ length * std::sin(yaw), length * std::cos(yaw), 0.0F };
            overlayHud->DrawArrow(start, end, 10.0F, 0.0F, color, 2.25F);
        };
        draw(window.finalYaw, 22.0F, 75.0F, 0x51D8FFFF);
        if (window.lastSampleAccepted && window.lastLockedYaw) {
            draw(*window.lastLockedYaw, 29.0F, 115.0F, 0xFFB547FF);
        }
    }

    bool StartLog()
    {
        auto directory = SKSE::log::log_directory();
        if (!directory) {
            return false;
        }
        try {
            auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
                (*directory / "NPCAttackTracking.log").string(), true);
            spdlog::set_default_logger(std::make_shared<spdlog::logger>(pluginName, sink));
            spdlog::flush_on(spdlog::level::info);
            return true;
        } catch (const spdlog::spdlog_ex&) {
            return false;
        }
    }

    std::filesystem::path SettingsPath()
    {
        std::array<wchar_t, 32768> executable{};
        const auto length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
        if (length == 0 || length >= executable.size()) {
            spdlog::warn("Could not resolve the game directory. Using default settings.");
            return {};
        }
        return std::filesystem::path(executable.data()).parent_path() /
            L"Data/SKSE/Plugins/NPCAttackTracking.ini";
    }

    void ApplyMenuSettings(const TrackingConfig::Values& values)
    {
        SKSE::GetTaskInterface()->AddTask([values] {
            settings = values.Resolve();
            overlayKey.store(values.overlayKey, std::memory_order_relaxed);
            if (!values.enabled || values.overlayKey == 0) {
                overlayEnabled.store(false, std::memory_order_relaxed);
            }
            {
                std::scoped_lock lock(windowsMutex);
                windows.clear();
            }
            spdlog::info("Menu settings applied. Enabled: {}, speed: {} deg/s, overlay key: {}",
                values.enabled, values.speed, values.overlayKey);
        });
    }

    bool IsNearbyWorld(const RE::Actor& actor, const RE::Actor& target)
    {
        const auto* cell = actor.GetParentCell();
        const auto* targetCell = target.GetParentCell();
        if (!cell || !targetCell) {
            return false;
        }
        if (cell == targetCell) {
            return true;
        }
        const auto* worldspace = actor.GetWorldspace();
        return worldspace && worldspace == target.GetWorldspace();
    }

    bool IsMeleeMarker(std::string_view text)
    {
        const auto event = text.substr(0, text.find_first_of(".$ \t"));
        return (event.size() == 8 && _strnicmp(event.data(), "HitFrame", 8) == 0) ||
               (event.size() == 11 && _strnicmp(event.data(), "preHitFrame", 11) == 0) ||
               (event.size() >= 13 && _strnicmp(event.data(), "Collision_Add", 13) == 0);
    }

    std::optional<AttackClip> FindAttackClip(const RE::Actor& actor, const AttackClip& previous)
    {
        RE::BSAnimationGraphManagerPtr manager;
        if (!actor.GetAnimationGraphManager(manager) || !manager) {
            return std::nullopt;
        }
        auto& runtimeData = manager->GetRuntimeData();
        RE::BSSpinLockGuard lock(runtimeData.updateLock);
        if (manager->graphs.empty()) {
            return std::nullopt;
        }
        const auto index = runtimeData.activeGraph;
        const auto* active = index < manager->graphs.size() && manager->graphs[index] ?
            manager->graphs[index].get() : manager->graphs[0].get();
        const auto* graph = active ? active->behaviorGraph : nullptr;
        if (!graph || !graph->activeNodes) {
            return std::nullopt;
        }

        AttackClip current;
        bool previousUnreadable = false;
        for (const auto& nodeInfo : *graph->activeNodes) {
            auto* node = nodeInfo.nodeClone;
            const auto* type = node ? node->GetClassType() : nullptr;
            if (!type || !type->name || std::string_view(type->name) != "hkbClipGenerator") {
                continue;
            }
            const auto* clip = static_cast<const RE::hkbClipGenerator*>(node);
            const auto* animation = clip->binding ? clip->binding->animation.get() : nullptr;
            if (!animation || !std::isfinite(clip->time) || !std::isfinite(clip->localTime)) {
                previousUnreadable |= clip == previous.generator;
                continue;
            }

            const char* nodeName = clip->name.c_str();
            const char* animationName = clip->animationName.c_str();
            const bool frameworkMelee = Tracking::IsFrameworkMeleeClip(
                nodeName ? nodeName : "", animationName ? animationName : "");
            const float startTime = clip->cropStartAmountLocalTime;
            const float endTime = animation->duration - clip->cropEndAmountLocalTime;
            const bool ended = Tracking::IsAttackClipEnd(clip->atEnd, frameworkMelee,
                clip->localTime, startTime, endTime);
            if (current.generator && !Tracking::PreferAttackClip(ended, clip->time, true,
                    current.Ended(), current.elapsed, current.annotated)) {
                continue;
            }

            bool melee = false;
            bool annotated = false;
            Tracking::ClipRules rules;
            const bool samePlayback = previous.generator == clip && previous.animation == animation &&
                clip->time + 0.025F >= previous.elapsed && clip->localTime >= previous.localTime;
            const auto previousLocalTime = samePlayback ? std::optional(previous.localTime) : std::nullopt;
            for (const auto& track : animation->annotationTracks) {
                for (const auto& annotation : track.annotations) {
                    const auto* raw = annotation.text.c_str();
                    if (!raw) {
                        continue;
                    }
                    const std::string_view text(raw);
                    melee = melee || IsMeleeMarker(text);
                    annotated |= rules.Add(text, annotation.time, clip->localTime, previousLocalTime);
                }
            }
            if ((melee || annotated || frameworkMelee) && (!current.generator ||
                    Tracking::PreferAttackClip(ended, clip->time, annotated,
                        current.Ended(), current.elapsed, current.annotated))) {
                current = { clip, animation, clip->time, clip->localTime, startTime, endTime, clip->atEnd,
                            annotated, frameworkMelee, rules, RE::BSFixedString(nodeName ? nodeName : "") };
            }
        }
        if (!current.generator && previousUnreadable) {
            return std::nullopt;
        }
        return current;
    }

    void LogWindow(RE::FormID actor, const AttackWindow& window)
    {
        if (window.samples == 0) {
            return;
        }
        auto slots = remainingWindowLogs.load(std::memory_order_relaxed);
        while (slots > 0 && !remainingWindowLogs.compare_exchange_weak(
                                slots, slots - 1, std::memory_order_relaxed)) {}
        if (slots > 0) {
            spdlog::info("Attack window: actor {:08X}, clip '{}', duration {:.3f}s, samples {}, turn frames {}, "
                         "world yaw start/last accepted/final {:.2f}/{:.2f}/{:.2f} deg (accepted {}), "
                         "applied {:.2f} deg, largest next-frame yaw change {:.2f} deg",
                actor, window.clip.name.c_str(), window.elapsed, window.samples, window.turnFrames,
                window.startYaw / Tracking::radiansPerDegree,
                window.lastLockedYaw.value_or(window.startYaw) / Tracking::radiansPerDegree,
                window.finalYaw / Tracking::radiansPerDegree, window.lastLockedYaw.has_value(),
                window.totalApplied / Tracking::radiansPerDegree, window.maxYawDrift / Tracking::radiansPerDegree);
        }
    }

    std::optional<AttackWindow> AdvanceWindow(RE::FormID actor, Phase phase, bool canStart,
                                              const AttackClip& clip, float yaw, float delta)
    {
        std::scoped_lock lock(windowsMutex);
        auto it = windows.find(actor);
        const bool inserted = it == windows.end();
        if (inserted && !canStart) {
            return std::nullopt;
        }
        auto& window = inserted ? windows.try_emplace(actor).first->second : it->second;
        const bool changedClip = clip.generator &&
            (clip.generator != window.clip.generator || clip.animation != window.clip.animation ||
             clip.elapsed + 0.025F < window.clip.elapsed);
        const bool nativeDrawStarted = phase == Phase::kDraw && window.phase != Phase::kDraw;
        const bool fadingClip = changedClip && window.clip.generator &&
            Tracking::IsFadingAttackClip(clip.elapsed, window.clip.elapsed,
                window.elapsed - window.clipObservedAt + delta, nativeDrawStarted);
        window.previousFrameDrift.reset();
        window.finalYaw = yaw;
        if (window.lastAppliedYaw) {
            window.previousFrameDrift = std::remainder(yaw - *window.lastAppliedYaw, Tracking::fullTurn);
            window.maxYawDrift = (std::max)(window.maxYawDrift, std::abs(*window.previousFrameDrift));
            window.lastAppliedYaw.reset();
        }
        if (inserted || (canStart && ((changedClip && !fadingClip) || (!clip.generator && nativeDrawStarted)))) {
            LogWindow(actor, window);
            window = {};
            window.startYaw = yaw;
            window.clip = clip;
        } else {
            window.elapsed += delta;
            window.localStep = 0.0F;
            if (changedClip || (window.clip.generator && !clip.generator)) {
                const bool naturallyEnded = window.ended || window.phase == Phase::kFollowThrough ||
                    window.clip.localTime >= window.clip.endTime - delta;
                if (!naturallyEnded) {
                    window.turn = {};
                }
                window.ended = true;
            } else if (clip.generator) {
                window.localStep = clip.localTime - window.clip.localTime;
                window.clipObservationInterval = window.elapsed - window.clipObservedAt;
                window.clipObservedAt = window.elapsed;
                window.clip = clip;
            }
        }
        window.finalYaw = yaw;
        window.ended |= window.clip.Ended() ||
            (!window.clip.generator && phase == Phase::kNone);
        window.phase = phase;
        window.lastSeen = gameTime;
        return window;
    }

    std::optional<float> FindGoal(RE::Actor& actor, float startYaw, Tracking::Sector sector, float range)
    {
        const auto target = actor.GetActorRuntimeData().currentCombatTarget.get();
        if (!target || target.get() == &actor || !target->Is3DLoaded() || target->IsDisabled() ||
            target->IsDead(false) || !IsNearbyWorld(actor, *target)) {
            return std::nullopt;
        }
        const auto offset = target->GetPosition() - actor.GetPosition();
        return Tracking::GoalOffset(startYaw, sector, offset.x, offset.y, offset.z, range, settings.height);
    }

    void TrackTarget(RE::Actor& actor, float delta)
    {
        const auto id = actor.GetFormID();
        const auto* state = actor.AsActorState();
        const auto phase = state->GetAttackState();
        const bool nativeStart = phase == Phase::kDraw || phase == Phase::kSwing;
        const bool meleeState = nativeStart || phase == Phase::kNone || phase == Phase::kHit ||
            phase == Phase::kNextAttack || phase == Phase::kFollowThrough;
        if (!meleeState || actor.IsPlayerRef() || !actor.Is3DLoaded() || actor.IsDead(false) ||
            !actor.IsInCombat() || actor.IsInKillMove() || state->IsStaggered() ||
            state->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal ||
            actor.IsOnMount() || !actor.IsHumanoid()) {
            std::scoped_lock lock(windowsMutex);
            if (const auto it = windows.find(id); it != windows.end()) {
                LogWindow(id, it->second);
                windows.erase(it);
            }
            return;
        }
        const float yaw = actor.GetAngleZ();
        if (!std::isfinite(yaw)) {
            return;
        }
        AttackClip previous;
        {
            std::scoped_lock lock(windowsMutex);
            if (const auto it = windows.find(id); it != windows.end()) {
                previous = it->second.clip;
            }
        }
        const auto observedClip = FindAttackClip(actor, previous);
        if (!observedClip && previous.generator) {
            std::scoped_lock lock(windowsMutex);
            if (const auto it = windows.find(id); it != windows.end() &&
                (phase != Phase::kDraw || it->second.phase == Phase::kDraw)) {
                // A failed observation says nothing about whether the clip ended.
                // Keep its clocks, but do not steer using stale animation data.
                auto& window = it->second;
                window.elapsed += delta;
                window.phase = phase;
                window.finalYaw = yaw;
                window.lastAppliedYaw.reset();
                return;
            }
        }
        const auto clip = observedClip.value_or(AttackClip{});
        const bool canStart = !clip.Ended() && (!clip.atEnd || nativeStart) &&
            (nativeStart || clip.annotated || clip.frameworkMelee);
        if (clip.frameworkMelee && !loggedFrameworkAttack.load(std::memory_order_relaxed) &&
            !loggedFrameworkAttack.exchange(true, std::memory_order_relaxed)) {
            spdlog::info("First BFCO/MCO melee clip: actor {:08X}, state {}, native start {}, at end {}",
                id, static_cast<unsigned>(phase), nativeStart, clip.atEnd);
        }
        auto window = AdvanceWindow(id, phase, canStart, clip, yaw, delta);
        if (!window) {
            return;
        }

        const auto& rules = window->clip.rules;
        const auto mode = rules.hasTimed ? Tracking::Mode::Timed :
            rules.hasPoints ? Tracking::Mode::Point : rules.base.mode.value_or(settings.mode);
        const auto policy = rules.ResolveTurn(settings.turn);
        auto sector = rules.base.sector.value_or(settings.sector);
        if (window->clip.annotated && !loggedAnnotation.exchange(true, std::memory_order_relaxed)) {
            spdlog::info("First clip override: actor {:08X}, mode {}, native start {}, max distance {:.1f}",
                id, static_cast<unsigned>(mode), nativeStart, rules.distance.value_or(settings.range));
        }

        bool sample = false;
        bool continuous = false;
        float detectionEnd = window->elapsed;
        const bool finalClipFrame = window->ended && clip.Ended() && window->localStep > 0.0F;
        const bool reachedModeStart = !rules.base.mode || window->clip.localTime >= rules.modeTime;
        const auto gameTimeAt = [&](float localTime) {
            return Tracking::GameTimeAtClipBoundary(window->elapsed,
                window->elapsed - window->clipObservationInterval, window->clip.localTime,
                window->clip.localTime - window->localStep, localTime);
        };
        if (mode == Tracking::Mode::Timed) {
            const auto timed = !window->ended || finalClipFrame ?
                rules.ResolveTimed(window->lastPointTime, sector) : std::nullopt;
            if (timed) {
                sample = true;
                continuous = timed->continuous && !window->ended;
                sector = timed->sector;
                window->timedEnd = timed->endTime;
                if (timed->pointTime) {
                    window->lastPointTime = *timed->pointTime;
                } else if (!continuous) {
                    detectionEnd = gameTimeAt(window->timedEnd);
                }
            } else if (window->turn.detecting && window->clip.localTime >= window->timedEnd) {
                detectionEnd = gameTimeAt(window->timedEnd);
            }
        } else if ((!window->ended || finalClipFrame) && rules.HasNewPoint(window->lastPointTime)) {
            sample = true;
            sector = *rules.point;
            window->lastPointTime = rules.pointTime;
        } else if (mode == Tracking::Mode::Opening) {
            if (!window->openingSampled) {
                window->openingStart = window->elapsed;
            }
            sample = !window->ended && reachedModeStart &&
                Tracking::ShouldSampleOpening(window->openingSampled,
                    window->elapsed - window->openingStart, settings.openingDetectionSeconds);
            continuous = sample && settings.openingDetectionSeconds > 0.0F;
            detectionEnd = (std::min)(detectionEnd, window->openingStart + settings.openingDetectionSeconds);
            window->openingSampled |= sample;
        } else if (mode == Tracking::Mode::Full) {
            sample = continuous = !window->ended && reachedModeStart;
        }

        const auto goal = sample ?
            FindGoal(actor, window->startYaw, sector, rules.distance.value_or(settings.range)) : std::nullopt;
        if (sample) {
            window->lastSampleAccepted = goal.has_value();
        }
        if (goal) {
            window->lastLockedYaw = std::fmod(window->startYaw + *goal + Tracking::fullTurn, Tracking::fullTurn);
        }
        window->samples += sample;
        if (sample && !loggedFirstSample.load(std::memory_order_relaxed) &&
            !loggedFirstSample.exchange(true, std::memory_order_relaxed)) {
            const auto target = actor.GetActorRuntimeData().currentCombatTarget.get();
            spdlog::info("First target sample: actor {:08X}, target {:08X}, state {}, aim accepted {}",
                id, target ? target->GetFormID() : 0,
                static_cast<unsigned>(phase), goal.has_value());
        }
        const bool firstSample = sample && (window->elapsed == 0.0F ||
            (!window->turn.detecting && !window->turn.goal));
        window->turn.Advance(sample, continuous, goal, sector, window->elapsed, detectionEnd);
        const float budget = window->turn.TakeTurnDelta(window->elapsed, delta, policy);
        const float turn = budget > 0.0F ?
            Tracking::GetTurn(yaw, window->startYaw, window->turn.sector, *window->turn.goal, budget, policy.speed) : 0.0F;

        const float offset = std::remainder(yaw - window->startYaw, Tracking::fullTurn);
        const bool firstNonzeroAim = sample && goal &&
            std::abs(std::remainder(*goal - offset, Tracking::fullTurn)) >= 0.001F &&
            !loggedNonzeroAim.load(std::memory_order_relaxed) &&
            !loggedNonzeroAim.exchange(true, std::memory_order_relaxed);
        if (firstSample || firstNonzeroAim) {
            auto slots = remainingAimLogs.load(std::memory_order_relaxed);
            while (slots > 0 && !remainingAimLogs.compare_exchange_weak(slots, slots - 1,
                                                                        std::memory_order_relaxed)) {}
            if (slots > 0 || firstNonzeroAim) {
                spdlog::info("Aim: actor {:08X}, state {}, clip {:.3f}, frame delta {:.6f}, "
                             "accepted {}, yaw/goal {:.2f}/{:.2f} deg, speed {:.1f}, budget {:.6f}, turn {:.3f} deg",
                    id, static_cast<unsigned>(phase), window->clip.localTime, delta,
                    goal.has_value(), offset / Tracking::radiansPerDegree,
                    goal.value_or(offset) / Tracking::radiansPerDegree, policy.speed / Tracking::radiansPerDegree,
                    budget, turn / Tracking::radiansPerDegree);
            }
        }

        if (turn != 0.0F) {
            const float heading = std::fmod(yaw + turn, Tracking::fullTurn);
            actor.SetHeading(heading < 0.0F ? heading + Tracking::fullTurn : heading);
            window->finalYaw = actor.GetAngleZ();
            window->lastAppliedYaw = window->finalYaw;
            const float applied = std::remainder(*window->lastAppliedYaw - yaw, Tracking::fullTurn);
            ++window->turnFrames;
            window->totalApplied += applied;
            if (!loggedTurn.exchange(true, std::memory_order_relaxed)) {
                spdlog::info("First correction: actor {:08X}, phase {}, requested/applied turn {:.2f}/{:.2f} deg",
                    id, static_cast<unsigned>(phase), turn / Tracking::radiansPerDegree,
                    applied / Tracking::radiansPerDegree);
            }
        }
        if (!continuous && window->turn.goal &&
            (budget <= 0.0F || (policy.end == Tracking::TurnEnd::Finish &&
                Tracking::ReachedGoal(window->finalYaw, window->startYaw, *window->turn.goal)))) {
            window->turn.goal.reset();
        }
        if (overlayEnabled.load(std::memory_order_relaxed) && window->samples > 0 &&
            (!window->ended || budget > 0.0F)) {
            DrawTrackingDirections(actor, *window);
        }
        if (window->samples > 0 && (window->elapsed <= 0.25F || window->previousFrameDrift || turn != 0.0F)) {
            auto slots = remainingFrameLogs.load(std::memory_order_relaxed);
            while (slots > 0 && !remainingFrameLogs.compare_exchange_weak(
                                    slots, slots - 1, std::memory_order_relaxed)) {}
            if (slots > 0) {
                spdlog::info("Tracking frame: actor {:08X}, elapsed {:.3f}, phase {}, selected '{}' at {:.3f}, "
                             "tracked '{}' at {:.3f}, selected at end {}, window ended {}, sampled {}, "
                             "world yaw before/after {:.2f}/{:.2f} deg, prior write drift {:+.2f} deg",
                    id, window->elapsed, static_cast<unsigned>(phase), clip.name.c_str(), clip.localTime,
                    window->clip.name.c_str(), window->clip.localTime, clip.atEnd, window->ended, sample,
                    yaw / Tracking::radiansPerDegree, window->finalYaw / Tracking::radiansPerDegree,
                    window->previousFrameDrift.value_or(0.0F) / Tracking::radiansPerDegree);
            }
        }
        std::scoped_lock lock(windowsMutex);
        if (const auto it = windows.find(id); it != windows.end()) {
            if (window->ended && !clip.generator && !window->turn.goal) {
                LogWindow(id, *window);
                windows.erase(it);
            } else {
                it->second = *window;
            }
        }
    }

    void UpdatePlayer(RE::PlayerCharacter* player, float playerDelta)
    {
        previousUpdate(player, playerDelta);
        if (!settings.enabled) {
            return;
        }

        const auto* timer = RE::BSTimer::GetSingleton();
        auto* processes = RE::ProcessLists::GetSingleton();
        auto* ui = RE::UI::GetSingleton();
        if (!timer || timer->pauseCount != 0 || !processes || !player->Is3DLoaded() ||
            (ui && ui->GameIsPaused())) {
            return;
        }
        const float delta = Tracking::ResolveFrameDelta(timer->delta, playerDelta);
        if (delta <= 0.0F) {
            return;
        }
        const auto frame = timer->runTimeMS;
        if (frame != 0 && lastGameFrame.exchange(frame, std::memory_order_relaxed) == frame) {
            return;
        }
        {
            std::scoped_lock lock(windowsMutex);
            gameTime += delta;
            if (gameTime >= nextPrune) {
                std::erase_if(windows, [](const auto& entry) {
                    return Tracking::AttackWindowExpired(gameTime, entry.second.lastSeen);
                });
                nextPrune = gameTime + 5.0;
            }
        }
        if (!loggedUpdate.load(std::memory_order_relaxed) &&
            !loggedUpdate.exchange(true, std::memory_order_relaxed)) {
            spdlog::info("First combat frame: player delta {:.6f}, game delta {:.6f}",
                playerDelta, timer->delta);
        }
        processes->ForEachHighActor([delta](RE::Actor* actor) {
            TrackTarget(*actor, delta);
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }

    template<class Function>
    bool HookUpdate(std::uintptr_t vtable, REL::ID stock, Function hook, Function& previous)
    {
        auto* slot = reinterpret_cast<Function*>(vtable) + updateSlot;
        const auto next = *slot;
        MEMORY_BASIC_INFORMATION page{};
        constexpr DWORD executablePages = PAGE_EXECUTE | PAGE_EXECUTE_READ |
                                          PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
        if (!next || VirtualQuery(reinterpret_cast<const void*>(next), &page, sizeof(page)) == 0 ||
            page.State != MEM_COMMIT || !(page.Protect & executablePages) || (page.Protect & PAGE_GUARD)) {
            return false;
        }
        if (page.AllocationBase == GetModuleHandleW(nullptr) && next != REL::Relocation<Function>{ stock }.get()) {
            return false;
        }

        DWORD protection = 0;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection)) {
            return false;
        }
        previous = next;
        *slot = hook;
        DWORD unused = 0;
        if (!VirtualProtect(slot, sizeof(*slot), protection, &unused)) {
            spdlog::error("Could not restore vtable page protection ({}).", GetLastError());
        }
        return true;
    }

    void OnMessage(SKSE::MessagingInterface::Message* message)
    {
        if (message->type == SKSE::MessagingInterface::kPreLoadGame ||
            message->type == SKSE::MessagingInterface::kNewGame) {
            std::scoped_lock lock(windowsMutex);
            windows.clear();
            gameTime = 0.0;
            nextPrune = 0.0;
            lastGameFrame.store(0, std::memory_order_relaxed);
            return;
        }
        if (message->type != SKSE::MessagingInterface::kDataLoaded || previousUpdate) {
            return;
        }

        if (SKSE::GetTaskInterface() && TrackingMenu::Register(settingsPath, initialSettings, ApplyMenuSettings)) {
            spdlog::info("Registered NPC Attack Tracking settings with SKSE Menu Framework.");
        }

        const REL::Relocation<std::uintptr_t> playerVtable{ RE::VTABLE_PlayerCharacter[0] };
        if (!HookUpdate(playerVtable.address(), stockUpdate, &UpdatePlayer, previousUpdate)) {
            spdlog::error("Could not install the verified PlayerCharacter::Update slot. Tracking is inactive.");
            return;
        }
        spdlog::info("PlayerCharacter::Update slot {:X} installed.", updateSlot);
        if (RootMotion::Install()) {
            spdlog::info("Animation-driven NPC movement basis hooks installed.");
        } else {
            spdlog::warn("Animation-driven NPC movement calls did not match Skyrim 1.5.97.");
        }
        overlayHud = static_cast<TRUEHUD_API::IVTrueHUD3*>(
            TRUEHUD_API::RequestPluginAPI(TRUEHUD_API::InterfaceVersion::V3));
        if (auto* input = RE::BSInputDeviceManager::GetSingleton()) {
            input->AddEventSink(&overlayInput);
            spdlog::info("Direction overlay hotkey DIK {} registered. TrueHUD V3: {}",
                overlayKey.load(std::memory_order_relaxed), overlayHud ? "available" : "unavailable");
        } else {
            spdlog::warn("Could not register the direction overlay hotkey.");
        }
    }
}

extern "C" __declspec(dllexport) bool SKSEAPI SKSEPlugin_Query(
    const SKSE::QueryInterface* skse, SKSE::PluginInfo* info)
{
    info->infoVersion = SKSE::PluginInfo::kVersion;
    info->name = pluginName;
    info->version = 23;
    return skse && !skse->IsEditor() && skse->RuntimeVersion() == runtime;
}

extern "C" __declspec(dllexport) bool SKSEAPI SKSEPlugin_Load(const SKSE::LoadInterface* skse)
{
    if (!skse || skse->RuntimeVersion() != runtime) {
        return false;
    }
    SKSE::Init(skse, false);
    if (!StartLog()) {
        return false;
    }
    settingsPath = SettingsPath();
    initialSettings = TrackingConfig::Read(settingsPath);
    settings = initialSettings.Resolve();
    overlayKey.store(initialSettings.overlayKey, std::memory_order_relaxed);
    const auto* messaging = SKSE::GetMessagingInterface();
    if (!messaging || !messaging->RegisterListener(OnMessage)) {
        spdlog::error("Could not register the SKSE message listener.");
        return false;
    }
    spdlog::info("NPCAttackTracking 0.9.2 for Skyrim 1.5.97. Enabled: {}, opening detection: {:.3f} s, sector: {:.1f} / {:.1f} deg",
        settings.enabled, settings.openingDetectionSeconds,
        settings.sector.right / Tracking::radiansPerDegree, settings.sector.left / Tracking::radiansPerDegree);
    return true;
}
