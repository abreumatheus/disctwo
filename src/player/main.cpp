// disctwo: plays music discs on a PlayStation. This is the screen, the controller and the handling of discs; see player.cpp for the music.
#include <string.h>

#include "app.hh"
#include "cover.hh"
#include "drive.hh"
#include "player.hh"
#include "psyqo/application.hh"
#include "psyqo/primitives/control.hh"
#include "psyqo/primitives/rectangles.hh"
#include "psyqo/primitives/sprites.hh"
#include "psyqo/simplepad.hh"
#include "psyqo/xprintf.h"
#include "sound.hh"
#include "stream.hh"
#include "text.hh"
#include "visual.hh"
extern "C" {
#include "font8x8_basic.h"      // Third-party: Daniel Hepper, https://github.com/dhepper/font8x8, public domain
#include "font8x8_ext_latin.h"  // the same
}

#ifdef LITE
#define NAME "disctwo lite"         // no cover art
#else
#define NAME "disctwo"
#endif
#define FILES "MP3, FLAC or WAV"

namespace {
constexpr int ROWS = 11, COLS = 36, LEFT = 16;
constexpr psyqo::Color rgb(u8 r, u8 g, u8 b) { return {{.r = r, .g = g, .b = b}}; }
constexpr auto BACK = rgb(10, 12, 24), TEXT = rgb(208, 212, 224), DIM = rgb(120, 128, 152), ACCENT = rgb(255, 184, 72), BAR = rgb(40, 56, 104);

// The buttons with a shape: characters 0x80 to 0x83, which Text never produces
#define CROSS "\x80"
#define CIRCLE "\x81"
#define SQUARE "\x82"
#define TRIANGLE "\x83"
constexpr u8 SHAPES[4][8] = {{0xc3, 0x66, 0x3c, 0x18, 0x3c, 0x66, 0xc3}, {0x3c, 0x66, 0xc3, 0xc3, 0xc3, 0x66, 0x3c}, {0xff, 0xc3, 0xc3, 0xc3, 0xc3, 0xc3, 0xff}, {0x18, 0x3c, 0x3c, 0x66, 0x66, 0xc3, 0xff}};
constexpr psyqo::Color SHADES[4] = {rgb(112, 160, 255), rgb(255, 96, 96), rgb(240, 136, 208), rgb(72, 208, 168)};

// In video memory: the font in three sizes, its colours, the cover
struct Face { psyqo::Vertex at; int w, h; };
constexpr Face FACES[3] = {{{{.x = FONT_X, .y = FONT_Y}}, 8, 8}, {{{.x = 832, .y = 0}}, 8, 16}, {{{.x = 896, .y = 0}}, 16, 16}};
enum { SMALL, HIGH, LARGE };
constexpr psyqo::Vertex COLOURS = {{.x = FONT_X, .y = COLOURS_Y}}, COVER = {{.x = 640, .y = 0}};
constexpr int SIDE = 144, TOP = 11;     // the cover on the now playing screen: ART_SIDE in art.h

class App final : public psyqo::Application {
    void prepare() override;
    void start() override;
    void frame() override;

    using Pad = psyqo::SimplePad;
    Pad m_pad;

    // Buttons, one bit each: down now, and pressed since they were last looked at
    u32 m_down = 0, m_pressed = 0, m_since = 0;

    enum { LID_OPEN, READING, NO_DISC, READY } m_disc = LID_OPEN;
    static constexpr int DEEP = 16;
    struct { u32 lba, size; int selected; char title[64]; } m_path[DEEP];       // the folders above the current one, and it
    int m_depth = 0, m_selected = 0, m_top = 0;
    u32 m_playlist = 0;             // see Catalog::playlist

    char m_note[48];
    u32 m_noteUntil = 0;
    int m_seek = 0;                 // seconds, collected while L2 or R2 is being pressed
    u32 m_seekAt = 0;
    u32 m_shown = ~0u;              // what the clock on screen says
    bool m_dirty = true, m_told = false;
    bool m_big = false;             // now playing screen instead of the list
    int m_visual = 0;               // what it shows, see Visual::name
    bool m_help = false;            // the help window is open
    u32 m_look = 0;                 // Cover::look() of what is on screen

