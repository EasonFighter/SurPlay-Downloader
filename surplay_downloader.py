#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
SurPlay 资源下载器 —— 独立 Windows 工具

作用
----
PCL2 / PCL CE 已在中国大陆地区移除「游戏本体下载 / 安装 / 文件补全」
等功能。本工具是独立程序，不改动 PCL CE 本体，通过公开 API 检索并
下载资源，再按 PCL CE 的目录结构安装到指定游戏版本。

支持的内容
----------
  · Mod            → versions/<ver>/mods/
  · 资源包         → versions/<ver>/resourcepacks/
  · 光影         → versions/<ver>/shaderpacks/
  · 数据包         → versions/<ver>/config/ 或 存档 datapacks/
  · 整合包(Modpack)→ 导入为新的游戏版本目录
  · MC 版本本体  → 需要正版账号，工具仅提供下载入口

数据源（均为公开 API）
----------------------
  · Modrinth  : https://api.modrinth.com/v2   （完全开放）
  · CurseForge: https://api.curseforge.com/v1 （需 API Key，可选）
  · Mojang    : https://piston-meta.mojang.com

界面
----
  深色主题，中文。左侧选类型，中间搜索结果，右侧日志与进度。

使用提示
--------
  · 游戏目录请指向 PCL CE 的 .minecraft（默认已填好）
  · MOD 类资源会装到所选「目标版本」的隔离目录
  · 需要正版授权才能合法下载与游玩 MC 本体

