#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
build_dll.py — 本地编译 PG3Fix_DLL（MSVC 2017 v141, Win32/x86）

参考 PanzerGeneral2CHS/Tools/ci/build_dll_local.py 的配方：
  v141 (MSVC 14.16) + Windows SDK 10.0.26100.0 + cl /LD /Y- /utf-8

用法：
  python Tools/build/build_dll.py                 # -> PG3Fix_DLL/build/PG3Fix.asi
  python Tools/build/build_dll.py --clean
  python Tools/build/build_dll.py --out X:/path/PG3Fix.asi
  python Tools/build/build_dll.py --deploy        # 编完直接部署到游戏 update 目录

部署目标（可用 --game-dir 覆盖）：
  I:/LocalGames/PGIII Scorched Earth/update/
"""

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

try:
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
except Exception:
    pass

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "PG3Fix_DLL"
DEFAULT_OUT = SRC / "build" / "PG3Fix.asi"
GAME_UPDATE = Path(r"I:/LocalGames/PGIII Scorched Earth/update")

# 本机已确认的 v141 位置（VS2017 Professional / VS18 BuildTools 都有同一 14.16 工具集）
CL_CANDIDATES = [
    Path(r"C:\Program Files (x86)\Microsoft Visual Studio\2017\Professional"
         r"\VC\Tools\MSVC\14.16.27023\bin\Hostx86\x86\cl.exe"),
    Path(r"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools"
         r"\VC\Tools\MSVC\14.16.27023\bin\Hostx86\x86\cl.exe"),
    Path(r"C:\Program Files\Microsoft Visual Studio\18\Community"
         r"\VC\Tools\MSVC\14.16.27023\bin\Hostx86\x86\cl.exe"),
]
SDK = Path(r"C:\Program Files (x86)\Windows Kits\10")
SDK_VER = "10.0.26100.0"
# 若 26100 不在，退而求其次用本机实际装的版本
if not (SDK / "Include" / SDK_VER).is_dir():
    vers = sorted([d.name for d in (SDK / "Include").iterdir()
                   if d.is_dir() and d.name[:2] == "10."], reverse=True)
    if vers:
        SDK_VER = vers[0]


def find_cl():
    on_path = shutil.which("cl") or shutil.which("cl.exe")
    if on_path:
        return Path(on_path), None
    for c in CL_CANDIDATES:
        if c.is_file():
            # cl.exe 在 <ver>/bin/Hostx86/x86/cl.exe → parents[3] = <ver>
            return c, c.parents[3]
    return None, None


def msvc_include_lib(v: Path):
    inc = ";".join([
        str(v / "include"),
        str(SDK / "Include" / SDK_VER / "ucrt"),
        str(SDK / "Include" / SDK_VER / "um"),
        str(SDK / "Include" / SDK_VER / "shared"),
    ])
    lib = ";".join([
        str(v / "lib" / "x86"),
        str(SDK / "Lib" / SDK_VER / "ucrt" / "x86"),
        str(SDK / "Lib" / SDK_VER / "um" / "x86"),
    ])
    return inc, lib


def build(clean: bool, out: Path):
    cl, v = find_cl()
    if cl is None:
        print("!! 未找到 cl.exe；请安装 VS2017 v141 x86 工具集")
        sys.exit(1)
    print(f"[cl]    {cl}")
    print(f"[sdk]   {SDK_VER}")

    out.parent.mkdir(parents=True, exist_ok=True)
    if clean and out.exists():
        out.unlink()

    cmd = [
        str(cl), "/nologo", "/LD", "/EHsc", "/Y-", "/utf-8", "/O2",
        "/D", "WIN32", "/D", "NDEBUG", "/D", "_WINDOWS", "/D", "_USRDLL",
        f"/Fo{str(out.parent)}\\",
        f"/I{str(SRC)}",
        str(SRC / "dllmain.cpp"),
        "/link", f"/OUT:{str(out)}",
        "/SUBSYSTEM:WINDOWS",
        "kernel32.lib", "user32.lib", "advapi32.lib",
    ]
    env = dict(os.environ)
    if v is not None:
        inc, lib = msvc_include_lib(v)
        env["INCLUDE"] = inc
        env["LIB"] = lib

    print("[build] 编译 PG3Fix.asi ...")
    rc = subprocess.run(cmd, env=env, cwd=str(ROOT))
    if rc.returncode != 0:
        print(f"!! 编译失败 rc={rc.returncode}")
        sys.exit(1)
    if not out.is_file():
        print(f"!! 编译声称成功但产物缺失：{out}")
        sys.exit(1)
    print(f"[OK]    {out}  ({out.stat().st_size} bytes)")
    return out


def deploy(asi: Path, game_update: Path):
    if not game_update.is_dir():
        print(f"!! 部署目录不存在：{game_update}")
        sys.exit(1)
    dst_asi = game_update / asi.name
    src_ini = ROOT / "dist" / "common" / "PG3Fix.ini"
    dst_ini = game_update / "PG3Fix.ini"
    shutil.copy2(asi, dst_asi)
    shutil.copy2(src_ini, dst_ini)
    print(f"[deploy] {dst_asi}")
    print(f"[deploy] {dst_ini}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--clean", action="store_true")
    ap.add_argument("--out", default=None)
    ap.add_argument("--deploy", action="store_true", help="编完复制到游戏 update 目录")
    ap.add_argument("--game-dir", default=str(GAME_UPDATE))
    args = ap.parse_args()

    out = Path(args.out) if args.out else DEFAULT_OUT
    asi = build(args.clean, out)
    if args.deploy:
        deploy(asi, Path(args.game_dir))


if __name__ == "__main__":
    main()
