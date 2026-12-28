/* Native Windows: Xbox controllers (XInput) for the pad hooks of pu_ext.c, which the browser build feeds from the
 * Gamepad API.  Driving: left stick / d-pad steer, RT gas, LT brake, A hand brake, RB/LB gear up/down, Y reset car,
 * X and B as in the browser build, Start = Esc.  Menus: the stick moves the mouse, A clicks, B and Start = Esc,
 * d-pad = arrow keys.  Only while the game's window is in front.  NFS5_NOPAD=1 turns it off. */
#include <windows.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; } XPad;
typedef struct { DWORD packet; XPad pad; } XState;
typedef struct { WORD low, high; } XVib;
typedef DWORD (WINAPI *GetStateFn)(DWORD, XState *);
typedef DWORD (WINAPI *SetStateFn)(DWORD, XVib *);
enum { X_UP = 1, X_DOWN = 2, X_LEFT = 4, X_RIGHT = 8, X_START = 0x10, X_LB = 0x100, X_RB = 0x200,
       X_A = 0x1000, X_B = 0x2000, X_X = 0x4000, X_Y = 0x8000 };

int pu_pad_mode(void);                       /* 0 frontend, 1 race menu, 2 driving */
static GetStateFn p_get; static SetStateFn p_set;
static volatile int g_on; static volatile uint32_t g_buttons;
static volatile float g_lx, g_rt, g_lt;
static volatile LONG g_rumble; static volatile DWORD g_rumble_end;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;

