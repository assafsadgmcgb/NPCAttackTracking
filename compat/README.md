# AMRR 0.3 可选兼容补丁

适用于 Skyrim SE 1.5.97 的 AMRR 0.3 分段版。上游基线为 [D7ry/AnimationMotionRevolution 0940adf](https://github.com/D7ry/AnimationMotionRevolution/commit/0940adf4a44b4970752c71ee41f7f0c90805b93f)。

引擎以区间首尾两个样本之差计算根位移。相邻区间可能重叠。补丁让起点推进持久状态，终点在该状态的副本上求值，减少因首尾状态互相覆盖而重复初始化的情况。真实的采样起点回退仍可触发重置。原 AMRR 的分段运动扭曲与边缘保护继续生效。

在 MO2 中将可选 ZIP 放在原 AMRR 模组之后，使兼容 DLL 生效。继续使用原 AMRR INI。NPC 攻击位移随朝向调整及 Block Cancel Fix 兼容在 [NPC Attack Tracking 主分支](https://github.com/assafsadgmcgb/NPCAttackTracking/tree/main) 提供。

[下载 AMRR 0.3 可选兼容包](https://github.com/assafsadgmcgb/NPCAttackTracking/raw/refs/heads/amr/package/AMRR-0.3-Paired-Samples-Skyrim-1.5.97-optional.zip)

[源码补丁](AMR-0940adf-paired-samples.patch) · [MIT 许可](AMR-LICENSE.txt)