    void mount();
    bool enter(int depth);
    bool open(int index);
    bool play(int index);
    bool playlist();
    void autoplay();
    void buttons();
    void text(int x, int y, const char* s, psyqo::Color c, int max = COLS, int face = SMALL);     // for the others, call font() first
    void right(int y, const char* s, psyqo::Color c) { text(LEFT + (COLS - int(strlen(s))) * 8, y, s, c); }
    void box(int x, int y, int w, int h, psyqo::Color c);
    void title(int y, const char* s);
    void middle(int y, const char* s, psyqo::Color c) { const int n = strlen(s); text(160 - (n > COLS ? COLS : n) * 4, y, s, c); }
    void font(int face);
    void time();
    void bottom();
    void help();
    void visual();
    void drawBig();
    void draw();

  public:
    void turn();
    void note(const char* s) { copy(m_note, s), m_noteUntil = frames() + 180, m_dirty = true; }
} s_app;

List s_list;                        // the folder on screen

// Folder contents are read while music plays on, so keep feeding it.
void wait() { do ::turn(), Player::poll(); while (!Drive::idle()); Stream::poll(); }     // the last one: it may have ended during Player::poll()
void nap() { for (u32 t = frames(); frames() - t < 30;) ::turn(); }

void App::prepare() {
    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W320).set(psyqo::GPU::VideoMode::AUTO).set(psyqo::GPU::ColorMode::C15BITS).set(psyqo::GPU::Interlace::PROGRESSIVE);
    gpu().initialize(config);
    Drive::cd.prepare();
    psyqo::Hardware::CDRom::CauseMask = 0x1f;       // otherwise only Drive::reset() does this, and looking at the lid comes first
}

void App::start() {
    m_pad.initialize();
    Sound::init();
    // Each font as a texture: characters 0x20 to 0xff, 16 per row, 4 bits per pixel. Enlarged here, as stretching while drawing
    // picks up parts of the characters next to it.
    static u32 pixels[16 * 32];
    for (auto& f : FACES)
        for (int row = 0; row < 14; row++) {
            memset(pixels, 0, sizeof pixels);
            for (int i = 0; i < 16; i++)
                for (int y = 0; y < f.h; y++)
                    for (int x = 0; x < f.w; x++) {
                        const int c = row * 16 + i, px = i * f.w + x;
                        const char* glyph = c < 96 ? font8x8_basic[c + 32] : c >= 128 ? font8x8_ext_latin[c - 128] : c < 100 ? reinterpret_cast<const char*>(SHAPES[c - 96]) : font8x8_basic[0];
                        pixels[y * f.w * 2 + px / 8] |= u32(glyph[y * 8 / f.h] >> (x * 8 / f.w) & 1) << (px % 8 * 4);
                    }
            gpu().uploadToVRAM(reinterpret_cast<u16*>(pixels), {.pos = {{.x = f.at.x, .y = s16(f.at.y + row * f.h)}}, .size = {{.w = s16(f.w * 4), .h = s16(f.h)}}});
        }
    gpu().enableScissor();                          // or nothing appears before the first flip
    alignas(4) static const u16 colours[2] = {0, 0x7fff};
    gpu().uploadToVRAM(colours, {.pos = COLOURS, .size = {{.w = 2, .h = 1}}});
}

// ---- discs and folders
void App::mount() {
    Player::stop();
    Stream::hold(true);
    m_depth = m_selected = 0;
    s_list.count = 0;
    bool ok = Catalog::open(::wait, nap);
    m_playlist = ok ? Catalog::playlist(s_list, ::wait) : 0;
    ok = ok && Catalog::root(s_list, ::wait);
    Stream::hold(false);
    m_disc = ok ? READY : NO_DISC;
    if (!ok) s_list.count = 0;
    m_pressed = 0;
    if (!ok) return;
    if (m_playlist) {
        if (playlist() && play(-1)) return;
        enter(0), m_selected = 0;
    }
    autoplay();
}

// Show it. It is the first entry of the top level, where O leads to it as well.
bool App::playlist() {
    m_path[0].selected = m_selected;
    m_path[1].lba = m_playlist;
    m_selected = Player::state() != Player::STOPPED && Player::list.lba == m_playlist ? Player::now().index : 0;
    return enter(1);
}

