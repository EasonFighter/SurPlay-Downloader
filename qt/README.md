# SurPlay 下载器 · Qt 版（1.0.0.2 Beta）

原 Python/tkinter 版本的 C++/Qt 重构，**界面布局保持一致**，但改用 Qt 原生（Windows vista 风格）控件，不再自绘主题。

## 环境

本机已在用：Qt 6.11.1 (mingw_64) + MinGW 13.1 + CMake + Ninja，全部位于 `D:\Qt`。

## 编译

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

## 结构

| 文件 | 作用 |
| --- | --- |
| `src/util.*` | SHA1、路径、JSON、同步 HTTP、Java 探测、**ZIP manifest 重写** |
| `src/downloader.*` | 单文件下载（SHA1 校验、已存在跳过、多源回退） |
| `src/mojang.*` | 版本清单/详情、原版安装、文件补全、Java 运行时补全 |
| `src/loaders.*` | Fabric / Quilt / Forge / NeoForge 安装 + 版本 json 修正 |
| `src/modrinth.*` | Modrinth 搜索与下载 |
| `src/mainwindow.*` | 界面（侧栏 / 搜索 / 结果表 / 任务表 / 日志 / 补全对话框） |

## 与原 Python 版的对应关系

- 下载器用 `QNetworkAccessManager`（每线程一个实例）+ `QtConcurrent::blockingMap` 并发，取代 Python 的 `ThreadPoolExecutor`
- Forge/NeoForge 安装器改用官方参数 **`--mirror`** 指向 BMCLAPI，**不再需要改写安装器 jar 内的 URL**
- NeoForge 仍需要给 patched 客户端 jar 注入 `Minecraft-Dists: client`，用 `rewriteJarManifest()` 做最小 ZIP 重写（只替换 MANIFEST，其余条目按原压缩数据整段复制，无需 zlib）
- 界面里 `MoJang 源 + Modrinth`、侧栏分组、分类胶囊、结果表列（名称/简介/分类版本/来源/下载量）、安装到版本行、进度条、日志区均与旧版一致

## 1.0.0.2 新增

- **设置对话框**：外观（深色 / 浅色 / 跟随系统）、调试模式（决定日志面板显隐）、下载线程 32~96（默认 64）
- **多线程分段下载**：按 Range 切片并发，每段独立 `.partN`，中断保留分段可续传
- **任务页可管理**：中断 / 继续 / 删除 / 清空已结束
- **模组详情页**：简介、加载器、可用版本表、一键下载
- **MC 版本可折叠分组**：顶层按大版本系列，子项为 原版 / fabric / quilt / forge / neoforge
- 筛选优先：版本命中排前并展开，加载器命中排在子项首位
- 窗口缩至 1040×640；日志默认隐藏；侧栏分组标题改为整块底色白字
- 启动即进入 Minecraft 栏并自动加载版本列表（加载中进度条转圈）
- Modrinth 单次返回 25 → 50 条

## 单文件打包（用户拿到一个 exe 就能跑）

**结论：用 WinRAR SFX，不要自己写自解压外壳。**

| 方案 | 结果 |
| --- | --- |
| 自写 Win32 外壳 + `CreateProcessW` 拉起子进程 | Windows Defender 判定为投放器，**直接拒绝执行**（Permission denied） |
| 自写外壳但只解压不启动 | 能跑（说明是行为判定，不是 PE 损坏） |
| **WinRAR SFX（官方签名模块）** | **正常，静默解压到 %TEMP% 并自动启动** |

打包（需要本机安装 WinRAR）：

```bash
python tools/pack_sfx_rar.py <staging_dir> <out.exe>
```

staging 目录里应包含 `SurPlayDownloader.exe`、`Qt6*.dll`、MinGW 运行库
（`libgcc_s_seh-1.dll` / `libstdc++-6.dll` / `libwinpthread-1.dll`）以及
`platforms/ imageformats/ iconengines/ networkinformation/ styles/ tls/ generic/`。

SFX 行为：静默解压到 `%TEMP%\RarSFX0` → 启动 → 退出后自动清理。
（`tools/sfx_stub.cpp` + `tools/pack_sfx.py` 是自写外壳的存档，保留作参考，别用于发布。）

## 已知限制

- OptiFine 仍只做可用性提示（其安装器是 GUI 程序，无法无界面安装）
