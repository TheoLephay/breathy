"""Shows the UI on the PC, without flashing: one .png per case of preview_ui.c, in build/ui_preview/

    pip install pillow
    python tools/preview_ui.py

Needs gcc, in the PATH or in WSL.
"""
import shutil
import subprocess
import sys
from pathlib import Path

from PIL import Image

W, H = 400, 300
ROOT = Path(__file__).resolve().parent.parent
OUT = "build/ui_preview"  # relative to ROOT, to be valid in WSL too
SOURCES = ["tools/preview_ui.c", "main/ui_model.c", "main/ui_layout.c", "main/gfx.c", "main/font_nunito.c"]


def main():
    if shutil.which("gcc"):
        prefix = []
    elif shutil.which("wsl"):
        prefix = ["wsl"]
    else:
        sys.exit("gcc not found")

    def run(*cmd):
        subprocess.run([*prefix, *cmd], cwd=ROOT, check=True)

    (ROOT / OUT).mkdir(parents=True, exist_ok=True)
    exe = f"./{OUT}/preview_ui.exe"
    run("gcc", "-Wall", "-Wextra", "-Imain", *SOURCES, "-o", exe, "-lm")
    run(exe, OUT)

    for path in sorted((ROOT / OUT).glob("*.bin")):
        data = path.read_bytes()
        bw = Image.frombytes("1", (W, H), data[:W * H // 8])
        red = Image.frombytes("1", (W, H), data[W * H // 8:])
        img = bw.convert("RGB")
        img.paste((200, 0, 0), mask=red)
        img.save(path.with_suffix(".png"))
        path.unlink()
        print(path.with_suffix(".png"))


if __name__ == "__main__":
    main()