// Play the first folder with music, beginning at the top. Any button ends the search.
void App::autoplay() {
    if (play(-1)) return;
    for (int i = 0; !m_pressed && !Stream::lidOpen();) {
        if (i < int(s_list.count) && s_list.e[i].type == Entry::FOLDER && s_list.e[i].lba != m_playlist && m_depth + 1 < DEEP) {
            if (!open(i) || play(-1)) return;
            i = 0;
        } else {
            if (!m_depth || !enter(m_depth - 1)) return;
            i = m_path[m_depth].selected + 1;
        }
    }
}

bool App::play(int index) {
    Player::play(s_list, index);
    if (Player::state() == Player::STOPPED) return false;
    m_selected = Player::now().index;
    return m_big = true;
}

// Go to a folder that is on the path already.
bool App::enter(int depth) {
    if (Player::state() != Player::STOPPED && Player::list.e[Player::now().index].type == Entry::TRACK) Player::stop();     // the drive can't do both
    Stream::hold(true);
    ::wait();
    const bool ok = depth ? Catalog::folder(s_list, m_path[depth].lba, m_path[depth].size, m_path[depth].title, ::wait) : Catalog::root(s_list, ::wait);
    Stream::hold(false);
    if (!ok) note("Can't read this folder");
    m_depth = depth;
    return ok;
}
bool App::open(int index) {
    const Entry e = s_list.e[index];
    if (e.lba == m_playlist) return playlist();
    auto& f = m_path[m_depth + 1];
    m_path[m_depth].selected = index;
    f.lba = e.lba, f.size = e.size;
    copy(f.title, s_list.name(index));
    m_selected = 0;
    return enter(m_depth + 1);
}

void App::buttons() {
    // Up, down, left and right repeat when held.
    const u32 arrows = 1 << Pad::Up | 1 << Pad::Down | 1 << Pad::Left | 1 << Pad::Right;
    if ((m_down & arrows) && frames() - m_since > 20) m_pressed |= m_down & arrows, m_since += 4;
    const u32 pressed = m_pressed;
    m_pressed = 0;                  // what is pressed from here on, while a track is being opened, waits for the next round
    if (!pressed && !m_seek) return;
    auto hit = [pressed](Pad::Button b) { return bool(pressed >> b & 1); };
    m_dirty = true;

    if (hit(Pad::Square)) m_help = !m_help;
    if (m_help || hit(Pad::Square)) return;

    if (hit(Pad::Select) && Player::state() != Player::STOPPED) m_big = !m_big;
    else if (Visual::COUNT > 1 && m_big && (hit(Pad::Left) || hit(Pad::Right))) {
        m_visual = (m_visual + (hit(Pad::Right) ? 1 : Visual::COUNT - 1)) % Visual::COUNT;
        note(Visual::name(m_visual));
    } else if (m_big && (pressed & (arrows | 1 << Pad::Circle))) return void(m_big = false);

    const int last = int(s_list.count) - 1;
    if (m_big) goto sound;          // nothing here is about the list
    if (hit(Pad::Up)) m_selected = m_selected ? m_selected - 1 : 0;
    if (hit(Pad::Down)) m_selected++;
    if (hit(Pad::Left)) m_selected -= ROWS;
    if (hit(Pad::Right)) m_selected += ROWS;
    if (m_selected > last) m_selected = last;
    if (m_selected < 0) m_selected = 0;

    if (hit(Pad::Cross) && last >= 0) {
        if (s_list.e[m_selected].type != Entry::FOLDER) play(m_selected);
        else if (m_depth + 1 < DEEP) open(m_selected);
    }
    if (hit(Pad::Circle)) {
        if (m_depth) enter(m_depth - 1), m_selected = m_path[m_depth].selected;
        else if (m_playlist) playlist();
    }
sound:
    if (hit(Pad::Triangle)) Player::nextMode(), m_noteUntil = 0;
    if (hit(Pad::Start)) Player::pause();
    if (hit(Pad::R1)) Player::skip(1);
    if (hit(Pad::L1)) Player::skip(-1);
    if (hit(Pad::R2)) m_seek += 10, m_seekAt = frames();
    if (hit(Pad::L2)) m_seek -= 10, m_seekAt = frames();
    if (m_seek && frames() - m_seekAt > 18) Player::seek(m_seek), m_seek = 0;
}

