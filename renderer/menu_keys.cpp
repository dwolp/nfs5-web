#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>
#include "menu_keys.h"
extern "C" {
#include "../runtime/cpu.h"
int pu_pad_mode(void);                              // 0 menus, 1 race menu, 2 driving
void pu_race_menu_point(int* x, int* y);
void metal_game_size(unsigned* w, unsigned* h);
}

namespace {
enum Kind { BUTTON, CONTROL, TAB, INPUT_, COMBO, COLOR, LIST, SLIDER, BINDING };
struct Item { uint32_t id; Kind kind; float x, y, w, h; std::string cmd; bool open, waiting, custom; int popup; float valueX, thumb; int val, cnt; bool noClick; };
struct Page { uint32_t window; std::vector<Item> items; bool space, race; };
struct Rows { float top, h; bool hovered, scroll; int hover, first, count, rowH, sel; float up[4], dn[4]; };

bool Ok(uint32_t a, uint32_t n) { return a >= 0x10000u && a < 0xF0000000u && mem_is_committed(a) && mem_is_committed(a + n - 1); }
uint32_t U(uint32_t a) { uint32_t v = 0; if (Ok(a, 4)) memcpy(&v, g_mem + a, 4); return v; }
int I(uint32_t a) { return (int)U(a); }
int B(uint32_t a) { return Ok(a, 1) ? g_mem[a] : 0; }
float F(uint32_t a) { float v = 0; if (Ok(a, 4)) memcpy(&v, g_mem + a, 4); return v; }
// a vector of pointers {begin, end}
bool Vec(uint32_t v, uint32_t max, uint32_t& b, uint32_t& e) { b = U(v); e = U(v + 4); return Ok(v, 8) && e >= b && e - b <= max && !((e - b) & 3) && (e == b || Ok(b, e - b)); }

int KindOf(uint32_t vt) {
    switch (vt) {
    case 0x005b5d10: case 0x005b5d80: case 0x005b5808: case 0x005b8ce4: case 0x005b6278: case 0x005b64b0: return BUTTON;
    case 0x005b60ac: case 0x005b59e4: case 0x005b5ac8: return INPUT_;
    case 0x005b5c24: return COMBO;   case 0x005b5ba8: return COLOR;  case 0x005b611c: return LIST;
    case 0x005b5b38: case 0x005b667c: case 0x005b5798: case 0x005b5970: case 0x005b7e0c: return CONTROL;
    case 0x005b5ed0: return TAB;     case 0x005b5e60: case 0x005b5fc4: return SLIDER; case 0x005bac84: return BINDING;
    }
    return -1;
}
Item Make(uint32_t id, Kind k, float x, float y, float w, float h) { Item t = {}; t.id = id; t.kind = k; t.x = x; t.y = y; t.w = w; t.h = h; t.valueX = t.thumb = -1; t.val = t.cnt = -1; return t; }
bool Inside(float x, float y, float w, float h) { return w > 0 && h > 0 && x >= 0 && y >= 0 && x + w <= 640 && y + h <= 480; }

// a message box over the menus
bool ReadDialog(Page& p) {
    uint32_t b, e; if (!Vec(U(0x0069a05c), 256, b, e)) return false;
    for (uint32_t q = e; q > b; ) {
        q -= 4; const uint32_t d = U(q);
        if (!Ok(d, 0x104) || !B(d + 0xd8) || U(d + 0xdc) != 0xff) continue;
        uint32_t cb, ce; if (!Vec(U(d + 0xd4), 64, cb, ce)) return false;
        int neg = -1, buttons = 0, lastButton = -1;
        for (uint32_t c = cb; c < ce; c += 4) {
            const uint32_t o = U(c);
            if (!Ok(o, 0xf8) || U(o) != 0x005ba108) continue;
            const float x = (float)(I(o + 0xdc) + I(o + 0xd4)), y = (float)(I(o + 0xe0) + I(o + 0xd8)), w = F(o + 0xe4), h = F(o + 0xe8);
            if (!Inside(x, y, w, h)) continue;
            const int text = I(o + 0xf0);
            if (text == 0x2bf || text == 0x2bd || text == 30142) neg = (int)p.items.size();     // "no", "cancel"
            lastButton = (int)p.items.size(); ++buttons;
            p.items.push_back(Make(o, BUTTON, x, y, w, h));
        }
        if (neg < 0 && buttons >= 1 && buttons <= 2) neg = lastButton;
        if (neg >= 0) p.items[(size_t)neg].cmd = "GOBACK";
        p.window = d; return true;
    }
    return false;
}
void Collect(Page& p, uint32_t owner, int px, int py, int depth) {
    if (depth > 8 || !Ok(owner, 0x110)) return;
    uint32_t b, e; if (!Vec(U(owner + 0x10c), 4096, b, e)) return;
    const uint32_t org = U(owner + 0xe0); if (!Ok(org, 0x40)) return;
    const int ox = px + I(org + 0x38), oy = py + I(org + 0x3c);
    for (uint32_t q = b; q < e; q += 4) {
        const uint32_t o = U(q); if (!Ok(o, 0x114)) continue;
        const uint32_t vt = U(o), flags = U(o + 0x10c), pos = U(o + 0xe0);
        if ((flags & 0x30) || !Ok(pos, 0x40)) continue;
        if ((vt == 0x005b6358 || vt == 0x005b6600) && Ok(o, 0x150)) { Collect(p, U(o + 0x14c), ox + I(pos + 0x38), oy + I(pos + 0x3c), depth + 1); continue; }
        const int k = KindOf(vt); if (k < 0) continue;
        const int x = ox + I(pos + 0x38) + I(o + 0xf8), y = oy + I(pos + 0x3c) + I(o + 0xfc), w = I(o + 0x100) - I(o + 0xf8), h = I(o + 0x104) - I(o + 0xfc);
        if (!Inside((float)x, (float)y, (float)w, (float)h)) continue;
        bool twice = false; for (const Item& t : p.items) twice |= t.id == o;
        if (twice) continue;
        Item t = Make(o, (Kind)k, (float)x, (float)y, (float)w, (float)h);
        if (vt == 0x005b5fc4) {
            const uint32_t m = U(o + 0x144), a = U(m + 0xd8), th = U(m + 0xec);
            if (U(m) != 0x005b6764 || U(a) != 0x005b502c || B(a + 0x1d) || U(th) != 0x005bb0ac) continue;
            t.cnt = I(a + 0x14); t.val = I(a + 0x18); t.thumb = (float)(x + I(th + 0x38));
        } else if (k == SLIDER) {
            const uint32_t a = U(o + 0x154);
            if (!U(o + 0x150) || U(a) != 0x005b502c || B(a + 0x1d)) continue;
            t.cnt = I(a + 0x14); t.val = I(a + 0x18);
        }
        if (k == SLIDER && (t.cnt < 2 || t.cnt > 4096 || t.val < 0 || t.val >= t.cnt)) continue;
        if (vt == 0x005b5d10 || vt == 0x005b5d80) {
            const uint32_t a = U(o + 0x148), s = U(a + 0x3c), f = U(a + 0x40);
            if (f > s && f - s <= 64 && Ok(s, f - s)) t.cmd.assign((const char*)g_mem + s, f - s);
        }
        if (k == COMBO) { const int l = I(o + 0x1f0); if (l > 0 && l < w - 4) t.valueX = (float)(x + l); }
        if (k == COMBO || k == COLOR) { t.open = (flags & 0x40) != 0; t.popup = I(o + 0x1c4); }
        t.custom = k == COLOR && B(0x0065b710);
        t.waiting = k == BINDING && (flags & 0x40);
        p.items.push_back(t);
    }
}
bool ReadMenu(Page& p) {
    if (ReadDialog(p)) return true;
    const uint32_t fe = U(0x0065b928); uint32_t b, e;
    if (!Ok(fe, 0xe0) || !Vec(U(fe + 0xd8), 32, b, e) || e == b) return false;
    const uint32_t layer = U(e - 4), w = U(layer);
    if (!Ok(layer, 8) || U(layer + 4) || !Ok(w, 0x110)) return false;       // +4: a page change under way
    Collect(p, w, 0, 0, 0);
    if (e - b == 4) Collect(p, U(fe + 0xdc), 0, 0, 0);                      // the bar at the bottom
    p.window = w; return true;
}
// the race's own menus, in the pixels of its layout
bool ReadRace(Page& p) {
    uint32_t b, e, page = 0; const uint32_t v = U(0x0060c9c4);
    if (Ok(v, 8)) { b = U(v); e = U(v + 4); if (e > b && e - b <= 64 && !((e - b) & 7) && Ok(b, e - b)) page = U(b); if (page && (!Ok(page, 0x200) || !U(page + 0xc))) return false; }
    const uint32_t replay = U(0x0060ca58); const bool over = I(0x00657424) == 2 && Ok(replay, 0x170);
    if (!page && !over) return false;
    const uint32_t type = page ? U(page) : 0;
    auto add = [&](uint32_t o, bool back) {
        if (!Ok(o, 0x104) || U(o) != 0x005b2904 || !B(o + 0x103)) return;
        const int x = I(o + 4), y = I(o + 8), w = I(o + 12), h = I(o + 16);
        if (w <= 0 || h <= 0 || x < 0 || y < 0 || w > 8192 || h > 8192) return;
        for (const Item& t : p.items) if (t.id == o) return;
        p.items.push_back(Make(o, BUTTON, (float)x, (float)y, (float)w, (float)h)); if (back) p.items.back().cmd = "GOBACK";
    };
    switch (type) {
    case 0: break;
    case 0x005b2d54: add(U(page + 0x120), true); add(U(page + 0x124), false); add(U(page + 0x128), false); break;                       // pause
    case 0x005b2b0c: add(U(page + 0x120), false); add(U(page + 0x124), false); add(U(page + 0x128), true); add(U(page + 0x12c), false); break;
    case 0x005b2f8c: add(U(page + 0x124), false); add(U(page + 0x128), true); break;
    case 0x005b3554: add(U(page + 0x128), false); add(U(page + 0x12c), true); break;                                                 // yes / no
    default: for (uint32_t o = 0x10; o < 0x200; o += 4) add(U(page + o), false);
    }
    p.space = type == 0x005b2a40 || type == 0x005b2e60 || type == 0x005b32b0 || type == 0x005b3210 || type == 0x005b2bfc || type == 0x005b2c88;
    if (over && (!page || p.space)) {
        const int sw = I(0x005b2ef0), sh = I(0x005b2ef4);
        if (sw > 0 && sh > 0 && sw < 200 && sh < 200) for (uint32_t o = 0x12c; o <= 0x15c; o += 8) {
            const int x = I(replay + o), y = I(replay + o + 4);
            if (x > 0 && y > 0) p.items.push_back(Make(replay + o, BUTTON, (float)x, (float)y, (float)sw, (float)sh));
        }
    }
    p.race = true; p.window = page ? page : replay;
    return p.space || !p.items.empty();
}
bool ReadPage(Page& p) { p = Page(); const int m = pu_pad_mode(); return m == 0 ? ReadMenu(p) : m == 1 ? ReadRace(p) : false; }
const Item* Find(const Page& p, uint32_t id) { for (const Item& t : p.items) if (t.id == id) return &t; return nullptr; }

bool ReadRows(const Item& t, Rows& r) {
    memset(&r, 0, sizeof r);
    const bool list = t.kind == LIST; if (!list && !((t.kind == COMBO || t.kind == COLOR) && t.open)) return false;
    r.h = list ? t.h : (float)I(t.id + 0x1c4); r.top = list ? t.y : t.y + t.h;
    if (r.h <= 0 || r.h > 480) return false;
    const uint32_t a = U(t.id + 0x144), vt = U(a), code = U(vt + 0x68), s = U(t.id + 0x1bc), bar = U(t.id + 0x1b8);
    r.count = U(vt + 0x24) == 0x004bc4a0 ? I(a + 0x14) : -1;
    r.sel = U(vt + 0x28) == 0x004bc4b0 && !B(a + 0x1d) ? I(a + 0x18) : -1;
    r.rowH = Ok(code, 8) && B(code) == 0xb8 && (B(code + 5) == 0xc3 || B(code + 5) == 0xc2) ? I(code + 1) : 0;
    if (r.rowH < 1 || r.rowH > 63) r.rowH = 0;
    r.first = U(U(s) + 0x28) == 0x004bc4b0 && !B(s + 0x1d) && I(s + 0x18) > 0 ? I(s + 0x18) : 0;
    r.hovered = B(t.id + 0x1a4) != 0; r.hover = I(t.id + 0x1a8);
    r.scroll = B(t.id + 0x1dc) && U(bar) == 0x005b6a64;
    if (r.scroll) for (int k = 0; k < 4; ++k) { r.up[k] = (float)I(bar + 0x12c + 4u * (uint32_t)k); r.dn[k] = (float)I(bar + 0x11c + 4u * (uint32_t)k); }
    if (r.scroll && (!Inside(r.up[0], r.up[1], r.up[2], r.up[3]) || !Inside(r.dn[0], r.dn[1], r.dn[2], r.dn[3]))) r.scroll = false;
    return true;
}

// ---- what is under way
struct Step { uint32_t m; uint32_t buttons; int x, y; DWORD wait; int key; };       // m 0: only a pause; key: a key for the game
std::deque<Step> g_steps; DWORD g_next = 0;
uint32_t g_focus = 0, g_window = 0, g_opening = 0;
uint32_t g_return = 0;                                      // the drop-down a row was just picked from: the cursor goes back to it
struct Auto { uint32_t id; int dir, stage; } g_auto;      // left / right on a closed drop-down: open, one row on, pick
float g_cx = -1, g_cy = -1;                 // the cursor as put last, menu pixels
int g_px = -1, g_py = -1;                   // the same in the game's
bool g_typing = false, g_eaten[256];
struct Seek { bool on; uint32_t id, window; int dir, target, tries, more; bool looked; } g_seek;

void ToGame(bool race, float x, float y, int& gx, int& gy) {
    unsigned w = 640, h = 480; metal_game_size(&w, &h);
    if (!race) { gx = (int)(x * w / 640.0f + 0.5f); gy = (int)(y * h / 480.0f + 0.5f); return; }
    // the race's menus sit in a box of the screen: the screen point that its own mapping takes there
    float bx = 1e9f, by = 1e9f; gx = (int)w / 2; gy = (int)h / 2;
    for (int i = 0; i < (int)w; ++i) { int a = i, b = (int)h / 2; pu_race_menu_point(&a, &b); const float d = fabsf((float)a - x); if (d < bx) { bx = d; gx = i; } }
    for (int i = 0; i < (int)h; ++i) { int a = gx, b = i; pu_race_menu_point(&a, &b); const float d = fabsf((float)b - y); if (d < by) { by = d; gy = i; } }
}
void Move(const Page& p, float x, float y, DWORD wait) { g_cx = x; g_cy = y; ToGame(p.race, x, y, g_px, g_py); g_steps.push_back({WM_MOUSEMOVE, 0, g_px, g_py, wait, 0}); }
void Press(DWORD wait) { g_steps.push_back({WM_LBUTTONDOWN, MK_LBUTTON, g_px, g_py, 110, 0}); g_steps.push_back({WM_LBUTTONUP, 0, g_px, g_py, wait, 0}); }
void PointOf(const Page& p, const Item& t, float& x, float& y) {
    x = t.x + t.w * 0.5f; y = t.y + t.h * 0.5f;
    if (t.valueX >= 0) x = (t.valueX + t.x + t.w) * 0.5f;
    if (t.kind == SLIDER) x = t.thumb >= 0 ? t.thumb + 3 : t.x + (t.val + 0.5f) * t.w / t.cnt;
    if (t.kind != TAB) return;
    float best = 1e9f; const float mid = x;             // tabs overlap: a point that no earlier one covers
    for (int n = 1; n < 20; ++n) {
        const float q = t.x + t.w * n / 20; bool covered = false;
        for (const Item& o : p.items) { if (o.id == t.id) break; if (o.kind == TAB && q >= o.x && q < o.x + o.w && y >= o.y && y < o.y + o.h) covered = true; }
        if (!covered && fabsf(q - mid) < best) { best = fabsf(q - mid); x = q; }
    }
}
void Focus(const Page& p, const Item& t) { float x, y; PointOf(p, t, x, y); g_focus = t.id; g_window = p.window; Move(p, x, y, 0); }
void Click(const Page& p, const Item& t) { float x, y; PointOf(p, t, x, y); Move(p, x, y, 70); Press(60); }
const Item* Next(const Page& p, const float* s, uint32_t self, int vk) {
    const bool hor = vk == VK_LEFT || vk == VK_RIGHT; const float sign = vk == VK_LEFT || vk == VK_UP ? -1.0f : 1.0f;
    const Item* best = nullptr; float bs = 1e9f;
    for (const Item& t : p.items) {
        if (t.id == self) continue;
        const float dx = t.x + t.w / 2 - s[0] - s[2] / 2, dy = t.y + t.h / 2 - s[1] - s[3] / 2, fwd = sign * (hor ? dx : dy), side = fabsf(hor ? dy : dx);
        if (fwd <= 0.5f) continue;
        const float a0 = hor ? s[1] : s[0], a1 = a0 + (hor ? s[3] : s[2]), b0 = hor ? t.y : t.x, b1 = b0 + (hor ? t.h : t.w);
        const float gap = fmaxf(0, fmaxf(a0, b0) - fminf(a1, b1)), score = fwd + side * 0.5f + gap * 2;
        if (score < bs) { bs = score; best = &t; }
    }
    return best;
}
void Slide(const Page& p, const Item& t, int dir) {
    const int big = t.cnt > 20 ? (t.cnt - 1) / 20 : 1; int want = t.val + dir * big;           // long ones by a twentieth
    want = want < 0 ? 0 : want >= t.cnt ? t.cnt - 1 : want; if (want == t.val) return;
    const float y = t.y + t.h / 2;
    if (t.thumb < 0) { Move(p, t.x + (want + 0.5f) * t.w / t.cnt, y, 50); Press(40); return; }
    const float off = t.thumb - t.x, tw = t.val > 0 ? fmaxf(4, t.w - off * (t.cnt - 1) / t.val) : t.w * 0.155f, cell = fmaxf(1, (t.w - tw) / (t.cnt - 1));
    const float x0 = t.thumb + fminf(4, tw / 2);
    Move(p, x0, y, 50); g_steps.push_back({WM_LBUTTONDOWN, MK_LBUTTON, g_px, g_py, 50, 0});
    Move(p, x0 + (want - t.val + dir * 0.5f) * cell, y, 50); g_steps.back().buttons = MK_LBUTTON;
    g_steps.push_back({WM_LBUTTONUP, 0, g_px, g_py, 40, 0});
}

// from row to row: the game says which row is under the cursor
void SeekRow(const Page& p, const Item& t, int dir) {
    if (g_seek.on) { g_seek.more = dir ? (g_seek.more + dir > 6 ? 6 : g_seek.more + dir < -6 ? -6 : g_seek.more + dir) : 0; return; }
    g_seek = {true, t.id, p.window, dir, 0, 0, 0, false};
}
bool OnRow(const Item& t, const Rows& r) { return r.hovered && g_cx >= t.x && g_cx <= t.x + t.w && g_cy >= r.top && g_cy < r.top + r.h; }
float RowX(const Item& t) { return t.valueX >= 0 ? (t.valueX + t.x + t.w) / 2 : t.x + t.w * 0.4f; }
void SeekTick() {
    Page p; const Item* t; Rows r;
    if (!ReadPage(p) || p.window != g_seek.window || !(t = Find(p, g_seek.id)) || !ReadRows(*t, r)) { g_seek.on = false; return; }
    static const bool log = getenv("MENULOG") != nullptr;
    if (log) fprintf(stderr, "[menu] rows of %08x: top %.0f high %.0f, hovered %d row %d, first %d count %d each %d chosen %d; cursor %.1f,%.1f; step %d try %d\n", t->id, r.top, r.h, r.hovered, r.hover, r.first, r.count, r.rowH, r.sel, g_cx, g_cy, g_seek.dir, g_seek.tries);
    const float h = r.rowH ? (float)r.rowH : 14.0f, lo = r.top + 1, hi = r.top + r.h - 1;
    auto end = [&] { g_seek.on = false; if (g_seek.more) { const int d = g_seek.more > 0 ? 1 : -1, m = g_seek.more - d; SeekRow(p, *t, d); g_seek.more = m; } };
    auto clamp = [&](float y) { return y < lo ? lo : y > hi ? hi : y; };
    if (!g_seek.looked) {
        g_seek.looked = true;
        if (!g_seek.dir || !OnRow(*t, r)) {                 // onto the chosen row if it shows, else the first
            const int shown = r.rowH ? (int)(r.h / r.rowH) : 1, at = r.sel >= r.first && r.sel < r.first + shown ? r.sel - r.first : 0;
            Move(p, RowX(*t), clamp(r.top + at * h + h / 2), 50); g_seek.dir = 0; return;
        }
        g_seek.target = r.hover + g_seek.dir;
        if (g_seek.target < 0 || (r.count >= 0 && g_seek.target >= r.count)) {      // past a list's end: to the next control
            const int vk = g_seek.dir > 0 ? VK_DOWN : VK_UP; g_seek.on = false;
            if (t->kind == LIST) { const float s[4] = {t->x, t->y, t->w, t->h}; if (const Item* n = Next(p, s, t->id, vk)) Focus(p, *n); }
            return;
        }
    } else {
        if (!g_seek.dir && !r.hovered && ++g_seek.tries < 12) {     // the list was still unfolding; the game takes no notice of a move to the same place
            Move(p, RowX(*t), clamp(g_cy + (g_seek.tries & 1 ? 1.0f : -1.0f)), 50); return;
        }
        if (!g_seek.dir || !r.hovered || r.hover == g_seek.target || ++g_seek.tries > 12) { end(); return; }
    }
    const bool moved = g_seek.tries > 0; const float step = fmaxf(2, roundf(h / 3));
    float y = moved ? g_cy + ((r.hover - g_seek.target) * g_seek.dir < 0 ? g_seek.dir * step : -g_seek.dir * step) : g_cy + g_seek.dir * h;
    if (y < lo || y > hi) {
        if (!r.scroll) { g_seek.on = false; return; }
        const float* a = g_seek.dir > 0 ? r.dn : r.up; const float back = clamp(g_cy);
        Move(p, a[0] + a[2] / 2, a[1] + a[3] / 2, 40); Press(40); y = back;
    }
    Move(p, RowX(*t), y, 45); if (!g_seek.tries) g_seek.tries = 1;
}
void Key(unsigned dik, int vk) { g_steps.push_back({0, 1, 0, 0, 120, (int)dik << 8 | vk}); g_steps.push_back({0, 0, 0, 0, 20, (int)dik << 8 | vk}); }

bool OnDown(int vk, bool repeat) {
    if (vk != VK_UP && vk != VK_DOWN && vk != VK_LEFT && vk != VK_RIGHT && vk != VK_RETURN && vk != VK_ESCAPE && vk != VK_TAB) return false;
    if (GetKeyState(VK_MENU) & 0x8000) return false;
    Page p; if (!ReadPage(p)) { g_focus = 0; g_typing = false; return false; }
    for (const Item& t : p.items) if (t.waiting) return false;                      // waits for its new key
    if (g_window != p.window) { g_focus = 0; g_typing = false; g_window = p.window; }
    const bool busy = !g_steps.empty(), arrow = vk == VK_UP || vk == VK_DOWN || vk == VK_LEFT || vk == VK_RIGHT;
    if (g_typing) { if (vk != VK_TAB && vk != VK_ESCAPE && vk != VK_UP && vk != VK_DOWN) return false; g_typing = false; if (vk == VK_ESCAPE) return true; }
    for (const Item& t : p.items) if (t.open) {                                     // an open drop-down has the keys
        Rows r; if (t.custom || !ReadRows(t, r)) return false;
        if (vk == VK_UP || vk == VK_DOWN) { if (!repeat || !g_seek.on) SeekRow(p, t, vk == VK_DOWN ? 1 : -1); }
        else if (vk == VK_ESCAPE && !repeat) { g_seek.on = false; if (!busy) Click(p, t); }
        else if (vk == VK_RETURN && !repeat && !busy && !g_seek.on) { if (OnRow(t, r)) { Press(60); g_return = g_focus = t.id; } else Click(p, t); }
        return true;
    }
    const Item* f = Find(p, g_focus);
    if (vk == VK_ESCAPE) {
        const Item* back = nullptr;
        for (const Item& t : p.items) if (t.cmd == "GOBACK" || t.cmd == "GOBACKMINUSONE" || t.cmd == "CANCELCREATEPLAYER") { back = &t; break; }
        if (!back) for (const Item& t : p.items) if (t.cmd == "SETNAMETHENBACK") back = &t;
        if (!back && !p.race && p.items.size() == 1 && p.items[0].kind == BUTTON) back = &p.items[0];
        if (!back || p.race) return false;                                           // the race's menus know Esc themselves
        if (!repeat && !busy) Click(p, *back);
        return true;
    }
    if (vk == VK_RETURN) {
        if (!f) { if (!p.space) return false; if (!repeat && !busy) Key(0x39, VK_SPACE); return true; }
        if (repeat || busy || g_seek.on || f->kind == SLIDER) return true;
        if (f->kind == LIST) { Rows r; if (ReadRows(*f, r) && OnRow(*f, r)) Press(60); else SeekRow(p, *f, 0); return true; }
        Click(p, *f); g_typing = f->kind == INPUT_; g_opening = f->kind == COMBO || f->kind == COLOR ? f->id : 0;
        return true;
    }
    if (p.items.empty()) return false;
    if (busy && repeat) return true;
    if (vk == VK_TAB) {
        const int n = (int)p.items.size(), at = f ? (int)(f - &p.items[0]) : -1, step = GetKeyState(VK_SHIFT) & 0x8000 ? n - 1 : 1;
        Focus(p, p.items[(size_t)(at < 0 ? 0 : (at + step) % n)]); return true;
    }
    if (f && f->kind == LIST && (vk == VK_UP || vk == VK_DOWN)) { SeekRow(p, *f, vk == VK_DOWN ? 1 : -1); return true; }
    if (f && f->kind == SLIDER && (vk == VK_LEFT || vk == VK_RIGHT)) { if (!busy) Slide(p, *f, vk == VK_RIGHT ? 1 : -1); return true; }
    // only where nothing stands beside it: with columns side by side, left / right goes between them
    if (f && f->kind == COMBO && (vk == VK_LEFT || vk == VK_RIGHT)) {
        const float q[4] = {f->x, f->y, f->w, f->h};
        if (!Next(p, q, f->id, VK_LEFT) && !Next(p, q, f->id, VK_RIGHT)) { if (!busy && !g_auto.id && !g_seek.on) { g_auto = {f->id, vk == VK_RIGHT ? 1 : -1, 0}; Click(p, *f); } return true; }
    }
    g_seek.on = false;
    float s[4] = {f ? f->x : g_cx, f ? f->y : g_cy, f ? f->w : 1, f ? f->h : 1};
    if (!f) {                                                                         // the control under the mouse, else the first
        if (g_cx < 0) { Focus(p, p.items[0]); return true; }
        for (const Item& t : p.items) if (g_cx >= t.x && g_cx < t.x + t.w && g_cy >= t.y && g_cy < t.y + t.h) f = &t;
        if (f) { s[0] = f->x; s[1] = f->y; s[2] = f->w; s[3] = f->h; }
    }
    const Item* n = Next(p, s, f ? f->id : 0, vk);
    if (!n && !f) n = &p.items[0];
    if (n) { Focus(p, *n); if (n->kind == LIST) SeekRow(p, *n, 0); }
    static const bool log = getenv("MENULOG") != nullptr;
    if (log) { fprintf(stderr, "[menu] window %08x, %d controls, key %02x -> %08x\n", p.window, (int)p.items.size(), vk, n ? n->id : 0);
        for (const Item& t : p.items) fprintf(stderr, "[menu]   %08x kind %d  %.0f,%.0f %.0fx%.0f %s%s\n", t.id, t.kind, t.x, t.y, t.w, t.h, t.cmd.c_str(), n && t.id == n->id ? "  <" : ""); }
    return arrow;
}
}  // namespace

