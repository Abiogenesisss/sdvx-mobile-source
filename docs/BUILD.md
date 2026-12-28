# Windows 构建指南

在 Windows x64 上用自备的 HDD 构建 Android 手机 APK。项目内的 Python 工具负责从 HDD 提取和整理素材，APK 由现有的 Gradle、CMake 和 Android NDK 构建。以下命令在 PowerShell 中运行。

## 1. 下载工具和源码

安装 [Git for Windows](https://git-scm.com/downloads/win)、[Python 3.13 x64](https://www.python.org/downloads/windows/) 和 [Visual Studio C++ Build Tools](https://visualstudio.microsoft.com/visual-cpp-build-tools/)。Python 安装时启用 `py` 启动器；Build Tools 选择“使用 C++ 的桌面开发”，包含 MSVC x64/x86 和 Windows SDK。编译音频库会用到 Git 的 `bash.exe`，请将 Git 安装目录下的 `bin` 加入 PATH。

克隆源码，在仓库根目录创建本项目专用的工具目录。示例使用纯英文路径。

```powershell
git clone https://github.com/Abiogenesisss/sdvx-mobile-source.git D:\src\sdvx-mobile-source
Set-Location D:\src\sdvx-mobile-source
$env:SDVX_TOOLCHAIN = 'D:\Dev\sdvx-source-tools'
New-Item -ItemType Directory -Force -Path $env:SDVX_TOOLCHAIN | Out-Null
```

下载并解压下列工具和 SDK。表中路径均相对于 `$env:SDVX_TOOLCHAIN`。

| 下载 | 解压位置与所需文件 |
| --- | --- |
| [JDK 17（Windows x64）](https://adoptium.net/temurin/releases/?version=17) | `jdk-17/bin/java.exe` |
| [Gradle 8.13（Binary）](https://services.gradle.org/distributions/gradle-8.13-bin.zip) | `gradle-8.13/bin/gradle.bat` |
| [Android SDK Command-line Tools（Windows）](https://developer.android.com/studio#command-tools) | `android-sdk/cmdline-tools/latest/bin/sdkmanager.bat` |
| [Live2D Cubism SDK for Native 5-r.5](https://www.live2d.com/en/sdk/download/native/) | 按厂商条款获取，解压到 `native-deps/CubismSdkForNative-5-r.5/`，保留 `Core/`、`Framework/` 和许可文件。 |
| [BASS 和 BASS_FX（Android 版）](https://www.un4seen.com/) | 分别解压到 `native-deps/bass/` 和 `native-deps/bass-fx/`，保留头文件和 arm64-v8a 库。 |

## 2. 安装 Android 组件和素材提取工具

```powershell
. .\tools\Enter-AndroidDev.ps1
sdkmanager.bat --sdk_root="$env:ANDROID_HOME" --licenses
sdkmanager.bat --sdk_root="$env:ANDROID_HOME" 'platform-tools' 'platforms;android-36' 'build-tools;36.0.0' 'ndk;28.2.13676358' 'cmake;3.22.1'
& .\tools\Install-SourceTools.ps1 -Toolchain $env:SDVX_TOOLCHAIN
```

最后一条命令会创建独立 Python 环境，安装素材解析库和 Windows 版 FFmpeg。首次构建时，脚本会自动下载 SDL3 等原生依赖。

## 3. 指定 HDD，构建 APK

选择包含 `data/others/music_db.xml` 和 `modules/soundvoltex.dll` 的 `contents` 目录。当前已适配 HDD 版本 `2026101300`，纯净版和带第三方启动器的目录都可使用。

```powershell
& .\tools\Build-FromHDD.ps1 -Hdd 'E:\KFC\contents' -Toolchain $env:SDVX_TOOLCHAIN
```

脚本先提取素材，再编译并签名。生成的 arm64-v8a 调试包位于 `development/android-native/build/outputs/apk/debug/sdvx-android-native-debug.apk`。

默认按[内置曲目清单](SONGS.md)提取本地可用曲目。要指定曲目，可在命令末尾加 `-SongIds 1,2,3`。只需提取素材时加 `-PrepareOnly`；之后可在相同工具环境中运行 `& .\tools\Build-SDVX.ps1` 生成 APK。

需要在手机上追加歌曲或领航员时，请使用对应 APK 制作增量包。[增量包制作与安装](INCREMENTAL.md)

### BLASTER GATE 曲目数据

构建工具会在 `contents` 的同级目录下查找 `asphyxia/plugins/sdvx@asphyxia/data/nbl.ts`。如果本地服务数据另存，可在 `Build-FromHDD.ps1` 命令后加 `-ServiceData 'E:\path\to\nbl.ts'`。没有七代 BLASTER GATE 事件数据时，BLASTER START 仍可游玩四首普通曲目，选曲页不显示空的挑战文件夹。

挑战目标取自事件登记的谱面与实际安装内容。通关后取得当前及下位目标谱面。BLASTER PASS 有效时，有评级的手动游玩也可取得对应目标。累计次数按曲目共用，达到事件规定次数时取得该曲剩余目标。AUTO 预览不计入进度。

### MEGAMIX BATTLE 素材

混音对战使用同一套曲目和增量包。先由曲目工具生成 `songs/library.json`，再由 `tools/prepare-graphics.py` 调用以下两个导出工具。

- `prepare-megamix-audio.py` 读取 `data/sound/automa/waves/wave_info_megamix_20260915.xml`。输出 `songs/megamix/segments.json` 与原盘 99004 过门音源 `songs/megamix/loops.s3v`。分段表覆盖扩展曲库，实际可选范围取决于已经安装的谱面、歌曲和封面。
- `prepare-megamix-ui.py` 接受 `data/graphics/ver07` 和项目的 `src/main/assets`，导出匹配方式、房号键盘、等待与抽签、选曲、手元、对战、结算、85 号背景和 NEXT AREA 共用封面。共用的 `prepare-cabinet-afp.py` 负责从 READY 导出 `megamix_out`。Gradle 合并资源时会保留 `music/megamix`。匹配、操作和回合音由图形准备入口的音频步骤导出。

Android 端在双方曲单确认、开始 NEXT AREA 时准备本局片段、判定数据和舞台图形。资源就绪后进入 READY，再显示先后攻提示。播放当前回合时，后台准备下一轮可选的过门和正文。每次过门共 32 拍，前 16 拍保持原速，后 16 拍过渡到下一段的折算速度。变速、尾音均衡和压缩使用现有 BASS_FX，音色和瞬态可能与街机不同。无需 Windows 试验场或额外音频插件。

### ARENA BATTLE 素材

`tools/prepare-graphics.py` 会在共用的对战资源之后运行 `prepare-arena-ui.py`，从七代 `data/graphics/ver07` 导出投票、三席血条、排名和个人胜负演出到 `src/main/assets/arena`。匹配窗口、六位数字键盘、CPU 头像和音效复用混音资源。原版 `hud_score_ex` 随 `compile-hud.py` 导出，启用 EX 分时由 `hud_main` 同时显示普通分和 EX 分。从已有的图形目录增量更新时，也要更新该 HUD。

对战使用现有的本地曲库和 VOX 文件。普通场改打其他难度时，舞台在原有的曲目预载任务里读取 CPU 的谱面。双方共用同一条音乐时钟。无需额外音源或匹配服务。

## 4. 单独运行双级 FX 音频回归测试

在仓库根目录运行。需要主机用 C++20 编译器和 nlohmann/json 头文件；用 MSVC 时请打开 Visual Studio 开发者终端。

```powershell
python -B .\tools\test_stage_audio.py --cxx cl
```

也可以指定 `--cxx clang++` 或 `--cxx g++`。如果不使用 Windows 工具链中的 nlohmann/json，可用 `--json-include` 指定包含 `nlohmann/json.hpp` 的目录。测试只编译备谱、判定和 DSP 代码，使用合成音频和谱面，无需 HDD、Android SDK 或 APK。

## 原生代码目录

Android 入口在 [cpp/platform/main.cpp](../development/android-native/src/main/cpp/platform/main.cpp)。下表路径相对于 [src/main/cpp](../development/android-native/src/main/cpp)。新增实现文件时，在同目录的 `CMakeLists.txt` 里登记。

| 要改的内容 | 位置 |
| --- | --- |
| 登录、选曲、支付和场次切换 | `cabinet/` 下的 `entry_room.cpp`、`songs.cpp`、`session.cpp`。档案在 `profile.cpp`，成绩和段位在 `results.cpp`。 |
| 菜单画面和交互 | `cabinet/views/` 绘制页面，`cabinet/ui.cpp` 处理控件，`input.cpp` 和 `actions.cpp` 分别处理输入和业务动作。 |
| 两种离线对战 | `battle/matching.cpp` 和 `battle/score.cpp` 提供共用匹配和 CPU 计分。模式专属逻辑在 `battle/arena/` 和 `battle/megamix/`。 |
| 谱面、判定和 FX | `chart/` 负责 VOX、备谱和实时判定，`audio/chart_dsp.cpp` 处理音频块，`audio/audio.cpp` 管理 BASS 播放。 |
| 打歌画面和演出 | `stage/prepare.cpp` 准备资源，`stage/stage.cpp` 更新时钟和输入，`playfield.cpp` 绘制轨道和手台，`presentation.cpp` 管理图层顺序与 HUD，`scene.cpp` 负责背景。 |
| 领航员与底层支持 | `crew/` 负责角色和语音调度，`graphics/` 负责 GLES、AFP 和共用控件，`assets/` 读取资源归档，`platform/` 接入 Android 和 SDL。 |

菜单和舞台通过 [game.h](../development/android-native/src/main/cpp/game.h) 中的 `Selection`、`PlayOptions` 和 `Result` 交接。两种对战共用舞台的输入、判定和光效。构建工具把本地生成的舞台注册表与登录公告写入 `cpp/generated/`，这些数据不随源码提交。
