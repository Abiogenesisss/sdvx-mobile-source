<h1 align="center">SDVX ∇ MOBILE</h1>

<p align="center">《SOUND VOLTEX》第七代 NABLA 的非官方 Android 竖屏复现项目</p>

<p align="center">
  <img alt="Android 8.0 及以上，64 位 ARM" src="https://img.shields.io/badge/Android-8.0%2B_%C2%B7_arm64-2E765C?style=flat&amp;logo=android&amp;logoColor=white&amp;labelColor=303944">
  <img alt="OpenGL ES 3.2" src="https://img.shields.io/badge/OpenGL_ES-3.2-456787?style=flat&amp;labelColor=303944">
  <a href="LICENSE"><img alt="MIT 许可证" src="https://img.shields.io/badge/License-MIT-655B86?style=flat&amp;labelColor=303944"></a>
</p>

<p align="center">
  <a href="docs/BUILD.md">Windows 构建指南</a> ·
  <a href="docs/INCREMENTAL.md">曲目与角色增量包安装说明</a>
</p>

## 项目现状

当前版本已复现部分街机界面与演出，支持领航员切换、选曲、打歌和本地成绩结算。APK 在 Windows 上使用自备的 HDD 数据构建，已验证的 HDD 版本为 `2026101300`。

### 游玩模式

当前源码的 8 个模式中，6 个已接入本地玩法。FRIEND 和 SINGLE BATTLE 尚未开放。下表按菜单顺序排列。支付使用本地模拟余额或投币。

| 模式 | 进度 | 当前可用内容 |
| --- | --- | --- |
| BLASTER | 已接入本地挑战 | BLASTER START 保证 4 首，含第 4 首 EX TRACK。可选普通曲目或进入 BLASTER GATE 挑战，进度随本地档案保存。 |
| SKILL ANALYZER（段位检定） | 已接入，需备齐课程曲目 | 支持选课、连续考核、成绩结算和段位称号切换。只列出谱面齐全的课程，默认内置曲目不足以组成完整课程，需用[增量包](docs/INCREMENTAL.md)补齐。 |
| PREMIUM TIME（限时游玩） | 已接入 | 10 分钟自由选曲，支持中途结束、快速重试和自动重试。 |
| NORMAL（普通游玩） | 已接入 | LIGHT START 可玩 1～3 首，失败后结束。STANDARD START 保底 3 首，手动通过第 3 首可进 EX TRACK。 |
| FRIEND（店内好友匹配） | 未接入 | 仅显示菜单入口，无法组队。 |
| MEGAMIX BATTLE（混音对战） | 已接入离线 CPU 对战 | 支持 ONLINE 房号输入、LOCAL 等待、先后手抽签、12 轮混音、过门换曲和 EXCEED GEAR。两条路线均由 CPU 补位。 |
| ARENA BATTLE（竞技场对战） | 已接入离线 CPU 对战 | 1 人对 3 名 CPU，四席各选一曲。支持普通场、ULTIMATE、积分制和总分制。 |
| SINGLE BATTLE（单人对战） | 未接入 | 可查看支付选项，尚不能开始对战。 |

**BLASTER GATE 是可选挑战。** 普通选曲保留原有可玩范围，挑战进度单独保存。BLASTER START 可直接挑战，STANDARD START 在 BLASTER ENERGY 满 100% 时可挑战一次。文件夹只显示本机有谱面且尚未达成的[活动目标](docs/BUILD.md#blaster-gate-曲目数据)。VARIANT GATE 和 VARIANT POWER 尚未接入。

### 操作与联机

| 功能 | 当前状态 |
| --- | --- |
| 触屏与激光判定 | 菜单支持触控。打歌时触屏操作仍不稳定，激光判定存在偏差。 |
| Type-C 手台 | 可控制菜单，打歌时输入延迟较高，难以正常游玩。 |
| 刷卡与联机 | 实体刷卡和联机游玩尚未接入。 |

## 许可

项目自有代码和文档采用 [MIT 许可证](LICENSE)。游戏素材、商标及第三方 SDK 的权利归各自权利人所有。仓库附带的启动图标和触屏按键图不在 MIT 授权范围内。
