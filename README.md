# disctwo

A music player for the PlayStation 1. It plays FLAC, MP3 and WAV files from a CD-R, and audio CDs. Load it from a memory card
or a boot CD, then swap in your music. If your files have covers in their tags, they show up on the TV.

![disctwo playing Brothers In Arms by Dire Straits, with the album cover](docs/img/now-playing.png)

**[Download the latest release](https://github.com/abreumatheus/disctwo/releases/latest)**, or [build it yourself](#building).

## What it does

- Plays 16-bit FLAC, MP3 up to 320 kbps (CBR or VBR, stereo or mono), 16-bit WAV and audio CDs. Files can be 8 to 48 kHz.
- No gaps between tracks.
- 16-bit stereo out of a sound chip whose voices only play 4-bit samples. [Here is how](#how-16-bit-sound-comes-out).
- Cover art: JPEG up to 1500 x 1500 and PNG up to 1000 x 1000. Or TIM, the console's own format, which shows up right away.
- Three visuals that move to the music: Tunnel, Flower and Globe. Press Left or Right while a song is on screen.
- Discs start playing as soon as they are read. Swap them whenever you like.
- Folder browsing while a song plays, playlists, repeat, shuffle and 10 second jumps.

PlayStation drives from North America and Europe have a
[hidden command](https://psx-spx.consoledev.net/cdromdrive/#cdrom-secret-unlock-commands) that makes them accept burned discs, so
you don't need a modchip. disctwo sends it before it reads your disc, and it lasts until you turn the console off. Japanese drives
don't have the command, so without a modchip those consoles only play audio CDs.

| | | |
|---|---|---|
| ![Tunnel: rings of light that follow the sound](docs/img/tunnel.png) | ![Flower: six petals drawn by the sound](docs/img/flower.png) | ![Globe: a wire globe that swells with the music](docs/img/globe.png) |

| | |
|---|---|
| ![Songs in a folder](docs/img/list.png) | ![Two folders, with shuffle on](docs/img/folders.png) |
| ![A playlist](docs/img/playlist.png) | ![The help window with all buttons](docs/img/help.png) |

## Which version do you need?

| What you have | Use this |
|---|---|
| No modchip | [Memory card](#memory-card) |
| Modchip, or something else that boots burned discs, like Tonyhax | [Boot CD](#boot-cd). Burn it and you are done |
| No memory card to spare, or no way to write to one | [Boot CD](#boot-cd). You will need a modchip or Tonyhax |
| Several consoles that boot burned discs | [Boot CD](#boot-cd). There is one disc for PAL consoles and one for all others. Memory cards are made for one model and BIOS |
| Japanese console, no modchip | [Memory card](#memory-card), but only for audio CDs |

There are two memory card versions:

- **Full** is only for genuine Sony PS1 memory cards, and for cards that use an SD card, like the PSxMemCard. Don't write it to
  anything else.
- **Lite** leaves out cover art and visuals, and is for every other card. Some third-party cards say 1 Mbit on the label but only
  have half of it inside, and full won't boot from those. Not sure what you have? Use lite.

## Memory card

**This wipes the memory card, saves included.** Use a spare one.

The card boots through [FreePSXBoot](https://github.com/brad-lin/FreePSXBoot).

### 1. Pick the right image

Look for the model number on the label under the console, then find the file for it. The name has the model, the BIOS version and
the memory card slot: `disctwo_scph-1001_v2.2_slot2.mcr`.

- **Go with slot 2 if you can.** If you use slot 1, take the card out once disctwo is running. With BIOS 2.0, slot 1 also needs a
  second memory card in slot 2.
- SCPH-1001, 1002, 3000, 101 and 102 came with more than one BIOS version. If you don't know which one you have, try them one at a
  time.
- **Only use full on a genuine Sony card, or on a PSxMemCard or similar that takes an SD card.** For any other card use lite. Its files
  start with `disctwo-lite`.

Supported models: SCPH-100, 101, 102, 103, 1000, 1001, 1002, 3000, 3500, 5000, 5001, 5003, 5500, 5501, 5502, 5503, 5552, 5903, 7000,
7000W, 7001, 7002, 7003, 7500, 7501, 7502, 7503, 9000, 9001, 9002, 9003 and 9903.

### 2. Write it to the card

**PSxMemCard Gen2 or SD2PSX:** you don't need CARD2. Copy the `.mcr` file to the microSD card as `MemoryCards/PS1/Card1/Card1-1.mcd`,
replacing the one that's there. Back that one up first if it has saves you want. Set the card to PS1 mode **before** you plug it into the
PlayStation, because PS2 mode can damage the console. Then select Card 1, Channel 1.

**Other cards:** use **CARD2**, our memory card writer for the PlayStation 2. It backs up your card before it touches anything, reads back
everything it writes, and checks the whole card again at the end. You need a PS2 that runs homebrew, a controller and a USB drive formatted as FAT32.

1. Download [CARD2](https://github.com/abreumatheus/disctwo/releases/download/card2-v1.0.1/CARD2-1.0.1.zip). Copy its
   `CARD2.ELF` and your `.mcr` file to the root of the USB drive.
2. Plug the drive into the PS2. Leave memory card slot 2 empty.
3. Open `mass:/CARD2.ELF` in wLaunchELF.
4. When the menu shows up, put the PS1 card in slot 2 of the PS2. This is always slot 2, whichever slot your image is for.
5. Press START, go to your `.mcr` file and press X.
6. Press Square. CARD2 saves a backup to the USB drive and asks you to confirm.
7. Hold L1, R1 and START for 2 seconds to write. It takes a few minutes. Leave the card and the drive in and don't turn the PS2 off.
8. When it says "Done. All 1024 frames verified.", turn the PS2 off and take the card out.

To go back to what was on the card, choose `BACKUP.MCD` in the backup folder (`DT000`, `DT001` and so on) and write it the same way.

CARD2 works on its own too. It writes any raw 128 KB `.mcr` or `.mcd` image, like the memory cards of
[Tonyhax International](https://github.com/alex-free/tonyhax):

| Button | |
|---|---|
| START | Choose the `.mcr` or `.mcd` file |
| X | Back up the card to a new folder on the USB drive |
| Triangle | Compare the card with the file, without changing it |
| Square | Back up the card, ask you to confirm, then write the file to it |
| SELECT | Look for the USB drive again |

Not sure if a card is any good? X also tells you if it doesn't read reliably, or if it may only hold 64 KB. See the
[CARD2 instructions](tools/ps2/README.txt) for the details.

### 3. Start disctwo

1. Put the card in the slot you picked the image for.
2. Turn the console on with the lid open.
3. Choose **Memory Card** in the menu and wait for disctwo to load.
4. When it says "Please insert disc 2", put in your music and close the lid.

Don't use this card for saves anymore. The PS2 browser and most memory card managers can freeze when they try to read it.

## Boot CD

For this one the console has to boot burned discs already, with a modchip or something like Tonyhax. The unlock command only works
once disctwo is running.

1. Pick the disc for your console: `disctwo-pal` for PAL, `disctwo` for US, Japanese and all others. Keep its `.cue` and `.bin` in the same folder.
2. Burn the `.cue` to a CD-R at low speed, for example with ImgBurn. On Linux or a Mac: `cdrdao write disctwo.cue`
3. Boot the PlayStation with it.
4. When it says "Please insert disc 2", open the lid, swap in your music and close the lid.

## Making a music disc

The easiest way is the **[disc maker](https://abreumatheus.github.io/disctwo/make/)**, a page that runs in your browser. It turns
your covers into TIM, the PlayStation's own picture format, so they show up as soon as a song starts instead of loading while it plays. That
needs disctwo 1.3.0 or newer, and lite has no covers.

Add your songs, edit their tags and covers, put them in order, and save a `.cue` and a `.bin`. Burn the `.cue` to a CD-R at low speed, as for
the [boot CD](#boot-cd).

To do it yourself, burn your files to a CD-R as a data disc. A 700 MB disc fits about 5 hours of 320 kbps MP3 or a little under 2 hours of FLAC.

- Use ISO 9660 with Joliet, which is what most burning programs do anyway. A UDF-only disc won't work.
- Single session, finalised.
- Use folders if you like. disctwo starts with the first one that has music in it.
- Covers have to be in the tags. A `cover.jpg` in the folder is ignored.
- For covers that show up right away, put a 16-bit TIM of up to 144 x 144 in the tags instead of a JPEG. Phones and computers usually won't show those, so do
  it on a copy of your music.

Put a `playlist.m3u` in the root of the disc, one song per line, and disctwo plays that first:

    Brothers in Arms/09 - Brothers In Arms.flac
    Brothers in Arms/02 - Money For Nothing.flac
    Singles/Sultans Of Swing.mp3

The list shows the names of the files. To show something else, put an `#EXTINF` line before a song: seconds, a comma and the name. Many
programs write these already.

    #EXTINF:421,01 - Brothers In Arms
    Brothers in Arms/09 - Brothers In Arms.flac

Most music players can export a playlist. Make sure it uses relative paths. `/` and `\` both work, capitals don't matter, and the text can be
UTF-8 or Latin-1. Songs that aren't on the disc are left out.

What won't play is listed under [Limits](#limits).

## Buttons

| Button | |
|---|---|
| X | Play, or open a folder |
| Circle | Up one folder. From the root it goes to the playlist, if there is one. You can also open "Playlist" at the top of the list there |
| Triangle | Repeat one, repeat all, shuffle, off |
| Square | Show or close the help |
| Up, Down | Move by one line |
| Left, Right | In the list, move by a page. While a song is on screen, switch between the cover and the visuals (not in lite) |
| L1, R1 | Previous track (or back to the start of this one), next track |
| L2, R2 | 10 seconds back, forward. Keep pressing to go further |
| START | Pause, resume |
| SELECT | Switch between the list and now playing |

Circle, Up or Down leaves the now playing screen. In lite, Left and Right do too. It comes back after 10 seconds if you don't press anything.

Repeat and shuffle apply to the folder, playlist or audio CD that is playing, and stay on when you change discs. If you change them in
the last 2 seconds of a file, they take effect one song later. On an audio CD, shuffle and repeat one cut about a quarter of a second
off the end of each song.

## If something goes wrong

| What happens | What to try |
|---|---|
| disctwo does not start from the memory card | Make sure the image matches your model and slot. If your model has more than one BIOS version, try the others. If you wrote full, try lite |
| CARD2 says "64 KiB mirror" | The card only has half the storage it claims. Write lite to it instead |
| The boot CD does not start | Your console needs a modchip or something like Tonyhax for this. Without one, use the memory card. With one, check that you burned the right disc for your console, and try a lower speed |
| "No disc that I can read." | Make sure the disc is finalised and is ISO 9660. If an audio CD plays fine, burn the CD-R again at a lower speed |
| The music stops for a few seconds, always in the same songs | The console has trouble reading that part of the disc. Burn it again, at a lower speed if you can |
| No cover | It has to be in the tags and within the [size limits](#limits). Lite has no covers |

Something else? [Open an issue](https://github.com/abreumatheus/disctwo/issues) with your console model and which version you used.

## Support

disctwo is free and open source. If you enjoy it, you can [buy me a coffee](https://ko-fi.com/matheusabreu).

## More

[dvdtwo](https://github.com/abreumatheus/dvdtwo) is a DVD player for the PlayStation 2, by the same author. It plays discs from any
region, with their menus, and upscales them to 1080i with a tuned Lanczos filter.

## Building

You need Docker, and Python 3 for the memory cards. No BIOS dump is needed.

    docker build -t disctwo-cc tools     # once
    ./build.sh player                    # boot CDs: build/disctwo.cue and build/disctwo-pal.cue
    python3 tools/mkcard.py              # memory cards: build/card/full and build/card/lite
    ./tools/ps2/build.sh                 # CARD2: build/ps2
    python3 tools/release.py 1.4.0       # all of the above as zip files: build/release
    python3 tools/release.py card2 1.0.1 # only CARD2

`tools/ps2/build.sh` includes the lite image for the SCPH-1001 v2.2, slot 2. For another one, give it the path of the
`.mcr` file. Keep `build/card/LICENSE.TXT` with any memory card images you distribute.

| Folder | Contents |
|---|---|
| `src/ps1` | For the benchmark, which uses no SDK: startup code, text output, timer, small libc, GTE/register macros |
| `src/player` | The player: C++ on [PSYQo](https://github.com/pcsx-redux/nugget/blob/main/psyqo/README.md), the SDK from the PCSX-Redux project |
| `src/mp3`, `src/flac` | The decoders: C control flow, assembly kernels |
| `src/art` | JPEG, PNG and TIM covers, decoded in small steps between the music |
| `src/spu` | Converts 16-bit samples for the sound chip |
| `bench` | The benchmark program |
| `tests` | Accuracy tests, and the player test in the emulator |
| `tools` | Boot disc and memory card makers, PS1 timing simulator, table generator, compiler and emulator containers |
| `docs` | The web page |
| `vendor` | Third-party code, unmodified |
| `build` | All output (not versioned) |

## Decoder speed

How much of the console's CPU time each decoder takes:

| Decoder | Average load | Worst frame |
|---|---|---|
| FLAC 16/44.1 stereo, `gflac` (GTE + assembly) | 16% | 18% |
| Same FLAC, `dr_flac` (plain C) | 65% | 93% |
| MP3 320k stereo 44.1 kHz, `gmp3` (GTE + assembly) | 60% | 68% |
| MP3 320k mono 44.1 kHz | 32% | 36% |
| MP3 128k stereo 22.05 kHz | 29% | 33% |
| MP3 64k mono 22.05 kHz | 16% | 18% |
| Sound output, needed on top of either | 7% | 8% |

The numbers come from `tools/sim.c`, a PS1 timing simulator written for this project.

## Benchmark and tests

    docker build -t disctwo-cc tools     # once
    python3 tools/mkclip.py              # once: makes the test clips (needs numpy, lame, ffmpeg)
    ./build.sh test-unlock              # host checks for the drive command sequence
    ./build.sh && ./run.sh               # build/bench/bench.exe, then simulate it
    tests/mp3.sh ; tests/mp3-stress.sh   # MP3 accuracy against ffmpeg
    tests/mp3-broken.sh                  # damaged and mid-stream MP3 data; needs both of the above first
    tests/flac.sh                        # FLAC: 11 ffmpeg encodes + 7 random files, all must be bit-exact
    tests/art.sh                         # covers: generated JPEGs, PNGs and TIMs against ImageMagick, and damaged ones; needs disctwo-emu, see below

    python3 tests/out.py                 # sound output stage against the exact filter
    docker build -t disctwo-emu --target emu tools      # once: Mednafen with a pretend modchip
    python3 tools/mkcard.py              # for the next one, which also starts the player from a memory card (BIOS 2.2 A)
    tests/player.sh SCPH-1001-bios.bin   # the player: swaps discs, presses buttons, compares the recorded sound with the originals
    LITE=1 tests/player.sh SCPH-1001-bios.bin    # the same for the player without cover art

Run the tests one after the other; they share files in `build`. The BIOS file is not included. `tests/player.sh` also saves
pictures of the screen in `build/test`.

Own music: put the files in this folder, a few seconds only (program, clips and about 200 KB must fit in 2 MB):

    ./build.sh B=build/own MP3=my.mp3 FLAC=my.flac && ./run.sh build/own

On a console, load `build/bench/bench.exe` with any PS-EXE loader. Each decoder prints its load and `OK` if the output
matches the simulator bit for bit. `** WRONG **` means the simulator's GTE or hazard model is off.

## How 16-bit sound comes out

The sound chip plays CD audio in full quality, but its own voices only play 4-bit ADPCM. ADPCM with its prediction switched
off is plain 4-bit PCM, though. So `src/spu` cuts every 16-bit sample into four 4-bit digits and plays each digit on its own
voice, at volumes 1, 1/16, 1/256 and 1/4096. The chip adds them up again: eight voices for stereo.

- The voices' interpolation dulls the treble (-5 dB at 15 kHz). A 7-tap filter on the GTE undoes that beforehand.
- The digits are cut from sound 6.5 dB below full scale, to leave room for that treble boost. Eight more voices play the same data at
  half the volume, which brings it back up to 3 dB below an audio CD.
- Measured in Mednafen against the original: flat within 0.1 dB up to 18 kHz, noise around 1 step of 16 bits.
- 2.5 seconds of sound wait in the sound chip's memory, and 1.2 MB of the file in main memory (8 s of FLAC, 30 s of MP3).

Audio CDs take the chip's direct input instead, untouched.

## How the MP3 decoder gets there

- `src/mp3/gmp3_asm.S`: all inner loops. `src/mp3/gmp3.c`: control flow.
  Frame sync, side info and scalefactors are parsed by minimp3's integer code; its floating-point decoder is not used.
- `tools/gentab.py` writes `gmp3_tab.c`: Huffman and window tables converted from `minimp3.h`, the rest computed from formulas.
  The x^(4/3) table is computed on the console instead, in a quarter of a second before the first MP3, as its 32 KB hardly compress,
  and the 53 KB of Huffman tables are filled in from a list of their codes.
- The GTE multiplies a 3x3 matrix by a vector in 8 cycles; one CPU multiply takes 6-13. Every stage except the
  32-point DCT (needs about 20-bit precision) is arranged as one small matrix applied to many vectors.
- Each channel's spectrum is scaled to fill 16 bits. If the transform overflows, it is halved and redone.
- Accuracy: 60-71 dB SNR against ffmpeg on the test clips.

## How the FLAC decoder gets there

- `src/flac/gflac_asm.S`: Rice decoding, prediction, stereo output. `src/flac/gflac.c`: headers and the exact 64-bit fallback.
- Prediction works in steps of three samples. The GTE applies three history lags to all three samples per command;
  the CPU only does the three multiplies that depend on samples inside the step.
- The 17-bit side channel can exceed the GTE's 16 bits. Such samples are detected and redone in C, so output stays exact.

## Limits

- FLAC: 16-bit, mono or stereo, blocks up to 4608 samples. 24-bit files return `GFLAC_UNSUPPORTED`. CRC-16 is not checked.
- FLAC prediction orders above 12 are decoded correctly but in C, far too slowly to play (order 32: about 320%).
  They are outside the FLAC streamable subset; ffmpeg's compression levels 11-12 can produce them, normal `flac` settings do not.
- FLAC with a loud, sustained left = -right signal also falls back to C: 67% average, 72% worst.
- MP3: mixed blocks return `GMP3_UNSUPPORTED`.
- WAV: 16-bit PCM only.
- Files of a kind that can't be played are skipped with a message.
- Seeking uses the average data rate: exact for constant-rate MP3s and WAVs, a little off in FLACs, and the clock is a little off after
  seeking in variable-rate MP3s.
- A folder or playlist shows at most 1000 entries. Names are shown in Latin-1; other characters become `?`.
- Covers: JPEG up to 1500x1500 and PNG up to 1000x1000, not interlaced, and 16-bit TIM up to 144x144, from ID3v2 tags and FLAC picture blocks. Not from files such as `cover.jpg`.
- Interrupt handlers must not touch the GTE or scratchpad, which the decoders use, and need a stack of their own, as the cover decoder's
  is in the scratchpad at times. PSYQo's are fine.

## Licence

[MIT](LICENSE), except the third-party code below, which keeps its own licence.

## Third-party code

The files in `vendor` are unmodified copies of the commits below. Where our own files use or adapt them, a
`Third-party:` comment marks the place.

| Project | Author | Licence | Used for |
|---|---|---|---|
| [minimp3](https://github.com/lieff/minimp3) `0dd168c4`<br>`vendor/minimp3.h` | lieff and contributors | [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) | Compiled into `src/mp3/gmp3.c`: frame sync, side info, scalefactor reading.<br>Adapted in `gmp3.c`: `scalefactors()` and its two tables.<br>Converted by `tools/gentab.py` into `gmp3_tab.c`: Huffman tables and synthesis window. |
| [font8x8](https://github.com/dhepper/font8x8) `8e279d2d`<br>`vendor/font8x8_basic.h`, `vendor/font8x8_ext_latin.h` | Daniel Hepper, after Marcel Sondaar and IBM | Public domain | Screen text in `src/ps1/rt.c` and `src/player/main.cpp` |
| [PSYQo](https://github.com/pcsx-redux/nugget) `d985d45c`<br>not in this repository | PCSX-Redux authors | [MIT](vendor/LICENSE.nugget) | Linked into the player: startup, interrupts, CD drive, screen, controller. `RawRead` in `src/player/drive.cpp` and `upload` in `sound.cpp` follow its code. |
| [EASTL](https://github.com/electronicarts/EASTL)<br>comes with PSYQo | Electronic Arts | [BSD 3-Clause](https://github.com/electronicarts/EASTL/blob/master/LICENSE) | Used by PSYQo and for sorting folders |
| [dr_flac](https://github.com/mackron/dr_libs) `dfbebc36`<br>`vendor/dr_flac.h` | David Reid | Public domain ([Unlicense](https://unlicense.org/)) or MIT-0 | Benchmark baseline only (`bench/dr_flac.c`). `src/flac` contains none of it. |

PSYQo and EASTL require that their licence texts go with every copy, so the boot disc carries them, with ours, in `LICENSE.TXT`.
The others require nothing. All can be combined with any licence, including the GPL. Debian's GCC, FFmpeg, LAME, NumPy, xorriso
and Mednafen are used as tools to build and test; no part of them is in this repository or in the program.

## AI disclaimer

disctwo was made with an agentic workflow: AI agents worked on the code, directed by a seasoned software engineer.

Playing FLAC and 320 kbps MP3 on a 33 MHz processor from 1994 takes heavily optimised assembly code. This breakthrough would not have
been possible without the help of AI in producing it.

This project is one of many proofs that AI can be used to create something useful, and not only slop.
