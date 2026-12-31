"""Build the pinned community ScriptHook for the Sicily test, using x64 MSVC."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parent
CACHE = Path(tempfile.gettempdir()) / "opencode"
WORK = CACHE / "sicily4-build"
REV = "8f30fe9eb259b486cf7ba80ec78d05fea9387273"
PREFIX = f"coop-anything-{REV}/tools/mafia2de/mafia2de_script_hook/SOURCE_CODE/"
SDK = "10.0.22621.3233"


def extract(filename, url, checksum, prefix, destination):
    archive = CACHE / filename
    if not archive.exists():
        urllib.request.urlretrieve(url, archive)
    with archive.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != checksum:
            raise ValueError(f"Wrong hash: {archive}")
    with zipfile.ZipFile(archive) as z:
        for name in z.namelist():
            if not name.startswith(prefix) or name.endswith("/"):
                continue
            path = (destination / name[len(prefix):]).resolve()
            if not path.is_relative_to(destination.resolve()):
                raise ValueError(name)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(z.read(name))


def adapt(src, gog):
    # Build only the game-thread tick. No plugin loader, global hotkeys,
    # unrelated scripts, watcher-thread Lua calls or experimental spawn API.
    files = src / "M2DEScriptHook/src"
    def change(name, transform):
        p = files / (name + ".cpp")
        text = p.read_text(encoding="utf-8-sig")
        result = transform(text)
        assert result != text, name
        p.write_text("// Modified for Sicily4; see build_hook.py\n" + result, encoding="utf-8")

    change("M2DEScriptHook", lambda s: s.replace("PluginSystem::instance()->LoadPlugins();", "")
           .replace("M2DEScriptHook::instance()->StartThreads();",
                    "M2DEScriptHook::instance(); LuaStateManager::instance()->StartThread();"))
    change("LuaStateManager", lambda s: s[:s.index("static lua_State *lastState")] + "return 0;\n}\n")
    # WrapEntity relies on the Steam entity layout. The GOG build uses only
    # the game's own Lua API, with no custom entity or spawn functions.
    keep = '' if gog else '(?!coopWrapEntity")'
    change("LuaFunctions", lambda s: re.sub(
        r'^\s*SetupGlobalLuaFunction\(L, "' + keep + r'.*?;\s*$', '', s, flags=re.M))
    def tick(s):
        s = s.replace("nowMs + 500;", "nowMs + 100;")
        s = s.replace("scripts/coop_tick.lua", "Sicily4/tick.lua")
        start = s.index("std::string code =", s.index("void ScriptSystem::RunTickScript"))
        end = s.index("// Quiet mode", start)
        return s[:start] + r'''
    static lua_State* registered = nullptr;
    if (registered != L) {
        if (!LuaFunctions::instance()->Setup()) return;
        registered = L;
    }
    const std::string code = "assert(loadfile('Sicily4/tick.lua'))()";
    ''' + s[end:]
    change("ScriptSystem", tick)


def build(gog=False):
    WORK.mkdir(parents=True, exist_ok=True)
    src = WORK / "source"
    extract("m2de-8f30fe9.zip", f"https://codeload.github.com/iwakur4a/coop-anything/zip/{REV}",
            "3d388a38af787b18a6724a681bd944792098cb999e54bf234f9db482083b4316",
            PREFIX, src)
    adapt(src, gog)
    for pkg, filename, digest in [
        ("microsoft.windows.sdk.cpp", "m2-sdk.zip", "e4efe1768ea61f4f999dbef61b09895320629f975f9ceed8290a9633e0c31623"),
        ("microsoft.windows.sdk.cpp.x64", "m2-sdk64.zip", "f8475cf8654763dd5d5db050b99788ef3ceae4436a2fba8fe4ea3b022c656e19"),
    ]:
        if not (WORK / pkg).exists():
            extract(filename, f"https://api.nuget.org/v3-flatcontainer/{pkg}/{SDK}/{pkg}.{SDK}.nupkg",
                    digest, "c/", WORK / pkg)
    vswhere = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    vs = subprocess.check_output([vswhere, "-latest", "-products", "*", "-property", "installationPath"],
                                 text=True).strip()
    vc = max((Path(vs) / "VC/Tools/MSVC").iterdir())
    inc = WORK / "microsoft.windows.sdk.cpp/Include/10.0.22621.0"
    lib = WORK / "microsoft.windows.sdk.cpp.x64"
    env = os.environ.copy()
    env["INCLUDE"] = os.pathsep.join(str(i) for i in [
        vc / "include", inc / "ucrt", inc / "shared", inc / "um", inc / "winrt",
        src / "M2DEScriptHook/include", src / "shared/include", src / "vendor/LUA"])
    env["LIB"] = os.pathsep.join(str(i) for i in [vc / "lib/x64", lib / "um/x64", lib / "ucrt/x64"])
    obj = WORK / "objects"
    obj.mkdir(exist_ok=True)
    for p in obj.glob("*.obj"):
        p.unlink()
    hook = src / "shared/include/hooking"
    compiler = vc / "bin/Hostx64/x64"
    def compile_sources(inputs, *extra):
        subprocess.run([compiler / "cl.exe", "/nologo", "/c", "/MP4", "/MT", "/O2", "/Gy",
                        "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", *extra, *inputs],
                       cwd=obj, env=env, check=True)
    compile_sources((hook / "libudis86").glob("*.c"), "/DWIN32")
    compile_sources([hook / "hooking.cpp", *(src / "M2DEScriptHook/src").glob("*.cpp")],
                    "/EHsc", "/std:c++17", "/DLUA_BUILD_AS_DLL", "/DLUA_LIB")
    subprocess.run([compiler / "link.exe", "/nologo", "/DLL", "/OUT:dxgi.dll", "/OPT:REF",
                    *obj.glob("*.obj"), "kernel32.lib", "user32.lib", "psapi.lib", "advapi32.lib"],
                   cwd=obj, env=env, check=True)
    out = ROOT / "payload"
    out.mkdir(exist_ok=True)
    shutil.copy2(obj / "dxgi.dll", out / ("dxgi-gog.dll" if gog else "dxgi.dll"))
    shutil.copy2(src / "LICENSE", out / "ScriptHook-LICENSE.txt")
    shutil.make_archive(str(out / ("ScriptHook-gog-source" if gog else "ScriptHook-source")), "zip", src)


if __name__ == "__main__":
    build("--gog" in sys.argv)
