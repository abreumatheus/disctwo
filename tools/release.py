"""Pack what has been built into the files of a release: python3 tools/release.py 1.1.0. See Building in README.md for the steps before it."""
from pathlib import Path
import sys
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


def main():
    version = sys.argv[1]
    images = [p for kind in ("full", "lite") for p in sorted((BUILD / "card" / kind).glob("*.mcr"))]
    assert len(images) == 156 and all(p.stat().st_size == 128 * 1024 for p in images), "run tools/mkcard.py first"
    crcs = "".join(f"{zlib.crc32(p.read_bytes()):08X}  {p.parent.name}/{p.name}\r\n" for p in images)
    packs = {
        "memory-card": {
            **{f"{p.parent.name}/{p.name}": p for p in images},
            "CARD2.ELF": BUILD / "ps2/CARD2.ELF",
            "CHECK2.ELF": BUILD / "ps2/CHECK2.ELF",
            "CARD2.TXT": ROOT / "tools/ps2/README.txt",
            "LICENSE.TXT": BUILD / "card/LICENSE.TXT",
            "PS2SDK.TXT": BUILD / "ps2/PS2SDK.TXT",
        },
        "boot-cd": {name: BUILD / name for name in ("disctwo.cue", "disctwo.bin", "disctwo-pal.cue", "disctwo-pal.bin", "LICENSE.TXT")},
    }
    (BUILD / "release").mkdir(exist_ok=True)
    for kind, files in packs.items():
        folder = f"disctwo-{version}-{kind}"
        with zipfile.ZipFile(BUILD / "release" / f"{folder}.zip", "w", zipfile.ZIP_DEFLATED) as z:
            for name, path in files.items():
                z.write(path, f"{folder}/{name}")
            if kind == "memory-card":
                z.writestr(f"{folder}/CRC32.TXT", crcs)
        print(z.filename)


if __name__ == "__main__":
    main()
