#include "catalog.hh"

#include <EASTL/sort.h>
#include <string.h>

#include "app.hh"
#include "drive.hh"
#include "psyqo/msf.hh"
#include "psyqo/xprintf.h"
#include "stream.hh"
#include "text.hh"

using CDL = psyqo::Hardware::CDRom::CDL;
using psyqo::btoi;

char Catalog::label[33];

namespace {
constexpr char PLAYLIST[] = "playlist.m3u";
alignas(4) u8 s_buf[8 * 2048];
u32 s_rootLba, s_rootSize, s_trackStart[101];
int s_first, s_last;     // audio tracks; none when first > last
bool s_data, s_joliet;
List s_play;             // the songs of playlist.m3u, in its order
u32 s_playLba, s_playSize;

u32 le32(const u8* p) { return p[0] | p[1] << 8 | p[2] << 16 | u32(p[3]) << 24; }
char lower(char c) { return (c >= 'A' && c <= 'Z') || (u8(c) >= 0xc0 && u8(c) < 0xdf) ? c + 32 : c; }

bool read(u32 lba, u32 n, void (*wait)(), u8* to = s_buf) {
    for (int tries = 0; tries < 3; tries++) {
        Drive::read(lba, n, to);
        wait();
        if (Drive::ok() && Drive::done() == n) return true;
    }
    return false;
}

// Folders first, then by name; numbers inside names count as numbers.
int compare(const char* a, const char* b) {
    for (;; a++, b++) {
        if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
            u32 x = 0, y = 0;
            for (; *a >= '0' && *a <= '9'; a++) x = x * 10 + *a - '0';
            for (; *b >= '0' && *b <= '9'; b++) y = y * 10 + *b - '0';
            if (x != y) return x < y ? -1 : 1;
        }
        const u8 x = lower(*a), y = lower(*b);
        if (x != y || !x) return x - y;
    }
}

void add(List& l, Entry::Type type, u32 lba, u32 size, const char* name) {
    const u32 len = strlen(name) + 1;
    if (l.count == sizeof l.e / sizeof *l.e || l.used + len > sizeof l.names) return;
    memcpy(l.names + l.used, name, len);
    l.e[l.count++] = {type, u16(l.used), lba, size};
    l.used += len;
}

// What kind of music is it? Takes the extension off its name. FOLDER: none.
Entry::Type kind(Text& t) {
    static const struct { const char* ext; Entry::Type type; } kinds[] = {
        {".mp3", Entry::MP3}, {".flac", Entry::FLAC}, {".fla", Entry::FLAC}, {".wav", Entry::WAV}};
    for (auto& k : kinds) {
        const int n = strlen(k.ext);
        int i = 0;
        while (i < n && t.n > n && lower(t.out[t.n - n + i]) == k.ext[i]) i++;
        if (i == n) return t.out[t.n - n] = 0, k.type;
    }
    return Entry::FOLDER;
}

void addRecord(List& l, const u8* r) {
    char name[128];
    Text t(name, sizeof name);
    if (s_joliet) t.utf16(r + 33, r[32], true); else t.latin1(r + 33, r[32]);
    for (int i = t.n - 1; i > 0; i--) if (name[i] == ';') { name[t.n = i] = 0; break; }   // version number
    if (!name[0] || name[0] == '.') return;                                               // hidden, or a Mac's "._" companion file
    const u32 lba = le32(r + 2), size = le32(r + 10);
    if (r[25] & 2) return add(l, Entry::FOLDER, lba, size, name);
    if (l.lba == s_rootLba && !compare(name, PLAYLIST)) s_playLba = lba, s_playSize = size;
    if (const auto type = kind(t)) add(l, type, lba, size, name);
}

// Is this what the playlist means? Programs that burn discs put _ for characters they don't allow, and cut long names.
bool same(const char* disc, const char* want) {
    for (int i = 0;; i++) {
        if (!disc[i]) return !want[i] || i >= 57;
        if (!want[i] || (disc[i] != '_' && lower(disc[i]) != lower(want[i]))) return false;
    }
}

// Playlists don't tell their encoding: it is UTF-8 if it looks like that, otherwise Latin-1.
void decode(Text& t, const u8* p, u32 n) {
    int more = 0;
    for (u32 i = 0; i < n && more >= 0; i++)
        if ((p[i] & 0xc0) == 0x80) more--;
        else more = more ? -1 : p[i] >= 0xf0 ? 3 : p[i] >= 0xe0 ? 2 : p[i] >= 0xc0 ? 1 : 0;
    if (more) t.latin1(p, n); else t.utf8(p, n);
}