本工具仅做资源检索与下载安装，不涉及任何破解或绕过技术保护措施。
"""

import json
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import urllib.parse
import urllib.request
import urllib.error
import zipfile
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

import tkinter as tk
from tkinter import ttk, messagebox, filedialog

try:
    from PIL import Image, ImageTk
    HAS_PIL = True
except Exception:
    HAS_PIL = False

# --------------------------------------------------------------- 常量
MODRINTH_API = "https://api.modrinth.com/v2"
CURSEFORGE_API = "https://api.curseforge.com/v1"
MOJANG_MANIFEST = "https://piston-meta.mojang.com/mc/game/version_manifest_v2.json"
LIBRARIES_URL = "https://libraries.minecraft.net/"
LIBRARIES_MIRROR = "https://bmclapi2.bangbang93.com/maven/"
ASSETS_URL = "https://resources.download.minecraft.net/"
ASSETS_MIRROR = "https://bmclapi2.bangbang93.com/assets/"
# Java 运行时（PCL CE 在大陆无法自动下载 Java，需 SurPlay 补上）
JAVA_RUNTIME_INDEX = ("https://launchermeta.mojang.com/v1/products/java-runtime/"
                      "2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json")
JAVA_RUNTIME_MIRROR = ("https://bmclapi2.bangbang93.com/v1/products/java-runtime/"
                       "2ec0cc96c44e5a76b9c8b7c39df7210883d12871/all.json")
JAVA_PLATFORM = "windows-x64"

UA = "SurPlayDownloader/1.0"
DEFAULT_MC_DIR = Path(r"E:\Eason(单独版)\cm\CE\.minecraft")

# 类型 -> (显示名, Modrinth project_type, 安装子目录)
KINDS = [
    ("Mod", "mod", "mods"),
    ("整合包", "modpack", None),
    ("资源包", "resourcepack", "resourcepacks"),
    ("光影", "shader", "shaderpacks"),
    ("数据包", "datapack", None),
    ("MC版本", None, None),
]

# PCL CE 风格配色
COLORS = {
    "bg": "#1e1e1e",        # 内容区底色
    "sidebar": "#2b2b2b",   # 左侧导航栏
    "panel": "#252525",     # 卡片
    "card": "#303030",      # 输入框 / 次级块
    "hover": "#3a3a3a",
    "header": "#3b82f6",    # 顶部蓝
    "accent": "#4a9eff",
    "accent2": "#3ad29f",
    "text": "#e8e8e8",
    "muted": "#8f8f8f",
    "border": "#3a3a3a",
    "danger": "#ff6b6b",
    "warn": "#ffb84a",
}

# MC 版本分类：愚人节版本按已知 id 精确匹配（转小写比较）
APRIL_FOOLS = {
    "15w14a", "1.rv-pre1", "3d shareware v1.34", "20w14infinite",
    "22w13oneblockatatime", "23w13a_or_b", "24w14potato",
    "25w14craftmine", "26w14a",
}
MC_CATEGORIES = ["全部", "正式版", "快照版", "远古版", "愚人节版"]


def mc_category_of(vid: str, vtype: str) -> str:
    low = (vid or "").lower()
    if low in APRIL_FOOLS:
        return "愚人节版"
    if vtype == "release":
        return "正式版"
    if vtype == "snapshot":
        return "快照版"
    if vtype in ("old_beta", "old_alpha"):
        return "远古版"
    return "其他"

FONT = "Microsoft YaHei UI"
FS = 10          # 正文字号
FS_SM = 9        # 小字
FS_TITLE = 13    # 标题字号


# --------------------------------------------------------------- HTTP
def http_get(url, headers=None, timeout=60, retries=4):
    hdrs = {"User-Agent": UA}
    if headers:
        hdrs.update(headers)
    last = None
    for i in range(retries):
        try:
            req = urllib.request.Request(url, headers=hdrs)
            with urllib.request.urlopen(req, timeout=timeout) as r:
                return r.read()
        except (urllib.error.URLError, urllib.error.HTTPError, OSError) as e:
            last = e
            if i < retries - 1:
                time.sleep(1.5 * (i + 1))
    raise RuntimeError(str(last) if last else "unknown error")


def http_json(url, **kw):
    return json.loads(http_get(url, **kw).decode("utf-8"))


# --------------------------------------------------------------- Modrinth
def mr_search(query, ptype, mcver=None, loader=None, limit=25):
    facets = [[f"project_type:{ptype}"]]
    if mcver:
        facets.append([f"versions:{mcver}"])
    if loader:
        facets.append([f"categories:{loader}"])
    params = {
        "query": query,
        "facets": json.dumps(facets),
        "limit": str(limit),
        "index": "relevance",
    }
    url = f"{MODRINTH_API}/search?" + urllib.parse.urlencode(params)
    d = http_json(url, timeout=40)
    return d.get("hits", []) or []


def mr_project(project_id):
    """项目详情：标题 / 简介 / 下载量 / 更新时间"""
    url = f"{MODRINTH_API}/project/{urllib.parse.quote(str(project_id), safe='')}"
    return http_json(url, timeout=40)


def mr_versions(project_id, mcver=None, loader=None):
    params = {}
    if mcver:
        params["game_versions"] = json.dumps([mcver])
    if loader:
        params["loaders"] = json.dumps([loader])
    url = f"{MODRINTH_API}/project/{urllib.parse.quote(str(project_id), safe='')}/version"
    if params:
        url += "?" + urllib.parse.urlencode(params)
    try:
        return http_json(url, timeout=40) or []
    except Exception:
        return []


def pick_file(versions, prefer_loader=None, prefer_mcver=None, prefer_release=True):
    """从版本列表里挑一个最合适的文件。"""
    if not versions:
        return None, None, None
    cands = []
    for v in versions:
        files = v.get("files") or []
        # 主文件优先
        prim = next((f for f in files if f.get("primary")), None) or (files[0] if files else None)
        if not prim:
            continue
        cands.append((v, prim, files))
    if not cands:
        return None, None, None

    def score(item):
        v, prim, files = item
        s = 0
        if prefer_release and v.get("version_type") == "release":
            s -= 100
        if prefer_loader and prefer_loader in (v.get("loaders") or []):
            s -= 50
        if prefer_mcver and prefer_mcver in (v.get("game_versions") or []):
            s -= 30
        return s

    cands.sort(key=score)
    v, prim, files = cands[0]
    return v, prim.get("url"), prim.get("filename") or f"{v.get('project_id')}-{v.get('version_number')}.jar"


# --------------------------------------------------------------- CurseForge
def cf_headers(api_key):
    if not api_key:
        return None
    return {"X-API-KEY": api_key, "Accept": "application/json"}


def cf_search(query, api_key, class_id=6, mcver=None, limit=25):
    h = cf_headers(api_key)
    if not h:
        return []
    params = {
        "gameId": "432",
        "classId": str(class_id),
        "searchFilter": query,
        "pageSize": str(limit),
    }
    if mcver:
        params["gameVersion"] = mcver
    url = f"{CURSEFORGE_API}/mods/search?" + urllib.parse.urlencode(params)
    try:
        d = http_json(url, headers=h, timeout=40)
        return d.get("data", []) or []
    except Exception:
        return []


# --------------------------------------------------------------- Mojang
def mojang_versions():
    return http_json(MOJANG_MANIFEST, timeout=40).get("versions", []) or []


def mojang_version_detail(url):
    return http_json(url, timeout=40)


def _java_version(java_exe):
    """返回 java 的主版本号（21.0.5 -> 21；1.8.0 -> 8）；取不到返回 0"""
    try:
        out = subprocess.run([java_exe, "-version"], capture_output=True,
                             text=True, timeout=10)
        txt = (out.stdout or "") + (out.stderr or "")
        m = re.search(r'version "([^"]+)"', txt)
        if m:
            v = m.group(1).split(".")
            if v[0] == "1" and len(v) > 1:
                return int(v[1])
            return int(v[0])
    except Exception:
        pass
    return 0


def find_java(min_ver: int = 0):
    """探测可用 Java：PATH → JAVA_HOME → .minecraft/runtime → PCL CE runtime。
    min_ver 指定最低主版本（NeoForge 需 21+，Forge 需 17+）。
    优先返回满足条件的最高版本；若没有满足的，退回任意可用 Java。"""
    cands = []
    try:
        w = shutil.which("java")
        if w:
            cands.append(w)
    except Exception:
        pass
    jh = os.environ.get("JAVA_HOME")
    if jh:
        cands.append(os.path.join(jh, "bin", "java.exe"))
        cands.append(os.path.join(jh, "bin", "java"))
    appdata = os.environ.get("APPDATA")
    if appdata:
        rt = Path(appdata) / ".minecraft" / "runtime"
        if rt.exists():
            for name in ("java.exe", "javaw.exe"):
                for p in rt.rglob(name):
                    cands.append(str(p))
    for base in (DEFAULT_MC_DIR / "runtime", DEFAULT_MC_DIR.parent / "runtime"):
        if base.exists():
            for p in base.rglob("java.exe"):
                cands.append(str(p))
    scored = []
    for c in cands:
        if c and os.path.isfile(c):
            v = _java_version(c)
            if v >= min_ver:
                scored.append((v, c))
    if not scored and min_ver:
        # 没有满足最低版本的，退回任意可用 Java（让 installer 自己报错更直观）
        for c in cands:
            if c and os.path.isfile(c):
                scored.append((_java_version(c), c))
    if scored:
        scored.sort(reverse=True)
        return scored[0][1]
    return None


def pick_latest_stable(versions):
    """从版本号列表里挑最新的稳定版（排除 beta/alpha/rc）。
    Fabric/Quilt 的 meta 返回顺序并不保证递增，必须自己按数字排序。"""
    def key(v):
        parts = []
        for seg in re.split(r"[.+\-]", v):
            m = re.match(r"^(\d+)", seg)
            if m:
                parts.append(int(m.group(1)))
            elif seg:
                parts.append(0)
        return tuple(parts)
    cands = [v for v in versions
             if not any(k in v.lower() for k in ("beta", "alpha", "rc", "snapshot"))]
    pool = cands or list(versions)
    return max(pool, key=key)


def neoforge_prefix(game: str) -> str:
    """NeoForge 版本线前缀：1.21.11 -> 21. （按 MC 次版本号，不用补丁号）
    1.21.x 的 NeoForge 线是 21.1.x，1.26.x 是 26.3.x，故只取次版本号。"""
    parts = game.split(".")
    if len(parts) >= 2 and parts[0] == "1":
        try:
            return "%d." % int(parts[1])
        except ValueError:
            return game + "."
    return game + "."


NEOFORGE_META = [
    "https://bmclapi2.bangbang93.com/maven/net/neoforged/neoforge/maven-metadata.xml",
    "https://maven.neoforged.net/releases/net/neoforged/neoforge/maven-metadata.xml",
]
NEOFORGE_MAVEN = [
    "https://bmclapi2.bangbang93.com/maven/net/neoforged/neoforge",
    "https://maven.neoforged.net/releases/net/neoforged/neoforge",
]
FORGE_MAVEN = [
    "https://bmclapi2.bangbang93.com/maven/net/minecraftforge/forge",
    "https://maven.minecraftforge.net/net/minecraftforge/forge",
]


def neoforge_versions(game: str) -> list:
    """NeoForge 该 MC 版本的构建列表（BMCLAPI 代理优先，回退官方）"""
    pref = neoforge_prefix(game)
    for u in NEOFORGE_META:
        try:
            # BMCLAPI 的元数据会 302 到 CDN 节点，偶尔较慢；多试几次、放宽超时
            xml = http_get(u, timeout=25, retries=3).decode("utf-8", "replace")
            vs = re.findall(r"<version>([^<]+)</version>", xml)
            hit = [v for v in vs if v.startswith(pref)]
            if hit:
                return hit
        except Exception:
            continue
    return []


def loader_availability(game: str) -> dict:
    """
    并发查询该 MC 版本可用的加载器 / OptiFine。
    返回 {key: [显示名, 最新版本或None, 错误信息, 可选版本列表]}
    """
    res = {
        "vanilla": ["原版（无加载器）", "—", "", []],
        "fabric": ["Fabric", None, "", []],
        "quilt": ["Quilt", None, "", []],
        "forge": ["Forge", None, "", []],
        "neoforge": ["NeoForge", None, "", []],
        "optifine": ["OptiFine（高清修复）", None, "", []],
    }

    def q_fabric():
        lst = http_json("https://meta.fabricmc.net/v2/versions/loader/%s" % game,
                        timeout=12, retries=1)
        vs = [x["loader"]["version"] for x in (lst or [])]
        return ((pick_latest_stable(vs) if vs else None),
                sorted(vs, reverse=True)[:30])

    def q_quilt():
        lst = http_json("https://meta.quiltmc.org/v3/versions/loader/%s" % game,
                        timeout=12, retries=1)
        vs = [x["loader"]["version"] for x in (lst or [])]
        return ((pick_latest_stable(vs) if vs else None),
                sorted(vs, reverse=True)[:30])

    def q_forge():
        p = http_json("https://files.minecraftforge.net/net/minecraftforge/forge/"
                      "promotions_slim.json", timeout=12, retries=1).get("promos") or {}
        out = []
        for v in (p.get("%s-recommended" % game), p.get("%s-latest" % game)):
            if v and v not in out:
                out.append(v)
        return (out[0] if out else None), out

    def q_neoforge():
        vs = neoforge_versions(game)
        if not vs:
            return None, []
        stable = [v for v in vs
                  if not any(k in v.lower() for k in ("beta", "alpha", "rc"))]
        latest = (stable or vs)[-1]
        return latest, (vs[-30:][::-1])

    def q_optifine():
        d = http_json("https://bmclapi2.bangbang93.com/optifine/%s" % game,
                      timeout=12, retries=1)
        arr = d.get("versions") if isinstance(d, dict) else d
        names = []
        for it in (arr or [])[:30]:
            n = it.get("filename") or it.get("patch") or ""
            if n:
                names.append(n)
        return (names[0] if names else None), names

    jobs = {"fabric": q_fabric, "quilt": q_quilt, "forge": q_forge,
            "neoforge": q_neoforge, "optifine": q_optifine}
    with ThreadPoolExecutor(max_workers=5) as ex:
        futs = {ex.submit(fn): k for k, fn in jobs.items()}
        for fu in as_completed(futs):
            k = futs[fu]
            try:
                latest, vers = fu.result()
                if latest:
                    res[k][1] = latest
                    res[k][3] = vers or []
            except Exception:
                res[k][2] = "查询失败（网络）"
    return res


def patch_installer_urls(src_jar: Path, out_jar: Path) -> int:
    """
    把 installer 内 json 里指向 maven.neoforged.net 的下载地址
    替换成本机可访问的 BMCLAPI 镜像，避免安装时因官方源不通而失败。
    返回被修改的文件数（0 表示无需/未能修改）。
    """
    import zipfile as _zip
    changed = 0
    zin = _zip.ZipFile(str(src_jar))
    zout = _zip.ZipFile(str(out_jar), "w", _zip.ZIP_DEFLATED)
    try:
        for item in zin.infolist():
            data = zin.read(item.filename)
            if item.filename.lower().endswith(".json"):
                try:
                    s = data.decode("utf-8")
                except Exception:
                    s = None
                if s and ("neoforged.net" in s):
                    s2 = (s.replace("https://maven.neoforged.net/releases/",
                                    "https://bmclapi2.bangbang93.com/maven/")
                           .replace("https://maven.neoforged.net/",
                                    "https://bmclapi2.bangbang93.com/maven/")
                           .replace("https://mirrors.neoforged.net/",
                                    "https://bmclapi2.bangbang93.com/"))
                    if s2 != s:
                        data = s2.encode("utf-8")
                        changed += 1
            zout.writestr(item, data)
    finally:
        zout.close()
        zin.close()
    return changed


HISTORY_FILE = Path(os.environ.get("APPDATA") or ".") / "SurPlay" / "downloads.json"


def load_history():
    """读取历史下载记录（最多 300 条）"""
    try:
        d = json.loads(HISTORY_FILE.read_text(encoding="utf-8"))
        return d if isinstance(d, list) else []
    except Exception:
        return []


def save_history(tasks):
    try:
        HISTORY_FILE.parent.mkdir(parents=True, exist_ok=True)
        clean = []
        for t in tasks[-300:]:
            clean.append({
                "name": t.get("name", ""),
                "status": t.get("status", ""),
                "percent": t.get("percent"),
                "detail": t.get("detail", ""),
                "dest": t.get("dest", ""),
                "error": t.get("error", ""),
                "url": t.get("url", ""),
                "sha": t.get("sha", ""),
                "kind": t.get("kind", ""),
                "mcver": t.get("mcver", ""),
                "loader": t.get("loader", ""),
                "mc_root": t.get("mc_root", ""),
            })
        HISTORY_FILE.write_text(json.dumps(clean, ensure_ascii=False, indent=2),
                                encoding="utf-8")
    except Exception:
        pass


def lib_relpath(name):
    parts = name.split(":")
    if len(parts) < 3:
        return None
    group, artifact, version = parts[0], parts[1], parts[2]
    base = f"{group.replace('.', '/')}/{artifact}/{version}/{artifact}-{version}"
    if len(parts) > 3 and parts[3]:
        base += f"-{parts[3]}"
    return base + ".jar"


def rules_allow(rules, os_name="windows"):
    if not rules:
        return True
    allowed = None
    has_allow = any(r.get("action") == "allow" for r in rules)
    for rule in rules:
        action = rule.get("action", "allow")
        os_rule = rule.get("os")
        if os_rule and os_rule.get("name") != os_name:
            continue
        allowed = (action == "allow")
    return (not has_allow) if allowed is None else allowed


class DownloadCancelled(Exception):
    """用户手动停止某个下载任务时抛出"""
    pass


# --------------------------------------------------------------- 下载器
class Downloader:
    def __init__(self, log=print, workers=12, on_task=None):
        self.log = log
        self.workers = workers
        self.on_task = on_task

    def download(self, url, dest: Path, expect_sha1=None, expect_size=None,
                 on_progress=None, should_cancel=None):
        """分块下载，支持进度回调与中途取消；已存在且校验通过则跳过。"""
        if dest.exists():
            try:
                if dest.stat().st_size > 0:
                    bad = False
                    if expect_sha1:
                        bad = sha1_file(dest) != expect_sha1
                    elif expect_size:
                        bad = dest.stat().st_size != expect_size
                    if not bad:
                        self.log(f"  跳过（已存在）: {dest.name}")
                        if on_progress:
                            sz = dest.stat().st_size
                            on_progress(100.0, sz, sz)
                        return "skip"
            except OSError:
                pass

        dest.parent.mkdir(parents=True, exist_ok=True)
        self.log(f"  下载: {dest.name}")
        tmp = dest.with_name(dest.name + ".part")
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA})
            with urllib.request.urlopen(req, timeout=180) as r:
                total = int(r.headers.get("Content-Length") or 0)
                got = 0
                with tmp.open("wb") as f:
                    while True:
                        if should_cancel and should_cancel():
                            raise DownloadCancelled()
                        chunk = r.read(65536)
                        if not chunk:
                            break
                        f.write(chunk)
                        got += len(chunk)
                        if on_progress:
                            pct = min(99.0, got * 100.0 / total) if total else None
                            on_progress(pct, got, total)
        except DownloadCancelled:
            self.log(f"  已停止: {dest.name}")
            try:
                tmp.unlink()
            except OSError:
                pass
            return "cancel"
        except Exception as e:
            self.log(f"  失败: {dest.name} -> {e}")
            try:
                tmp.unlink()
            except OSError:
                pass
            return "fail"

        if expect_sha1 and sha1_file(tmp) != expect_sha1:
            self.log(f"  sha1 校验失败: {dest.name}")
            try:
                tmp.unlink()
            except OSError:
                pass
            return "fail"
        if expect_size and tmp.stat().st_size != expect_size:
            self.log(f"  大小不符: {dest.name}")
            return "fail"

        shutil.move(str(tmp), str(dest))
        if on_progress:
            sz = dest.stat().st_size
            on_progress(100.0, sz, sz)
        self.log(f"  完成: {dest.name} ({dest.stat().st_size/1024/1024:.1f} MB)")
        return "ok"


def sha1_bytes(data: bytes):
    import hashlib
    return hashlib.sha1(data).hexdigest()


def sha1_file_bytes(data: bytes):
    return sha1_bytes(data)


def sha1_file(path: Path):
    import hashlib
    h = hashlib.sha1()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class Spinner:
    """
    转圈加载指示器（Canvas 圆弧旋转，18~22px 大小）
    用法：sp = Spinner(parent); sp.cv.pack(...); sp.start() / sp.stop()
    """
    def __init__(self, parent, size=20, bg=None, color=None, width=2):
        self.size = size
        self.color = color or COLORS["accent"]
        self.bw = width
        self.cv = tk.Canvas(parent, width=size, height=size,
                            bg=bg or COLORS["panel"], highlightthickness=0)
        self.angle = 90
        self.running = False
        self._job = None

    def _draw(self):
        self.cv.delete("all")
        m = self.bw + 1
        self.cv.create_oval(m, m, self.size - m, self.size - m,
                            outline=COLORS["card"], width=self.bw)
        self.cv.create_arc(m, m, self.size - m, self.size - m,
                           start=self.angle, extent=90, style=tk.ARC,
                           outline=self.color, width=self.bw)

    def _tick(self):
        if not self.running:
            return
        self._draw()
        self.angle = (self.angle - 18) % 360
        self._job = self.cv.after(45, self._tick)

    def start(self):
        if self.running:
            return
        self.running = True
        self._tick()

    def stop(self):
        self.running = False
        if self._job:
            try:
                self.cv.after_cancel(self._job)
            except Exception:
                pass
            self._job = None
        self.cv.delete("all")


# --------------------------------------------------------------- GUI
class App:
    def __init__(self, root):
        self.root = root
        self.root.title("SurPlay 资源下载器 %s" % APP_VERSION)
        self.root.configure(bg=COLORS["bg"])
        self.root.minsize(900, 620)
        self._fit_window()
        self.results = []
        self.kind_buttons = {}
        self.tasks = load_history()   # 载入历史下载记录
        # 上次若被强制关闭/崩溃，残留的「下载中」要纠正为「已中断」
        for t in self.tasks:
            if t.get("status") in ("下载中", "等待中", "正在停止…"):
                t["status"] = "已中断"
                t["percent"] = None
                t["detail"] = "上次未完成"
        self.task_win = None
        self.complete_win = None
        self.icon_cache = {}
        self.mc_category = "全部"  # MC 版本分类
        self.dl = Downloader(log=self.log, on_task=self._task_update)
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self._setup_style()
        self._build()

    def _fit_window(self):
        """默认窗口按屏幕分辨率的比例取自截图 1080x723 / 2880x1920，
        即宽约 37.5%、高约 37.7%（约 3:2），并居中"""
        try:
            sw = self.root.winfo_screenwidth()
            sh = self.root.winfo_screenheight()
        except Exception:
            self.root.geometry("1080x723")
            return
        w = max(720, int(sw * 1080 / 2880))
        h = max(480, int(sh * 723 / 1920))
        x = max(0, (sw - w) // 2)
        y = max(0, (sh - h) // 2 - 24)
        self.root.geometry("%dx%d+%d+%d" % (w, h, x, y))

    def log(self, msg=""):
        def _do():
            self.txt_log.configure(state=tk.NORMAL)
            self.txt_log.insert(tk.END, msg + "\n")
            self.txt_log.see(tk.END)
            self.txt_log.configure(state=tk.DISABLED)
        self.root.after(0, _do)

    # ---------------------------------------------------------- 样式
    def _setup_style(self):
        st = ttk.Style()
        try:
            st.theme_use("clam")
        except tk.TclError:
            pass
        st.configure(".", background=COLORS["bg"], foreground=COLORS["text"],
                     font=(FONT, FS))
        st.configure("Treeview",
                     background=COLORS["panel"], fieldbackground=COLORS["panel"],
                     foreground=COLORS["text"], borderwidth=0, rowheight=64,
                     font=(FONT, FS))
        st.configure("Treeview.Heading",
                     background=COLORS["sidebar"], foreground=COLORS["muted"],
                     borderwidth=0, relief="flat", font=(FONT, FS_SM, "bold"))
        st.map("Treeview.Heading", background=[("active", COLORS["hover"])])
        st.map("Treeview",
               background=[("selected", "#3d5a80")],
               foreground=[("selected", "#ffffff")])
        st.configure("TCombobox",
                     fieldbackground=COLORS["card"], background=COLORS["card"],
                     foreground=COLORS["text"], arrowcolor=COLORS["muted"],
                     bordercolor=COLORS["border"], lightcolor=COLORS["card"],
                     darkcolor=COLORS["card"], padding=6, font=(FONT, FS))
        st.map("TCombobox",
               fieldbackground=[("readonly", COLORS["card"])],
               foreground=[("readonly", COLORS["text"])])
        st.configure("Horizontal.TProgressbar",
                     troughcolor=COLORS["card"], background=COLORS["accent"],
                     bordercolor=COLORS["card"], lightcolor=COLORS["accent"],
                     darkcolor=COLORS["accent"], thickness=6)
        self.root.option_add("*TCombobox*Listbox.background", COLORS["card"])
        self.root.option_add("*TCombobox*Listbox.foreground", COLORS["text"])
        self.root.option_add("*TCombobox*Listbox.selectBackground", COLORS["accent"])
        self.root.option_add("*TCombobox*Listbox.selectForeground", "#ffffff")
        self.root.option_add("*TCombobox*Listbox.font", (FONT, FS))

    # ---------------------------------------------------------- 控件工厂
    def _button(self, parent, text, command, primary=False, small=False):
        if primary:
            bg, fg, hv = COLORS["accent"], "#ffffff", "#5eaaff"
        else:
            bg, fg, hv = COLORS["card"], COLORS["text"], COLORS["hover"]
        b = tk.Button(parent, text=text, command=command, bg=bg, fg=fg,
                      activebackground=hv, activeforeground=fg,
                      relief=tk.FLAT, bd=0,
                      padx=12 if small else 18, pady=5 if small else 7,
                      font=(FONT, FS_SM if small else FS), cursor="hand2",
                      highlightthickness=0)
        b.bind("<Enter>", lambda e: b.configure(bg=hv))
        b.bind("<Leave>", lambda e: b.configure(bg=bg))
        return b

    def _nav_section(self, parent, text):
        tk.Label(parent, text=text, bg=COLORS["sidebar"], fg=COLORS["muted"],
                 font=(FONT, FS_SM), anchor="w").pack(fill=tk.X, padx=16, pady=(14, 4))

    def _nav_item(self, parent, text, val):
        wrap = tk.Frame(parent, bg=COLORS["sidebar"])
        wrap.pack(fill=tk.X)
        bar = tk.Frame(wrap, bg=COLORS["sidebar"], width=3)
        bar.pack(side=tk.LEFT, fill=tk.Y)
        lbl = tk.Label(wrap, text=text, bg=COLORS["sidebar"], fg=COLORS["text"],
                       font=(FONT, FS), anchor="w", padx=14, pady=9, cursor="hand2")
        lbl.pack(side=tk.LEFT, fill=tk.X, expand=True)
        for w in (wrap, lbl):
            w.bind("<Button-1>", lambda e, v=val: self._set_kind(v))
            w.bind("<Enter>", lambda e, w=wrap, l=lbl: self._nav_hover(w, l, True))
            w.bind("<Leave>", lambda e, w=wrap, l=lbl: self._nav_hover(w, l, False))
        self.nav_items[val] = (wrap, bar, lbl)

    def _nav_hover(self, wrap, lbl, on):
        vk = getattr(self, "var_kind", None)
        if vk is None:
            return
        cur = vk.get()
        for v, (w, b, l) in self.nav_items.items():
            if l is lbl and v == cur:
                return
        bg = COLORS["hover"] if on else COLORS["sidebar"]
        wrap.configure(bg=bg)
        lbl.configure(bg=bg)

    def _set_kind(self, val):
        self.var_kind.set(val)
        for v, (wrap, bar, lbl) in self.nav_items.items():
            if v == val:
                wrap.configure(bg=COLORS["card"])
                lbl.configure(bg=COLORS["card"], fg=COLORS["accent"])
                bar.configure(bg=COLORS["accent"])
            else:
                wrap.configure(bg=COLORS["sidebar"])
                lbl.configure(bg=COLORS["sidebar"], fg=COLORS["text"])
                bar.configure(bg=COLORS["sidebar"])
        if hasattr(self, "lbl_hint"):
            self._on_kind_changed()

    def _on_kind_changed(self):
        q = self.var_kind.get()
        hints = {
            "mcver": "留空=全部；加载器可选 原版/Fabric/Quilt（下载时自动安装）",
            "mod": "如 sodium / fabric api",
            "modpack": "如 cobbblemon",
            "resourcepack": "如 faithful",
            "shader": "如 complementary",
            "datapack": "如 terralith",
        }
        self.lbl_hint.configure(text=hints.get(q, ""))
        if q == "mcver":
            if self.var_loader.get() not in ("原版", "fabric", "quilt"):
                self.var_loader.set("原版")
            if hasattr(self, "cat_row"):
                self.cat_row.pack(fill=tk.X, pady=(8, 0))
        else:
            if self.var_loader.get() == "原版":
                self.var_loader.set("fabric")
            if hasattr(self, "cat_row"):
                self.cat_row.pack_forget()

    def _set_mc_category(self, cat):
        self.mc_category = cat
        for w in self.cat_row.winfo_children():
            w.destroy()
        for c in MC_CATEGORIES:
            self._chip(self.cat_row, c, c == cat,
                       lambda x=c: self._set_mc_category(x))
        if self.var_kind.get() == "mcver":
            self._search()

    # ---------------------------------------------------------- 构建界面
    def _build(self):
        # 顶部蓝色栏
        header = tk.Frame(self.root, bg=COLORS["header"], height=48)
        header.pack(fill=tk.X)
        header.pack_propagate(False)
        self.lbl_title = tk.Label(header, text="SurPlay 资源下载器",
                                  bg=COLORS["header"], fg="#ffffff",
                                  font=(FONT, 14, "bold"), cursor="hand2")
        self.lbl_title.pack(side=tk.LEFT, padx=(18, 10))
        self.lbl_title.bind("<Button-1>", lambda e: self._show_list())
        self.btn_tasks = tk.Button(
            header, text="下载任务", command=self._show_tasks,
            bg="#2563eb", fg="#ffffff", activebackground="#1d4ed8",
            activeforeground="#ffffff", relief=tk.FLAT, bd=0,
            padx=14, pady=4, font=(FONT, FS_SM, "bold"),
            cursor="hand2", highlightthickness=0)
        self.btn_tasks.pack(side=tk.RIGHT, padx=(8, 16))

        self.btn_complete = tk.Button(
            header, text="文件补全", command=self._show_complete,
            bg="#2563eb", fg="#ffffff", activebackground="#1d4ed8",
            activeforeground="#ffffff", relief=tk.FLAT, bd=0,
            padx=14, pady=4, font=(FONT, FS_SM, "bold"),
            cursor="hand2", highlightthickness=0)
        self.btn_complete.pack(side=tk.RIGHT, padx=(0, 4))

        tk.Label(header, text="%s  ·  Mojang 官方源 + Modrinth" % APP_VERSION,
                 bg=COLORS["header"],
                 fg="#bfdbfe", font=(FONT, FS_SM)).pack(side=tk.RIGHT)

        main = tk.Frame(self.root, bg=COLORS["bg"])
        main.pack(fill=tk.BOTH, expand=True)

        # 左侧导航
        side = tk.Frame(main, bg=COLORS["sidebar"], width=190)
        side.pack(side=tk.LEFT, fill=tk.Y)
        side.pack_propagate(False)
        self.var_kind = tk.StringVar(value="mcver")
        self.nav_items = {}
        self._nav_section(side, "Minecraft")
        self._nav_item(side, "  Minecraft", "mcver")
        self._nav_section(side, "社区资源")
        self._nav_item(side, "  模组", "mod")
        self._nav_item(side, "  整合包", "modpack")
        self._nav_item(side, "  数据包", "datapack")
        self._nav_item(side, "  资源包", "resourcepack")
        self._nav_item(side, "  光影包", "shader")

        # 右侧容器：列表页 / 详情页 共用
        self.page_host = tk.Frame(main, bg=COLORS["bg"])
        self.page_host.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)

        right = tk.Frame(self.page_host, bg=COLORS["bg"])
        right.pack(fill=tk.BOTH, expand=True, padx=16, pady=12)
        self.page_list = right

        self.page_detail = tk.Frame(self.page_host, bg=COLORS["bg"])
        self.page_mcver = tk.Frame(self.page_host, bg=COLORS["bg"])
        self.filter_mc = "全部"
        self.filter_loader = "全部"
        self.detail_versions = []
        self.cur_detail = None

        row0 = tk.Frame(right, bg=COLORS["bg"])
        row0.pack(fill=tk.X, pady=(0, 10))
        tk.Label(row0, text="游戏目录", bg=COLORS["bg"], fg=COLORS["muted"],
                 font=(FONT, FS_SM)).pack(side=tk.LEFT, padx=(0, 8))
        self.var_dir = tk.StringVar(value=str(DEFAULT_MC_DIR))
        tk.Entry(row0, textvariable=self.var_dir, bg=COLORS["card"],
                 fg=COLORS["text"], insertbackground=COLORS["text"],
                 relief=tk.FLAT, bd=0, font=(FONT, FS_SM)).pack(
                     side=tk.LEFT, fill=tk.X, expand=True, padx=(0, 8), ipady=6)
        self._button(row0, "浏览", self._browse, small=True).pack(side=tk.LEFT)

        sc = tk.Frame(right, bg=COLORS["panel"])
        sc.pack(fill=tk.X, pady=(0, 10))
        inner = tk.Frame(sc, bg=COLORS["panel"])
        inner.pack(fill=tk.X, padx=14, pady=12)

        r1 = tk.Frame(inner, bg=COLORS["panel"])
        r1.pack(fill=tk.X, pady=(0, 8))
        self.var_q = tk.StringVar()
        e = tk.Entry(r1, textvariable=self.var_q, bg=COLORS["card"],
                     fg=COLORS["text"], insertbackground=COLORS["text"],
                     relief=tk.FLAT, bd=0, font=(FONT, FS))
        e.pack(side=tk.LEFT, fill=tk.X, expand=True, padx=(0, 8), ipady=8)
        e.bind("<Return>", lambda ev: self._search())
        self._button(r1, "搜索", self._search, primary=True).pack(side=tk.LEFT)

        r2 = tk.Frame(inner, bg=COLORS["panel"])
        r2.pack(fill=tk.X)
        tk.Label(r2, text="版本", bg=COLORS["panel"], fg=COLORS["muted"],
                 font=(FONT, FS_SM)).pack(side=tk.LEFT, padx=(0, 6))
        self.var_mc = tk.StringVar(value="")
        tk.Entry(r2, textvariable=self.var_mc, width=10, bg=COLORS["card"],
                 fg=COLORS["text"], insertbackground=COLORS["text"],
                 relief=tk.FLAT, bd=0, font=(FONT, FS_SM)).pack(side=tk.LEFT, ipady=6)
        tk.Label(r2, text="加载器", bg=COLORS["panel"], fg=COLORS["muted"],
                 font=(FONT, FS_SM)).pack(side=tk.LEFT, padx=(14, 6))
        self.var_loader = tk.StringVar(value="原版")
        self.cmb_loader = ttk.Combobox(r2, textvariable=self.var_loader, width=12,
                                       state="readonly",
                                       values=["原版", "fabric", "quilt", "forge", "neoforge"])
        self.cmb_loader.pack(side=tk.LEFT)
        self.lbl_hint = tk.Label(r2, text="", bg=COLORS["panel"], fg=COLORS["muted"],
                                 font=(FONT, FS_SM))
        self.lbl_hint.pack(side=tk.LEFT, padx=(14, 0))

        # MC 版本分类胶囊（仅 MC 版本页显示）
        self.cat_row = tk.Frame(inner, bg=COLORS["panel"])
        for c in MC_CATEGORIES:
            self._chip(self.cat_row, c, c == self.mc_category,
                       lambda x=c: self._set_mc_category(x))

        card = tk.Frame(right, bg=COLORS["panel"])
        card.pack(fill=tk.BOTH, expand=True, pady=(0, 10))
        self.tree = ttk.Treeview(card,
                                 columns=("name", "desc", "ver", "loader", "dl"),
                                 show="tree headings")
        self.tree.heading("#0", text="")
        self.tree.column("#0", width=64, minwidth=64, stretch=False)
        for col, txt, w, anchor, stretch in [
                ("name", "名称", 250, tk.W, False),
                ("desc", "简介", 430, tk.W, True),
                ("ver", "分类 / 版本", 130, tk.W, False),
                ("loader", "来源", 110, tk.W, False),
                ("dl", "下载量", 100, tk.E, False)]:
            self.tree.heading(col, text=txt)
            self.tree.column(col, width=w, anchor=anchor, stretch=stretch)
        sb = ttk.Scrollbar(card, orient=tk.VERTICAL, command=self.tree.yview)
        self.tree.configure(yscroll=sb.set)
        self.tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, padx=(6, 0), pady=6)
        sb.pack(side=tk.RIGHT, fill=tk.Y, pady=6)
        self.tree.bind("<Double-1>", lambda e: self._open_detail())
        self.tree.bind("<Return>", lambda e: self._open_detail())

        row4 = tk.Frame(right, bg=COLORS["bg"])
        row4.pack(fill=tk.X, pady=(0, 8))
        tk.Label(row4, text="安装到版本", bg=COLORS["bg"], fg=COLORS["muted"],
                 font=(FONT, FS_SM)).pack(side=tk.LEFT, padx=(0, 8))
        self.var_target = tk.StringVar(value="")
        self.cmb_target = ttk.Combobox(row4, textvariable=self.var_target,
                                       width=28, state="readonly")
        self.cmb_target.pack(side=tk.LEFT, padx=(0, 8))
        self._button(row4, "刷新", self._refresh_versions, small=True).pack(
            side=tk.LEFT, padx=(0, 8))
        self._button(row4, "下载并安装", self._download_selected,
                     primary=True).pack(side=tk.LEFT)
        self._button(row4, "下载任务", self._show_tasks, small=True).pack(
            side=tk.RIGHT)

        self.var_prog = tk.DoubleVar(value=0.0)
        ttk.Progressbar(right, variable=self.var_prog, maximum=100).pack(
            fill=tk.X, pady=(0, 8))

        logcard = tk.Frame(right, bg=COLORS["panel"], height=110)
        logcard.pack(fill=tk.X)
        logcard.pack_propagate(False)
        self.txt_log = tk.Text(logcard, bg=COLORS["panel"], fg=COLORS["muted"],
                               relief=tk.FLAT, bd=0, font=(FONT, FS_SM),
                               insertbackground=COLORS["text"], wrap=tk.WORD)
        logsb = ttk.Scrollbar(logcard, orient=tk.VERTICAL, command=self.txt_log.yview)
        self.txt_log.configure(yscrollcommand=logsb.set)
        self.txt_log.pack(side=tk.LEFT, fill=tk.BOTH, expand=True,
                          padx=(10, 0), pady=8)
        logsb.pack(side=tk.RIGHT, fill=tk.Y, pady=8)
        self.txt_log.configure(state=tk.DISABLED)

        self._refresh_versions()
        self._set_kind("mcver")
        self._build_fab()
        self.log("就绪：左侧选类型 → 输入关键词 → 搜索 → 双击结果下载安装。")
        self.log("下载进度：点右下角蓝色按钮查看所有任务。")

    # ---------------------------------------------------------- 版本列表
    def _refresh_versions(self):
        mc = Path(self.var_dir.get())
        vdir = mc / "versions"
        vers = []
        if vdir.exists():
            vers = sorted(d.name for d in vdir.iterdir() if d.is_dir())
        self.cmb_target["values"] = vers
        if vers and not self.var_target.get():
            self.var_target.set(vers[0])

    def _browse(self):
        d = filedialog.askdirectory(initialdir=self.var_dir.get() or ".")
        if d:
            self.var_dir.set(d)
            self._refresh_versions()

    # ---------------------------------------------------------- 目录选择
    def _ensure_mc_structure(self, mc_root: Path):
        """补全标准 .minecraft 子文件夹，避免装完看着不完整
        （saves/mods/resourcepacks 等由启动器首次运行创建，这里提前建好）"""
        for sub in ("saves", "mods", "resourcepacks", "shaderpacks",
                    "texturepacks", "logs", "crash-reports", "screenshots",
                    "config", "libraries", "assets", "versions", "runtime"):
            try:
                (mc_root / sub).mkdir(parents=True, exist_ok=True)
            except OSError:
                pass
        lp = mc_root / "launcher_profiles.json"
        if not lp.exists():
            try:
                lp.write_text(json.dumps({"profiles": {}, "settings": {},
                                          "version": 3}), encoding="utf-8")
            except OSError:
                pass

    def _ask_dir_for(self, kind=None):
        """让用户选择 .minecraft 文件夹（MC 与资源下载都落到这里）"""
        cur = self.var_dir.get() or str(DEFAULT_MC_DIR)
        d = filedialog.askdirectory(title="选择 .minecraft 文件夹", initialdir=cur)
        if not d:
            return None
        p = Path(d)
        if p.name.lower() != ".minecraft":
            if not messagebox.askyesno(
                    "确认",
                    f"所选文件夹名不是 .minecraft：\n{p}\n\n"
                    "选错了请点「否」重新选择。\n仍要使用它吗？"):
                return None
        self.var_dir.set(str(p))
        self._ensure_mc_structure(p)
        self._refresh_versions()
        return p

    def _ask_install_dir(self, kind):
        """资源下载：让用户直接指定安装目录（默认落在对应子文件夹）"""
        submap = {"mod": "mods", "modpack": "mods", "resourcepack": "resourcepacks",
                  "shader": "shaderpacks", "datapack": "datapacks"}
        sub = submap.get(kind, "mods")
        mc = Path(self.var_dir.get() or str(DEFAULT_MC_DIR))
        target = self.var_target.get().strip()
        default = (mc / "versions" / target / sub) if target else (mc / sub)
        try:
            default.mkdir(parents=True, exist_ok=True)
        except OSError:
            pass
        d = filedialog.askdirectory(
            title=f"选择 {sub} 安装文件夹（可任意指定位置）",
            initialdir=str(default) if default.exists() else str(mc))
        if not d:
            return None
        return Path(d)

    # ---------------------------------------------------------- 下载任务
    def _new_task(self, name, dest, url=None, sha=None, extra=None):
        task = {"name": name, "status": "等待中", "percent": 0.0,
                "detail": "", "dest": str(dest), "error": "",
                "url": url or "", "sha": sha or "",
                "_cancel": threading.Event()}
        if extra:
            task.update(extra)
        self.tasks.append(task)
        save_history(self.tasks)
        self._task_update()
        return task

    def _on_close(self):
        """关闭窗口：有未完成任务时确认；确认后删除半成品并标记为已中断"""
        running = [t for t in self.tasks
                   if t.get("status") in ("下载中", "等待中")]
        if running:
            msg = ("还有 %d 个下载任务未完成。\n\n"
                   "关闭后会删除这些任务已下载一半的临时文件，\n"
                   "任务会记为「已中断」，下次启动可再次下载。\n\n"
                   "确定要关闭吗？" % len(running))
            if not messagebox.askyesno("确认关闭", msg):
                return

        removed = self._cleanup_unfinished()
        if removed:
            self.log("退出前清理了 %d 个未完成的临时文件" % removed)
        save_history(self.tasks)
        try:
            self.root.destroy()
        except Exception:
            pass

    def _cleanup_unfinished(self):
        """把所有未完成任务的半成品 .part 删掉，状态记为「已中断」"""
        removed = 0
        for t in self.tasks:
            if t.get("status") in ("下载中", "等待中", "正在停止…"):
                ev = t.get("_cancel")
                if ev is not None:
                    ev.set()          # 先通知下载线程退出
                t["status"] = "已中断"
                t["percent"] = None
                t["detail"] = "已清理"
                try:
                    p = Path(t.get("dest", ""))
                    part = p.with_name(p.name + ".part")
                    if part.exists():
                        part.unlink()
                        removed += 1
                except Exception:
                    pass
        return removed

    def _set_progress(self, pct, task=None):
        """更新主界面进度条，并可同步某个任务（MC 本体/依赖下载用）"""
        if task is not None and pct is not None:
            task["percent"] = pct
            if task.get("status") in ("等待中", ""):
                task["status"] = "下载中"

        def _do():
            try:
                if pct is not None:
                    self.var_prog.set(pct)
            except Exception:
                pass
            self._render_tasks()
        try:
            self.root.after(0, _do)
        except Exception:
            pass

    def _task_update(self):
        def _do():
            self._render_tasks()
            try:
                running = len([t for t in self.tasks
                               if t.get("status") in ("下载中", "等待中", "正在停止…")])
                self.btn_tasks.configure(
                    text=("下载任务 (%d)" % running) if running else "下载任务")
            except Exception:
                pass
        try:
            self.root.after(0, _do)
        except Exception:
            pass

    def _render_tasks(self):
        if not (self.task_win is not None and self.task_win.winfo_exists()):
            return
        t = self.task_tree
        t.delete(*t.get_children())
        for i, task in enumerate(self.tasks):
            pct = task.get("percent")
            pct_s = ("%d%%" % pct) if isinstance(pct, (int, float)) else "…"
            t.insert("", tk.END, iid=str(i), values=(
                task["name"], task["status"], pct_s,
                task.get("detail", ""), task["dest"]))

    def _open_task_dir(self):
        sel = self.task_tree.selection()
        if not sel:
            return
        task = self.tasks[int(sel[0])]
        p = Path(task["dest"])
        d = p.parent if p.parent.exists() else Path(self.var_dir.get())
        if d.exists():
            try:
                os.startfile(str(d))
            except Exception:
                pass

    def _clear_tasks(self):
        if not self.tasks:
            return
        if not messagebox.askyesno("确认", "清空所有下载记录？\n（不会删除已下载的文件）"):
            return
        self.tasks = [t for t in self.tasks
                      if t.get("status") in ("下载中", "等待中")]
        save_history(self.tasks)
        self._render_tasks()
        self.log("已清空下载记录")

    def _show_tasks(self):
        if self.task_win is not None and self.task_win.winfo_exists():
            self.task_win.lift()
            self._render_tasks()
            return
        w = tk.Toplevel(self.root)
        w.title("下载任务")
        w.geometry("800x440")
        w.configure(bg=COLORS["bg"])
        w.transient(self.root)

        head = tk.Frame(w, bg=COLORS["panel"], height=46)
        head.pack(fill=tk.X)
        head.pack_propagate(False)
        tk.Label(head, text="下载任务", bg=COLORS["panel"], fg=COLORS["text"],
                 font=(FONT, FS_TITLE, "bold")).pack(side=tk.LEFT, padx=16)
        tk.Label(head, text="双击任务可打开所在文件夹", bg=COLORS["panel"],
                 fg=COLORS["muted"], font=(FONT, FS_SM)).pack(side=tk.RIGHT, padx=16)

        body = tk.Frame(w, bg=COLORS["bg"])
        body.pack(fill=tk.BOTH, expand=True, padx=12, pady=10)
        self.task_tree = ttk.Treeview(
            body, columns=("name", "status", "pct", "detail", "dest"),
            show="headings")
        for col, txt, wd, a, st in [
                ("name", "文件", 230, tk.W, True),
                ("status", "状态", 90, tk.W, False),
                ("pct", "进度", 70, tk.E, False),
                ("detail", "已下载", 130, tk.E, False),
                ("dest", "保存位置", 260, tk.W, False)]:
            self.task_tree.heading(col, text=txt)
            self.task_tree.column(col, width=wd, anchor=a, stretch=st)
        sb = ttk.Scrollbar(body, orient=tk.VERTICAL, command=self.task_tree.yview)
        self.task_tree.configure(yscroll=sb.set)
        self.task_tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        sb.pack(side=tk.RIGHT, fill=tk.Y)
        self.task_tree.bind("<Double-1>", lambda e: self._task_double_click())

        foot = tk.Frame(w, bg=COLORS["bg"])
        self.task_foot = foot
        # before=body：先占住底部，否则会被 expand 的表格区挤成 0 高度
        foot.pack(side=tk.BOTTOM, fill=tk.X, padx=12, pady=(0, 10), before=body)
        self._button(foot, "停止选中", self._stop_task,
                     small=True).pack(side=tk.LEFT, padx=(0, 8))
        self._button(foot, "重试选中", self._retry_task, primary=True,
                     small=True).pack(side=tk.LEFT, padx=(0, 8))
        self._button(foot, "打开文件夹", self._open_task_dir,
                     small=True).pack(side=tk.LEFT, padx=(0, 8))
        self._button(foot, "清除已完成", self._clear_finished,
                     small=True).pack(side=tk.LEFT, padx=(0, 8))
        self._button(foot, "清空全部", self._clear_tasks,
                     small=True).pack(side=tk.LEFT)

        self.task_win = w
        self._render_tasks()

    # ---------------------------------------------------------- 文件补全
    def _show_complete(self):
        if getattr(self, "complete_win", None) is not None and self.complete_win.winfo_exists():
            self.complete_win.lift()
            self._render_complete()
            return
        mc = Path(self.var_dir.get())
        if not mc.exists():
            if not self._ask_dir_for():
                return
            mc = Path(self.var_dir.get())
        vdir = mc / "versions"
        vers = []
        if vdir.exists():
            for d in sorted(vdir.iterdir()):
                if d.is_dir() and (d / (d.name + ".json")).exists():
                    vers.append(d.name)
        if not vers:
            messagebox.showinfo(
                "文件补全",
                "该 .minecraft 下还没有任何已安装版本。\n"
                "请先在主界面下载/安装一个版本，再来补全。")
            return

        w = tk.Toplevel(self.root)
        w.title("文件补全")
        w.geometry("720x470")
        w.configure(bg=COLORS["bg"])
        w.transient(self.root)
        self.complete_win = w

        head = tk.Frame(w, bg=COLORS["panel"], height=46)
        head.pack(fill=tk.X)
        head.pack_propagate(False)
        tk.Label(head, text="文件补全", bg=COLORS["panel"], fg=COLORS["text"],
                 font=(FONT, FS_TITLE, "bold")).pack(side=tk.LEFT, padx=16)
        self.complete_statelbl = tk.Label(
            head, text="选版本 → 补全缺失的本体/依赖库/资产，使其可被 PCL 启动",
            bg=COLORS["panel"], fg=COLORS["muted"], font=(FONT, FS_SM))
        self.complete_statelbl.pack(side=tk.LEFT, padx=8)
        self.complete_progvar = tk.DoubleVar(value=0.0)
        ttk.Progressbar(head, variable=self.complete_progvar, maximum=100,
                        length=140).pack(side=tk.RIGHT, padx=16)

        body = tk.Frame(w, bg=COLORS["bg"])
        body.pack(fill=tk.BOTH, expand=True, padx=12, pady=10)
        self.complete_tree = ttk.Treeview(
            body, columns=("ver", "status"), show="headings")
        self.complete_tree.heading("ver", text="已安装版本")
        self.complete_tree.column("ver", width=380, anchor=tk.W, stretch=True)
        self.complete_tree.heading("status", text="状态")
        self.complete_tree.column("status", width=220, anchor=tk.W)
        for v in vers:
            self.complete_tree.insert("", tk.END, iid=v, values=(v, "待补全"))
        sb = ttk.Scrollbar(body, orient=tk.VERTICAL, command=self.complete_tree.yview)
        self.complete_tree.configure(yscroll=sb.set)
        self.complete_tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)
        sb.pack(side=tk.RIGHT, fill=tk.Y)

        foot = tk.Frame(w, bg=COLORS["bg"])
        foot.pack(side=tk.BOTTOM, fill=tk.X, padx=12, pady=(0, 10), before=body)
        self._button(foot, "开始补全选中", self._complete_selected,
                     primary=True, small=True).pack(side=tk.LEFT, padx=(0, 8))
        self._button(foot, "补全全部", self._complete_all,
                     small=True).pack(side=tk.LEFT)

    def _render_complete(self):
        if not (getattr(self, "complete_win", None) is not None
                and self.complete_win.winfo_exists()):
            return
        mc = Path(self.var_dir.get())
        vdir = mc / "versions"
        have = set()
        if vdir.exists():
            for d in vdir.iterdir():
                if d.is_dir() and (d / (d.name + ".json")).exists():
                    have.add(d.name)
        for iid in self.complete_tree.get_children():
            if iid not in have:
                self.complete_tree.delete(iid)
        for v in sorted(have):
            if not self.complete_tree.exists(v):
                self.complete_tree.insert("", tk.END, iid=v, values=(v, "待补全"))

    def _set_complete_status(self, vid, s):
        def _do():
            try:
                self.complete_tree.set(vid, "status", s)
            except Exception:
                pass
        try:
            self.root.after(0, _do)
        except Exception:
            pass

    def _complete_threaded(self, mc, vid, notify=True):
        statelbl = getattr(self, "complete_statelbl", None)
        progvar = getattr(self, "complete_progvar", None)

        def logfn(m):
            self.log(m)

        def progfn(p):
            try:
                if p is not None:
                    self.var_prog.set(p)
                    if progvar is not None:
                        progvar.set(p)
            except Exception:
                pass

        def runner():
            self._set_complete_status(vid, "补全中…")
            if statelbl is not None:
                try:
                    statelbl.configure(text="补全中：%s" % vid)
                except Exception:
                    pass
            try:
                msg = self._complete_version(mc, vid, logfn=logfn, progfn=progfn)
            except Exception as e:
                msg = "补全出错: %s" % e
                self._set_complete_status(vid, "失败")
                if notify:
                    self.root.after(0, lambda: messagebox.showerror("文件补全", msg))
                return
            if "失败：0" in msg or "失败 0" in msg:
                self._set_complete_status(vid, "已完成")
            else:
                self._set_complete_status(vid, "完成(部分失败)")
            if notify:
                self.root.after(0, lambda: messagebox.showinfo("文件补全", msg))
        threading.Thread(target=runner, daemon=True).start()

    def _complete_selected(self):
        sel = self.complete_tree.selection()
        if not sel:
            messagebox.showinfo("提示", "请先在列表里选中一个版本（可多选）")
            return
        mc = Path(self.var_dir.get())
        notify = (len(sel) == 1)
        for vid in sel:
            self._complete_threaded(mc, vid, notify=notify)

    def _complete_all(self):
        mc = Path(self.var_dir.get())
        for vid in self.complete_tree.get_children():
            self._complete_threaded(mc, vid, notify=False)

    def _start_task(self, url, dest, sha, name, task=None):
        """建任务并在后台下载；task 非空则复用（重试场景）"""
        if task is None:
            task = self._new_task(name, dest, url, sha)
        else:
            task["url"] = url or ""
            task["sha"] = sha or ""
        self._launch(task, url, Path(dest), sha)
        return task

    def _launch(self, task, url, dest, sha):
        def prog(pct, got, total):
            task["status"] = "下载中"
            if pct is None:
                task["percent"] = None
                task["detail"] = "%.1f MB" % (got / 1048576.0)
            else:
                task["percent"] = pct
                task["detail"] = ("%.1f / %.1f MB" % (got / 1048576.0, total / 1048576.0)
                                  if total else "%.1f MB" % (got / 1048576.0))

            def _do():
                try:
                    if pct is not None:
                        self.var_prog.set(pct)   # 主界面进度条同步
                except Exception:
                    pass
                self._render_tasks()
            try:
                self.root.after(0, _do)
            except Exception:
                pass

        def runner():
            ev = task.get("_cancel")
            if ev is None:
                ev = threading.Event()
                task["_cancel"] = ev
            ev.clear()
            task["status"] = "下载中"
            self._task_update()
            try:
                st = self.dl.download(url, dest, expect_sha1=sha, on_progress=prog,
                                      should_cancel=ev.is_set)
            except Exception as e:
                task["status"] = "失败"
                task["error"] = str(e)
                save_history(self.tasks)
                self._task_update()
                return
            if st == "ok":
                task["status"] = "完成"
                task["percent"] = 100.0
            elif st == "skip":
                task["status"] = "已存在"
                task["percent"] = 100.0
            elif st == "cancel":
                task["status"] = "已停止"
                task["percent"] = None
                task["detail"] = "已取消"
            else:
                task["status"] = "失败"
            save_history(self.tasks)
            self._task_update()

        threading.Thread(target=runner, daemon=True).start()

    def _selected_task(self):
        sel = self.task_tree.selection()
        if not sel:
            return None
        try:
            return self.tasks[int(sel[0])]
        except Exception:
            return None

    def _retry_task(self):
        """重试：已中断 / 失败的任务重新下载"""
        task = self._selected_task()
        if not task:
            messagebox.showinfo("提示", "请先在列表中选中一个任务")
            return
        if task.get("status") in ("下载中", "等待中"):
            messagebox.showinfo("提示", "该任务正在下载中")
            return

        # ── MC 本体 / 加载器任务：按版本号重跑完整安装流程 ──
        if task.get("kind") == "mcver":
            vid = task.get("mcver")
            if not vid:
                messagebox.showinfo("提示", "这条记录缺少版本号，无法重试")
                return
            loader = task.get("loader") or None
            mc = Path(task.get("mc_root") or self.var_dir.get())
            task["status"] = "等待中"
            task["percent"] = 0.0
            task["detail"] = ""
            task["error"] = ""
            self._render_tasks()

            def runner():
                msg = ""
                try:
                    msg = self._install_mc(
                        mc, {"project_id": vid, "_kind": "mcver"},
                        None, loader=loader, task=task)
                    if task.get("status") != "失败":
                        task["status"] = "完成"
                        task["percent"] = 100.0
                except Exception as e:
                    task["status"] = "失败"
                    task["error"] = str(e)
                    msg = "重试失败: %s" % e
                save_history(self.tasks)
                self._task_update()
                self.log(msg)

            threading.Thread(target=runner, daemon=True).start()
            self.log("重新安装: %s" % task.get("name", ""))
            return

        url = task.get("url")
        if not url:
            messagebox.showinfo("提示", "这条记录缺少下载地址，无法重试")
            return
        dest = Path(task.get("dest", ""))
        if not str(dest):
            messagebox.showinfo("提示", "这条记录缺少保存路径")
            return
        task["status"] = "等待中"
        task["percent"] = 0.0
        task["detail"] = ""
        task["error"] = ""
        self._render_tasks()
        self._start_task(url, dest, task.get("sha"), task.get("name", ""), task=task)
        self.log("重新下载: %s" % task.get("name", ""))

    def _task_double_click(self):
        task = self._selected_task()
        if not task:
            return
        if task.get("status") in ("完成", "已存在"):
            self._open_task_dir()
        else:
            self._retry_task()

    def _stop_task(self):
        """停止正在下载的选中任务"""
        task = self._selected_task()
        if not task:
            messagebox.showinfo("提示", "请先在列表中选中一个任务")
            return
        if task.get("status") not in ("下载中", "等待中", "正在停止…"):
            messagebox.showinfo("提示", "该任务当前不在下载中")
            return
        ev = task.get("_cancel")
        if ev is None:
            ev = threading.Event()
            task["_cancel"] = ev
        ev.set()
        task["status"] = "正在停止…"
        self._render_tasks()
        self.log("正在停止: %s" % task.get("name", ""))

    def _clear_finished(self):
        """清除已结束（完成/已存在/失败/已停止/已中断）的任务记录"""
        done_states = ("完成", "已存在", "失败", "已停止", "已中断")
        keep = [t for t in self.tasks if t.get("status") not in done_states]
        n = len(self.tasks) - len(keep)
        if n <= 0:
            messagebox.showinfo("提示", "没有已结束的任务可清除")
            return
        self.tasks = keep
        save_history(self.tasks)
        self._render_tasks()
        self.log("已清除 %d 条已结束的任务记录" % n)

    def _build_fab(self):
        """右下角悬浮按钮：查看所有下载任务状态"""
        c = tk.Canvas(self.root, width=60, height=60, bg=COLORS["bg"],
                      highlightthickness=0)
        c.create_oval(3, 3, 57, 57, fill=COLORS["accent"], outline="")
        c.create_text(30, 29, text="⬇", fill="#ffffff", font=(FONT, 20, "bold"))
        c.place(relx=1.0, rely=1.0, x=-22, y=-22, anchor="se")
        c.bind("<Button-1>", lambda e: self._show_tasks())
        self.fab = c

    # ---------------------------------------------------------- MC 版本详情
    def _open_mcver(self, vid):
        self.cur_mcver = vid
        self.mcver_choice = tk.StringVar(value="vanilla")
        self.lbl_title.configure(text="← %s · 选择安装方式" % vid)
        self.page_list.pack_forget()
        self.page_detail.pack_forget()
        self._build_mcver_page(vid)
        self.page_mcver.pack(fill=tk.BOTH, expand=True, padx=16, pady=12)
        self._load_mcver_loaders(vid)

    def _build_mcver_page(self, vid):
        for w in self.page_mcver.winfo_children():
            w.destroy()

        head = tk.Frame(self.page_mcver, bg=COLORS["panel"])
        head.pack(fill=tk.X, pady=(0, 10))
        hb = tk.Frame(head, bg=COLORS["panel"])
        hb.pack(fill=tk.X, padx=16, pady=14)
        # 标题行：版本号 + 转圈加载指示
        trow = tk.Frame(hb, bg=COLORS["panel"])
        trow.pack(fill=tk.X)
        tk.Label(trow, text=vid, bg=COLORS["panel"], fg=COLORS["text"],
                 font=(FONT, 16, "bold"), anchor="w").pack(side=tk.LEFT)
        self.spinner = Spinner(trow, size=20, bg=COLORS["panel"])
        self.spinner.cv.pack(side=tk.LEFT, padx=(12, 0))
        self.spinner.start()

        self.lbl_mcver_sub = tk.Label(
            hb, text="正在查询该版本可用的加载器…", bg=COLORS["panel"],
            fg=COLORS["muted"], font=(FONT, FS_SM), anchor="w")
        self.lbl_mcver_sub.pack(fill=tk.X, pady=(4, 0))

        body = tk.Frame(self.page_mcver, bg=COLORS["panel"])
        body.pack(fill=tk.BOTH, expand=True, pady=(0, 10))
        tk.Label(body, text="选择要安装的加载器（右侧可选具体版本）",
                 bg=COLORS["panel"], fg=COLORS["muted"], font=(FONT, FS_SM),
                 anchor="w").pack(fill=tk.X, padx=16, pady=(12, 6))

        self.loader_rows = {}
        self.loader_ver_cb = {}
        for key in ("vanilla", "fabric", "quilt", "forge", "neoforge", "optifine"):
            row = tk.Frame(body, bg=COLORS["panel"])
            row.pack(fill=tk.X, padx=16, pady=4)
            rb = tk.Radiobutton(
                row, variable=self.mcver_choice, value=key,
                bg=COLORS["panel"], fg=COLORS["text"],
                selectcolor=COLORS["card"], activebackground=COLORS["panel"],
                activeforeground=COLORS["text"], font=(FONT, FS),
                anchor="w", text=key, cursor="hand2")
            rb.pack(side=tk.LEFT)
            cb = None
            if key != "vanilla":      # 原版没有可选版本，不建下拉框
                cb = ttk.Combobox(row, state="disabled", width=22,
                                  font=(FONT, FS_SM), values=[])
                cb.pack(side=tk.RIGHT, padx=(6, 2))
            st = tk.Label(row, text="检测中…", bg=COLORS["panel"],
                          fg=COLORS["muted"], font=(FONT, FS_SM))
            st.pack(side=tk.RIGHT, padx=(0, 4))
            self.loader_rows[key] = (rb, st)
            self.loader_ver_cb[key] = cb

        # ── 自定义版本名称（仅加载器安装可改名；原版禁用） ──
        name_row = tk.Frame(body, bg=COLORS["panel"])
        name_row.pack(fill=tk.X, padx=16, pady=(10, 2))
        tk.Label(name_row, text="版本名称（可选）", bg=COLORS["panel"],
                 fg=COLORS["muted"], font=(FONT, FS_SM)).pack(
                     side=tk.LEFT, padx=(0, 8))
        self.var_ver_name = tk.StringVar(value="")
        self.ent_ver_name = tk.Entry(
            name_row, textvariable=self.var_ver_name, width=32,
            font=(FONT, FS_SM), bg=COLORS["bg"], fg=COLORS["text"],
            insertbackground=COLORS["text"], relief=tk.FLAT, bd=1,
            state=tk.DISABLED)
        self.ent_ver_name.pack(side=tk.LEFT, padx=(0, 8))
        self.lbl_ver_name_hint = tk.Label(
            name_row, text="原版即官方版本号，无法重命名", bg=COLORS["panel"],
            fg=COLORS["muted"], font=(FONT, FS_SM))
        self.lbl_ver_name_hint.pack(side=tk.LEFT)
        self.mcver_choice.trace_add("write", self._on_mcver_choice)

        foot = tk.Frame(self.page_mcver, bg=COLORS["bg"])
        foot.pack(fill=tk.X)
        self._button(foot, "返回列表", self._show_list, small=True).pack(
            side=tk.LEFT, padx=(0, 8))
        self._button(foot, "下载并安装", self._install_mcver,
                     primary=True).pack(side=tk.LEFT)
        tk.Label(foot, text="安装时会弹出目录选择", bg=COLORS["bg"],
                 fg=COLORS["muted"], font=(FONT, FS_SM)).pack(
                     side=tk.LEFT, padx=12)

    def _on_mcver_choice(self, *a):
        """切换加载器时启用/禁用「版本名称」输入；原版禁用并说明"""
        if getattr(self, "mcver_choice", None) is None:
            return
        vanilla = (self.mcver_choice.get() == "vanilla")
        st = tk.DISABLED if vanilla else tk.NORMAL
        try:
            self.ent_ver_name.configure(state=st)
        except Exception:
            return
        if vanilla:
            self.lbl_ver_name_hint.configure(
                text="原版即官方版本号，无法重命名")
        else:
            self.lbl_ver_name_hint.configure(
                text="装完后在 PCL 里显示的版本名；留空用默认")

    def _sanitize_ver_name(self, s):
        """清洗成合法的文件夹/版本名（去掉 Windows 非法字符并限长）"""
        bad = set('<>:"/\\|?*')
        out = "".join(ch for ch in (s or "") if ch not in bad and ord(ch) >= 32)
        out = out.strip().strip(".")
        return out[:60]

    def _load_mcver_loaders(self, vid):
        def work():
            return loader_availability(vid)

        def done(res):
            try:
                self.spinner.stop()
                self.spinner.cv.pack_forget()
            except Exception:
                pass
            for key, (rb, st) in self.loader_rows.items():
                item = res.get(key) or [key, None, "", []]
                name = item[0]
                ver = item[1]
                err = item[2] if len(item) > 2 else ""
                vers = item[3] if len(item) > 3 else []
                cb = self.loader_ver_cb.get(key)
                rb.configure(text=name)
                if key == "vanilla":
                    st.configure(text="直接安装 Minecraft 本体", fg=COLORS["muted"])
                elif err:
                    st.configure(text=err, fg=COLORS["warn"])
                    rb.configure(state=tk.DISABLED)
                elif ver:
                    st.configure(text="可用 · %s" % ver, fg=COLORS["accent2"])
                    if cb is not None and vers:
                        cb.configure(values=["最新"] + list(vers),
                                     state="readonly")
                        cb.current(0)
                else:
                    st.configure(text="该版本无构建", fg=COLORS["danger"])
                    rb.configure(state=tk.DISABLED)
            self.lbl_mcver_sub.configure(
                text="绿色=可用　灰色=不支持　黄色=查询失败。选好后点「下载并安装」。")

        def runner():
            res = work()
            self.root.after(0, lambda: done(res))

        threading.Thread(target=runner, daemon=True).start()

    def _install_mcver(self):
        vid = getattr(self, "cur_mcver", None)
        if not vid:
            return
        choice = self.mcver_choice.get()
        if choice == "optifine":
            messagebox.showinfo(
                "OptiFine",
                "OptiFine 必须用它自己的安装器，本工具暂只做可用性检测。\n"
                "建议：先装原版或 Fabric，再把 OptiFine 的 jar 放进 mods。")
            return
        mc = self._ask_dir_for()
        if mc is None:
            return
        lt = None if choice == "vanilla" else choice

        # 自定义版本名称（仅加载器安装可改；原版忽略）
        custom = self.var_ver_name.get().strip() if choice != "vanilla" else ""
        if custom:
            custom = self._sanitize_ver_name(custom)
            if not custom:
                messagebox.showwarning(
                    "版本名称", "版本名称含非法字符，已忽略，使用默认名称。")
                custom = ""
            elif custom == vid:
                messagebox.showerror(
                    "版本名称", "不能与原版版本号 %s 同名，请换一个。" % vid)
                return
            elif (mc / "versions" / custom).exists():
                if not messagebox.askyesno(
                        "版本名称",
                        "已存在名为「%s」的版本，覆盖它吗？" % custom):
                    return

        # 读取该加载器行右侧选择的版本（"最新" 表示不指定）
        sel_ver = None
        cb = getattr(self, "loader_ver_cb", {}).get(choice)
        if cb is not None:
            v = (cb.get() or "").strip()
            if v and v != "最新":
                sel_ver = v

        item = {"project_id": vid, "_kind": "mcver", "title": vid}
        t = self._new_task(
            "%s 本体" % vid,
            mc / "versions" / vid / ("%s.jar" % vid),
            extra={"kind": "mcver", "mcver": vid, "loader": lt or "",
                   "loader_ver": sel_ver or "", "mc_root": str(mc)})

        def runner():
            try:
                msg = self._install_mc(mc, item, None, loader=lt, task=t,
                                       loader_ver=sel_ver, ver_name=custom)
            except Exception as e:
                t["status"] = "失败"
                t["error"] = str(e)
                save_history(self.tasks)
                self._task_update()
                self.root.after(0, lambda: messagebox.showerror("安装失败", str(e)))
                return
            t["status"] = "完成"
            t["percent"] = 100.0
            t["detail"] = ""
            save_history(self.tasks)
            self._task_update()
            self._set_progress(100)
            self.log(msg)
            self.root.after(0, lambda: messagebox.showinfo("安装完成", msg))

        threading.Thread(target=runner, daemon=True).start()

    # ---------------------------------------------------------- 详情页
    def _show_list(self):
        if not hasattr(self, "page_detail"):
            return
        self.page_detail.pack_forget()
        if hasattr(self, "page_mcver"):
            self.page_mcver.pack_forget()
        self.page_list.pack(fill=tk.BOTH, expand=True, padx=16, pady=12)
        self.lbl_title.configure(text="SurPlay 资源下载器")

    def _open_detail(self):
        sel = self.tree.selection()
        if not sel:
            return
        item = self.results[self.tree.index(sel[0])]
        if item.get("_kind") == "mcver":
            self._open_mcver(item["project_id"])
            return
        self.cur_detail = item
        # 继承列表页已选的「版本 / 加载器」，进详情页直接落到对应筛选
        mc_pref = (self.var_mc.get() or "").strip()
        ld_pref = (self.var_loader.get() or "").strip()
        self.filter_mc = mc_pref or "全部"
        self.filter_loader = ("全部" if (not ld_pref or ld_pref == "原版")
                              else ld_pref)
        self.lbl_title.configure(text="← 资源下载 · " + str(item.get("title")))
        self.page_list.pack_forget()
        self._build_detail_page()
        self.page_detail.pack(fill=tk.BOTH, expand=True, padx=16, pady=12)
        self._load_detail()

    def _build_detail_page(self):
        for w in self.page_detail.winfo_children():
            w.destroy()
        it = self.cur_detail or {}

        info = tk.Frame(self.page_detail, bg=COLORS["panel"])
        info.pack(fill=tk.X, pady=(0, 10))
        box = tk.Frame(info, bg=COLORS["panel"])
        box.pack(fill=tk.X, padx=16, pady=14)
        trow = tk.Frame(box, bg=COLORS["panel"])
        trow.pack(fill=tk.X)
        tk.Label(trow, text=it.get("title") or "", bg=COLORS["panel"],
                 fg=COLORS["text"], font=(FONT, 15, "bold"),
                 anchor="w").pack(side=tk.LEFT)
        self.dspinner = Spinner(trow, size=18, bg=COLORS["panel"])
        self.dspinner.cv.pack(side=tk.LEFT, padx=(10, 0))
        self.dspinner.start()
        self.lbl_desc = tk.Label(box, text="正在加载…", bg=COLORS["panel"],
                                 fg=COLORS["muted"], font=(FONT, FS_SM),
                                 anchor="w", justify="left", wraplength=720)
        self.lbl_desc.pack(fill=tk.X, pady=(4, 6))
        self.lbl_meta = tk.Label(box, text="", bg=COLORS["panel"],
                                 fg=COLORS["muted"], font=(FONT, FS_SM), anchor="w")
        self.lbl_meta.pack(fill=tk.X, pady=(0, 10))
        bar = tk.Frame(box, bg=COLORS["panel"])
        bar.pack(fill=tk.X)
        self._button(bar, "打开 Modrinth", self._open_url, small=True).pack(
            side=tk.LEFT, padx=(0, 8))
        self._button(bar, "复制名称", lambda: self._copy(it.get("title")),
                     small=True).pack(side=tk.LEFT, padx=(0, 8))
        self._button(bar, "复制链接", self._copy_url, small=True).pack(
            side=tk.LEFT, padx=(0, 8))
        self._button(bar, "返回列表", self._show_list, small=True).pack(side=tk.LEFT)

        fcard = tk.Frame(self.page_detail, bg=COLORS["panel"])
        fcard.pack(fill=tk.X, pady=(0, 10))
        fin = tk.Frame(fcard, bg=COLORS["panel"])
        fin.pack(fill=tk.X, padx=16, pady=10)
        self.filter_row1 = tk.Frame(fin, bg=COLORS["panel"])
        self.filter_row1.pack(fill=tk.X, pady=(0, 6))
        self.filter_row2 = tk.Frame(fin, bg=COLORS["panel"])
        self.filter_row2.pack(fill=tk.X)

        vc = tk.Frame(self.page_detail, bg=COLORS["panel"])
        vc.pack(fill=tk.BOTH, expand=True)
        self.vtree = ttk.Treeview(vc, columns=("mc", "ver", "loader", "date", "file"),
                                  show="headings")
        for col, txt, w, a, st in [
                ("mc", "MC 版本", 110, tk.W, False),
                ("ver", "版本号", 170, tk.W, False),
                ("loader", "加载器", 130, tk.W, False),
                ("date", "发布时间", 110, tk.W, False),
                ("file", "文件名", 360, tk.W, True)]:
            self.vtree.heading(col, text=txt)
            self.vtree.column(col, width=w, anchor=a, stretch=st)
        vsb = ttk.Scrollbar(vc, orient=tk.VERTICAL, command=self.vtree.yview)
        self.vtree.configure(yscroll=vsb.set)
        self.vtree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True, padx=(6, 0), pady=6)
        vsb.pack(side=tk.RIGHT, fill=tk.Y, pady=6)
        self.vtree.bind("<Double-1>", lambda e: self._download_version())

    def _load_detail(self):
        pid = (self.cur_detail or {}).get("project_id")

        def work():
            proj, vs = {}, []
            try:
                proj = mr_project(pid)
            except Exception:
                pass
            try:
                vs = mr_versions(pid) or []
            except Exception:
                pass
            return proj, vs

        def done(res):
            try:
                self.dspinner.stop()
                self.dspinner.cv.pack_forget()
            except Exception:
                pass
            proj, vs = res
            self.detail_versions = vs
            if proj:
                desc = (proj.get("description") or "").strip()
                if len(desc) > 280:
                    desc = desc[:280] + "…"
                self.lbl_desc.configure(text=desc or "（无简介）")
                self.lbl_meta.configure(text=(
                    f"⬇ {proj.get('downloads', 0):,}    ｜    "
                    f"更新于 {str(proj.get('updated', ''))[:10]}    ｜    来源 Modrinth"))
            else:
                self.lbl_desc.configure(text="（详情获取失败，版本列表仍可用）")
            self._build_filters()
            self._render_versions()

        def runner():
            res = work()
            self.root.after(0, lambda: done(res))

        threading.Thread(target=runner, daemon=True).start()

    def _chip(self, parent, text, active, cmd):
        bg = COLORS["accent"] if active else COLORS["card"]
        fg = "#ffffff" if active else COLORS["text"]
        b = tk.Label(parent, text=text, bg=bg, fg=fg, font=(FONT, FS_SM),
                     padx=10, pady=3, cursor="hand2")
        b.pack(side=tk.LEFT, padx=(0, 6))
        b.bind("<Button-1>", lambda e: cmd())

    def _build_filters(self):
        for row in (self.filter_row1, self.filter_row2):
            for w in row.winfo_children():
                w.destroy()
        import re

        def vkey(s):
            nums = re.findall(r"\d+", s)
            return [int(n) for n in nums] if nums else [0]

        mcs = []
        for v in self.detail_versions:
            for g in (v.get("game_versions") or []):
                if g not in mcs:
                    mcs.append(g)
        mcs.sort(key=vkey, reverse=True)
        self.mc_options = ["全部"] + mcs[:16]
        if self.filter_mc != "全部" and self.filter_mc not in self.mc_options:
            # 列表页选的版本该资源没有 → 退回「全部」，避免空列表
            self.filter_mc = "全部"
        tk.Label(self.filter_row1, text="实例筛选", bg=COLORS["panel"],
                 fg=COLORS["muted"], font=(FONT, FS_SM)).pack(side=tk.LEFT, padx=(0, 10))
        for m in self.mc_options:
            self._chip(self.filter_row1, m, m == self.filter_mc,
                       lambda x=m: self._set_filter("mc", x))

        lds = []
        for v in self.detail_versions:
            for l in (v.get("loaders") or []):
                if l not in lds:
                    lds.append(l)
        self.loader_options = ["全部"] + lds
        if self.filter_loader != "全部" and self.filter_loader not in self.loader_options:
            self.filter_loader = "全部"
        tk.Label(self.filter_row2, text="加载器筛选", bg=COLORS["panel"],
                 fg=COLORS["muted"], font=(FONT, FS_SM)).pack(side=tk.LEFT, padx=(0, 10))
        for l in self.loader_options:
            self._chip(self.filter_row2, l, l == self.filter_loader,
                       lambda x=l: self._set_filter("loader", x))

    def _set_filter(self, kind, val):
        if kind == "mc":
            self.filter_mc = val
        else:
            self.filter_loader = val
        self._build_filters()
        self._render_versions()

    def _render_versions(self):
        self.vtree.delete(*self.vtree.get_children())
        cnt = 0
        for v in self.detail_versions:
            gvs = v.get("game_versions") or []
            lds = v.get("loaders") or []
            if self.filter_mc != "全部" and self.filter_mc not in gvs:
                continue
            if self.filter_loader != "全部" and self.filter_loader not in lds:
                continue
            files = v.get("files") or []
            prim = next((f for f in files if f.get("primary")), None) \
                or (files[0] if files else {})
            self.vtree.insert("", tk.END, iid=str(id(v)), values=(
                ", ".join(gvs[:3]), v.get("version_number", ""),
                ",".join(lds), str(v.get("date_published", ""))[:10],
                prim.get("filename", "")))
            cnt += 1
        if cnt == 0:
            self.log("当前筛选下没有版本（%s / %s），点「全部」可放宽条件"
                     % (self.filter_mc, self.filter_loader))
        else:
            self.log("可选版本 %d 个（%s / %s）"
                     % (cnt, self.filter_mc, self.filter_loader))
            kids = self.vtree.get_children()
            if kids:                       # 自动选中第一条，直接可双击下载
                self.vtree.selection_set(kids[0])
                self.vtree.focus(kids[0])

    def _download_version(self):
        sel = self.vtree.selection()
        if not sel:
            messagebox.showinfo("提示", "请先选中一个版本")
            return
        iid = sel[0]
        v = next((x for x in self.detail_versions if str(id(x)) == iid), None)
        if not v:
            return
        files = v.get("files") or []
        prim = next((f for f in files if f.get("primary")), None) \
            or (files[0] if files else None)
        if not prim or not prim.get("url"):
            messagebox.showinfo("提示", "该版本没有可下载文件")
            return

        kind = (self.cur_detail or {}).get("_kind")
        install_dir = self._ask_install_dir(kind)
        if install_dir is None:
            return
        dest = install_dir / (prim.get("filename") or "download.jar")

        sha = (prim.get("hashes") or {}).get("sha1")
        self._start_task(prim["url"], dest, sha,
                         prim.get("filename") or "download.jar")
        self.log(f"已加入下载任务 -> {dest}")
        messagebox.showinfo(
            "已开始下载",
            f"{prim.get('filename')}\n\n保存到：\n{dest}\n\n"
            "点右下角蓝色按钮可查看下载进度。")

    def _open_url(self):
        import webbrowser
        pid = (self.cur_detail or {}).get("project_id")
        if pid:
            webbrowser.open(f"https://modrinth.com/project/{pid}")

    def _copy(self, text):
        if not text:
            return
        self.root.clipboard_clear()
        self.root.clipboard_append(str(text))
        self.log(f"已复制：{text}")

    def _copy_url(self):
        pid = (self.cur_detail or {}).get("project_id")
        if pid:
            self._copy(f"https://modrinth.com/project/{pid}")

    # ---------------------------------------------------------- 图标
    def _load_icon(self, idx, item):
        """异步下载并缓存 Modrinth 图标（无 Pillow 时静默跳过）"""
        if not HAS_PIL:
            return
        url = item.get("icon_url")
        if not url:
            return
        iid = str(idx)
        if url in self.icon_cache:
            if self.tree.exists(iid):
                self.tree.item(iid, image=self.icon_cache[url])
            return

        def work():
            try:
                req = urllib.request.Request(url, headers={"User-Agent": UA})
                with urllib.request.urlopen(req, timeout=20) as r:
                    return r.read()
            except Exception:
                return None

        def done(data):
            if not data:
                return
            try:
                from io import BytesIO
                img = Image.open(BytesIO(data)).convert("RGBA")
                img.thumbnail((48, 48), Image.LANCZOS)
                photo = ImageTk.PhotoImage(img)
            except Exception:
                return
            self.icon_cache[url] = photo
            if self.tree.exists(iid):
                self.tree.item(iid, image=photo)

        def runner():
            data = work()
            self.root.after(0, lambda: done(data))

        threading.Thread(target=runner, daemon=True).start()

    # ---------------------------------------------------------- 搜索
    def _search(self):
        q = self.var_q.get().strip()
        kind = self.var_kind.get()
        self.tree.delete(*self.tree.get_children())
        self.results = []
        self.log(f"搜索 [{kind}] {q!r} ...")

        def work():
            try:
                if kind == "mcver":
                    hits = []
                    for v in mojang_versions():
                        cat = mc_category_of(v.get("id"), v.get("type"))
                        if self.mc_category != "全部" and cat != self.mc_category:
                            continue
                        if q and q.lower() not in v["id"].lower():
                            continue
                        hits.append({
                            "title": v["id"],
                            "version": cat,
                            "loader": v.get("type", ""),
                            "downloads": 0,
                            "project_id": v["id"],
                            "url": v["url"],
                            "_kind": "mcver",
                        })
                        if len(hits) >= 80:
                            break
                    return hits
                ptype = kind
                ld = self.var_loader.get()
                if ld == "原版":
                    ld = None
                hits = mr_search(q, ptype, mcver=self.var_mc.get().strip() or None,
                                 loader=ld)
                out = []
                for h in hits:
                    out.append({
                        "title": h.get("title"),
                        "desc": h.get("description") or "",
                        "icon_url": h.get("icon_url") or "",
                        "version": h.get("latest_version") or "",
                        "loader": ", ".join(h.get("categories") or [])[:14],
                        "downloads": h.get("downloads") or 0,
                        "project_id": h.get("project_id") or h.get("slug"),
                        "url": None,
                        "_kind": "modrinth",
                    })
                return out
            except Exception as e:
                self.log(f"搜索失败: {e}")
                return []

        def done(hits):
            self.results = hits
            for i, h in enumerate(hits):
                self.tree.insert("", tk.END, iid=str(i), values=(
                    h["title"], (h.get("desc") or "")[:110],
                    h["version"], h["loader"], h["downloads"]))
            self.log(f"找到 {len(hits)} 条结果")
            for i, h in enumerate(hits[:30]):
                if h.get("icon_url"):
                    self._load_icon(i, h)

        self._run_async(work, done)

    # ---------------------------------------------------------- 下载安装
    def _download_selected(self):
        sel = self.tree.selection()
        if not sel:
            messagebox.showinfo("提示", "请先在列表中选中一项")
            return
        idx = self.tree.index(sel[0])
        item = self.results[idx]
        mc = self._ask_dir_for(item.get("_kind"))
        if mc is None:
            return
        target = self.var_target.get().strip() or None

        self.log(f"开始处理: {item['title']}")
        self.var_prog.set(5)

        def work():
            try:
                if item["_kind"] == "mcver":
                    return self._install_mc(mc, item, target)
                # Modrinth 资源：取该项目的版本列表，挑最新兼容的
                vs = mr_versions(item["project_id"],
                                 mcver=self.var_mc.get().strip() or None,
                                 loader=self.var_loader.get())
                if not vs:
                    return "该项目没有匹配当前 MC 版本/加载器的版本"
                v = vs[0]
                files = v.get("files") or []
                prim = next((f for f in files if f.get("primary")), None) or (files[0] if files else None)
                if not prim or not prim.get("url"):
                    return "没有可下载的文件"
                url = prim["url"]
                fname = prim.get("filename") or f"{item['project_id']}-{v.get('version_number')}.jar"
                # 按类型决定落地目录
                sub = dict((t, s) for t, p, s in KINDS).get(
                    "Mod")  # 默认 mods
                for text, ptype2, sub2 in KINDS:
                    if ptype2 == self.var_kind.get():
                        sub = sub2
                        break
                if sub is None:
                    sub = "mods"
                dest_dir = (mc / "versions" / target) if target else mc
                dest = dest_dir / sub / fname
                st = self.dl.download(url, dest)
                return f"安装完成 -> {dest}"
            except Exception as e:
                return f"出错: {e}"

        def done(msg):
            self.log(msg)
            self.var_prog.set(100)
            messagebox.showinfo("完成", msg)

        self._run_async(work, done)

    # ---------------------------------------------------------- 异步
    def _run_async(self, work, done):
        def _t():
            res = work()
            self.root.after(0, lambda: done(res))
        threading.Thread(target=_t, daemon=True).start()

    # ---------------------------------------------------------- 安装 MC 版本
    # ---------------------------------------------------------- 文件补全
    def _mojang_detail_by_id(self, vid):
        """按版本 id 从 Mojang 清单取 version json（本地缺失父版本时回退用）"""
        try:
            for v in mojang_versions():
                if v.get("id") == vid:
                    return mojang_version_detail(v["url"])
        except Exception:
            pass
        return None

    def _complete_version(self, mc_root, vid, logfn=None, progfn=None):
        """文件补全：扫描某个已安装版本的全部文件，下载缺失/损坏的
        （client.jar、依赖库、资产索引、资产对象），使其可被 PCL 正常启动。
        PCL CE 在大陆禁用了自带的文件补全，于是这里补上；安装完成后也自动调用。"""
        logfn = logfn or self.log
        progfn = progfn or self._set_progress
        self._ensure_mc_structure(mc_root)

        # 1) 构造继承链（优先读本地 json；父版本缺失则回 Mojang 拉）
        chain = []
        cur = vid
        guard = 0
        while cur and guard < 30:
            guard += 1
            vjson = mc_root / "versions" / cur / (cur + ".json")
            data = None
            if vjson.exists():
                try:
                    data = json.loads(vjson.read_text(encoding="utf-8"))
                except Exception:
                    data = None
            if data is None:
                data = self._mojang_detail_by_id(cur)
            if not data:
                logfn("  缺失版本定义，无法补全其依赖: %s" % cur)
                break
            chain.append((cur, data))
            nxt = (data.get("inheritsFrom") or "").strip()
            cur = nxt or None
        if not chain:
            return "找不到版本 %s 的本地信息，无法补全" % vid

        # 2) 收集所有待检文件（本体 jar + 依赖库 + 资产索引）
        jobs = []  # (kind, url_builder, dest, sha, 显示名)
        for cvid, data in chain:
            cli = (data.get("downloads") or {}).get("client") or {}
            if cli.get("url"):
                jar = mc_root / "versions" / cvid / (cvid + ".jar")
                jobs.append(("jar", lambda u=cli["url"]: u, jar,
                             cli.get("sha1"), "本体 %s.jar" % cvid))
        for rel, sha in collect_libraries(chain):
            ru = rel.replace("\\", "/")
            dest = mc_root / "libraries" / rel
            jobs.append(("lib", lambda u=ru: LIBRARIES_URL + u, dest,
                         sha, "库 " + ru.split("/")[-1]))
        # 资产索引：沿继承链找第一个声明了 assetIndex 的版本
        # （NeoForge 等顶层通常不含，继承自父版本；只查顶层会导致资产对象完全不下载）
        idx_id = idx_url = idx_sha = None
        for _cvid, _data in chain:
            _ai = (_data.get("assetIndex") or {})
            if _ai.get("id") and _ai.get("url"):
                idx_id, idx_url, idx_sha = _ai.get("id"), _ai.get("url"), _ai.get("sha1")
                break
        if idx_id and idx_url:
            idx_path = mc_root / "assets" / "indexes" / ("%s.json" % idx_id)
            # BMCLAPI 优先（国内 Mojang CDN 常慢/被墙），Mojang 回退
            jobs.append(("idx", lambda iid=idx_id: ASSETS_MIRROR + "indexes/%s.json" % iid,
                         idx_path, idx_sha, "资产索引 %s" % idx_id))

        logfn("开始补全版本 %s：缺失文件自动下载，已存在则跳过…" % vid)
        ok = fail = skip = 0
        failed = []
        n = max(1, len(jobs))
        for i, (kind, url_fn, dest, sha, name) in enumerate(jobs):
            u = url_fn()
            st = self.dl.download(u, dest, expect_sha1=sha)
            if st == "fail" and kind == "lib":
                ru = str(dest.relative_to(mc_root / "libraries")).replace("\\", "/")
                st = self.dl.download(LIBRARIES_MIRROR + ru, dest, expect_sha1=sha)
            if st == "fail" and kind == "idx":
                st = self.dl.download(idx_url, dest, expect_sha1=sha)
            if st == "ok":
                ok += 1
            elif st == "fail":
                fail += 1
                failed.append(name)
            else:
                skip += 1
            progfn(50.0 * i / n)

        # 3) 资产对象（读索引后按 objects 批量并发下载，BMCLAPI 优先、Mojang 回退）
        if idx_id and idx_path.exists():
            try:
                idx_data = json.loads(idx_path.read_text(encoding="utf-8"))
            except Exception:
                idx_data = None
            if idx_data:
                objs = [(k, o.get("hash"))
                        for k, o in (idx_data.get("objects") or {}).items()
                        if o.get("hash")]
                total = max(1, len(objs))
                done = 0
                from concurrent.futures import ThreadPoolExecutor

                def _one(k, h):
                    ob = mc_root / "assets" / "objects" / h[:2] / h
                    try:
                        st = self.dl.download(
                            ASSETS_MIRROR + "objects/" + h[:2] + "/" + h, ob,
                            expect_sha1=h)
                        if st == "fail":
                            st = self.dl.download(
                                ASSETS_URL + h[:2] + "/" + h, ob, expect_sha1=h)
                        return k, st
                    except Exception:
                        return k, "fail"

                with ThreadPoolExecutor(max_workers=10) as ex:
                    for k, st in ex.map(lambda p: _one(*p), objs):
                        if st == "ok":
                            ok += 1
                        elif st == "fail":
                            fail += 1
                            failed.append("资源 " + k)
                        else:
                            skip += 1
                        done += 1
                        progfn(50 + 50.0 * done / total)
        # 3.5) 版本 jar：NeoForge/Forge 安装器只生成 json，不生成
        #      versions/<id>/<id>.jar；而 PCL 在 json 无 "jar" 键时按「版本ID.jar」
        #      判定，误认为缺失 → 触发下载 → 地区受限 → 启动取消。这里补上
        jar_msg = ""
        try:
            jar_msg = self._ensure_version_jar(mc_root, vid, logfn)
        except Exception as e:
            jar_msg = "补版本 jar 出错: %s" % e
            logfn("  " + jar_msg)

        # 4) Java 运行时：MC 1.21.1+/26.x 分别要求 Java 21/25，PCL CE 在大陆
        #    下载不了 Java，会导致启动被直接取消（CancelledException）→ 这里补上
        jv = None
        for _cvid, _data in chain:
            if _data.get("javaVersion"):
                jv = _data["javaVersion"]
                break
        java_msg = ""
        if jv and jv.get("component"):
            try:
                java_msg = self._ensure_java_runtime(
                    mc_root, jv["component"], jv.get("majorVersion"), logfn, progfn)
            except Exception as e:
                java_msg = "Java 运行时补全出错: %s" % e
                logfn("  " + java_msg)

        progfn(100)
        summary = ("文件补全完成：版本 %s\n新增 %d / 已存在 %d / 失败 %d"
                   % (vid, ok, skip, fail))
        if jar_msg:
            summary += "\n" + jar_msg
        if java_msg:
            summary += "\n" + java_msg
        if failed:
            summary += "\n失败项（可重试）: " + ", ".join(failed[:8])
        logfn(summary)
        return summary

    # ------------------------------------------------------- Forge/NeoForge 版本修正
    def _ensure_version_jar(self, mc_root, vid, logfn=None):
        """修正 Forge/NeoForge 版本 json，使其能被 PCL 判定完整且被 FML 正常加载。

        NeoForge 26.x 实测（0.4.1.0 攻克）需要三件事，缺一就报错：
          1. json 里没有 "jar" 键时 PCL 会去找 versions/<id>/<id>.jar，
             找不到就判定「文件缺失」→ 想下载 → 地区受限 → 启动被取消。
             解法：把 "jar" 指到父版本 id（官方字段，正规做法）。
             注意：不要真放一份 <id>.jar，否则会被 FML 当成开发环境 jar。
          2. `net.neoforged:neoforge:<ver>:universal` 必须出现在 libraries 里，
             否则 FML 报 "patched Minecraft jar is missing"（其实缺的是 NeoForge 本体）。
          3. patched 客户端 jar 必须在 classpath 上，且其 MANIFEST 要带
             `Minecraft-Dists: client`，否则被 InDevJarLocator 当成 dev jar，
             报 "dev environment Minecraft jar ... out-of-date gradle plugin"。
             它按 maven 坐标 minecraft-client-patched:<mcVersion>-<neoFormVersion> 找。
        """
        logfn = logfn or self.log
        vjson = mc_root / "versions" / vid / (vid + ".json")
        if not vjson.exists():
            return ""
        try:
            d = json.loads(vjson.read_text(encoding="utf-8"))
        except Exception:
            return ""

        # 已扁平化（无 inheritsFrom）的实例是自包含的，一律不动，避免误伤整合包
        if not d.get("inheritsFrom"):
            return ""

        args = ((d.get("arguments") or {}).get("game") or [])

        def arg(name):
            for i, a in enumerate(args):
                if a == name and i + 1 < len(args):
                    return args[i + 1]
            return None

        nf_ver = arg("--fml.neoForgeVersion")
        forge_ver = arg("--fml.forgeVersion")
        mc_ver = arg("--fml.mcVersion") or d.get("inheritsFrom")
        nf_build = arg("--fml.neoFormVersion")
        # 现代 Forge/NeoForge 的 json 往往不带 --fml.*Version 参数，从 libraries 兜底推断
        if not nf_ver:
            for _n in [l.get("name", "") for l in (d.get("libraries") or [])]:
                if _n.startswith("net.neoforged:neoforge:"):
                    nf_ver = _n.split(":")[2]
                    break
        if not forge_ver:
            for _n in [l.get("name", "") for l in (d.get("libraries") or [])]:
                if (_n.startswith("net.minecraftforge:forge:")
                        and _n.endswith(":universal")):
                    _full = _n.split(":")[2]
                    if "-" in _full:
                        forge_ver = _full.split("-", 1)[1]
                    break
        if not mc_ver:
            return ""
        # 说明：Fabric / Quilt 等继承型版本同样需要下面第 1 步（补 jar 字段），
        # 所以这里不再按加载器类型提前 return。

        parent = d.get("inheritsFrom") or mc_ver
        libs = d.setdefault("libraries", [])
        notes = []
        dirty = False

        # 1) 游戏 jar 的处理（NeoForge 与 Forge 完全不同，实测出来的）
        #    NeoForge：不能放 <id>.jar（会被 FML 当 dev jar），用 jar 字段指向父版本，
        #              再靠 libraries 里的 minecraft-client-patched 提供 MC 类。
        #    Forge   ：恰恰相反，必须把 forge-<full>-client.jar 复制成 <id>.jar
        #              并且**删掉** jar 字段，否则父版本的原版 jar 会进 classpath，
        #              触发 "Field fluid is not private" 之类补丁缺失崩溃。
        stray = mc_root / "versions" / vid / (vid + ".jar")
        if forge_ver and not nf_ver:
            if "jar" in d:
                d.pop("jar", None)
                dirty = True
                notes.append("移除 jar 字段")
            full_f = "%s-%s" % (mc_ver, forge_ver)
            cj = (mc_root / "libraries" / "net" / "minecraftforge" / "forge"
                  / full_f / ("forge-%s-client.jar" % full_f))
            if cj.exists() and not stray.exists():
                try:
                    shutil.copyfile(str(cj), str(stray))
                    notes.append("版本jar=patched client")
                except OSError:
                    pass
        else:
            if d.get("jar") != parent:
                d["jar"] = parent
                dirty = True
                notes.append("jar→%s" % parent)
            if stray.exists():
                try:
                    stray.unlink()
                    notes.append("删除多余 %s.jar" % vid)
                except OSError:
                    pass

        # 2) 补 neoforge/forge 本体库
        if nf_ver:
            rel = ("net/neoforged/neoforge/%s/neoforge-%s-universal.jar"
                   % (nf_ver, nf_ver))
            coord = "net.neoforged:neoforge:%s:universal" % nf_ver
        else:
            rel = ("net/minecraftforge/forge/%s-%s/forge-%s-%s-universal.jar"
                   % (mc_ver, forge_ver, mc_ver, forge_ver))
            coord = ("net.minecraftforge:forge:%s-%s:universal"
                     % (mc_ver, forge_ver))
        uf = mc_root / "libraries" / rel
        if uf.exists() and not any(l.get("name") == coord for l in libs):
            libs.append({"name": coord, "downloads": {"artifact": {
                "path": rel, "sha1": sha1_file(uf), "size": uf.stat().st_size,
                "url": "https://bmclapi2.bangbang93.com/maven/" + rel}}})
            dirty = True
            notes.append("补本体库")

        # 3) NeoForge 26.x：把 patched 客户端放到 FML 期望的 maven 坐标并打标记
        if nf_ver:
            coord_ver = ("%s-%s" % (mc_ver, nf_build)) if nf_build else nf_ver
            prel = ("net/neoforged/minecraft-client-patched/%s/"
                    "minecraft-client-patched-%s.jar" % (coord_ver, coord_ver))
            pj = mc_root / "libraries" / prel
            src = (mc_root / "libraries" / "net" / "neoforged"
                   / "minecraft-client-patched" / nf_ver
                   / ("minecraft-client-patched-%s.jar" % nf_ver))
            if not pj.exists() and src.exists():
                try:
                    pj.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(str(src), str(pj))
                    notes.append("patched→%s" % coord_ver)
                except OSError:
                    pass
            if pj.exists():
                # MANIFEST 里补 Minecraft-Dists: client（FML 靠它区分生产/开发）
                try:
                    self._mark_patched_jar(pj)
                except Exception as e:
                    logfn("  标记 patched jar 失败: %s" % e)
                pcoord = ("net.neoforged:minecraft-client-patched:%s" % coord_ver)
                h = sha1_file(pj)
                cur = next((l for l in libs
                            if l.get("name") == pcoord), None)
                if cur is None:
                    libs.append({"name": pcoord, "downloads": {"artifact": {
                        "path": prel, "sha1": h, "size": pj.stat().st_size,
                        "url": "https://bmclapi2.bangbang93.com/maven/" + prel}}})
                    dirty = True
                    notes.append("补 patched 库")
                else:
                    art = (cur.setdefault("downloads", {}).setdefault(
                        "artifact", {}))
                    if art.get("sha1") != h:
                        art.update({"path": prel, "sha1": h,
                                    "size": pj.stat().st_size})
                        dirty = True
                        notes.append("更新 patched 库")

        if dirty:
            vjson.write_text(json.dumps(d, ensure_ascii=False, indent=2),
                             encoding="utf-8")
        if not notes:
            return ""
        msg = "版本已修正（%s）" % "、".join(notes)
        logfn("  " + msg)
        return msg

    def _mark_patched_jar(self, jar_path):
        """给 patched 客户端 jar 的 MANIFEST 补 Minecraft-Dists: client。
        已有则跳过；内容用临时文件替换，避免写坏原 jar。"""
        with zipfile.ZipFile(str(jar_path)) as z:
            mf = z.read("META-INF/MANIFEST.MF").decode("utf-8", "replace")
            if "Minecraft-Dists" in mf:
                return False
            lines = mf.splitlines()
            idx = 1 if lines and lines[0].startswith("Manifest-Version") else 0
            lines.insert(idx, "Minecraft-Dists: client")
            newmf = ("\r\n".join(lines) + "\r\n").encode("utf-8")
            tmp = str(jar_path) + ".tmp"
            with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as zo:
                for it in z.infolist():
                    data = (newmf if it.filename == "META-INF/MANIFEST.MF"
                            else z.read(it.filename))
                    zo.writestr(it, data)
        os.replace(tmp, str(jar_path))
        return True

    # ------------------------------------------------------- Java 运行时补全
    def _ensure_java_runtime(self, mc_root, component, major, logfn=None,
                            progfn=None):
        """按 Mojang 官方 runtime 布局补全 Java，供 PCL 自动识别。
        目录：.minecraft/runtime/<component>/windows-x64/<component>/bin/java.exe"""
        logfn = logfn or self.log
        if not component:
            return ""
        base = mc_root / "runtime" / component / JAVA_PLATFORM
        root = base / component          # 官方布局：<组件>/<平台>/<组件>/bin/java.exe
        exe = root / "bin" / "java.exe"
        if exe.exists():
            return "Java %s 运行时已存在" % major

        all_json = None
        for u in (JAVA_RUNTIME_MIRROR, JAVA_RUNTIME_INDEX):
            try:
                all_json = http_json(u, timeout=30, retries=2)
                if all_json:
                    break
            except Exception:
                continue
        if not all_json:
            return "Java 运行时清单获取失败（网络不可达，可稍后重试补全）"

        entries = ((all_json.get(JAVA_PLATFORM) or {}).get(component) or [])
        if not entries:
            return "官方清单里没有 %s / %s 运行时" % (JAVA_PLATFORM, component)
        man_url = ((entries[0].get("manifest") or {}).get("url")) or ""
        if not man_url:
            return "Java 运行时 manifest 地址缺失"
        try:
            man = http_json(man_url, timeout=40, retries=2)
        except Exception as e:
            return "Java 运行时 manifest 下载失败: %s" % e

        jobs = []
        for rel, meta in (man.get("files") or {}).items():
            if (meta.get("type") or "file") != "file":
                continue
            raw = (meta.get("downloads") or {}).get("raw") or {}
            if not raw.get("url") or not rel:
                continue
            jobs.append((rel, raw["url"], raw.get("sha1"), raw.get("size")))
        if not jobs:
            return "Java 运行时清单里没有可下载文件"

        logfn("  正在补 Java %s 运行时（%d 个文件，约 180MB，请稍候）…"
              % (major, len(jobs)))
        from concurrent.futures import ThreadPoolExecutor

        def _one(rel, url, sha, size):
            try:
                return self.dl.download(url, root / rel, expect_sha1=sha,
                                        expect_size=size)
            except Exception:
                return "fail"

        okn = skipn = failn = 0
        with ThreadPoolExecutor(max_workers=8) as ex:
            for st in ex.map(lambda j: _one(*j), jobs):
                if st == "ok":
                    okn += 1
                elif st == "fail":
                    failn += 1
                else:
                    skipn += 1
        msg = ("Java %s 运行时：新增 %d / 已存在 %d / 失败 %d"
               % (major, okn, skipn, failn))
        if exe.exists():
            msg += "\n  Java 已就位：%s" % exe
        else:
            msg += "\n  未生成 java.exe，可能是下载失败，请重试补全"
        logfn("  " + msg.replace("\n", "\n  "))
        return msg

    def _install_mc(self, mc_root: Path, item, target=None, loader=None, task=None,
                    loader_ver=None, ver_name=None):
        self._ensure_mc_structure(mc_root)
        self._last_installed_vid = None
        vers = mojang_versions()
        entry = next((v for v in vers if v["id"] == item["project_id"]), None)
        if not entry:
            return "官方清单里没有这个版本"
        data = mojang_version_detail(entry["url"])
        vid = data.get("id", item["project_id"])
        vdir = mc_root / "versions" / vid
        vdir.mkdir(parents=True, exist_ok=True)
        (vdir / f"{vid}.json").write_text(
            json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")

        # client.jar（占进度 0~60%）
        cli = (data.get("downloads") or {}).get("client") or {}
        if cli.get("url"):
            self._set_progress(0, task)

            def _cp(p, got, total):
                self._set_progress((p or 0) * 0.6, task)
            self.dl.download(cli["url"], vdir / f"{vid}.jar",
                            expect_sha1=cli.get("sha1"),
                            expect_size=cli.get("size"),
                            on_progress=_cp)

        # libraries
        chain = [(vid, data)]
        cur = data.get("inheritsFrom")
        while cur:
            e2 = next((v for v in vers if v["id"] == cur), None)
            if not e2:
                break
            d2 = mojang_version_detail(e2["url"])
            chain.append((cur, d2))
            cur = d2.get("inheritsFrom")

        libs = collect_libraries(chain)
        ok = fail = skip = 0
        failed_names = []
        total_libs = max(1, len(libs))
        for i, (rel, sha) in enumerate(libs, 1):
            rel_u = rel.replace("\\", "/")
            st = self.dl.download(LIBRARIES_URL + rel_u,
                                  mc_root / "libraries" / rel, expect_sha1=sha)
            if st == "fail":
                # 官方源失败时回退 BMCLAPI 镜像
                st = self.dl.download(LIBRARIES_MIRROR + rel_u,
                                      mc_root / "libraries" / rel, expect_sha1=sha)
            if st == "ok":
                ok += 1
            elif st == "fail":
                fail += 1
                failed_names.append(rel_u.split("/")[-1])
            else:
                skip += 1
            self._set_progress(60 + 40.0 * i / total_libs, task)

        if failed_names and task is not None:
            task["detail"] = "失败 %d 个: %s" % (
                len(failed_names), ", ".join(failed_names[:3]))

        # 资产索引：PCL CE 判断「版本是否已安装」需要它；对象首次启动再拉
        idx = (data.get("assetIndex") or {})
        if idx.get("url") and idx.get("id"):
            idx_path = mc_root / "assets" / "indexes" / ("%s.json" % idx["id"])
            try:
                idx_path.parent.mkdir(parents=True, exist_ok=True)
                self._set_progress(99, task)
                # 先 BMCLAPI 镜像，失败再回 Mojang 官方
                r = self.dl.download(ASSETS_MIRROR + "indexes/%s.json" % idx["id"],
                                     idx_path, expect_sha1=idx.get("sha1"),
                                     expect_size=idx.get("size"))
                if r == "fail":
                    r = self.dl.download(idx["url"], idx_path,
                                         expect_sha1=idx.get("sha1"),
                                         expect_size=idx.get("size"))
                if r == "fail":
                    self.log("  资产索引下载失败（可忽略，启动时自动补）")
                else:
                    self.log("  资产索引已下载: %s" % idx["id"])
            except Exception as e:
                self.log("  资产索引下载失败（可忽略，启动时自动补）: %s" % e)

        extra = ""
        lt = ((loader if loader is not None else self.var_loader.get()) or "").lower()
        # fabric/quilt 纯 HTTP 拉 profile；forge/neoforge 走 installer（在
        # _install_loader 内部分派到 _install_forge）。四种加载器都必须安装，
        # 否则只剩原版本体，PCL CE 会把 NeoForge 误判为原版。
        if lt in ("fabric", "quilt", "forge", "neoforge"):
            extra = "\n" + self._install_loader(mc_root, vid, lt, loader_ver,
                                                ver_name)

        # 下载完成后自动做文件补全（PCL CE 在大陆禁用了自带补全，
        # 这里把资产对象等缺失文件补齐，使其能直接启动）
        final_vid = getattr(self, "_last_installed_vid", None) or vid
        self.log("安装完成，开始自动补全缺失文件…")
        comp_msg = self._complete_version(mc_root, final_vid)

        if fail == 0:
            if skip and not ok:
                body = "依赖库 %d 个本机已存在，无需重复下载" % skip
            elif ok and skip:
                body = "新下载 %d 个依赖，%d 个已存在" % (ok, skip)
            else:
                body = "依赖库 %d 个全部下载完成" % ok
            return ("版本 %s 已就绪\n\n本体：已下载\n%s\n失败：0%s\n%s\n\n"
                    "可以直接在 PCL CE 中启动。" % (vid, body, extra, comp_msg))
        return ("版本 %s 部分完成\n\n依赖库：新增 %d / 已存在 %d / 失败 %d%s\n%s\n\n"
                "可选中该任务点「重试选中」补齐缺失的库。"
                % (vid, ok, skip, fail, extra, comp_msg))

    def _install_loader(self, mc_root: Path, game: str, lt: str,
                        ver_override=None, ver_name=None) -> str:
        """安装加载器：Fabric/Quilt 纯 HTTP；Forge/NeoForge 调 installer"""
        if lt in ("forge", "neoforge"):
            return self._install_forge(mc_root, game, lt, ver_override, ver_name)
        try:
            if lt == "fabric":
                base = "https://meta.fabricmc.net/v2/versions/loader"
            else:
                base = "https://meta.quiltmc.org/v3/versions/loader"

            if ver_override:
                loader_ver = ver_override
            else:
                lst = http_json(f"{base}/{game}", timeout=40)
                if not lst:
                    return f"{lt} 没有 {game} 的可用加载器版本"
                loader_ver = pick_latest_stable(
                    [x["loader"]["version"] for x in lst])
            data = http_json(f"{base}/{game}/{loader_ver}/profile/json", timeout=40)

            vid2 = data.get("id") or f"{lt}-loader-{loader_ver}-{game}"
            if ver_name:                      # 用户自定义版本名
                vid2 = ver_name
            vdir = mc_root / "versions" / vid2
            vdir.mkdir(parents=True, exist_ok=True)
            data["id"] = vid2                 # 让版本名与文件夹一致，PCL 才能识别
            (vdir / f"{vid2}.json").write_text(
                json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
            self._last_installed_vid = vid2

            n_ok = n_fail = n_skip = 0
            for lib in data.get("libraries") or []:
                art = (lib.get("downloads") or {}).get("artifact") or {}
                # Fabric/Quilt 的库把下载地址放在顶层 url，且通常只是 maven 根地址
                # （如 https://maven.fabricmc.net/），必须自己拼完整路径，
                # 否则会把仓库首页 HTML 存成 jar（BadZipFile）。
                path = art.get("path") or lib_relpath(lib.get("name", ""))
                url = art.get("url")
                if not url:
                    base = (lib.get("url") or "").strip()
                    if not base or not path:
                        continue
                    if base.endswith(".jar"):
                        url = base
                    else:
                        url = base.rstrip("/") + "/" + path.replace("\\", "/")
                if not url or not path:
                    continue
                st = self.dl.download(url, mc_root / "libraries" / path,
                                      expect_sha1=art.get("sha1") or lib.get("sha1"))
                if st == "ok":
                    n_ok += 1
                elif st == "fail":
                    n_fail += 1
                else:
                    n_skip += 1
            return (f"已装 {lt} loader {loader_ver} → 版本 {vid2}"
                    f"（依赖 新增 {n_ok}/跳过 {n_skip}/失败 {n_fail}）")
        except Exception as e:
            return f"{lt} 加载器安装失败: {e}"

    def _install_forge(self, mc_root: Path, game: str, lt: str,
                       ver_override=None, ver_name=None) -> str:
        """Forge / NeoForge：下载 installer 后用本机 java 无头安装"""
        label = lt
        # NeoForge 21.x/26.x 需要 Java 21+，Forge 需要 Java 17+
        min_j = 21 if lt == "neoforge" else 17
        java = find_java(min_j)
        if not java:
            return (f"{label} 需要 Java {min_j}+，但本机没找到满足要求的 Java。\n"
                    f"解决办法（任选其一）：\n"
                    f"  1. 用 PCL CE 先启动一次 1.21+ 的原版游戏"
                    f"（它会自动下载 Java {min_j} 到 .minecraft/runtime）；\n"
                    f"  2. 自行安装 JDK {min_j} 并加进 PATH / JAVA_HOME。")
        try:
            # installer 要求目录里存在 launcher_profiles.json，缺失则补一个最小的
            lp = mc_root / "launcher_profiles.json"
            if not lp.exists():
                lp.write_text(json.dumps({"profiles": {}, "settings": {}, "version": 3}),
                              encoding="utf-8")
            if lt == "forge":
                if ver_override:
                    ver = ver_override
                else:
                    promos = http_json(
                        "https://files.minecraftforge.net/net/minecraftforge/forge/"
                        "promotions_slim.json", timeout=25).get("promos") or {}
                    ver = (promos.get("%s-recommended" % game)
                           or promos.get("%s-latest" % game))
                    if not ver:
                        return "Forge 还没有 %s 的构建（Forge 对新版跟进较慢）" % game
                full = "%s-%s" % (game, ver)
                rel = "%s/forge-%s-installer.jar" % (full, full)
                bases = FORGE_MAVEN
                label = "Forge %s" % full
            else:
                if ver_override:
                    ver = ver_override
                else:
                    vers = neoforge_versions(game)
                    if not vers:
                        return ("NeoForge 还没有 %s 的构建，或版本列表获取失败"
                                "（BMCLAPI / maven.neoforged.net 均不可达，请检查网络后重试）"
                                % game)
                    # 优先挑稳定版（排除 beta/alpha/rc），没有稳定版再取最新
                    stable = [v for v in vers
                              if not any(k in v.lower()
                                         for k in ("beta", "alpha", "rc"))]
                    ver = (stable or vers)[-1]
                rel = "%s/neoforge-%s-installer.jar" % (ver, ver)
                bases = NEOFORGE_MAVEN
                label = "NeoForge %s" % ver

            tmp_dir = mc_root / ".surplay_tmp"
            tmp_dir.mkdir(parents=True, exist_ok=True)
            jar = tmp_dir / ("%s-installer.jar" % lt)
            got = False
            for b in bases:
                if self.dl.download(b + "/" + rel, jar) != "fail":
                    got = True
                    break
            if not got:
                return "%s installer 下载失败（所有源均不可用）" % label

            # 关键：installer 内部还会去 maven.neoforged.net 拉库，先替换成可用镜像
            run_jar = jar
            try:
                patched = tmp_dir / ("%s-installer-patched.jar" % lt)
                n = patch_installer_urls(jar, patched)
                if n:
                    run_jar = patched
                    self.log("  已把 installer 内 %d 处下载地址指向 BMCLAPI 镜像" % n)
            except Exception as e:
                self.log("  installer 打补丁失败（继续用原版）: %s" % e)

            self.log(f"  运行 {label} 安装器（可能几分钟，请耐心等）…")
            proc = subprocess.run(
                [java, "-jar", str(run_jar), "--installClient", str(mc_root)],
                capture_output=True, text=True, timeout=900, cwd=str(mc_root))
            tail = ((proc.stdout or "") + (proc.stderr or ""))[-400:].strip()
            try:
                jar.unlink()
            except OSError:
                pass
            if proc.returncode == 0:
                # 安装器自己决定版本夹名（如 26.1-forge-62.0.9），扫一下最新生成的那个
                final_id = ("neoforge-%s" % ver) if lt == "neoforge" else full
                try:
                    cands = []
                    for _p in (mc_root / "versions").iterdir():
                        if not _p.is_dir():
                            continue
                        if str(ver) not in _p.name or "forge" not in _p.name.lower():
                            continue
                        if (_p / (_p.name + ".json")).exists():
                            cands.append((_p.stat().st_mtime, _p.name))
                    if cands:
                        final_id = sorted(cands)[-1][1]
                except Exception:
                    pass
                self._last_installed_vid = final_id
                # 补 versions/<id>/<id>.jar，否则 PCL 判定文件缺失、启动被取消
                try:
                    self._ensure_version_jar(mc_root, final_id)
                except Exception as e:
                    self.log("  补版本 jar 失败: %s" % e)
                msg = f"{label} 安装完成（版本 {final_id} 已生成）"
                if ver_name:
                    msg += ("\n（Forge/NeoForge 的版本名由安装器自动生成，"
                            "无法自定义，可在 PCL 里改名）")
                return msg
            return f"{label} 安装器返回 {proc.returncode}：{tail[:200]}"
        except subprocess.TimeoutExpired:
            return f"{label} 安装超时（超过 15 分钟）"
        except Exception as e:
            return f"{label} 安装失败: {e}"


# --------------------------------------------------------------- 库收集
def collect_libraries(chain):
    libs = []
    for _vid, data in chain:
        for lib in data.get("libraries") or []:
            if not rules_allow(lib.get("rules")):
                continue
            dl = lib.get("downloads") or {}
            art = dl.get("artifact")
            if art and art.get("path"):
                libs.append((art["path"], art.get("sha1")))
            else:
                p = lib_relpath(lib.get("name", ""))
                if p:
                    libs.append((p, None))
            natives = lib.get("natives") or {}
            if "windows" in natives:
                key = natives["windows"]
                cl = dl.get("classifiers") or {}
                if key in cl and cl[key].get("path"):
                    cc = cl[key]
                    libs.append((cc["path"], cc.get("sha1")))
    seen, out = set(), []
    for p, s in libs:
        if p not in seen:
            seen.add(p)
            out.append((p, s))
    return out


# 版本号：大版本.大更新.功能更新.编译次数
#   第1位 大版本        0 = 内测
#   第2位 大更新        结构性大改动时 +1，后两位归 0/1
#   第3位 功能更新      每完成一个功能 +1，第4位归 1
#   第4位 编译次数      同一功能重新编译时 +1
VER_MAJOR = 0
VER_UPDATE = 4
VER_FEATURE = 1
VER_BUILD = 3
APP_VERSION = "%d.%d.%d.%d" % (VER_MAJOR, VER_UPDATE, VER_FEATURE, VER_BUILD)


def enable_dpi_awareness():
    """
    让 Windows 在高 DPI 缩放下按真实像素渲染，否则 exe 会被系统位图拉伸而发虚。
    必须在创建 Tk 窗口之前调用。
    """
    try:
        from ctypes import windll
        try:
            windll.shcore.SetProcessDpiAwareness(2)   # per-monitor DPI aware
        except Exception:
            try:
                windll.user32.SetProcessDPIAware()    # 旧系统回退
            except Exception:
                pass
    except Exception:
        pass


def main():
    enable_dpi_awareness()
    root = tk.Tk()
    app = App(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
