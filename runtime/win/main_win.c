/* nfs5-web: native Windows x64 entry point (WEB1).  After nfsu2-web's
 * tests/boot.c (macOS) and runtime/web/main_web.c (browser):
 * memory, the PE image, TEB/PEB, file roots, dispatch, win32; then the
 * guest's entry point on its own thread.
 *
 *   nfs5_native.exe <out/PORSCHE.EXE> [game folder]
 *
 * The EXE is the patched copy gen.sh made; the game folder (default: the
 * EXE's folder) is where the game's files are read from (fileio_set_root).
 * Environment as in nfsu2-web: VERBOSE / TRACE_MAX (import call trace),
 * BT (backtraces), ALARM=<s> (time limit, default 30 s; 0 = none). */
#include "cpu.h"
#include "decls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <pthread.h>
#include <windows.h>
#include <fcntl.h>

extern jmp_buf g_exit_jmp; extern int g_exit_code, g_exit_armed; extern int g_bt_on;
void dispatch_init(void); void dispatch_report(void);
void win32_init(void); void win32_report(void);
void fileio_set_root(const char*);
void fileio_set_write_root(const char*);
void lifecycle_guest_exited(int code); int lifecycle_drain_writes(double max_s);
int win32_freeze_guest(int max_ms);
void guest_lock(CPU*); void guest_unlock(void);
void win32_set_trace_max(uint32_t);
extern uint64_t g_hook_hits, g_gs_fail;
extern uint64_t g_stat_indirect_ok, g_stat_indirect_miss, g_stat_unsupported, g_win32_calls;
extern void (*g_report_fn)(void);

/* PU's entry point: OptionalHeader.AddressOfEntryPoint 0x1A2D1A (the CRT's WinMainCRTStartup) */
#define PU_ENTRY   0x005A2D1Au
#define TEB_BASE   0x00C00000u
#define PEB_BASE   0x00C10000u
#define STACK_LO   0x7F000000u
#define STACK_HI   0x7FF00000u

static CPU cpu; static CPU *const c = &cpu;

static void all_reports(void){
    static int done; if (done) return; done = 1;
    win32_report();
    { void thrash_report(void), com_report(void); thrash_report(); com_report(); }
    dispatch_report();
    fflush(stderr);
}

static DWORD WINAPI alarm_thread(LPVOID p){
    Sleep((DWORD)(uintptr_t)p * 1000u);
    fprintf(stderr, "\n*** TIME LIMIT REACHED - the guest is still running\n");
    fprintf(stderr, "    import calls: %llu  indirect: %llu  traps: %llu\n",
            (unsigned long long)g_win32_calls, (unsigned long long)g_stat_indirect_ok,
            (unsigned long long)g_stat_unsupported);
    { extern void guest_backtrace(CPU*, int);
      extern CPU *g_all_cpus[]; extern uint32_t g_all_tids[]; extern int g_all_n;
      fprintf(stderr, "    --- call chains of all guest threads (%d) ---\n", g_all_n);
      for (int i = 0; i < g_all_n; i++){
          if (!g_all_cpus[i]) continue;
          fprintf(stderr, "    [thread %d  tid=%u  esp=0x%08x]\n", i, g_all_tids[i], g_all_cpus[i]->esp);
          guest_backtrace(g_all_cpus[i], 26);
      } }
    all_reports();
    { extern int __llvm_profile_write_file(void) __attribute__((weak)); if (__llvm_profile_write_file) __llvm_profile_write_file(); }   /* a -fprofile-generate build */
    _exit(2);
    return 0;
}

static void *guest_main_thread(void *unused){
    (void)unused;
    mem_altstack_install();
    if (setjmp(g_exit_jmp) == 0){
        g_exit_armed = 1;
        guest_lock(&cpu);
        PUSH32(0xDEADC0DEu);
        sub_005a2d1a(&cpu);
        guest_unlock();
        fprintf(stderr, "\n*** guest entry point returned (eip=0x%08x, eax=0x%08x)\n", cpu.eip, cpu.eax);
    } else {
        fprintf(stderr, "\n*** guest exited with code %d\n", g_exit_code);
        guest_unlock();
    }
    lifecycle_guest_exited(g_exit_code);
    return 0;
}

/* TICKLOG=1: the game's own clocks every 2 s (they are written by the timer callback) */
static DWORD WINAPI ticklog_thread(LPVOID u){ (void)u; for (;;){ Sleep(2000);
    fprintf(stderr, "[ticklog] tick %u  ms %u%c", *(uint32_t*)(g_mem + 0x6b7c7cu), *(uint32_t*)(g_mem + 0x6b7c40u), 10); } }

/* Started without arguments (a double-click): everything is beside the program.  engine\\PORSCHE.EXE is the patched
 * program image, game\\ the user's own game folder (only read), save\\ what the game writes, settings.ini the display,
 * log\\ the last run's log. */
