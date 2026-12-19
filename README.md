# SurPlay 下载器（C++ / Qt 6）

面向 **PCL CE（Plain Craft Launcher 社区版）** `.minecraft` 目录的 Minecraft 资源下载与安装工具。
**全项目纯 C++**：界面与逻辑用 Qt 6（Widgets / Network / Concurrent）+ Win32 API，无 Python、无 tkinter。

因为 PCL CE 在中国大陆禁用了「Minecraft 下载 / 文件补全 / 整合包安装」，很多版本装完启动不了、加载器识别不出来。这个工具就是来补上这些缺口的。

## 功能

- **下载 Minecraft 原版**：本体 jar、依赖库、资产索引与全部资产对象
- **安装四种加载器**：Fabric / Quilt / Forge / NeoForge，自动挑最新稳定版
- **下载 Modrinth 资源**：Mod、整合包、资源包、光影、数据包
- **文件补全**：按版本 json 逐项校验（大小 + SHA1），补齐 client.jar / 依赖库 / 资产索引 / 资产对象 / natives
- **Java 运行时补全**：按 Mojang 官方 `runtime/<组件>/windows-x64/<组件>` 布局自动下载 Java 17/21/25
- **加载器兼容修正**：自动处理 PCL CE 与 FML 对版本 json 的不同要求（见下）
- **多线程分段下载**：Range 切片并发，每段独立 `.partN`，中断可续传（线程数 32~96 可调）
- **设置**：外观（深色 / 浅色 / 跟随系统）、调试模式（日志面板显隐）
- **任务页**：中断 / 继续 / 删除 / 清空已结束
- **模组详情页**：简介、加载器、可用版本表、一键下载
- **自动更新**：启动时自动检查 GitHub Releases，顶栏「检查更新」可看版本列表并一键更新（下载校验 SHA256 → 自动替换并重启）

## 为什么需要「兼容修正」

| 问题 | 现象 | 处理 |
| --- | --- | --- |
| Forge/NeoForge 版本目录里没有 `<版本ID>.jar` | PCL 判定「文件缺失」→ 想下载 → 地区受限 → 启动被取消 | 补全逻辑按加载器类型分别处理 |
| NeoForge 26.x 的 `version.json` 不含 NeoForge 本体库 | FML 报 `The patched Minecraft jar is missing` | 把 `net.neoforged:neoforge:<ver>:universal` 写进 `libraries` |
| patched 客户端 jar 未带 `Minecraft-Dists` | FML 报 `dev environment Minecraft jar ... out-of-date gradle plugin` | 给 MANIFEST 注入 `Minecraft-Dists: client`，并按 `minecraft-client-patched:<mc>-<neoForm>` 坐标放置 |
| Forge 62 需要打过补丁的客户端 jar | `Field fluid is not private and an instance field` | 把 `forge-<full>-client.jar` 复制成 `<版本ID>.jar`，并移除 json 的 `jar` 字段 |
| Fabric/Quilt 的库只给 maven 根地址 | 下载到的 jar 打不开 | 自行拼接 `根地址 + group/artifact/version/文件名` |
| Fabric/Quilt 的版本列表顺序不单调 | 选中很旧的加载器版本 | 剔除 beta/alpha/rc 后按数字排序取最新 |

> NeoForge 与 Forge 的游戏 jar 策略**正好相反**，代码里分成两条分支，别随手改。

## 编译

环境：Qt 6.11.1 (mingw_64) + MinGW 13.1 + CMake + Ninja，全部位于 `D:\Qt`。

```bash
export PATH="/d/Qt/Tools/mingw1310_64/bin:/d/Qt/Tools/Ninja:/d/Qt/Tools/CMake_64/bin:$PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="D:/Qt/6.11.1/mingw_64" \
      -DCMAKE_CXX_COMPILER="D:/Qt/Tools/mingw1310_64/bin/g++.exe"
ninja -C build
```

产物 `build/SurPlayDownloader.exe`。拷到目标目录后执行：

```bash
windeployqt --release --no-translations <exe>
```

## 目录结构

