# SurPlay 下载器 · Qt 版（1.0.0.1 Beta）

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

## 已知限制

- 尚未做深色主题（故意保留 Qt 原生观感）
- OptiFine 仍只做可用性提示（其安装器是 GUI 程序，无法无界面安装）
