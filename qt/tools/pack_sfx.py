"""把 Qt 运行目录打包成单文件 exe（zip 载荷 + 自解压外壳）。

用法：
    python tools/pack_sfx.py <staging_dir> <stub.exe> <out.exe>

为什么要压缩：Windows Defender 会把「exe 内嵌明文 PE」判定为投放器并阻止运行，
换成 deflate 压缩的 zip 载荷后即可正常放行。外壳用系统自带 tar.exe 解压。

运行时解压到 %LOCALAPPDATA%\\SurPlayDownloader\\<size-tag>\\，再启动
SurPlayDownloader.exe；tag 变化（新版本）会自动重新解压。
"""
import os
import struct
import sys
import zipfile


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    staging, stub, out = sys.argv[1], sys.argv[2], sys.argv[3]

    tmp_zip = out + ".payload.zip"
    count = 0
    with zipfile.ZipFile(tmp_zip, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for root, _dirs, files in os.walk(staging):
            for f in sorted(files):
                full = os.path.join(root, f)
                rel = os.path.relpath(full, staging).replace("\\", "/")
                z.write(full, rel)
                count += 1

    stub_bytes = open(stub, "rb").read()
    payload = open(tmp_zip, "rb").read()

    blob = bytearray(stub_bytes)
    offset = len(blob)
    blob += payload
    blob += b"SPK1" + struct.pack("<QQ", offset, len(payload))

    with open(out, "wb") as f:
        f.write(blob)
    os.remove(tmp_zip)

    print("文件 %d 个，载荷 %.1f MB，输出 %.1f MB -> %s"
          % (count, len(payload) / 1048576.0, len(blob) / 1048576.0, out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
