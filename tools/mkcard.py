"""Build disctwo memory cards for every PlayStation model: build/card/{full,lite}/*_scph-MODEL_vBIOS_slotN.mcr

lite is the player without cover art. It also fits third-party cards that hold only 64 KiB and repeat it in the upper half."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HALF = 64 * 1024
# BIOS version, date and region, and the consoles that have it. Several models came with more than one.
MODELS = {
    "1.0-19940922-I": "1000",
    "1.1-19950122-I": "3000",
    "2.0-19950507-A": "1001",
    "2.0-19950510-E": "1002",
    "2.1-19950717-A": "1001",
    "2.1-19950717-E": "1002",
    "2.1-19950717-I": "3000 3500",
    "2.2-19951204-A": "1001 5003 5903",
    "2.2-19951204-E": "1002",
    "2.2-19951204-I": "5000",
    "3.0-19960909-I": "5500",
    "3.0-19961118-A": "5001 5501 5503 7003",
    "3.0-19970106-E": "5502 5552",
    "4.0-19970818-I": "7000 7500 9000",
    "4.1-19971114-A": "7000W",
    "4.1-19971216-A": "7001 7501 7503 9001 9003 9903",
    "4.1-19971216-E": "7002 7502 9002",
    "4.3-20000311-I": "100",
    "4.4-20000324-A": "101",
    "4.4-20000324-E": "102",
    "4.5-20000525-A": "101 103",
    "4.5-20000525-E": "102",
}


def check_image(image, packed):
    if len(image) != 2 * HALF or image[:2] != b"MC":
        raise ValueError("Expected a raw 128 KiB PS1 memory card")
    if len(packed) <= 2048 or packed[:8] != b"PS-X EXE":
        raise ValueError("Invalid packed PS-X EXE")
    pc, _, load, size = struct.unpack_from("<4I", packed, 16)
    if not load <= pc < load + size or size != len(packed) - 2048:
        raise ValueError("Invalid packed program address or size")
    # The entire program, including the decompressor at the end.
    if packed[2048:] not in image:
        raise ValueError(f"The packed program ({len(packed) - 2048} bytes) does not fit on the card with the loader")


def main():
    os.chdir(ROOT)
    subprocess.run(["./build.sh", "build/disctwo.exe", "build/LICENSE.TXT"], check=True)
    subprocess.run(["./build.sh", "LITE=1", "build/disctwo-lite.exe"], check=True)
    subprocess.run(["docker", "build", "-q", "-t", "disctwo-card", "-f", "tools/Dockerfile.card", "tools"], check=True)
    dest = ROOT / "build/card"
    dest.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        tmp = Path(tmp)
        # Where to load the packed program: away from the player's destination in low RAM, and where the console's menu has nothing, as its
        # interrupt handlers go on while the card is read. They are at 0x80100004 in BIOS 3.0 E, 0x801231d8 in 4.1 and 0x80140004 in 2.2 A.
        # 0x80180000 to 0x801a8000 is empty in 2.2 A, 3.0 A and E, 4.0 I, 4.1 A and E.
        # No -fastload: it starts the program through a CPU breakpoint, which Mednafen lacks, so it couldn't be tested.
        subprocess.run([
            "docker", "run", "--rm", "--network=none", "-u", f"{os.getuid()}:{os.getgid()}",
            "-v", f"{ROOT}/build:/build:ro", "-v", f"{tmp}:/out", "-w", "/out", "disctwo-card", "sh", "-ec", """
                for player in disctwo disctwo-lite; do
                    ps1-packer /build/$player.exe -tload 0x80188000 -nopad -o $player.exe
                    for bios in "$@"; do for slot in 1 2; do
                        builder -bios $bios -slot $slot -in $player.exe -out $player.$bios.$slot
                    done; done
                done > log || { cat log; exit 1; }
                cat /licenses/*.txt > notices.txt
            """, "sh", *MODELS
        ], check=True)
        for player, folder in ("disctwo", "full"), ("disctwo-lite", "lite"):
            packed = (tmp / f"{player}.exe").read_bytes()
            (dest / folder).mkdir(exist_ok=True)
            for bios, models in MODELS.items():
                for slot in 1, 2:
                    image = (tmp / f"{player}.{bios}.{slot}").read_bytes()
                    if folder == "lite":
                        # Writing the upper half of a 64 KiB card overwrites the lower one, so both must be the same.
                        # check_image then fails if the program didn't fit into the lower half.
                        image = image[:HALF] * 2
                    check_image(image, packed)
                    for model in models.split():
                        (dest / folder / f"{player}_scph-{model}_v{bios[:3]}_slot{slot}.mcr").write_bytes(image)
        (dest / "LICENSE.TXT").write_bytes(Path("build/LICENSE.TXT").read_bytes() + b"\n" + (tmp / "notices.txt").read_bytes())
    for folder in "full", "lite":
        print(f"{len(list((dest / folder).iterdir()))} cards in {dest / folder}")


if __name__ == "__main__":
    main()
