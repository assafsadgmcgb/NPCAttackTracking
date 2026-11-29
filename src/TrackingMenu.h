#pragma once

#include "TrackingConfig.h"

namespace TrackingMenu
{
    // Interfaces provided by the SKSE Menu Framework 3 public API.
    // https://github.com/QTR-Modding/SKSE-Menu-Framework-3-API
    struct Vec2 { float x; float y; };
    struct Widgets
    {
        bool (*checkbox)(const char*, bool*);
        bool (*combo)(const char*, int*, const char*, int);
        bool (*sliderInt)(const char*, int*, int, int, const char*, int);
        bool (*sliderFloat)(const char*, float*, float, float, const char*, int);
        bool (*inputFloat)(const char*, float*, float, float, const char*, int);
        bool (*button)(const char*, Vec2);
        void (*separator)(const char*);
        void (*text)(const char*, const char*);
        void (*wrap)(float);
        void (*endWrap)();
        void (*disable)(bool);
        void (*endDisable)();
    };

    inline Widgets ui{};
    inline bool chinese = false;
    inline TrackingConfig::Values saved;
    inline TrackingConfig::Values draft;
    inline std::filesystem::path ini;
    inline void (*apply)(const TrackingConfig::Values&) = nullptr;
    inline const char* status = nullptr;

    inline const char* Text(const char* en, const char* zh)
    {
        return chinese ? zh : en;
    }

    inline void Explain(const char* en, const char* zh)
    {
        ui.wrap(0.0F);
        ui.text(Text(en, zh), nullptr);
        ui.endWrap();
    }

    inline void Side(const char* toggle, const char* label, std::optional<float>& value,
        float fallback, float minimum, float maximum)
    {
        bool enabled = value.has_value();
        if (ui.checkbox(toggle, &enabled)) {
            value = enabled ? std::optional(fallback) : std::nullopt;
        }
        if (value) {
            ui.sliderFloat(label, &*value, minimum, maximum, "%.1f", 0);
            *value = (std::clamp)(*value, minimum, maximum);
        }
    }