static float stick(SHORT v, float dead){
    const float f = v / 32767.0f, a = fabsf(f);
    if (a <= dead) return 0;
    const float r = (a - dead) / (1.0f - dead);
    return f < 0 ? -(r > 1 ? 1 : r) : (r > 1 ? 1 : r);
}
static float trigger(BYTE v){ return v <= 12 ? 0 : (v - 12) / 243.0f; }
static HWND game_window(void){
    HWND h = FindWindowA("nfs5web", 0); DWORD pid = 0;
    if (h) GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId() ? h : 0;
}
static void key(HWND h, int vk, int sc, int ext, int down){
    const LPARAM l = 1 | (LPARAM)sc << 16 | (ext ? 1 << 24 : 0) | (down ? 0 : (LPARAM)0xC0000000u);
    PostMessageA(h, down ? WM_KEYDOWN : WM_KEYUP, (WPARAM)vk, l);
}
static void *pad_thread(void *arg){
    (void)arg;
    int idx = -1, was_mode = 0; DWORD look = 0; WORD prev = 0; HWND h = 0; float ax = 0, ay = 0; LONG sent = 0; DWORD esc_up = 0;
    for (;; Sleep(8)){
        const DWORD now = GetTickCount();
        XState s;
        if (idx < 0){
            if ((int)(now - look) < 0) continue;
            look = now + 2000;                                      /* asking for absent pads is slow: every 2 s */
            for (int i = 0; i < 4 && idx < 0; i++) if (p_get(i, &s) == ERROR_SUCCESS) idx = i;
            if (idx < 0) continue;
            fprintf(stderr, "[pad] controller %d connected\n", idx + 1);
        }
        if (p_get(idx, &s) != ERROR_SUCCESS){ fprintf(stderr, "[pad] controller %d gone\n", idx + 1); idx = -1; g_on = 0; sent = 0; continue; }
        if (!h || !IsWindow(h)) h = game_window();
        const int front = h && GetForegroundWindow() == h;
        if (!front) memset(&s.pad, 0, sizeof s.pad);
        const WORD b = s.pad.buttons, rise = b & ~prev, fall = prev & ~b;
        const int mode = pu_pad_mode();
        float lx = stick(s.pad.lx, 0.20f);
        g_lx = b & X_LEFT ? -1.0f : b & X_RIGHT ? 1.0f : lx;
        g_rt = trigger(s.pad.rt); g_lt = trigger(s.pad.lt);
        g_buttons = (b & X_A ? 1u : 0) | (b & X_B ? 2u : 0) | (b & X_X ? 4u : 0) | (b & X_Y ? 8u : 0) | (b & X_LB ? 16u : 0) | (b & X_RB ? 32u : 0);
        g_on = 1;
        const LONG want = (int)(g_rumble_end - now) > 0 && front ? g_rumble : 0;
        if (want != sent && p_set){ XVib v = { (WORD)(want & 0xFFFF), (WORD)((ULONG)want >> 16) }; p_set(idx, &v); sent = want; }
        if (h){
            if (esc_up && (int)(now - esc_up) >= 0){ key(h, VK_ESCAPE, 0x01, 0, 0); esc_up = 0; }
            if (front && !esc_up && ((rise & X_START) || (mode != 2 && was_mode == mode && (rise & X_B)))){ key(h, VK_ESCAPE, 0x01, 0, 1); esc_up = now + 80; }
            static const struct { WORD b; int vk, sc; } arrow[4] = { { X_UP, VK_UP, 0x48 }, { X_DOWN, VK_DOWN, 0x50 }, { X_LEFT, VK_LEFT, 0x4B }, { X_RIGHT, VK_RIGHT, 0x4D } };
            for (int i = 0; i < 4; i++){
                if (mode != 2 && (rise & arrow[i].b)) key(h, arrow[i].vk, arrow[i].sc, 1, 1);
                if (fall & arrow[i].b) key(h, arrow[i].vk, arrow[i].sc, 1, 0);
            }
            POINT p; RECT r;
            if (front && mode != 2 && GetCursorPos(&p) && GetClientRect(h, &r)){
                const float ly = stick(s.pad.ly, 0.20f), v = r.bottom * 0.0085f;     /* a screen height in about a second */
                ax += lx * fabsf(lx) * v; ay -= ly * fabsf(ly) * v;
                const int dx = (int)ax, dy = (int)ay; ax -= dx; ay -= dy;
                if (dx || dy){
                    POINT a = { 0, 0 }; ClientToScreen(h, &a);
                    p.x += dx; p.y += dy;
                    if (p.x < a.x) p.x = a.x;
                    if (p.x >= a.x + r.right) p.x = a.x + r.right - 1;
                    if (p.y < a.y) p.y = a.y;
                    if (p.y >= a.y + r.bottom) p.y = a.y + r.bottom - 1;
                    SetCursorPos(p.x, p.y);
                }
                if (rise & X_A){ ScreenToClient(h, &p); PostMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(p.x, p.y)); }
            }
            if ((fall & X_A) && GetCursorPos(&p)){ ScreenToClient(h, &p); PostMessageA(h, WM_LBUTTONUP, 0, MAKELPARAM(p.x, p.y)); }
        }
        prev = b; was_mode = mode;
    }
    return 0;
}
static void pad_start(void){
    if (getenv("NFS5_NOPAD")) return;
    HMODULE m = LoadLibraryExA("xinput1_4.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return;
    p_get = (GetStateFn)(void *)GetProcAddress(m, "XInputGetState");
    p_set = (SetStateFn)(void *)GetProcAddress(m, "XInputSetState");
    pthread_t t;
    if (p_get && pthread_create(&t, 0, pad_thread, 0) == 0) pthread_detach(t);
}
void pad_init(void){ pthread_once(&g_once, pad_start); }      /* renderer/thrash_dx11.cpp, when the window exists */
int host_pad_read(uint32_t *buttons, float *lx, float *rt, float *lt){
    if (!g_on) return 0;
    *buttons = g_buttons; *lx = g_lx; *rt = g_rt; *lt = g_lt;
    return 1;
}
void host_pad_rumble(float low, float high, int ms){
    const int l = (int)(low * 65535.0f), h = (int)(high * 65535.0f);
    g_rumble = (LONG)((uint32_t)(l > 65535 ? 65535 : l < 0 ? 0 : l) | (uint32_t)(h > 65535 ? 65535 : h < 0 ? 0 : h) << 16);
    g_rumble_end = GetTickCount() + (DWORD)ms;
}

/* What only the browser build has */
void win32_gil_report(void){ }                                 /* GILREP=1's text (win32_ext.c, wasm only) */
void r_fx_streaks(const float *seg, const uint32_t *col, int n, const float *cam, float width){ }   /* fireworks (r_web.c) */
