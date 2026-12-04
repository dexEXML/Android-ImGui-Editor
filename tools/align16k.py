#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 APK 里未压缩的 .so 数据区起始偏移对齐到 16KB（可带偏移补偿）。

Android 15/16 的 16KB 页设备直接 mmap APK 内的 ELF，要求 .so 的
数据偏移按 16384 对齐；没有 zipalign 的环境（纯 NDK + JDK）用这个脚本补。

用法：
    python3 tools/align16k.py in.apk out.apk [--bias N]
--bias 表示"希望数据偏移 % 16384 == N"，用来抵消签名器改动前序条目造成的整体位移。
"""
import sys
import zipfile

PAGE = 16384
ALIGN_ID = 0xD935      # 业界通用的对齐扩展字段 id（zipalign 也用它）


def make_extra(orig, total):
    """把 extra 补到 total 字节：追加一个对齐填充字段。"""
    if total <= len(orig):
        return orig
    body = total - len(orig) - 4
    if body < 0:
        return orig
    return orig + ALIGN_ID.to_bytes(2, "little") + body.to_bytes(2, "little") + b"\x00" * body


def rewrite(src, dst, extra_len):
    """extra_len=None 时原样复制；否则把 so 条目的 extra 补到该长度。"""
    zin = zipfile.ZipFile(src, "r")
    pos = {}
    actual = {}
    with open(dst, "wb") as fh:
        zout = zipfile.ZipFile(fh, "w")
        for info in zin.infolist():
            data = zin.read(info.filename)
            zi = zipfile.ZipInfo(info.filename, date_time=info.date_time)
            zi.compress_type = info.compress_type
            zi.external_attr = info.external_attr
            zi.create_system = info.create_system
            zi.internal_attr = info.internal_attr
            zi.extra = info.extra
            is_so = info.filename.endswith(".so") and info.compress_type == zipfile.ZIP_STORED
            if is_so and extra_len is not None:
                zi.extra = make_extra(info.extra, extra_len)
            hdr = zout.fp.tell()
            zout.writestr(zi, data)
            pos[info.filename] = hdr + 30 + len(info.filename) + len(zi.extra)
            actual[info.filename] = len(zi.extra)
        zout.close()
    zin.close()
    return pos, actual


def main():
    argv = sys.argv[1:]
    bias = 0
    if "--bias" in argv:
        i = argv.index("--bias")
        bias = int(argv[i + 1]) % PAGE
        del argv[i:i + 2]
    if len(argv) != 2:
        print(__doc__)
        sys.exit(2)
    src, dst = argv

    zin = zipfile.ZipFile(src, "r")
    so = [i for i in zin.infolist()
          if i.filename.endswith(".so") and i.compress_type == zipfile.ZIP_STORED]
    if not so:
        zin.close()
        rewrite(src, dst, None)
        return
    name = so[0].filename
    orig_extra = len(so[0].extra)
    zin.close()

    # 探针：先写一个略大的 extra，实测 zipfile 是否自己又加了字段
    probe = orig_extra + 64
    pos, actual = rewrite(src, dst, probe)
    k = actual[name] - probe
    anchor = pos[name] - actual[name]          # extra 之外（含 30 字节头 + 文件名）的基准

    want = (bias - (anchor + k)) % PAGE
    if want < orig_extra + 4:
        want += PAGE
    pos, actual = rewrite(src, dst, want)
    off = pos[name]
    if off % PAGE != bias:
        want += (bias - off) % PAGE
        pos, actual = rewrite(src, dst, want)
        off = pos[name]
    print("%-40s offset %d  16K=%s (bias %d)" % (name, off, off % PAGE == bias, bias))
    if off % PAGE != bias:
        sys.exit("对齐失败")


if __name__ == "__main__":
    main()
