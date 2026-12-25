"""Pack what has been built into the files of a release: python3 tools/release.py 1.2.0, or card2 1.0.0 for CARD2 alone. See Building in README.md for the steps before it."""
from pathlib import Path
import sys
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


CARD2 = {
    "CARD2.ELF": BUILD / "ps2/CARD2.ELF",
    "CHECK2.ELF": BUILD / "ps2/CHECK2.ELF",
    "CARD2.TXT": ROOT / "tools/ps2/README.txt",
    "PS2SDK.TXT": BUILD / "ps2/PS2SDK.TXT",
}


def pack(folder, files, **texts):
    (BUILD / "release").mkdir(exist_ok=True)
    with zipfile.ZipFile(BUILD / "release" / f"{folder}.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for name, path in files.items():
            z.write(path, f"{folder}/{name}")
        for name, text in texts.items():
            z.writestr(f"{folder}/{name}.TXT", text)
    print(z.filename)


def main():
    version = sys.argv[-1]
    if sys.argv[1] == "card2":
        return pack(f"CARD2-{version}", {**CARD2, "LICENSE.TXT": ROOT / "LICENSE"})
    images = [p for kind in ("full", "lite") for p in sorted((BUILD / "card" / kind).glob("*.mcr"))]
    assert len(images) == 156 and all(p.stat().st_size == 128 * 1024 for p in images), "run tools/mkcard.py first"
    crcs = "".join(f"{zlib.crc32(p.read_bytes()):08X}  {p.parent.name}/{p.name}\r\n" for p in images)
    packs = {
        "memory-card": {
            **{f"{p.parent.name}/{p.name}": p for p in images},
            **CARD2,
            "LICENSE.TXT": BUILD / "card/LICENSE.TXT",
        },
        "boot-cd": {name: BUILD / name for name in ("disctwo.cue", "disctwo.bin", "disctwo-pal.cue", "disctwo-pal.bin", "LICENSE.TXT")},
    }
    pack(f"disctwo-{version}-memory-card", packs["memory-card"], CRC32=crcs)
    pack(f"disctwo-{version}-boot-cd", packs["boot-cd"])


if __name__ == "__main__":
    main()
