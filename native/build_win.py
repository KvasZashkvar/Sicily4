"""Build native/dxgi.dll on Windows using MSVC (cl.exe) or CMake."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
NATIVE = ROOT / "native"
BUILD = NATIVE / "build-msvc"


def find_msvc():
    vswhere = Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / \
        "Microsoft Visual Studio/Installer/vswhere.exe"
    if not vswhere.is_file():
        return None
    inst = subprocess.check_output(
        [str(vswhere), "-latest", "-products", "*", "-property", "installationPath"],
        text=True,
    ).strip()
    if not inst:
        return None
    return Path(inst) / "VC/Auxiliary/Build/vcvars64.bat"


def main():
    if sys.platform != "win32":
        print("Use native/build.sh on Linux (podman + mingw-w64).")
        sys.exit(1)

    BUILD.mkdir(parents=True, exist_ok=True)
    vcvars = find_msvc()
    if not vcvars or not vcvars.is_file():
        raise RuntimeError("Visual Studio C++ Build Tools (vcvars64.bat) not found.")

    sources = " ".join(
        f'"{NATIVE / "src" / name}"'
        for name in ("dllmain.cpp", "log.cpp", "pattern.cpp", "dxgi_proxy.cpp", "udp_bridge.cpp", "remote_player.cpp", "engine.cpp")
    )
    cmd = (
        f'call "{vcvars}" && '
        f'cl.exe /nologo /std:c++17 /O2 /W3 /MT /Gy /EHsc '
        f'/DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS '
        f'/I"{NATIVE / "src"}" {sources} '
        f'/link /DLL /DEF:"{NATIVE / "dxgi.def"}" /OUT:"{BUILD / "dxgi.dll"}" '
        f'/OPT:REF /OPT:ICF ws2_32.lib kernel32.lib user32.lib'
    )
    subprocess.run(["cmd.exe", "/c", cmd], cwd=BUILD, check=True)
    dst = ROOT / "payload" / "dxgi.dll"
    shutil.copy2(BUILD / "dxgi.dll", dst)
    print(f"Built {dst} ({dst.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