| 路径 | 作用 |
| --- | --- |
| `src/main.cpp` | 入口（QApplication、主题、MainWindow） |
| `src/mainwindow.*` | 主窗口核心：构造、主题、设置、日志、任务队列 |
| `src/mainwindow_ui.cpp` | 页面构建与导航：顶栏 / 侧栏 / 列表 / 任务 / 详情 / MC 版本详情页 |
| `src/mainwindow_query.cpp` | 搜索 / 详情 / 下载 / 安装动作 |
| `src/mw_helpers.h` | 内部小工具（版本分类、愚人节版本识别等） |
| `src/mainwindow_update.cpp` | 检查更新 / GitHub 版本列表对话框 / 自动更新流程 |
| `src/updater.*` | 更新内核：Releases API、版本比较、下载校验、自替换重启（`--apply-update`） |
| `src/util.*` | SHA1、路径、JSON、HTTP、Java 探测、**ZIP manifest 重写** |
| `src/downloader.*` | 单文件下载与多线程分段下载（SHA1 校验、续传、多源回退） |
| `src/mojang.*` | 版本清单/详情、原版安装、文件补全、Java 运行时补全 |
| `src/loaders.*` | Fabric / Quilt / Forge / NeoForge 安装 + 版本 json 修正 |
| `src/modrinth.*` | Modrinth 搜索与下载 |
| `src/theme.*` | 主题（深色/浅色/跟随系统）与全局 QSS |
| `src/widgets.*` | 自定义控件 |
| `tools/packsfx.cpp` | **单文件打包工具（C++）**：WinRAR SFX |
| `tools/sfx_stub.cpp` | 早期自写外壳存档（已被 Defender 拦，仅留作参考） |

## 单文件打包（用户拿到一个 exe 就能跑）

**结论：用 WinRAR SFX，不要自己写自解压外壳。**

- 自写 Win32 外壳 + `CreateProcessW` 拉起子进程 → Windows Defender 判为投放器，**直接拒绝执行**
- **WinRAR SFX（官方签名模块）** → 正常，静默解压到 `%TEMP%\RarSFX0` → 启动 → 退出后自动清理

staging 目录需包含 `SurPlayDownloader.exe`、`Qt6*.dll`、MinGW 运行库
（`libgcc_s_seh-1.dll` / `libstdc++-6.dll` / `libwinpthread-1.dll`）以及
`platforms/ imageformats/ iconengines/ networkinformation/ styles/ tls/ generic/`。

```powershell
tools\packsfx.exe <staging_dir> <out.exe>
```

（`tools/packsfx.cpp` 编译：`g++ -O2 -std=c++17 -municode -static -o packsfx.exe packsfx.cpp`；
需要本机装有 WinRAR，默认 `C:\Program Files\WinRAR\WinRAR.exe`。）

## 自动更新

- **版本列表来源**：`GET https://api.github.com/repos/EasonFighter/SurPlay-Downloader/releases?per_page=30`
  （含预发布；资产优先取名字带 `Single` 的 `.exe`）。
- **版本比较**：按点分数字逐段比较（`1.0.1.3` > `1.0.0.3`），数字相同则正式版 > 预发布。
- **触发方式**：
  - 启动后 1.5 秒静默检查 → 有更新弹出版本列表对话框（可在「设置 → 启动时自动检查 GitHub 更新」关闭，也可「跳过此版本」）；
  - 顶栏「检查更新」按钮手动打开同一对话框。
- **更新流程**：`updater.cpp` 下载资产到 `%TEMP%\SurPlayUpdate\`（进度条 + 大小 + GitHub `digest` 的 SHA256 校验）→
  启动 `新版本.exe --apply-update <新exe> <目标exe> <旧进程PID>` 辅助进程 → 旧进程退出后覆盖目标 exe 并重新启动。
  全程只用 Win32 API，不依赖 shell / 脚本宿主；单文件 WinRAR SFX 运行时自动定位外层 exe。
- **发布新版本**：改 `CMakeLists.txt` 的 `APP_VERSION_STR` 与 `project(VERSION)` → 编译 → 建 tag `vX.Y.Z-beta`
  并上传 `.exe` 资产（名字带 `Single` 优先）。

## 历史

- **1.0.0.1**：从原 Python/tkinter 版重构为 C++/Qt 6，界面布局保持一致；深色模式 + 圆角按钮
- **1.0.0.2**：设置对话框、多线程分段下载、任务管理、模组详情页、MC 版本折叠分组
- **1.0.0.3**：MC 版本双击进详情页选加载器
- **1.0.1.x**：细节完善（版本号见 `CMakeLists.txt` 的 `APP_VERSION_STR`）
- **1.0.1.3**：自动更新：GitHub Releases 版本列表、启动自动检查、下载校验、自动替换重启

## 已知限制

- OptiFine 仅做可用性检测（其安装器是 GUI 程序，无法无界面安装）；建议改用 Sodium / Iris