u32 length(const u8* s) { return strlen(reinterpret_cast<const char*>(s)); }
u32 folderPart(const u8* path) {                    // up to and including the last slash
    u32 n = length(path);
    while (n && path[n - 1] != '/') n--;
    return n;
}

// Read the folder that a path of n bytes leads to.
bool walk(List& l, const u8* path, u32 n, void (*wait)()) {
    bool ok = Catalog::folder(l, s_rootLba, s_rootSize, "", wait);
    for (u32 i = 0, end; ok && i < n; i = end + 1) {
        for (end = i; path[end] != '/'; end++);
        if (end - i <= 2 && (end == i || path[i] == '.' || path[i + 1] == ':')) continue;       // "/", ".", "..", "D:"
        char name[128];
        Text t(name, sizeof name);
        decode(t, path + i, end - i);
        ok = false;
        for (u32 k = 0; k < l.count && !ok; k++)
            if (l.e[k].type == Entry::FOLDER && same(l.name(k), name)) {
                if (!Catalog::folder(l, l.e[k].lba, l.e[k].size, "", wait)) return false;
                ok = true;
            }
    }
    return ok;
}
}  // namespace

u32 Catalog::playlist(List& l, void (*wait)()) {
    s_play.count = s_play.used = s_playLba = 0;
    u8* const text = Stream::memory();
    if (!s_data || !folder(l, s_rootLba, s_rootSize, "", wait) || !s_playLba) return 0;
    // ponytail: only the first megabyte, and 1000 songs as in a folder
    if (s_playSize >= Stream::SECTORS * 2048) s_playSize = Stream::SECTORS * 2048 - 1;
    if (!::read(s_playLba, (s_playSize + 2047) / 2048, wait, text)) return 0;
    text[s_playSize] = 0;

    // First every song is a FOLDER, with its line for the sector number, and for the size where its name is, from the line "#EXTINF:seconds,name"
    // before it, or an empty one. Then read each folder once and see which songs are in it.
    const u32 none = s_playSize;                    // the 0 at the end
    u32 songs = 0, named = none;
    for (u32 at = memcmp(text, "\xef\xbb\xbf", 3) ? 0 : 3; text[at] && songs < sizeof s_play.e / sizeof *s_play.e;) {
        const u32 line = at;
        const bool info = !memcmp(text + at, "#EXTINF:", 8);
        if (info) named = none;
        for (; text[at] && text[at] != '\r' && text[at] != '\n'; at++) {
            if (text[at] == '\\' && text[line] != '#') text[at] = '/';
            if (info && named == none && text[at] == ',') named = at + 1;
        }
        if (at > line && text[line] != '#') s_play.e[songs++] = {Entry::FOLDER, 0, line, named}, named = none;
        if (text[at]) text[at++] = 0;
    }
    for (u32 i = 0; i < songs; i++) {
        if (s_play.e[i].type != Entry::FOLDER || !s_play.e[i].size) continue;       // done
        const u8* const path = text + s_play.e[i].lba;
        const u32 n = folderPart(path);
        if (!walk(l, path, n, wait)) l.count = 0;
        for (u32 j = i; j < songs; j++) {
            Entry& e = s_play.e[j];
            const u8* const other = text + e.lba;
            if (e.type != Entry::FOLDER || !e.size || folderPart(other) != n || memcmp(path, other, n)) continue;
            char name[128];
            Text t(name, sizeof name);
            decode(t, other + n, length(other + n));
            const auto type = kind(t);
            const u8* title = text + e.size;
            while (*title == ' ') title++;
            e.size = 0;
            for (u32 k = 0; type && k < l.count; k++) {
                const u32 most = *title ? sizeof s_play.names / 1000 : 128;        // so 1000 given names fit; the screen shows less of them
                if (l.e[k].type != type || !same(l.name(k), name) || s_play.used + most > sizeof s_play.names) continue;
                Text to(s_play.names + s_play.used, most);
                if (*title) decode(to, title, length(title));
                else to.latin1(reinterpret_cast<const u8*>(l.name(k)), ~0u);
                e = l.e[k], e.name = s_play.used, s_play.used += to.n + 1;
                break;
            }
        }
    }
    u32 found = 0;
    for (u32 i = 0; i < songs; i++) if (s_play.e[i].type != Entry::FOLDER) s_play.e[found++] = s_play.e[i];
    if (found < songs) {
        char s[48];
        snprintf(s, sizeof s, "Playlist songs not found: %d", int(songs - found));
        note(s);
    }
    copy(s_play.title, "Playlist");
    s_play.lba = s_playLba, s_play.count = found;
    return found ? s_playLba : 0;
}

