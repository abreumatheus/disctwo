// What is on the disc: folders and music files of a data disc, tracks of an audio CD.
#pragma once
extern "C" {
#include "rt.h"
}

struct Entry {
    enum Type : u8 { FOLDER, TRACK, MP3, FLAC, WAV } type;
    u16 name;       // offset into List::names
    u32 lba, size;  // bytes; for a TRACK, sectors
};
// ponytail: folders with more than 1000 entries or 40 KB of names are cut off there
struct List {
    Entry e[1000];
    char names[40000];
    u32 count, used;
    u32 lba;        // identifies the folder
    char title[64];
    const char* name(u32 i) const { return names + e[i].name; }
};

namespace Catalog {
extern char label[33];                                  // disc name
// Look at the disc that was just inserted. `wait` runs until the drive is idle. False: no disc or an unreadable one.
bool open(void (*wait)(), void (*nap)());
bool root(List& l, void (*wait)());                     // the disc's top level, including audio tracks
bool folder(List& l, u32 lba, u32 size, const char* title, void (*wait)());
// Look for playlist.m3u and find its songs, which takes the memory of Stream. If it has any, folder() gives them for
// the sector number that this returns, and the top level begins with it; 0 if not. Uses `l` as a workspace.
u32 playlist(List& l, void (*wait)());
}  // namespace Catalog
