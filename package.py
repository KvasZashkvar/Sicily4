from pathlib import Path
import os
import subprocess
import sys
import tempfile
import zipfile

root = Path(__file__).resolve().parent
dist = root / "Update" if "--separate" in sys.argv else root
dist.mkdir(exist_ok=True)
work = Path(tempfile.gettempdir()) / "opencode"
env = os.environ.copy()
env["PYTHONPATH"] = str(work / "m2build-py")
bundle = work / "Sicily4-files.zip"
# These are files for the game, not dependencies of the launcher process.
with zipfile.ZipFile(bundle, "w", zipfile.ZIP_DEFLATED) as z:
    for path in (root / "payload").iterdir():
        if path.name != "steam_api64.dll":
            z.write(path, path.name)
subprocess.run([sys.executable, "-m", "PyInstaller", "--noconfirm", "--onefile", "--windowed",
                "--log-level", "WARN", "--distpath", str(dist),
                "--add-data", str(bundle) + ":.",
                "--add-binary", str(root / "payload/steam_api64.dll") + ":steam",
                "--workpath", str(work / "Sicily4-pyi"), "--specpath", str(work),
                str(root / "Sicily4.py")], env=env, check=True)
with zipfile.ZipFile(dist / "Sicily4.zip", "w", zipfile.ZIP_DEFLATED) as z:
    z.write(dist / "Sicily4.exe", "Sicily4/Sicily4.exe")
    for name in ["README.md", "Sicily4.py", "session.py", "steam_link.py", "build_hook.py", "package.py"]:
        z.write(root / name, "Sicily4/" + name)
    for path in (root / "payload").iterdir():
        z.write(path, "Sicily4/payload/" + path.name)
