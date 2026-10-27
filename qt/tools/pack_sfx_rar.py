"""把 staging 目录打成「一个 exe 就能跑」的单文件（WinRAR SFX）。

为什么不用自写外壳：Windows Defender 会把「自己解压 + 用 CreateProcessW 拉起子进程」的
未签名小程序判定为投放器并直接拒绝执行（实测 Permission denied）。WinRAR 的 SFX 模块是
正规签名组件，不会被拦，所以改用它的自解压格式。

依赖：本机装了 WinRAR（默认 C:\Program Files\WinRAR\WinRAR.exe）。

用法：
    python tools/pack_sfx_rar.py <staging_dir> <out.exe>

SFX 行为：静默解压到 %TEMP%\\RarSFX0 -> 运行 SurPlayDownloader.exe -> 退出后自动清理。
"""
import os
import subprocess
import sys
import tempfile

WINRAR = r"C:\Program Files\WinRAR\WinRAR.exe"

COMMENT = """Setup=SurPlayDownloader.exe
TempMode
Silent=1
Overwrite=1
Delete="#"
"""


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    staging, out = sys.argv[1], sys.argv[2]
    if not os.path.isfile(WINRAR):
        print("找不到 WinRAR：%s" % WINRAR)
        return 3
    if not os.path.isfile(os.path.join(staging, "SurPlayDownloader.exe")):
        print("staging 里没有 SurPlayDownloader.exe")
        return 4

    cmt = os.path.join(tempfile.gettempdir(), "surplay_sfx_comment.txt")
    with open(cmt, "w", encoding="utf-8", newline="\r\n") as f:
        f.write(COMMENT)

    if os.path.exists(out):
        os.remove(out)

    cmd = [WINRAR, "a", "-r", "-sfx", "-m5", "-ibck", "-z" + cmt, out, "*"]
    subprocess.run(cmd, cwd=staging, check=True)
    size = os.path.getsize(out) / 1048576.0 if os.path.exists(out) else 0
    print("输出 %s（%.1f MB）" % (out, size))
    return 0


if __name__ == "__main__":
    sys.exit(main())