bool Menu_Key(int vk, bool down, bool repeat) {
    if (vk < 0 || vk > 255) return false;
    static int on = -1; if (on < 0) { const char* e = getenv("MENU_KEYS"); on = !(e && *e == '0'); }
    if (!on) return false;
    if (!down) { const bool e = g_eaten[vk]; g_eaten[vk] = false; return e; }
    if (repeat && !g_eaten[vk]) return false;                 // the game had it go down
    const bool e = OnDown(vk, repeat); if (e) g_eaten[vk] = true;
    return e || repeat;
}
void Menu_Tick() {
    const DWORD now = GetTickCount();
    if ((int)(now - g_next) < 0) return;
    if (!g_steps.empty()) {
        const Step s = g_steps.front(); g_steps.pop_front(); g_next = now + s.wait;
        if (s.m) Host_MenuMouse(s.m, s.buttons, s.x, s.y); else if (s.key) Host_MenuKey((unsigned)s.key >> 8, s.key & 255, s.buttons != 0);
        return;
    }
    if (g_seek.on) { SeekTick(); return; }
    if (g_auto.id) {
        Page p; Rows r; const Item* t = ReadPage(p) ? Find(p, g_auto.id) : nullptr;
        if (!t || !t->open || !ReadRows(*t, r) || g_auto.stage > 2) { g_auto.id = 0; return; }
        const int stage = g_auto.stage++;
        if (stage == 0) { SeekRow(p, *t, 0); return; }
        const int to = r.hover + g_auto.dir;
        if (stage == 1 && OnRow(*t, r) && to >= 0 && (r.count < 0 || to < r.count)) { SeekRow(p, *t, g_auto.dir); return; }
        if (stage == 2 && OnRow(*t, r)) { Press(60); g_return = t->id; } else Click(p, *t);
        g_auto.id = 0; return;
    }
    if (g_return) {
        Page p; const uint32_t id = g_return; g_return = 0;
        if (ReadPage(p) && p.window == g_window) if (const Item* t = Find(p, id)) if (!t->open) { Focus(p, *t); return; }
    }
    if (g_opening) {                                            // a drop-down just opened: onto its chosen row
        Page p; const uint32_t id = g_opening; g_opening = 0;
        if (ReadPage(p)) if (const Item* t = Find(p, id)) if (t->open && !t->custom) SeekRow(p, *t, 0);
    }
}
void Menu_MouseMoved(int x, int y) {
    if (abs(x - g_px) <= 2 && abs(y - g_py) <= 2) return;      // our own move, come back from Windows
    unsigned w = 640, h = 480; metal_game_size(&w, &h);
    int a = x, b = y; const bool race = pu_pad_mode() != 0;
    if (race) pu_race_menu_point(&a, &b);
    g_cx = race ? (float)a : x * 640.0f / w; g_cy = race ? (float)b : y * 480.0f / h; g_px = x; g_py = y;
    g_focus = 0; g_seek.on = false;
}