static char g_app_exe[MAX_PATH + 32], g_app_root[MAX_PATH + 32];
static int app_layout(void){
    char dir[MAX_PATH], p[MAX_PATH + 32];
    if (!GetModuleFileNameA(0, dir, sizeof dir)) return 0;
    char *s = strrchr(dir, '\\'); if (!s) return 0; *s = 0;
    snprintf(g_app_exe, sizeof g_app_exe, "%s\\engine\\PORSCHE.EXE", dir);
    snprintf(g_app_root, sizeof g_app_root, "%s\\game\\", dir);
    for (char *q = g_app_root; *q; q++) if (*q == '\\') *q = '/';
    if (GetFileAttributesA(g_app_exe) == INVALID_FILE_ATTRIBUTES || GetFileAttributesA(g_app_root) == INVALID_FILE_ATTRIBUTES){
        MessageBoxA(0, "The folders \"engine\" and \"game\" must be beside this program.", "Porsche Unleashed", MB_ICONERROR);
        exit(1); }
    snprintf(p, sizeof p, "%s\\save", dir); CreateDirectoryA(p, 0); if (!getenv("NFS5_SAVEDIR")) _putenv_s("NFS5_SAVEDIR", p);
    snprintf(p, sizeof p, "%s\\log", dir); CreateDirectoryA(p, 0); if (!getenv("DX11Z_OUT")) _putenv_s("DX11Z_OUT", p);
    snprintf(p, sizeof p, "%s\\log\\log.txt", dir); freopen(p, "w", stderr);
    snprintf(p, sizeof p, "%s\\settings.ini", dir);
    if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES){
        FILE *f = fopen(p, "w");
        if (f){ fputs("; Porsche Unleashed, native Windows build\n"
                      "[display]\n"
                      "; borderless = full screen, windowed = a window of width x height\n"
                      "mode=borderless\n"
                      "; 0 = the desktop's size\nwidth=0\nheight=0\n"
                      "; 1 = wait for the screen (smooth), 0 = as fast as possible\nvsync=1\n"
                      "; edge smoothing: 1, 2, 4 or 8\nmsaa=4\n"
                      "; 0 = races in 4:3\nwidescreen=1\n"
                      "; screens wider than this shape: the race's gauges and maps nearer the middle (1.78 = 16:9, 2.0 = a bit wider, 0 = at the edges)\nhud_aspect=1.78\n"
                      "; the glow of the sun and the lamps: 0 = off (as in 2000), 1 = normal, 2 = strong\nbloom=1\n"
                      "; the surroundings reflected in the cars' paint and windows: 0 = off (as in 2000), 1 = on\nreflections=1\n"
                      "; the headlights light the road, the walls and the cars: 0 = the game's own (as in 2000), 1 = on\nheadlights=1\n"
                      "; the outlines of trees, fences and skylines: 0 = blocky (as in 2000), 1 = smooth\nsmooth_edges=1\n"
                      "; the cars' shadows: 0 = a dark patch (as in 2000), 1 = their real shape\ncar_shadows=1\n"
                      "; wet roads that mirror the surroundings while it rains: 0 = off (as in 2000), 1 = on\nwet_roads=1\n"
                      "; sense of speed, rims that spin and the ground rushing by: 0 = off (as in 2000), 1 = normal, 2 = strong\nspeed_blur=1\n"
                      "[game]\n"
                      "; 1 = play the two intro films at the start (Esc skips one)\nintro=0\n"
                      "; 0 = the plain game: no High Stakes tracks, no Hot Pursuit\nextras=1\n", f); fclose(f); } }
    if (!getenv("DX11Z_INI")) _putenv_s("DX11Z_INI", p);
    /* extras\\: files read in place of the game folder's (converted High Stakes tracks, the Hot Pursuit menu); without it the stock game */
    const int intro = GetPrivateProfileIntA("game", "intro", 0, p), extras = GetPrivateProfileIntA("game", "extras", 1, p);
    if (!extras) _putenv_s("PURSUIT", "0");
    if (!getenv("HUD_ASPECT")){ char a[16]; GetPrivateProfileStringA("display", "hud_aspect", "1.78", a, sizeof a, p); _putenv_s("HUD_ASPECT", a); }
    snprintf(p, sizeof p, "%s/extras", dir);
    for (char *q = p; *q; q++) if (*q == '\\') *q = '/';
    if (extras && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES && !getenv("NFS5_ADDON")) _putenv_s("NFS5_ADDON", p);
    if (!getenv("ALARM")) _putenv_s("ALARM", "0");              /* no time limit */
    /* the intro films (EArts-av, inPC-av) only when asked for: a quick start */
    if (!intro && !getenv("NFS5_ARGS")) _putenv_s("NFS5_ARGS", "nointromovies=1");
    return 1;
}