// ---- screen. The CPU sends everything itself. PSYQo's own text and drawing lists use DMA in two ways that never finish in Mednafen:
// links with address bit 23 set (reported as a bus error there) and one-word blocks (it wants room for a whole command first).
void App::text(int x, int y, const char* s, psyqo::Color c, int max, int face) {
    const Face& f = FACES[face];
    const int n = strlen(s), shown = n > max ? max : n;
    psyqo::Prim::Sprite p(rgb(c.r / 2, c.g / 2, c.b / 2));     // 128 is full brightness here
    p.texInfo.clut = psyqo::PrimPieces::ClutIndex(COLOURS), p.size = {{.w = s16(f.w), .h = s16(f.h)}};
    for (int i = 0; i < shown; i++, x += f.w) {
        const u8 g = (n > max && i >= max - 2 ? '.' : s[i]) - 32;
        if (!g) continue;
        p.position = {{.x = s16(x), .y = s16(y)}};
        p.texInfo.u = g % 16 * f.w, p.texInfo.v = g / 16 * f.h;
        gpu().sendPrimitive(p);
    }
}
void App::box(int x, int y, int w, int h, psyqo::Color c) {
    psyqo::Prim::Rectangle p(c);
    p.position = {{.x = s16(x), .y = s16(y)}}, p.size = {{.w = s16(w), .h = s16(h)}};
    if (w > 0) gpu().sendPrimitive(p);
}

// Up to 18 characters are twice as large, longer ones only twice as high.
void App::title(int y, const char* s) {
    const int n = strlen(s), face = n * 16 <= COLS * 8 ? LARGE : HIGH;
    font(face);
    text(160 - (n > COLS ? COLS : n) * FACES[face].w / 2, y, s, TEXT, COLS, face);
    font(SMALL);
}
void App::font(int face) {
    psyqo::Prim::TPage page;
    page.attr.setPageX(FACES[face].at.x / 64).setPageY(FACES[face].at.y / 256).set(psyqo::Prim::TPageAttr::Tex4Bits).setDithering(false).enableDisplayArea();
    gpu().sendPrimitive(page);
}

const char* credits() {
    static char line[132];
    const Track& t = Player::now();
    snprintf(line, sizeof line, "%s%s%s", t.artist, t.artist[0] && t.album[0] ? " - " : "", t.type == Entry::TRACK ? Catalog::label : t.album);
    return line;
}

// Position in the track, and its format
void App::time() {
    const Track& t = Player::now();
    const u32 at = Player::position();
    if (t.seconds) {
        box(LEFT, 198, COLS * 8, 3, BAR);
        box(LEFT, 198, at < t.seconds ? COLS * 8 * at / t.seconds : COLS * 8, 3, ACCENT);
    }
    char line[32];
    snprintf(line, sizeof line, "%d:%02d / %d:%02d", int(at / 60), int(at % 60), int(t.seconds / 60), int(t.seconds % 60));
    text(LEFT, 206, line, TEXT);
    right(206, Player::state() == Player::PAUSED ? "paused" : t.format, DIM);
}

// A message, or how it plays
void App::bottom() {
    static const char* const modes[] = {"", "Repeat one", "Repeat all", "Shuffle"};
    if (m_noteUntil) return text(LEFT, 217, m_note, ACCENT);
    text(LEFT, 217, modes[Player::mode()], ACCENT);
    if (!m_help) text(LEFT + 31 * 8 - 4, 217, SQUARE, SHADES[2]), right(217, "Help", DIM);
}

