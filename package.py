from pathlib import Path
import os
import subprocess
import sys
import tarfile
import tempfile
import zipfile

IS_WINDOWS = sys.platform == "win32"
STEAM_LIBS = {"steam_api64.dll", "libsteam_api.so"}
STEAM_LIB = "steam_api64.dll" if IS_WINDOWS else "libsteam_api.so"

root = Path(__file__).resolve().parent
dist = root / "Update" if "--separate" in sys.argv else root
dist.mkdir(exist_ok=True)
work = Path(tempfile.gettempdir()) / "opencode"
work.mkdir(exist_ok=True)
env = os.environ.copy()
if IS_WINDOWS:
    env["PYTHONPATH"] = str(work / "m2build-py")
bundle = work / "Sicily4-files.zip"
# These are files for the game, not dependencies of the launcher process.
with zipfile.ZipFile(bundle, "w", zipfile.ZIP_DEFLATED) as z:
    for path in (root / "payload").iterdir():
        if path.name not in STEAM_LIBS:
            z.write(path, path.name)
sep = ";" if IS_WINDOWS else ":"
cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--onefile",
       "--log-level", "WARN", "--distpath", str(dist),
       "--add-data", f"{bundle}{sep}.",
       "--add-binary", f"{root / 'payload' / STEAM_LIB}{sep}steam",
       "--workpath", str(work / "Sicily4-pyi"), "--specpath", str(work),
       str(root / "Sicily4.py")]
if IS_WINDOWS:
    cmd.insert(5, "--windowed")
subprocess.run(cmd, env=env, check=True)
sources = ["README.md", "Sicily4.py", "session.py", "steam_link.py", "build_hook.py", "package.py"]
if IS_WINDOWS:
    with zipfile.ZipFile(dist / "Sicily4.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.write(dist / "Sicily4.exe", "Sicily4/Sicily4.exe")
        for name in sources:
            z.write(root / name, "Sicily4/" + name)
        for path in (root / "payload").iterdir():
            z.write(path, "Sicily4/payload/" + path.name)
else:
    with tarfile.open(dist / "Sicily4-linux.tar.gz", "w:gz") as t:
        t.add(dist / "Sicily4", arcname="Sicily4/Sicily4")
        for name in sources:
            t.add(root / name, arcname="Sicily4/" + name)
        for path in (root / "payload").iterdir():
            t.add(path, arcname="Sicily4/payload/" + path.name)