bool Catalog::open(void (*wait)(), void (*nap)()) {
    s_first = 1, s_last = 0, s_data = s_joliet = false, s_rootLba = 0, label[0] = 0;
    // After the lid closes, the drive needs a few seconds to spin up and recognise the disc, and answers with errors until then.
    for (int tries = 0;; tries++) {
        if (tries == 24) return false;
        if (tries % 8 == 0) Drive::reset(), wait();                 // not every time, or it may never get to finish
        Drive::command(CDL::GETTN), wait();
        if (Drive::ok() && Drive::reply[2]) break;
        if (Drive::reply[0] & 0x10) return false;                   // the lid is open
        nap();
    }
    s_first = btoi(Drive::reply[1]), s_last = btoi(Drive::reply[2]);
    for (int i = 0; i <= s_last; i++) {                             // "track 0" is where the disc ends
        if (i && i < s_first) continue;
        Drive::command(CDL::GETTD, psyqo::itob(i)), wait();
        if (!Drive::ok()) return false;
        s_trackStart[i ? i : s_last + 1] = (btoi(Drive::reply[1]) * 60 + btoi(Drive::reply[2])) * 75 - 150;
    }
    // The TOC is available even on a locked drive. Ask for access once the disc
    // has spun up, before trying to read any data. Audio CDs work either way.
    Drive::tryUnlock(wait);
    // Is it a data disc? Then audio can only follow the data track. On audio CDs the drive looks for data in vain and reports an error.
    bool data = false;
    for (int tries = 0; tries < 2 && !data; tries++) {
        if (tries) Drive::reset(), wait();
        Drive::read(16, 1, s_buf, 200), wait();
        data = Drive::ok() && Drive::done();
    }
    if (data) s_first++;
    if (data && !memcmp(s_buf + 1, "CD001", 5)) {
        s_data = true;
        Text(label, sizeof label).latin1(s_buf + 40, 32);
        s_rootLba = le32(s_buf + 158), s_rootSize = le32(s_buf + 166);
        for (u32 i = 17; i < 32 && ::read(i, 1, wait) && s_buf[0] != 255; i++)
            if (s_buf[0] == 2 && s_buf[88] == '%' && s_buf[89] == '/') {     // Joliet: the same files with their full names
                s_joliet = true;
                Text(label, sizeof label).utf16(s_buf + 40, 32, true);
                s_rootLba = le32(s_buf + 158), s_rootSize = le32(s_buf + 166);
            }
        for (int i = strlen(label) - 1; i >= 0 && label[i] == ' '; i--) label[i] = 0;
    } else if (!data) {
        // Bit 7: refused, 6: no disc, 4: audio. The last one is never set with a modchip, so only use this to tell data discs that
        // the console refuses because it is not unlocked.
        Drive::reset(), wait();
        Drive::command(CDL::GETID), wait();
        if ((Drive::reply[1] & 0xc0) && !(Drive::reply[1] & 0x10)) return false;
        copy(label, "Audio CD");
    }
    return true;
}

bool Catalog::folder(List& l, u32 lba, u32 size, const char* title, void (*wait)()) {
    if (s_play.count && lba == s_play.lba) return memcpy(&l, &s_play, sizeof l), true;
    l.count = l.used = 0, l.lba = lba;
    copy(l.title, title);
    if (lba == s_rootLba && s_play.count) add(l, Entry::FOLDER, s_play.lba, 0, "Playlist");
    const u32 first = l.count;                      // it stays at the top
    for (u32 left = (size + 2047) / 2048; left;) {
        const u32 n = left < 8 ? left : 8;
        if (!::read(lba, n, wait)) return false;
        for (u32 s = 0; s < n; s++)
            for (u32 o = s * 2048; o < (s + 1) * 2048 && s_buf[o] >= 34; o += s_buf[o])
                if (s_buf[o + 32] > 1 || s_buf[o + 33] > 1) addRecord(l, s_buf + o);        // names 0 and 1 are this folder and its parent
        lba += n, left -= n;
    }
    eastl::shell_sort(l.e + first, l.e + l.count, [&l](const Entry& a, const Entry& b) {
        if ((a.type == Entry::FOLDER) != (b.type == Entry::FOLDER)) return a.type == Entry::FOLDER;
        return compare(l.names + a.name, l.names + b.name) < 0;
    });
    return true;
}

bool Catalog::root(List& l, void (*wait)()) {
    l.count = l.used = 0, l.lba = 0, l.title[0] = 0;
    if (s_data && !folder(l, s_rootLba, s_rootSize, "", wait)) return false;
    for (int i = s_first; i <= s_last; i++) {
        char name[] = "Track 00";
        name[6] += i / 10, name[7] += i % 10;
        add(l, Entry::TRACK, s_trackStart[i], s_trackStart[i + 1] - s_trackStart[i], name);
    }
    return true;
}
