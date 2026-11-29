# NPC Attack Tracking

Skyrim SE 1.5.97 的 SKSE 插件。人形 NPC 可以在近战攻击中转向当前仇恨目标。默认追踪范围为动作起始朝向的左右各 90°，目标超出角度时转向最近的边界。距离或高差超限时，当次判定跳过。

## 下载与演示

- [下载 0.9.2 候选安装包](https://github.com/assafsadgmcgb/NPCAttackTracking/releases/download/v0.9.2/NPCAttackTracking-0.9.2-Skyrim-1.5.97-candidate.zip)
- [0.9.2 发布说明与 AMRR 可选包](https://github.com/assafsadgmcgb/NPCAttackTracking/releases/tag/v0.9.2)
- [可选 AMRR 0.3 兼容分支](https://github.com/assafsadgmcgb/NPCAttackTracking/tree/amr)
- [下载游戏内演示视频](https://github.com/assafsadgmcgb/NPCAttackTracking/releases/download/v0.8.1/NPCAttackTracking-Demo.mp4)

https://github.com/user-attachments/assets/f8326630-3843-4bfc-8b8c-1bd4743cd553

## 安装与全局配置

用 MO2 安装 0.9.2 候选版 ZIP。升级时可保留自定义 INI。需要 Skyrim SE 1.5.97、SKSE 2.0.20 和对应的 Address Library。配置文件位于 `SKSE/Plugins/NPCAttackTracking.ini`。手动编辑 INI 后需重新启动游戏。

## 0.9.2 候选版

NPC 转向后，动画驱动的剩余攻击位移跟随新的水平朝向。兼容 Block Cancel Fix 1.1.1 和 2.1，保留原有玩家格挡取消回调。已在 Skyrim SE 1.5.97 的隔离竞技场验证全程与延迟追踪。实际 MO2 配置的日志也确认，0.9.2 成功接入 Block Cancel Fix 2.1，BFCO 重击中有追踪转向，AMRR 0.3 仍有位移缩放。原录像招式的实际落点仍待同场景对照。

## 游戏内设置

安装 [SKSE Menu Framework](https://www.nexusmods.com/skyrimspecialedition/mods/120352) 后，进游戏按它的菜单键（默认 F1），打开 **NPC Attack Tracking → 设置**。菜单包含启用开关、判定模式和起手时长、转速、角度及左右覆盖、水平距离和高差、续转方式及时间、方向箭头快捷键。每项都附有用法说明。

选 **应用并保存** 后，设置写入 NPCAttackTracking.ini 并在当前游戏生效，可在菜单中随时重新启用追踪。动作的 HKX 注释仍可覆盖对应选项。菜单会跟随框架字体配置中的 EnableChinese 选用中文或英文。SKSE Menu Framework 是可选依赖，未安装时仍可使用 INI。

## 游戏内方向显示

进入游戏后按 **F8** 开关，默认隐藏。符合追踪条件并开始取样的 NPC 攻击会显示两条世界空间箭头。

- **蓝色**表示 NPC 当前的实际水平朝向。
- **橙色**表示插件当前锁定的目标方向，包含角度范围限制。若最近一次判定没有有效目标，橙色箭头会消失。

判定窗口结束后，橙色箭头会保留最后锁定的方向，便于观察 NPC 实际转向与目标方向之间的差异。显示使用 TrueHUD V3 的调试绘制 API。没有 TrueHUD 时，基础攻击追踪仍可使用。

要改键，在 INI 的 `[Debug]` 段设置 `OverlayHotkey` 为键盘 DirectInput 扫描码。F8 为 66，设为 0 会停用快捷键。旧版 INI 缺少这个字段时默认用 F8。

| 设置 | 默认值 | 含义 |
|---|---|---|
| `Enabled` | 1 | 设为 0 时停用整个插件 |
| `TrackingAngleDegrees` | 180 | 无角度注释动作的总角度，范围 0–360，左右均分 |
| `TrackingRightDegrees` | 按总角度均分 | 可选。取消注释后单独设置右侧角度，范围 0–180 |
| `TrackingLeftDegrees` | 按总角度均分 | 可选。取消注释后单独设置左侧角度，范围 -180–0 |
| `TrackingMode` | `opening` | `opening` 为开头判定，`full` 为全程判定 |
| `OpeningDetectionSeconds` | 0.20 | 开头判定窗口，范围 0–10 游戏秒，支持小数。0 为只在起手判定一次 |
| `TrackingTurnEnd` | `finish` | `duration` 在设定时间到期时停止，`finish` 转到最后一次判定的方向时停止 |
| `TrackingTurnSeconds` | 0.25 | `duration` 模式下，完成判定后继续转向的游戏秒数 |
| `DegreesPerSecond` | 180 | 每秒最大转向角，范围 0–720。0 停止转向；单动作注释允许 0–360 |
| `MaxDistance` | 500 | 最大水平距离，范围 1–2048 游戏单位 |
| `MaxHeightDifference` | 100 | 最大高差，范围 1–1024 游戏单位 |

`opening` 从新攻击开始计时。设置 `OpeningDetectionSeconds=0.20` 时，NPC 在开头 0.20 游戏秒内逐帧更新目标方向，到期后继续转向最后一次判定的方向。窗口内最近一次判定没有合格目标时，当前没有追踪方向。`OpeningDetectionSeconds` 对 `full` 和 HKX 的 `timed` 模式无效。

`full` 在攻击动作有效期间持续读取目标，包含命中和收招。已识别的动画可追踪到 Clip 结束。缺少可识别攻击 Clip 时，按游戏的近战状态判断结束。动作起始朝向始终是角度范围的基准。

## 单个动作的 HKX 注释

角度顺序是**右侧正角、左侧负角**。例如 `60 -30` 表示相对于动作起始朝向，右转最多 60°，左转最多 30°。每侧最多 180°，`0 0` 停用追踪。旧版单数字注释仍按对称总角度解释。

攻击判定注释的时间表示开始取样的动画时间。放在 0 秒时，从动作开始取样。到达注释时间后的第一次角色更新执行判定。

| 注释 | 用法 |
|---|---|
| `NPCAttackTracking 60 -30 opening` | 从注释时间起执行开头判定，持续时间使用 INI |
| `NPCAttackTracking 60 -30 full` | 从注释时间起持续判定到攻击结束 |
| `NPCAttackTracking 60 -30` | 到达注释时间时判定一次。可给同一动作设置多个判定点 |
| `NPCAttackTracking full` | 从注释时间持续判定，沿用全局角度 |

0.6 及更早版本中，单独写角度会继承 INI 判定模式。从 0.7 开始，该写法只在标注时间判定一次。若原动作需要持续判定，可在原角度注释后加 `opening` 或 `full`，并将注释放在 0 秒。

在 HKX 中添加 `NPCAttackTrackingDistance 500`，可将该动作的最大水平判定距离改为 500 游戏单位。建议放在 0 秒，支持 1–2048。它作用于整个动作，适用于开头、全程和各定时判定窗口。同一动作有多条有效距离注释时，使用时间最早的一条。没有有效距离注释时读取 INI 的 `MaxDistance`；高度继续使用 `MaxHeightDifference`。

例如，开头判定的动作只有在取样当时满足距离才会锁定方向。后续按判定结果继续转向时，仍遵循原有的停止规则。

## 定时段

注释所在时间是窗口起点，`timed` 后面的数字是**动画秒数**。可在一个 HKX 中加入多条，每段可设自己的角度。

| HKX 注释时间 | 注释 | 实际判定区间 |
|---:|---|---|
| 0.15 | `NPCAttackTracking 60 -30 timed 0.20` | 0.15 秒起至 0.35 秒前 |
| 0.55 | `NPCAttackTracking 35 -70 timed 0.15` | 0.55 秒起至 0.70 秒前 |

有有效 `timed` 或单次判定注释时，该动作按注释的窗口和判定点取样。窗口重叠时使用开始时间较晚的窗口。单次判定点落在窗口内时，该帧使用单次注释的角度。省略定时注释的角度（例如 `NPCAttackTracking timed 0.20`）时，先读取同一动作显式 `opening` 或 `full` 注释提供的角度，再回退到 INI。所有窗口共用动作开始时记录的朝向。使用 OAR 时，把注释加在 NPC 实际播放的替换 HKX 上。

如果同一片段在两次更新之间跳过整个定时段，下一帧用当时的目标位置补取样。若当前帧已经落在另一个定时段，则使用当前段。补取样后的定时转向预算从跨过旧窗口的时刻起算。

## 判定结束后继续转向

转向可以在判定期间进行。判定结束后，NPC 继续朝最后一次判定出的方向转。动作注释优先覆盖 INI 里的对应设置。以下两条是整段 HKX 的转向设置，建议放在 0 秒。它们的时间戳不会触发判定。

| 注释 | 用法 |
|---|---|
| `NPCAttackTrackingTurn 0.30` | 判定结束后继续转向 0.30 游戏秒。填 0 表示结束后立即停转 |
| `NPCAttackTrackingTurn finish` | 直到转到最后一次判定出的朝向 |

单次起手判定从判定帧开始计算转向时间。开头持续判定则从开头判定窗口结束时起算，`full` 从攻击片段结束时起算。多个 `timed` 窗口各自计算结束后的转向时间。下一窗口一旦开始，就采用该窗口的判定。比如在 0.15 动画秒开启一个 0.20 动画秒的判定窗口，再设置 `NPCAttackTrackingTurn 0.30`，判定在 0.35 动画秒结束，随后继续转向 0.30 游戏秒。

新攻击、受击硬直、倒地和退出战斗会结束旧的转向。带本插件有效注释的攻击片段，以及识别到的 BFCO／MCO 普通攻击和重击片段，都可以独立开启窗口。其他无注释动作使用原版起手和挥击状态。BFCO／MCO 的实际混合和中断时序需要在游戏内核对。

## 分段转速

同一个 HKX 可以添加多条独立的 `NPCAttackTrackingSpeed` 注释。首条速度从动作起手就生效，后续每条从自己的动画时间戳开始生效，直到下一条有效速度注释。只有没有有效速度注释的动作才使用 INI 的 `DegreesPerSecond`。

| HKX 注释时间 | 注释 | 生效区间 |
|---:|---|---|
| 0.20 | `NPCAttackTrackingSpeed 120` | 从动作起手至 0.50 秒前，最大 120°/游戏秒 |
| 0.50 | `NPCAttackTrackingSpeed 180` | 从 0.50 秒起，最大 180°/游戏秒 |

速度范围是 0–360，填 0 时暂停转向。速度注释只调整仍在进行的转向上限。只有一条有效速度注释时，整个动作都使用该转速。

## 游戏内验收

先用无注释动作对照 `opening`、`OpeningDetectionSeconds=0.20` 的开头窗口和 `full`。在挥击途中横移，观察 NPC 在各自的判定窗口内是否更新目标角度。再对照 `Turn 0.30` 和 `Turn finish`，检查窗口结束后何时停转，并在 BFCO／MCO 连段中交替使用带注释的动作。运行日志为 SKSE 日志目录中的 `NPCAttackTracking.log`。

日志中的 `First combat frame` 表示每帧追踪入口已执行，`First BFCO/MCO melee clip` 表示检测到框架攻击片段，`Aim` 记录目标判定和转向预算。`First correction` 记录请求和实际转向角，`Attack window` 汇总判定次数、转向帧数、累计写入角以及下一帧角度变化。

使用 `pwsh -NoProfile -File .\build.ps1` 构建。脚本默认复用本机 KTSB-Rebuild 工具目录，可使用 `-ToolsDirectory` 指定同布局目录。
