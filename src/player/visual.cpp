#include "visual.hh"

#include <string.h>

#include "app.hh"
#include "common/hardware/dma.h"
#include "common/kernel/events.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/hardware/cpu.hh"
#include "psyqo/hardware/gpu.hh"
#include "psyqo/kernel.hh"
#include "sound.hh"

// The music comes first, so this never waits for the graphics chip: it makes a list of what to draw, which goes there by DMA, and an
// interrupt shows the result. Most of a picture is the one before it, stretched, turned and a little darker. That leaves the trails.
namespace {
constexpr int W = 320, H = 200, CX = W / 2, CY = H / 2;            // the panel is below that
constexpr int BANDS = 16;
constexpr int EDGE = 8;                                            // left and right of the picture and of the panel
constexpr u32 BACK = 0x180c0a, TEXT = 0xe0d4d0, DIM = 0x988078, ACCENT = 0x48b8ff, BAR = 0x683828;      // as in main.cpp

// ---- sine: 256 steps for a turn, 4096 = 1
struct Sines {
    s16 v[256];
    constexpr Sines() : v() {
        for (int i = 0; i < 256; i++) {
            const double x = (i < 128 ? i : i - 256) * 3.14159265358979 / 128;
            double term = x, sum = x;
            for (int n = 1; n < 12; n++) term *= -x * x / ((2 * n) * (2 * n + 1)), sum += term;
            v[i] = s16(sum * 4096 + (sum < 0 ? -.5 : .5));
        }
    }
};
constexpr Sines SINES;
int sine(int a) { return SINES.v[a & 255]; }
int cosine(int a) { return SINES.v[(a + 64) & 255]; }
u32 rgb(int r, int g, int b) { return u32(b) << 16 | u32(g) << 8 | u32(r); }
// A colour of the rainbow, l up to 255
u32 hue(int h, int l) { return rgb((sine(h) + 4096) * l >> 13, (sine(h + 85) + 4096) * l >> 13, (sine(h + 170) + 4096) * l >> 13); }

// ---- the list
u32 s_commands[4000], *s_end;
u32* add(u32 n) {                                                  // a command of n words
    static u32 none[16];
    if (s_end + n + 2 > s_commands + sizeof s_commands / 4) return none;
    u32* p = s_end + 1;
    *s_end = n << 24 | (reinterpret_cast<u32>(p + n) & 0xffffff);
    s_end = p + n;
    return p;
}
u32 xy(int x, int y) { return u32(y) << 16 | (x & 0xffff); }
void mode(u32 page) { *add(1) = 0xe1000400 | page; }               // bits 5 and 6: how it mixes. 1: added to what is there
void line(int x0, int y0, u32 c0, int x1, int y1, u32 c1) {        // added
    u32* p = add(4);
    p[0] = 0x52000000 | c0, p[1] = xy(x0, y0), p[2] = c1, p[3] = xy(x1, y1);
}
void box(int x, int y, int w, int h, u32 c) {
    u32* p = add(3);
    p[0] = 0x60000000 | c, p[1] = xy(x, y), p[2] = xy(w, h);
}
void shade(int x, int y, int w, int h, u32 top, u32 low) {
    u32* p = add(8);
    p[0] = 0x38000000 | top, p[1] = xy(x, y), p[2] = top, p[3] = xy(x + w, y), p[4] = low, p[5] = xy(x, y + h), p[6] = low, p[7] = xy(x + w, y + h);
}
void window(int x, int y, int w, int h, int top) {                 // draw only there; top: the buffer
    u32* p = add(2);
    p[0] = 0xe3000000 | (y + top) << 10 | x, p[1] = 0xe4000000 | (y + top + h - 1) << 10 | (x + w - 1);
}
void text(int x, int y, const char* s, u32 c) {
    mode(FONT_X / 64 | 16);
    for (; *s && x < W; s++, x += 8) {
        const u32 g = u8(*s) - 32;
        if (!g || x <= -8) continue;
        u32* p = add(3);
        p[0] = 0x74000000 | c, p[1] = xy(x, y), p[2] = (COLOURS_Y << 6 | FONT_X / 16) << 16 | g / 16 * 8 << 8 | g % 16 * 8;
    }
}

// ---- what is heard now
s16 s_wave[Sound::LOOK][2];                                         // up to 512
u8 s_band[BANDS], s_peak[BANDS];                                   // 0 to 63
u32 s_bass;                                                        // its average
int s_kick;                                                        // 64 at a beat, then falling

int loudness(u32 x) {                                              // 8 for each doubling
    int n = 0;
    while (x >= 16) x >>= 1, n += 8;
    return n + (x > 8 ? int(x) - 8 : 0);
}
void listen() {
    Sound::look(s_wave);
    // Which notes are in it: the 128 values as 64 complex ones, transformed in place, then taken apart again.
    constexpr int N = 64;
    static s16 re[N], im[N];
    for (int i = 0; i < N; i++) {
        int to = 0;
        for (int b = 0; b < 6; b++) to |= (i >> b & 1) << (5 - b);
        const s16* w = s_wave[i * 2];
        const int fade = (4096 - cosine(i * 4)) >> 1;              // in and out at the ends
        re[to] = (w[0] + w[1]) * fade >> 9, im[to] = (w[2] + w[3]) * fade >> 9;
    }
    for (int half = 1; half < N; half *= 2)
        for (int k = 0; k < half; k++) {
            const int c = cosine(k * 128 / half), s = sine(k * 128 / half);
            for (s16 *ra = re + k, *ia = im + k; ra < re + N; ra += 2 * half, ia += 2 * half) {
                const int xr = ra[half], xi = ia[half], r = (xr * c + xi * s) >> 12, i = (xi * c - xr * s) >> 12, ar = *ra, ai = *ia;
                ra[half] = (ar - r) >> 1, ia[half] = (ai - i) >> 1, *ra = (ar + r) >> 1, *ia = (ai + i) >> 1;
            }
        }
    auto strength = [](int k) {
        const int ar = re[k], ai = im[k], br = re[N - k], bi = -im[N - k], c = cosine(k * 2), s = sine(k * 2), dr = ar - br, di = ai - bi;
        int r = (ar + br + ((di * c - dr * s) >> 12)) / 2, i = (ai + bi - ((dr * c + di * s) >> 12)) / 2;
        r = r < 0 ? -r : r, i = i < 0 ? -i : i;
        return u32(r > i ? r + i / 2 : i + r / 2);
    };
    static const u8 edge[BANDS + 1] = {1, 2, 3, 4, 5, 6, 7, 9, 11, 14, 17, 21, 26, 32, 40, 50, 63};
    for (int b = 0; b < BANDS; b++) {
        u32 most = 0;
        for (int i = edge[b]; i < edge[b + 1]; i++) {
            const u32 v = strength(i);
            if (v > most) most = v;
        }
        int l = loudness(most * 16) - 16 + b;                      // the treble is weaker
        l = l > 63 ? 63 : l < 0 ? 0 : l;
        s_band[b] = l > s_band[b] ? l : s_band[b] > 4 ? s_band[b] - 4 : 0;
        if (s_band[b] >= s_peak[b]) s_peak[b] = s_band[b];
        else s_peak[b]--;
    }
    const u32 bass = (s_band[0] + s_band[1]) * 16;
    s_kick = bass > s_bass + 90 && s_kick < 24 ? 64 : s_kick * 7 / 8;
    s_bass = (s_bass * 15 + bass) / 16;
}

// ---- scenes. Buffers are 256 lines apart; `from` is the one on screen.
int s_time;                                                        // pictures so far

// The picture before this one, `size`/4096 as large, turned, and `fade`: 0x808080 keeps it as it is. It goes there twice, half and half and
// one pixel apart, which blurs it: enlarged again and again, it would fall into squares.
void again(int from, int size, int turn, u32 fade) {
    constexpr int NX = 10, NY = 8;
    const int shift = s_time % 2 ? 1 : -1;
    u32* f = add(3);
    f[0] = 0x02000000, f[1] = xy(0, from ^ 256), f[2] = xy(W, H);
    const int c = cosine(turn) * 4096 / size, s = sine(turn) * 4096 / size;
    static u8 u[NY + 1][NX + 1];
    static s16 at[NY + 1][NX + 1];
    for (int y = 0; y <= NY; y++)
        for (int x = 0; x <= NX; x++) {
            const int dx = x * W / NX - CX, dy = y * H / NY - CY;
            int sx = CX + ((dx * c + dy * s + 2048) >> 12), sy = CY + ((dy * c - dx * s + 2048) >> 12);
            at[y][x] = sx < 0 ? 0 : sx > W - 1 ? W - 1 : sx;
            u[y][x] = sy < 0 ? 0 : sy > H - 1 ? H - 1 : sy;
        }
    for (int y = 0; y < NY; y++)
        for (int x = 0; x < NX; x++) {
            int least = W;
            for (int i = 0; i < 4; i++)
                if (at[y + i / 2][x + i % 2] < least) least = at[y + i / 2][x + i % 2];
            least &= ~63;                                          // a texture starts at a multiple of 64 and is 256 wide
            u32 *p = add(9), *q = add(9);
            p[0] = 0x2c000000 | fade, q[0] = 0x2e808080;
            for (int i = 0; i < 4; i++) {
                const int gx = x + i % 2, gy = y + i / 2, tx = at[gy][gx], ty = u[gy][gx];
                const u32 to = xy(gx * W / NX, gy * H / NY), page = u32(i == 1 ? 0x100 | from / 256 << 4 | least / 64 : 0) << 16;
                p[1 + 2 * i] = q[1 + 2 * i] = to;
                p[2 + 2 * i] = page | ty << 8 | (tx - least);
                const int bx = tx + shift, by = ty + shift;
                q[2 + 2 * i] = page | (by < 0 ? 0 : by > H - 1 ? H - 1 : by) << 8 | ((bx < least ? least : bx > W - 1 ? W - 1 : bx) - least);
            }
        }
}

// Four points of light
void star(int x, int y, int r, u32 c) {
    static const s8 way[5][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    const int w = r / 10 + 1;
    for (int i = 0; i < 4; i++) {
        const int dx = way[i][0], dy = way[i][1];
        u32* p = add(6);
        p[0] = 0x32000000 | c, p[1] = xy(x + dy * w, y - dx * w), p[2] = c, p[3] = xy(x - dy * w, y + dx * w), p[4] = 0, p[5] = xy(x + dx * r, y + dy * r);
    }
}

void tunnel(int from) {
    const int t = s_time;
    again(from, 4096 + 200 + s_kick * 5, sine(t) >> 11, 0x7e7e7e);
    mode(32);
    constexpr int N = 64;
    int px = 0, py = 0;
    for (int i = 0; i <= N; i++) {
        const int k = i % N, w = s_wave[k][0] + s_wave[k][1], v = s_wave[k + N][0] + s_wave[k + N][1];
        const int r = 34 + s_kick / 4 + ((w * k + v * (N - k)) >> 11);       // two pieces of the wave, so that the ends meet
        const int a = i * 4 + t, x = CX + (r * cosine(a) >> 12), y = CY + (r * sine(a) >> 12);
        if (i) {
            const u32 c = hue(i * 4 + t * 2, 255);
            line(px, py, c, x, y, c), line(px, py + 1, c >> 1 & 0x7f7f7f, x, y + 1, c >> 1 & 0x7f7f7f);
        }
        px = x, py = y;
    }
    if (s_kick > 40)
        for (int i = 0; i < 3; i++) star(CX + (70 * cosine(t * 37 + i * 85) >> 12), CY + (70 * sine(t * 37 + i * 85) >> 12), s_kick / 3, 0xffffff);
}

// Six petals, each the same on both sides of its middle, and nothing turns: arms that bend one way make ugly shapes.
void flower(int from) {
    const int t = s_time;
    again(from, 4096 - 110 - s_kick * 2, 0, 0x7e7e7c);
    box(0, 0, W, 2, 0), box(0, H - 2, W, 2, 0), box(0, 0, EDGE + 2, H, 0), box(W - EDGE - 2, 0, EDGE + 2, H, 0);       // what comes in from outside is black
    mode(32);
    constexpr int N = 24;
    static s16 out[N + 1], side[N + 1];                            // along the middle of a petal, and away from it
    for (int i = 0; i <= N; i++) {
        const int w = (s_wave[i * 3][0] + s_wave[i * 3][1]) >> 3;
        out[i] = 10 + i * (74 + s_kick / 4) / N;
        side[i] = ((22 + w) * sine(i * 128 / N)) >> 12;            // they meet at both ends
    }
    for (int k = 0; k < 6; k++) {
        const int c = cosine(k * 256 / 6 + 64), s = sine(k * 256 / 6 + 64);
        int x[2], y[2];
        for (int i = 0; i <= N; i++) {
            const u32 h = hue(t + i * 5 + k % 2 * 40, 230);
            for (int m = 0; m < 2; m++) {
                const int b = m ? -side[i] : side[i], nx = CX + ((out[i] * c - b * s) >> 12), ny = CY + ((out[i] * s + b * c) >> 12);
                if (i) line(x[m], y[m], h, nx, ny, h);
                x[m] = nx, y[m] = ny;
            }
        }
    }
}

void globe() {
    const int t = s_time;
    shade(0, 0, W, 120, 0x100800, 0x6a2a08), shade(0, 120, W, H - 120, 0x3c1804, 0x100400);
    mode(32);
    for (int i = -9; i <= 9; i++) line(CX + i * 12, 120, 0x602000, CX + i * 60, H, 0xc06010);     // the floor
    for (int i = 0; i < 7; i++) {
        const int z = 16 * (i + 1) - (t & 15), y = 120 + 1000 / (z + 4);
        if (y < H) line(0, y, 0x904010, W, y, 0x904010);
    }
    for (int i = 0; i < 20; i++) {                                 // some stars
        const int x = (i * 97 + 31 + t / (2 + i % 3)) % W, y = i * 53 % 112, l = 90 + (sine(t * 3 + i * 40) >> 6);
        box(x, y, 1, 1, rgb(l, l, l));
    }
    constexpr int LONG = 16, LAT = 9;
    static struct { int x, y; u32 c; } at[LAT][LONG];
    const int tilt = 14, ct = cosine(tilt), st = sine(tilt);
    for (int j = 0; j < LAT; j++) {
        const int up = (j + 1) * 128 / (LAT + 1), su = sine(up), cu = cosine(up);
        for (int i = 0; i < LONG; i++) {
            const int r = 48 + s_kick / 8 + (s_band[(i < 8 ? i : 15 - i) * 2] * su >> 13), flat = r * su >> 12, y = -r * cu >> 12;
            const int x = flat * cosine(i * 16 + t) >> 12, z = flat * sine(i * 16 + t) >> 12;
            const int y2 = (y * ct - z * st) >> 12, z2 = (z * ct + y * st) >> 12, near = 300 * 256 / (280 + z2);
            const int l = 130 - z2 * 2;                            // the far side is darker
            at[j][i] = {CX + (((x * ct - y2 * st) >> 12) * near >> 8), 92 + (((y2 * ct + x * st) >> 12) * near >> 8), rgb(l * 3 / 8, l * 7 / 8, l > 255 ? 255 : l)};
        }
    }
    auto edge = [](auto& a, auto& b) { line(a.x, a.y, a.c, b.x, b.y, b.c); };
    for (int j = 0; j < LAT; j++)
        for (int i = 0; i < LONG; i++) {
            edge(at[j][i], at[j][(i + 1) % LONG]);
            if (j + 1 < LAT) edge(at[j][i], at[j + 1][i]);
        }
    int px = 0, py = 0;
    for (int i = 0; i <= 48; i++) {                                // a ring of sound around it
        const int w = s_wave[i % 48 * 2][0] >> 2, a = i * 256 / 48 - t, x0 = 100 * cosine(a) >> 12, y0 = (26 * sine(a) >> 12) + w / 5;
        const int x = CX + ((x0 * ct + y0 * st) >> 12), y = 92 + ((y0 * ct - x0 * st) >> 12);
        if (i && !(sine(a) < -1200 && x0 < 60 && x0 > -60)) line(px, py, 0x40ffb0, x, y, 0x40ffb0);      // it goes behind
        px = x, py = y;
    }
    if (s_kick > 8) star(CX - 30, 62, s_kick / 2, 0xffffff);
}

// A window like the one with the buttons: the song and the spectrum
void panel(int top, const char* line1, const char* line2, u32 at, u32 all) {
    mode(0);
    box(0, H, W, 40, BACK), box(EDGE, H + 2, W - 2 * EDGE, 30, BAR), box(EDGE + 1, H + 3, W - 2 * EDGE - 2, 28, BACK);
    constexpr int X = 12, Y = H + 4, TALL = 25, WIDE = 216, BARS = 241, STEP = 4;
    for (int b = 0; b < BANDS; b++) {
        const int h = s_band[b] * 22 / 63, x = BARS + b * STEP;
        shade(x, Y + 24 - h, 3, h, h > 14 ? ACCENT : 0xc08058, BAR);
        box(x, Y + 22 - s_peak[b] * 21 / 63, 3, 1, 0xe0e8f0);
    }
    for (int y = Y + 3; y < Y + TALL; y += 3) box(BARS - 1, y, BANDS * STEP + 1, 1, BACK);
    if (all) box(X + 4, Y + 21, WIDE - 8, 2, BAR), box(X + 4, Y + 21, at < all ? (WIDE - 8) * at / all : WIDE - 8, 2, ACCENT);
    window(X + 2, Y, WIDE - 4, TALL, top);
    const int n = strlen(line1), room = (WIDE - 8) / 8;
    int x = X + 4;
    if (n > room) {                                                // go round
        const int length = (n + 5) * 8, by = s_time % length;
        text(x - by + length, Y + 3, line1, TEXT);
        x -= by;
    }
    text(x, Y + 3, line1, TEXT), text(X + 4, Y + 12, line2, DIM);
}

// ---- showing it
bool s_on;
volatile bool s_ready;                                             // a new picture is being drawn, and not on screen yet
int s_shown, s_home;                                               // which buffer is on screen, and was when we started: 0 or 256
u32 s_drawn;
struct { int scene; const char *line1, *line2; u32 at, all; } s_what;       // see poll()

bool drawn() { return !(DMA_CTRL[DMA_GPU].CHCR & 0x01000000) && (u32(psyqo::Hardware::GPU::Ctrl) & 0x04000000); }
void blank() {                                                     // interrupt: the screen is between two pictures
    if (!s_ready || !drawn()) return;
    s_shown ^= 256;
    psyqo::Hardware::GPU::Ctrl = 0x05000000 | s_shown << 10;
    s_ready = false;
}
void dmaInterrupt(bool on) {                                       // PSYQo's would look for a callback of its own
    psyqo::Kernel::fastEnterCriticalSection();
    psyqo::Hardware::CPU::DICR = (u32(psyqo::Hardware::CPU::DICR) & 0xfbffff) | (on ? 0x40000 : 0);
    psyqo::Kernel::fastLeaveCriticalSection();
}
void send() {
    *s_end = 0xffffff;                                              // an empty command, and the end
    dmaInterrupt(false);
    psyqo::Hardware::GPU::Ctrl = 0x04000002;
    DMA_CTRL[DMA_GPU].MADR = reinterpret_cast<u32>(s_commands);
    DMA_CTRL[DMA_GPU].BCR = 0;
    psyqo::Kernel::dmaReleaseBarrier();
    DMA_CTRL[DMA_GPU].CHCR = 0x01000401;
}
}  // namespace

const char* Visual::name(int scene) {
    static const char* const names[COUNT] = {"Cover", "Tunnel", "Flower", "Globe"};
    return names[scene];
}

void Visual::settle() {
    if (!s_on) return;
    while (!drawn());
    psyqo::Hardware::GPU::Ctrl = 0x04000001;
    dmaInterrupt(true);
}

void Visual::poll(int scene, const char* line1, const char* line2, u32 at, u32 all) {
    if (!s_on) {
        static bool installed;
        if (!installed) {
            installed = true;
            syscall_enableEvent(psyqo::Kernel::openEvent(0xf2000003, 2, EVENT_MODE_CALLBACK, blank));
        }
        s_on = true, s_ready = false, s_home = s_shown = screen(), s_drawn = 0;
    }
    s_what = {scene, line1, line2, at, all};
    turn();
}

void Visual::turn() {
    if (!s_on || s_ready) return;
    // 30 or 25 pictures per second. Half as many until there is half a second of sound, as after a jump, and none if it is about to run out:
    // a picture takes 5 ms. With no sound at all there is nothing to disturb.
    const u32 ahead = Sound::ahead();
    const bool file = Player::state() == Player::PLAYING && Player::now().type != Entry::TRACK;
    if (frames() - s_drawn < (file && ahead < Sound::rate() / 2 ? 4 : 2) || (file && Sound::running() && ahead < Sound::rate() / 10)) return;
    const auto [scene, line1, line2, at, all] = s_what;
    s_drawn = frames();
    s_time++;
    listen();
    const int top = s_shown ^ 256;
    s_end = s_commands;
    *add(1) = 0xe5000000 | top << 11;
    *add(1) = 0xe6000001;                                          // mark all pixels, or black ones are transparent when used again
    window(0, 0, W, H, top);
    if (scene == 1) tunnel(s_shown);
    else if (scene == 2) flower(s_shown);
    else globe();
    box(0, 0, EDGE, H, BACK), box(W - EDGE, 0, EDGE, H, BACK);
    window(0, H, W, 40, top);
    panel(top, line1, line2, at, all);
    *add(1) = 0xe6000000;
    settle();
    send();
    s_ready = true;
}

void Visual::stop() {
    if (!s_on) return;
    while (s_ready);
    settle();
    s_on = false;
    if (s_shown == s_home) return;
    // Others draw to the buffer that is on screen now, so move the picture to the other one.
    for (u32 word : {0x80000000u, xy(0, s_shown), xy(0, s_home), xy(W, 240)}) psyqo::Hardware::GPU::Data = word;
    while (!drawn());
    psyqo::Hardware::GPU::Ctrl = 0x05000000 | s_home << 10;
}