int main(int argc, char **argv){
    const int app = argc == 1 && app_layout();
    const char *exe = argc > 1 ? argv[1] : app ? g_app_exe : "PORSCHE.EXE";
    const char *root = argc > 2 ? argv[2] : app ? g_app_root : exe;
    setvbuf(stderr, 0, _IONBF, 0);
    _set_fmode(_O_BINARY);                  /* the runtime's open()/fopen() are POSIX: no CRLF or ^Z translation */
    /* 1 ms timer resolution, as the game had on Windows 9x/XP (its loader
     * and frontend Sleep(1) between steps), and no timer power throttling:
     * Windows 11 ignores the resolution request of a process without a
     * visible window otherwise (headless runs).  The runtime's own nanosleep
     * does not depend on it (runtime/win/sleep_win.c). */
    { PROCESS_POWER_THROTTLING_STATE pt = {0};
      pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
      pt.ControlMask = PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION | PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
      pt.StateMask = 0;
      typedef BOOL (WINAPI *SPI)(HANDLE, int, LPVOID, DWORD);
      SPI spi = (SPI)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation");
      if (spi) spi(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt); }
    { extern unsigned __stdcall timeBeginPeriod(unsigned); timeBeginPeriod(1); }
    /* DPI: one coordinate space for the renderer's window.  Unaware, with
     * display scaling, mouse messages arrived in scaled units while
     * GetClientRect gave pixels (a message at 1000,800 came in as 500,400):
     * the game's cursor moved at half speed and never reached the bottom. */
    { typedef BOOL (WINAPI *SDAC)(HANDLE);
      SDAC f = (SDAC)(void *)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext");
      if (!f){ HMODULE u = LoadLibraryA("user32.dll"); f = u ? (SDAC)(void *)GetProcAddress(u, "SetProcessDpiAwarenessContext") : 0; }
      if (f) f((HANDLE)(intptr_t)-4);       /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */ }

    mem_init(); mem_fault_handler_install();
    if (getenv("TICKLOG")) CloseHandle(CreateThread(0, 0, ticklog_thread, 0, 0, 0));
    if (mem_load_pe(exe)) return 1;
    mem_commit(TEB_BASE, 0x20000);
    mem_commit(STACK_LO, STACK_HI - STACK_LO);
    fileio_set_root(root);
    { extern int fileio_set_addon(const char *); const char *ad = getenv("NFS5_ADDON"); if (ad && *ad) fileio_set_addon(ad); }
    { const char *sd = getenv("NFS5_SAVEDIR"); if (sd && *sd) fileio_set_write_root(sd); }
    dispatch_init(); win32_init();
    if (getenv("BT")) g_bt_on = 1;
    g_report_fn = all_reports;
    if (getenv("TRACE_MAX")) win32_set_trace_max((uint32_t)atoi(getenv("TRACE_MAX")));
    else if (getenv("VERBOSE")) win32_set_trace_max(400u);

    /* TEB (fs:) */
    MR32(TEB_BASE+0x00) = 0xFFFFFFFFu;      /* end of the SEH chain */
    MR32(TEB_BASE+0x04) = STACK_HI;         /* StackBase  */
    MR32(TEB_BASE+0x08) = STACK_LO;         /* StackLimit */
    MR32(TEB_BASE+0x18) = TEB_BASE;         /* Self       */
    MR32(TEB_BASE+0x20) = 100;              /* ProcessId  */
    MR32(TEB_BASE+0x24) = 1;                /* ThreadId   */
    MR32(TEB_BASE+0x2C) = TEB_BASE+0x1000;  /* TLS array  */
    MR32(TEB_BASE+0x30) = PEB_BASE;         /* PEB        */
    mem_commit(PEB_BASE, 0x1000);
    MR32(PEB_BASE+0x08) = 0x00400000u;      /* ImageBaseAddress */
    MR32(PEB_BASE+0xA4) = 5; MR32(PEB_BASE+0xA8) = 1;

    { extern CPU *g_cur_cpu; g_cur_cpu = &cpu; }
    memset(&cpu, 0, sizeof cpu);
    cpu.esp = STACK_HI - 0x1000u;
    cpu.top = 0; cpu.fcw = 0x027f;          /* Windows default: PC=53, RC near, masked */
    cpu.fs_base = TEB_BASE;
    cpu.gs_base = TEB_BASE;

    fprintf(stderr, "\n=== running the entry point: 0x%08x ===\n", PU_ENTRY);
    fprintf(stderr, "    TEB=0x%08x  stack=0x%08x..0x%08x  esp=0x%08x\n\n", TEB_BASE, STACK_LO, STACK_HI, cpu.esp);
    { unsigned a = getenv("ALARM") ? (unsigned)atoi(getenv("ALARM")) : 30u;
      if (a) CloseHandle(CreateThread(0, 0, alarm_thread, (LPVOID)(uintptr_t)a, 0, 0)); }
    {   /* the lifted code carries the guest call chain on the host C stack */
        pthread_attr_t at; pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 256u * 1024u * 1024u);
        pthread_t th;
        int pe = pthread_create(&th, &at, guest_main_thread, 0); if (pe != 0){
            fprintf(stderr, "could not start the guest main thread (error %d)\n", pe); return 1; }
        pthread_join(th, 0);
    }
    lifecycle_drain_writes(5.0);
    if (!win32_freeze_guest(2000)) fprintf(stderr, "a guest thread still holds the guest lock\n");
    fprintf(stderr, "\n  hook hits: %llu   /GS failures: %llu\n",
            (unsigned long long)g_hook_hits, (unsigned long long)g_gs_fail);
    all_reports();
    return g_exit_code;
}
