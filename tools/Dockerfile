# docker build -t disctwo-cc tools              compiler and PSYQo
# docker build -t disctwo-emu --target emu tools   headless emulator, for tests/player.py
# Mednafen with a "modchip": let every disc pass as licensed. Unmodified, it refuses to read discs burned the way computers do it.
FROM debian:bookworm-slim AS mednafen
RUN sed -i 's/^Types: deb$/Types: deb deb-src/' /etc/apt/sources.list.d/debian.sources && apt-get update && apt-get build-dep -y --no-install-recommends mednafen && cd /tmp && apt-get source -q mednafen
RUN cd /tmp/mednafen-*/ && sed -i 's/^  if(disc_id)/  if(!disc_id) disc_id = "SCEA";\n  if(disc_id)/' src/psx/cdc.cpp && grep -q '!disc_id) disc_id = "SCEA"' src/psx/cdc.cpp \
 && ./configure --disable-apple2 --disable-gb --disable-gba --disable-lynx --disable-md --disable-nes --disable-ngp --disable-pce --disable-pce-fast --disable-pcfx --disable-sms --disable-snes --disable-snes-faust --disable-ss --disable-ssfplay --disable-vb --disable-wswan \
 && make -s -j8 && cp src/mednafen /usr/local/bin/

FROM debian:bookworm-slim AS emu
RUN apt-get update && apt-get install -y --no-install-recommends mednafen xvfb xdotool xorriso imagemagick python3-numpy ffmpeg lame flac && rm -rf /var/lib/apt/lists/*
COPY --from=mednafen /usr/local/bin/mednafen /usr/local/bin/

FROM debian:bookworm-slim AS cc
RUN apt-get update && apt-get install -y --no-install-recommends g++-mipsel-linux-gnu gcc libc6-dev make python3-minimal git ca-certificates && rm -rf /var/lib/apt/lists/*
# PSYQo has no releases: use one fixed commit. The library is built here once, in the same mode the player uses.
RUN git init -q /opt/nugget && cd /opt/nugget && git fetch -q --depth 1 https://github.com/pcsx-redux/nugget.git d985d45c49f68d27dd576b74acc1310eec29f597 && git checkout -q FETCH_HEAD \
 && make -C psyqo -j8 PREFIX=mipsel-linux-gnu FORMAT=elf32-tradlittlemips
# host compiler for the text test, and the ISO writer for the boot disc
RUN apt-get update && apt-get install -y --no-install-recommends g++ xorriso python3-numpy && rm -rf /var/lib/apt/lists/*