// A window with all the buttons, over whatever is on screen
void App::help() {
    psyqo::Prim::Rectangle shade(rgb(0, 0, 0));
    shade.position = {{.x = 0, .y = 0}}, shade.size = {{.w = 320, .h = 240}};
    gpu().sendPrimitive(shade.setSemiTrans());
    constexpr int X = 32, Y = 30, W = 256, H = 162;
    box(X, Y, W, H, BAR), box(X + 1, Y + 1, W - 2, H - 2, BACK);
    middle(Y + 11, "Buttons", ACCENT);
    static const struct { const char *button, *what; } lines[] = {
        {CROSS, "Play, open folder"}, {CIRCLE, "Back"}, {TRIANGLE, "Repeat, shuffle"}, {SQUARE, "Close help"}, {"Arrows", Visual::COUNT > 1 ? "List, visuals" : "Move in the list"},
        {"L1 R1", "Previous, next"}, {"L2 R2", "10 s back, forward"}, {"START", "Pause"}, {"SELECT", "Now playing"}};
    int y = Y + 32;
    for (auto& l : lines) {
        const int shape = u8(l.button[0]) - 0x80;
        text(X + 16, y, l.button, shape < 0 ? TEXT : SHADES[shape]);
        text(X + 88, y, l.what, DIM);
        y += 14;
    }
}

// Instead of the cover. It draws by itself, so there is no returning from frame() meanwhile.
void App::visual() {
    static char line1[200], line2[40];
    const Track& t = Player::now();
    const u32 at = Player::position();
    const char* by = credits();
    if (m_noteUntil) copy(line1, m_note);
    else snprintf(line1, sizeof line1, "%s%s%s", t.title, *by ? " - " : "", by);
    snprintf(line2, sizeof line2, "%d:%02d  %s", int(at / 60), int(at % 60), Player::state() == Player::PAUSED ? "paused" : t.format);
    Visual::poll(m_visual, line1, line2, at, t.seconds);
}

void App::drawBig() {
    const Track& t = Player::now();
    const auto cover = Cover::state();
    int y = cover == Cover::NONE ? 88 : 168;
    if (cover == Cover::READY) {
        psyqo::Prim::TPage page;
        page.attr.setPageX(COVER.x / 64).setPageY(COVER.y / 256).set(psyqo::Prim::TPageAttr::Tex16Bits).setDithering(false).enableDisplayArea();
        gpu().sendPrimitive(page);
        const u8 l = Cover::light();
        u32 w, h;
        Cover::size(w, h);
        psyqo::Prim::Sprite p(rgb(l, l, l));
        p.position = {{.x = s16(160 - w / 2), .y = s16(TOP + (SIDE - h) / 2)}}, p.size = {{.w = s16(w), .h = s16(h)}};
        p.texInfo.u = COVER.x % 64, p.texInfo.v = COVER.y % 256;
        gpu().sendPrimitive(p);
        font(SMALL);
    } else if (cover == Cover::LOADING) {
        const int x = 160 - SIDE / 2;
        box(x, TOP, SIDE, SIDE, BAR), box(x + 1, TOP + 1, SIDE - 2, SIDE - 2, BACK);
        middle(TOP + 60, "Loading cover", DIM);
        box(x + 20, TOP + 76, SIDE - 40, 3, BAR);
        box(x + 20, TOP + 76, (SIDE - 40) * Cover::progress() / 100, 3, ACCENT);
    }
    title(y, t.title);
    middle(y + 18, credits(), DIM);
    time();
    bottom();
}

void App::draw() {
    gpu().clear(BACK);
    font(SMALL);
    m_look = Cover::look();
    if (m_big) return drawBig();
    text(LEFT, 18, NAME, ACCENT);
    if (m_disc != READY || !s_list.count) {
        text(LEFT, 88, m_disc == READING ? "Reading the disc..." : m_disc == NO_DISC ? "No disc that I can read." : "Please insert disc 2", TEXT);
        if (m_disc == READING) text(LEFT, 104, "Open lid to stop", DIM);
        else text(LEFT, 104, "Open the lid and swap in a disc with", DIM), text(LEFT, 116, FILES " files, or an audio", DIM), text(LEFT, 128, "CD, and close it again.", DIM);
        return;
    }
    right(18, Catalog::label, DIM);
    if (m_depth) text(LEFT, 31, s_list.title, DIM);

    if (m_top > m_selected) m_top = m_selected;
    if (m_top < m_selected - ROWS + 1) m_top = m_selected - ROWS + 1;
    if (m_top + ROWS > int(s_list.count)) m_top = int(s_list.count) > ROWS ? s_list.count - ROWS : 0;
    const bool active = Player::state() != Player::STOPPED;
    const Track& t = Player::now();
    box(LEFT - 4, 43 + (m_selected - m_top) * 11, COLS * 8 + 8, 11, BAR);
    for (int i = 0; i < ROWS && m_top + i < int(s_list.count); i++) {
        const int n = m_top + i, y = 45 + i * 11;
        const bool folder = s_list.e[n].type == Entry::FOLDER, playing = active && s_list.lba == Player::list.lba && n == int(t.index);
        if (playing) text(LEFT, y, "\xbb", ACCENT);
        if (folder) text(LEFT, y, "/", DIM);
        text(LEFT + 12, y, s_list.name(n), playing ? ACCENT : folder ? DIM : TEXT, COLS - 2);
    }

    box(LEFT, 169, COLS * 8, 1, BAR);
    if (active) {
        text(LEFT, 175, t.title, TEXT);
        text(LEFT, 186, credits(), DIM);
        time();
    }
    bottom();
}

