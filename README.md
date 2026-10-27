# SurPlay 下载器

> **C++/Qt 版（1.0.0.3 Beta）已上线**：界面布局与 Python 版一致，Qt 原生控件，
> 支持深色/浅色/跟随系统、圆角按钮、多线程分段下载、任务中断续传、模组详情页。
> 源码在 [`qt/`](qt/)，Release 里的 **单文件 exe** 下载后双击即可运行（无需 DLL）。
> 下面这份说明对应 Python 版（0.4.1.3，仍在维护）。

一个面向 **PCL CE（Plain Craft Launcher 社区版）** 用户目录的 Minecraft 资源下载与安装工具。图形界面基于 tkinter，单文件 EXE 分发。

因为 PCL CE 在中国大陆禁用了「Minecraft 下载 / 文件补全 / 整合包安装」，很多版本装完启动不了、加载器识别不出来。这个工具就是来补上这些缺口的。

## 功能

- **下载 Minecraft 原版**：本体 jar、依赖库、资产索引与全部资产对象
- **安装四种加载器**：Fabric / Quilt / Forge / NeoForge，自动挑最新稳定版
- **下载 Modrinth 资源**：Mod、整合包、资源包、光影、数据包
- **文件补全**：按版本 json 逐项校验（大小 + SHA1），补齐 client.jar / 依赖库 / 资产索引 / 资产对象 / natives
- **Java 运行时补全**：按 Mojang 官方 `runtime/<组件>/windows-x64/<组件>` 布局自动下载 Java 17/21/25
- **加载器兼容修正**：自动处理 PCL CE 与 FML 对版本 json 的不同要求（见下）

## 为什么需要「兼容修正」

实测出来的坑，都已在代码里自动处理：

| 问题 | 现象 | 处理 |
| --- | --- | --- |
| Forge/NeoForge 版本目录里没有 `<版本ID>.jar` | PCL 判定「文件缺失」→ 想下载 → 地区受限 → 启动被取消（`CancelledException`） | 补全逻辑会按加载器类型分别处理 |
| NeoForge 26.x 的 `version.json` 不含 NeoForge 本体库 | FML 报 `The patched Minecraft jar is missing` | 把 `net.neoforged:neoforge:<ver>:universal` 写进 `libraries` |
| patched 客户端 jar 未带 `Minecraft-Dists` | FML 报 `dev environment Minecraft jar ... out-of-date gradle plugin` | 给 MANIFEST 注入 `Minecraft-Dists: client`，并按 `minecraft-client-patched:<mc>-<neoForm>` 坐标放置 |
| Forge 62 需要打过补丁的客户端 jar | `Field fluid is not private and an instance field` | 把 `forge-<full>-client.jar` 复制成 `<版本ID>.jar`，并移除 json 的 `jar` 字段 |
| Fabric/Quilt 的库只给 maven 根地址 | 下载到的 jar 打不开（`BadZipFile`） | 自行拼接 `根地址 + group/artifact/version/文件名` |
| Fabric/Quilt 的版本列表顺序不单调 | 选中很旧的加载器版本 | 剔除 beta/alpha/rc 后按数字排序取最新 |

> NeoForge 与 Forge 的游戏 jar 策略**正好相反**，代码里分成两条分支，别随手改。

## 使用

1. 下载 Release 里的 `SurPlay下载器.exe`，双击运行
2. 选择 `.minecraft` 目录（默认 `E:\Eason(单独版)\cm\CE\.minecraft`，可自行修改）
3. 「版本」填 MC 版本号，「加载器」选 原版 / Fabric / Quilt / Forge / NeoForge
4. 点「搜索」→ 选中条目 → 下载安装
5. 安装完成后会自动做文件补全与 Java 运行时补全，之后回 PCL CE 直接启动

标题栏的「文件补全」按钮可对已安装版本单独执行补全（修历史遗留的坏实例）。

### Java 要求

| 加载器 / 版本 | Java |
| --- | --- |
| MC 1.20.5 及以下 | 17+ |
| MC 1.21.x / NeoForge 21.x | 21+ |
| MC 26.1+ / NeoForge 26.x / Forge 62.x | 25+ |

找不到满足要求的 Java 时，程序会提示两种解决办法；也可以直接让「文件补全」自动下载。

## 自行打包

```bash
# 需要 Python 3.9 + tkinter（Windows 官方安装包自带）
pip install pyinstaller pillow
pyinstaller --clean "SurPlay下载器.spec"
```

产物在 `dist/SurPlay下载器.exe`（单文件）。

> 注意：**不要**用没有 tkinter 的 Python 打包，否则启动会报 `No module named 'tkinter'`。

## 说明

- 本工具只做文件的**下载与摆放**，不含任何游戏文件，也不修改/绕过登录校验
- 游戏本体与模组版权归各自作者所有，请通过官方渠道购买正版
- 需要正版账号才能进入正版服务器；单机请使用启动器的离线账户