    inline void __stdcall Render()
    {
        const auto integer = [](const char* label, int& value, int minimum, int maximum) {
            ui.sliderInt(label, &value, minimum, maximum, "%d", 0);
            value = (std::clamp)(value, minimum, maximum);
        };

        Explain("Applies to new tracking updates when saved. HKX annotations can override the settings for a move.",
                "保存后即用于新的追踪更新。动作自身的 HKX 注释可以覆盖对应设置。");
        const bool dirty = draft != saved;
        ui.disable(!dirty);
        if (ui.button(Text("Apply and save", "应用并保存"), { 0, 0 })) {
            if (TrackingConfig::Save(ini, draft, saved)) {
                saved = draft;
                apply(saved);
                status = Text("Saved to NPCAttackTracking.ini.", "已保存到 NPCAttackTracking.ini。");
            } else {
                status = Text("INI write failed. Settings were not applied. Check write permissions and retry.",
                              "INI 写入失败，设置尚未应用。请检查写入权限后重试。");
            }
        }
        ui.endDisable();
        if (status) {
            ui.text(status, nullptr);
        }

        ui.separator(Text("Target tracking", "目标追踪"));
        ui.checkbox(Text("Enable attack tracking", "启用攻击追踪"), &draft.enabled);
        Explain("Lets humanoid NPCs steer melee attacks toward their current combat target.",
                "人形 NPC 执行近战攻击时，可以朝当前战斗目标修正朝向。");

        ui.combo(Text("Target sampling", "目标判定方式"), &draft.mode,
            Text("Opening only\0Full attack\0", "仅在起手判定\0全程判定\0"), -1);
        Explain("Opening samples at the start. Full attack refreshes the target direction while the attack is active.",
                "起手模式在动作开头取样。全程模式在攻击有效期间持续更新目标方向。");
        ui.disable(draft.mode != 0);
        ui.sliderFloat(Text("Opening window (game seconds)", "起手窗口（游戏秒）"), &draft.openingSeconds,
            0.0F, 10.0F, "%.2f", 0);
        draft.openingSeconds = (std::clamp)(draft.openingSeconds, 0.0F, 10.0F);
        ui.endDisable();
        Explain("Used by Opening. 0 samples once at startup. Range: 0 to 10 game seconds.",
                "用于起手模式。填 0 时只在起手取样一次。范围为 0–10 游戏秒。");

        integer(Text("Maximum horizontal distance", "最大水平距离"), draft.distance, 1, Tracking::maxDistance);
        Explain("Rejects targets beyond this horizontal distance. Range: 1 to 2048 game units.",
                "超出该水平距离的目标不会被锁定。范围为 1–2048 游戏单位。");
        integer(Text("Maximum height difference", "最大高度差"), draft.height, 1, 1024);
        Explain("Rejects targets too far above or below the NPC. Range: 1 to 1024 game units.",
                "高度差超过该值的目标不会被锁定。范围为 1–1024 游戏单位。");

        ui.separator(Text("Turn limits", "转向限制"));
        integer(Text("Maximum turn speed (deg/sec)", "最大转速（度／游戏秒）"), draft.speed, 0, 720);
        Explain("Limits how fast the NPC can turn. 0 pauses turning. Range: 0 to 720 degrees per game second.",
                "限制 NPC 转向的速度。填 0 暂停转向。范围为每游戏秒 0–720 度。");
        integer(Text("Total angle (degrees)", "总转向角度（度）"), draft.angle, 0, 360);
        Explain("By default, the total is split equally left and right from the attack's starting heading. 360 covers all directions.",
                "默认从攻击起始朝向向左右平分。360 度覆盖所有方向。");
        const float halfAngle = draft.angle * 0.5F;
        Side(Text("Override right limit", "单独限制右侧"), Text("Right limit (degrees)", "右侧角度（度）"),
            draft.right, halfAngle, 0.0F, 180.0F);
        Side(Text("Override left limit", "单独限制左侧"), Text("Left limit (degrees)", "左侧角度（度）"),
            draft.left, -halfAngle, -180.0F, 0.0F);
        Explain("Each override replaces half the total on its own side. Right uses positive angles, left uses negative angles.",
                "可独立覆盖各侧默认角度。右侧用正值，左侧用负值，单侧最多 180 度。");

        ui.combo(Text("After target sampling ends", "判定结束后"), &draft.turnEnd,
            Text("Turn until aligned\0Turn for a fixed duration\0", "转到锁定朝向\0限时续转\0"), -1);
        Explain("Finish turns toward the last locked direction until aligned. Fixed duration uses the time below.",
                "转到锁定朝向会在对准后停止。限时续转使用下方的时间上限。");
        ui.disable(draft.turnEnd == 0);
        if (ui.inputFloat(Text("Extra turn time (game seconds)", "续转时间（游戏秒）"), &draft.turnSeconds,
                0.05F, 0.25F, "%.3f", 0)) {
            draft.turnSeconds = std::isfinite(draft.turnSeconds) ? (std::max)(draft.turnSeconds, 0.0F) : 0.0F;
        }
        ui.endDisable();
        Explain("Used by fixed duration. 0 stops turning as soon as sampling ends.",
                "仅用于限时续转。填 0 时，判定结束即停止转向。");

        ui.separator(Text("Direction overlay", "方向调试显示"));
        integer(Text("Overlay hotkey (DirectInput)", "显示快捷键（DirectInput）"), draft.overlayKey, 0, 255);
        Explain("With TrueHUD, the key toggles arrows for actual facing (blue) and locked direction (orange). 66 = F8, 0 disables the key.",
                "安装 TrueHUD 后可用快捷键切换箭头。蓝色是实际朝向，橙色是锁定方向。66 为 F8，0 禁用快捷键。");
    }

    inline bool Register(const std::filesystem::path& file, const TrackingConfig::Values& values,
        void (*applySettings)(const TrackingConfig::Values&))
    {
        const auto module = GetModuleHandleW(L"SKSEMenuFramework.dll");
        if (!module) {
            return false;
        }
        const auto bind = [module](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(GetProcAddress(module, name));
            return function != nullptr;
        };
        void (*addPage)(const char*, void (__stdcall*)()) = nullptr;
        if (!bind(addPage, "AddSectionItem") ||
            !bind(ui.checkbox, "igCheckbox") || !bind(ui.combo, "igCombo_Str") ||
            !bind(ui.sliderInt, "igSliderInt") || !bind(ui.sliderFloat, "igSliderFloat") ||
            !bind(ui.inputFloat, "igInputFloat") || !bind(ui.button, "igButton") ||
            !bind(ui.separator, "igSeparatorText") || !bind(ui.text, "igTextUnformatted") ||
            !bind(ui.wrap, "igPushTextWrapPos") || !bind(ui.endWrap, "igPopTextWrapPos") ||
            !bind(ui.disable, "igBeginDisabled") || !bind(ui.endDisable, "igEndDisabled")) {
            return false;
        }
        const auto frameworkIni = file.parent_path() / L"SKSEMenuFramework.ini";
        wchar_t language[16]{};
        GetPrivateProfileStringW(L"Fonts", L"EnableChinese", L"false", language,
            static_cast<DWORD>(std::size(language)), frameworkIni.c_str());
        chinese = _wcsicmp(language, L"true") == 0 || std::wstring_view(language) == L"1";
        ini = file;
        saved = draft = values;
        apply = applySettings;
        addPage(Text("NPC Attack Tracking/Settings", "NPC Attack Tracking/设置"), Render);
        return true;
    }
}