// ---- main loop. Returning from frame() waits for the picture to change, so do that only when there is something to show.
void App::frame() {
    if (m_disc == READING) {
        if ((m_told = !m_told)) return draw();      // first show that it will take a while
        mount(), m_dirty = true;
    }
    while (true) {
        turn();
        // The visuals and the music together leave too little time for a cover, so it waits, and the music gets its part of the memory back.
        const bool moving = Visual::COUNT > 1 && m_big && m_visual && !m_help && Player::state() != Player::STOPPED;
        if (moving || !Cover::busy()) Player::poll();
        Cover::show(Player::state() == Player::STOPPED ? nullptr : &Player::now());
        if (moving) Stream::spareStop();
        else Cover::poll();
        if (Stream::lidOpen()) {
            if (m_help) m_help = false, m_dirty = true;
            if (m_disc != LID_OPEN) Player::stop(), m_disc = LID_OPEN, s_list.count = 0, m_dirty = true;
            m_pressed = 0;
        } else if (m_disc == LID_OPEN) m_disc = READING, m_dirty = true;       // once: after NO_DISC, wait for the lid
        else buttons();
        if (Player::state() == Player::STOPPED) {
            if (m_big) m_big = false, m_dirty = true;
        } else if (m_big) {
            if (Cover::look() != m_look) m_dirty = true;
        } else if (Player::state() == Player::PLAYING && !m_help && !m_down && frames() - m_since > 10 * gpu().getRefreshRate()) m_big = m_dirty = true;
        if (m_noteUntil && int(frames() - m_noteUntil) > 0) m_noteUntil = 0, m_dirty = true;
        const u32 clock = Player::state() == Player::STOPPED ? ~0u : Player::position() << 8 | (Player::now().index & 255);
        if (clock != m_shown) m_shown = clock, m_dirty = true;
        if (Visual::COUNT > 1 && m_big && m_visual && !m_help && Player::state() != Player::STOPPED) {
            m_dirty = false, visual();
            continue;
        }
        if (!m_dirty) continue;
        m_dirty = false;
        Visual::stop();
        if (Visual::COUNT > 1) gpu().enableScissor();       // it draws elsewhere
        draw();
        if (m_help) help();
        return;
    }
}

void App::turn() {
    gpu().pumpCallbacks();
    u32 now = 0;
    for (auto pad : {Pad::Pad1, Pad::Pad2})
        if (m_pad.isPadConnected(pad))
            for (int b = 0; b < 16; b++) now |= u32(m_pad.isButtonPressed(pad, Pad::Button(b))) << b;
    if (now != m_down) m_pressed |= now & ~m_down, m_down = now, m_since = frames();
    Sound::poll();
    Visual::turn();
    Stream::poll();
}
}  // namespace

void turn() { s_app.turn(); }
u32 frames() { return s_app.gpu().getLiveFrameCount(); }
void note(const char* s) { s_app.note(s); }
u32 screen() { return s_app.gpu().getParity() ? 0 : 256; }
void picture(u32 y, const u16* pixels, u32 w) { Visual::settle(), s_app.gpu().uploadToVRAM(pixels, {.pos = {{.x = COVER.x, .y = s16(COVER.y + y)}}, .size = {{.w = s16(w), .h = 1}}}); }

int main() { return s_app.run(); }
