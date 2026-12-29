// HZ4, native Windows build: the animated textures of a converted NFS4 track (GameData/Track/<track>.tan). The same file
// format and behaviour as runtime/web/r_web.c (tan_*): see tex_anim.h.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "tex_anim.h"
#include "dx11_texture.h"

extern "C" int fileio_resolve_game(const char* win, char* out, size_t outsz);
extern "C" const char* pu_track_name(void);   // runtime/pu_ext.c: the track being loaded

static const int kFrames = 8, kSlots = 4096;
struct TanEntry { char tag[4]; int kind, frames, delay; float scroll; int w, h; std::vector<uint8_t> px; };
static std::vector<TanEntry> g_tan;
static bool  g_enabled = true, g_loaded = false;
static char  g_track[64], g_name[12];
static short g_of[kSlots];               // entry + 1
static short g_frame[kSlots][kFrames];   // frame slot + 1

extern "C" void r_tex_name(const char* name) { snprintf(g_name, sizeof g_name, "%s", name); }
const char* TexAnim_Name() { return g_name; }
void TexAnim_Configure(bool enabled) { g_enabled = enabled; }

static uint32_t Ticks() {   // the NFS4 clock, 1/64 s
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 64 + t.tv_nsec / 15625000);
}

static void Load() {
    const char* track = pu_track_name();
    if (g_loaded && !strncmp(track, g_track, sizeof g_track - 1)) return;
    g_tan.clear();
    snprintf(g_track, sizeof g_track, "%s", track);
    g_loaded = true;
    char win[128], path[1024];
    snprintf(win, sizeof win, "GameData\\Track\\%s.tan", g_track);
    FILE* f = fileio_resolve_game(win, path, sizeof path) ? fopen(path, "rb") : nullptr;
    if (!f) return;
    char magic[4]; uint32_t count = 0;
    if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "TAN1", 4) && fread(&count, 4, 1, f) == 1 && count < 1024) {
        for (uint32_t i = 0; i < count; i++) {
            TanEntry e; uint8_t kind, frames; uint16_t delay, w, h;
            if (fread(e.tag, 1, 4, f) != 4 || fread(&kind, 1, 1, f) != 1 || fread(&frames, 1, 1, f) != 1 ||
                fread(&delay, 2, 1, f) != 1 || fread(&e.scroll, 4, 1, f) != 1 || fread(&w, 2, 1, f) != 1 ||
                fread(&h, 2, 1, f) != 1 || frames < 1 || frames > kFrames || !w || !h || w > 1024 || h > 1024) break;
            e.kind = kind; e.frames = frames; e.delay = delay ? delay : 1; e.w = w; e.h = h;
            e.px.resize((size_t)(frames - 1) * w * h * 4);
            if (!e.px.empty() && fread(e.px.data(), 1, e.px.size(), f) != e.px.size()) break;
            g_tan.push_back(std::move(e));
        }
    }
    fclose(f);
    fprintf(stderr, "[hs] %s: %d animated textures\n", win, (int)g_tan.size());
}

void TexAnim_OnReset() {   // every slot is gone, the frames with them
    memset(g_of, 0, sizeof g_of); memset(g_frame, 0, sizeof g_frame); g_loaded = false;
}

void TexAnim_OnFree(int slot) {
    if (slot < 0 || slot >= kSlots || !g_of[slot]) return;
    g_of[slot] = 0;
    for (int k = 0; k < kFrames; k++) {
        const int t = g_frame[slot][k];
        g_frame[slot][k] = 0;
        if (t) Tex_Free((void*)(intptr_t)t);
    }
}

void TexAnim_OnUpload(int slot, const char*, int w, int h) {
    if (!g_enabled || slot < 0 || slot >= kSlots) return;
    TexAnim_OnFree(slot);
    if (!g_name[0] || g_name[0] == '?') return;
    Load();
    for (size_t i = 0; i < g_tan.size(); i++) {
        const TanEntry& e = g_tan[i];
        if (memcmp(e.tag, g_name, 4)) continue;
        if (w > e.w || h > e.h || e.w % w || e.h % h) return;
        g_of[slot] = (short)(i + 1);
        const int fx = e.w / w, fy = e.h / h, d = fx * fy;
        std::vector<uint8_t> px((size_t)w * h * 4);
        for (int k = 1; k < e.frames; k++) {   // box filter down to the uploaded size, BGRA
            const uint8_t* src = e.px.data() + (size_t)(k - 1) * e.w * e.h * 4;
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int c = 0; c < 4; c++) {
                int acc = 0;
                for (int j = 0; j < fy; j++) for (int m = 0; m < fx; m++)
                    acc += src[((size_t)(y * fy + j) * e.w + x * fx + m) * 4 + c];
                px[((size_t)y * w + x) * 4 + c] = (uint8_t)(acc / d);
            }
            void* t = Tex_CreateInternal(w, h, px.data());
            if (!t) return;
            g_frame[slot][k] = (short)(intptr_t)t;
        }
        return;
    }
}

void* TexAnim_Substitute(void* handle) {
    const int slot = (int)(intptr_t)handle - 1;
    if (slot < 0 || slot >= kSlots || !g_of[slot]) return handle;
    const TanEntry& e = g_tan[g_of[slot] - 1];
    if (e.kind != 1 || e.frames < 2) return handle;
    const int k = (int)((Ticks() / (uint32_t)e.delay) % (uint32_t)e.frames);
    return k && g_frame[slot][k] ? (void*)(intptr_t)g_frame[slot][k] : handle;
}

float TexAnim_VOffset(int slot) {
    if (slot < 0 || slot >= kSlots || !g_of[slot]) return 0.0f;
    const TanEntry& e = g_tan[g_of[slot] - 1];
    return e.kind == 2 ? (float)(Ticks() & 0x3FF) * e.scroll : 0.0f;   // whole repeats at the wrap
}
