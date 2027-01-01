/* Entry point: load the ELF image into EE RAM and run the recompiled code. */
#include "rt.h"
#include "config.h"
#include <stdlib.h>
#include <math.h>
#include <windows.h>
#include <io.h>
#include <stdarg.h>

ee_state ee;
int g_log_sys, g_log_io, g_turbo;
static u64 max_frames;

static const char *elf_name = "SLUS_203.70";

static int show_window = 1;

/* The game reached EE code the recompiler did not generate. In a windowed run
 * say so on screen instead of just vanishing. */
static void missing_code(u32 addr, const char *what) {
    FILE *m = fopen("missing_entries.txt", "a");
    if (m) { fprintf(m, "%08x\n", addr); fclose(m); }
    if (show_window) {
        char msg[2048], cwd[4 * MAX_PATH] = "";   /* UTF-8 paths: up to 3 bytes a letter */
        GetCurrentDirectoryA(sizeof cwd, cwd);
        snprintf(msg, sizeof msg, "The game %s %08x, which was not recompiled, and has to stop.\n\n"
                 "The address was added to %s\\missing_entries.txt. Please report it. (Developers: add it "
                 "to khrecomp\\extra_ee.txt and build again; the game then gets past this point.)", what, addr, cwd);
        MessageBoxA(NULL, msg, "Kingdom Hearts: missing code", MB_OK | MB_ICONERROR);
    }
    exit(3);
}

/* ---- crashes --------------------------------------------------------------------------
 * An unhandled exception (any thread) is logged with where it happened, and three files go
 * into the game folder, kept on this PC (nothing is sent): kh_crash.txt (version, time,
 * the error and where), a small minidump kh_crash.dmp (MiniDumpNormal: the threads'
 * stacks; written as .part, renamed when complete) and kh_crash.ini (a copy of the
 * settings). A window run says so in a message box. CRASH_TEST=<frame> raises an access
 * violation at that frame (to check this path). From Mat Hoffman 2 and BMX 2's crash
 * reports, on Tenchu's layout (files next to kh.log). */
typedef BOOL (WINAPI *minidump_fn)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
/* set by crash_install: the filter takes no CRT stream lock (another thread may
   have crashed holding it) and loads no DLL (the loader lock) (Codex) */
static HANDLE crash_log_h = INVALID_HANDLE_VALUE;
static minidump_fn crash_md;
static const char *crash_log_name = "the log";
static HANDLE crash_txt = INVALID_HANDLE_VALUE;   /* kh_crash.txt while the filter writes it */
static int crash_txt_ok = 1;                       /* every line of it written whole */
static void crash_log(const char *fmt, ...) {      /* the same line into the log and kh_crash.txt */
    char b[512]; va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (n < 0) return; if (n >= (int)sizeof b) n = (int)sizeof b - 1;
    DWORD w; if (crash_log_h != INVALID_HANDLE_VALUE) WriteFile(crash_log_h, b, (DWORD)n, &w, NULL);
    if (crash_txt != INVALID_HANDLE_VALUE && !(WriteFile(crash_txt, b, (DWORD)n, &w, NULL) && w == (DWORD)n)) crash_txt_ok = 0;
}
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep);
static void crash_install(int log_is_file) {
    crash_log_h = (HANDLE)(intptr_t)_get_osfhandle(_fileno(stderr));
    if (log_is_file) crash_log_name = "kh.log";
    HMODULE dh = LoadLibraryA("dbghelp.dll");
    crash_md = dh ? (minidump_fn)(void *)GetProcAddress(dh, "MiniDumpWriteDump") : NULL;
    SetUnhandledExceptionFilter(crash_filter);
}
static LONG WINAPI crash_filter(EXCEPTION_POINTERS *ep) {
    static volatile LONG once;
    static volatile DWORD first_tid;
    if (InterlockedExchange(&once, 1)) {   /* a second crash meanwhile */
        if (first_tid == GetCurrentThreadId()) TerminateProcess(GetCurrentProcess(), ep->ExceptionRecord->ExceptionCode);   /* the same thread (in the box's message loop): end at once */
        Sleep(INFINITE);                  /* another thread waits for the report */
    }
    first_tid = GetCurrentThreadId();
    char cwd[4 * MAX_PATH] = "";   /* UTF-8 paths: up to 3 bytes a letter */
    GetCurrentDirectoryA(sizeof cwd, cwd);
    HMODULE base = GetModuleHandleA(NULL);
    u64 at = (u64)(uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    crash_txt = CreateFileA("kh_crash.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    int txt_opened = crash_txt != INVALID_HANDLE_VALUE;
    if (!txt_opened) DeleteFileA("kh_crash.txt");   /* an older run's report is never listed with this one */
    {   /* the report's head: no folder names in it (the box shows the folder) */
        const char *app_version(void); SYSTEMTIME t; GetLocalTime(&t);
        char h[160]; DWORD w;
        int n = snprintf(h, sizeof h, "Kingdom Hearts recomp %s, crash at %04u-%02u-%02u %02u:%02u:%02u\r\n", app_version(),
                         t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        if (crash_txt != INVALID_HANDLE_VALUE && n > 0 && !(WriteFile(crash_txt, h, (DWORD)n, &w, NULL) && w == (DWORD)n)) crash_txt_ok = 0;
    }
    crash_log("CRASH: exception %08lx at %p (exe+%llx) on thread %lu, frame %llu, EE ra %08x pc-ish %08x\n",
        ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress,
        (unsigned long long)(at - (u64)(uintptr_t)base), GetCurrentThreadId(), (unsigned long long)g_frame, GW(31), GW(31) - 8);
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2) {
        ULONG_PTR kind = ep->ExceptionRecord->ExceptionInformation[0];
        crash_log("CRASH: %s address %p\n", kind == 0 ? "reading" : kind == 1 ? "writing" : kind == 8 ? "executing" : "accessing",
                  (void *)ep->ExceptionRecord->ExceptionInformation[1]);
    }
    int dumped = 0;
    minidump_fn md = crash_md;
    DeleteFileA("kh_crash.dmp");   /* an older run's: never left beside this run's report */
    if (md) {
        HANDLE f = CreateFileA("kh_crash.dmp.part", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            /* MINIDUMP_EXCEPTION_INFORMATION is packed to 4 (dbghelp.h): the pointer sits at offset 4 */
#pragma pack(push, 4)
            struct { DWORD tid; EXCEPTION_POINTERS *ep; BOOL client; } mei = { GetCurrentThreadId(), ep, FALSE };
#pragma pack(pop)
            /* MiniDumpNormal: the threads' stacks and the loaded modules only (a few hundred KB) */
            dumped = md(GetCurrentProcess(), GetCurrentProcessId(), f, 0, &mei, NULL, NULL) != 0;
            CloseHandle(f);
            if (dumped) dumped = MoveFileExA("kh_crash.dmp.part", "kh_crash.dmp", MOVEFILE_REPLACE_EXISTING) != 0;
            if (!dumped) DeleteFileA("kh_crash.dmp.part");
        }
    }
    int ini = CopyFileA("kh.ini", "kh_crash.ini", FALSE) != 0;   /* the settings of this run (none on a fresh install) */
    if (!ini) DeleteFileA("kh_crash.ini");
    crash_log("CRASH: %s\n", dumped ? "minidump written to kh_crash.dmp" : "no minidump (dbghelp.dll missing or failed)");
    if (crash_txt != INVALID_HANDLE_VALUE) {
        HANDLE t = crash_txt; crash_txt = INVALID_HANDLE_VALUE; CloseHandle(t);
        if (!crash_txt_ok) DeleteFileA("kh_crash.txt");   /* a cut-off report (a full disk) is not left */
    }
    int txt = txt_opened && crash_txt_ok;
    if (show_window) {
        char msg[2000];
        snprintf(msg, sizeof msg, "Kingdom Hearts stopped because of an error (exception %08lx at exe+%llx, frame %llu).\n\n"
                 "These files are in %s:\n  %s\n%s%s%s\n"
                 "They stay on this PC: nothing is sent. They hold folder names and pieces of the game's memory. "
                 "If you want to report the crash, attach them to an issue on the project's GitHub page.\n\n"
                 "(Your memory card files are not affected.)",
                 ep->ExceptionRecord->ExceptionCode, (unsigned long long)(at - (u64)(uintptr_t)base), (unsigned long long)g_frame,
                 cwd, crash_log_name, txt ? "  kh_crash.txt\n" : "", dumped ? "  kh_crash.dmp\n" : "  (no crash dump could be written)\n",
                 ini ? "  kh_crash.ini (your settings)\n" : "");
        MessageBoxA(NULL, msg, "Kingdom Hearts: crash", MB_OK | MB_ICONERROR | MB_SETFOREGROUND | MB_TASKMODAL);
    }
    return EXCEPTION_EXECUTE_HANDLER;   /* end the process (exit code = the exception code) */
}
void crash_test_check(void) {   /* kernel.c, each vblank */
    static long long at = -2; if (at == -2) { const char *e = getenv("CRASH_TEST"); at = e ? atoll(e) : -1; }
    if (at >= 0 && (long long)g_frame == at) { LOG("CRASH_TEST: raising an access violation\n"); *(volatile int *)(uintptr_t)8 = 1; }
}

static ee_fn table_find(const ee_func_entry *t, unsigned n, u32 addr) {
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        if (t[m].addr == addr) return t[m].fn;
        if (t[m].addr < addr) lo = m + 1; else hi = m;
    }
    return 0;
}
static int ov_is(const ee_overlay *o) {
    for (int k = 0; k < 8; k++) if (mr32(o->sig[k].addr) != o->sig[k].word) return 0;
    return 1;
}
/* the overlay that is in memory now: all share one address, so its words are compared before each call into it */
static const ee_overlay *ov_current(void) {
    static const ee_overlay *cur;
    if (cur && ov_is(cur)) return cur;
    for (int k = 0; ee_overlays[k]; k++) if (ov_is(ee_overlays[k])) {
        cur = ee_overlays[k]; LOG("ee: overlay %s in use, frame %llu\n", cur->name, (unsigned long long)g_frame); return cur;
    }
    return cur = 0;
}
#define OV_BASE 0x00f20000u
#define OV_TOP  0x00fd0000u
ee_fn ee_lookup(u32 addr) {
    if (addr >= OV_BASE && addr < OV_TOP) { const ee_overlay *o = ov_current(); return o ? table_find(o->tab, o->count, addr) : 0; }
    return table_find(ee_table, ee_table_count, addr);
}

/* interp.c: a missing function is logged once and interpreted (RECOMP_DISCOVER=0: the game stops there) */
int interp_on(void);
int interp_plausible(u32 a);
void ee_interp(u32 pc);
static u32 elf_end;   /* end of the ELF image in memory (.bss included): above it is code the game loaded itself */
int interp_plausible_loaded(u32 a);
static int discover(u32 addr) {
    static u32 seen[4096]; static unsigned nseen;
    addr &= 0x1fffffff;
    /* NFS MW loads small code blobs from its data files into the heap: always interpreted (the recompiler
       never sees them, and they change with what is loaded) */
    if (addr >= elf_end && addr < 0x02000000u && interp_plausible_loaded(addr)) {
        static u32 dseen[256]; static unsigned ndseen; unsigned k = 0;
        while (k < ndseen && dseen[k] != addr) k++;
        if (k == ndseen && ndseen < 256) { dseen[ndseen++] = addr; LOG("ee: interpreting loaded code at %08x (ra %08x)\n", addr, GW(31)); }
        ee_interp(addr);
        return 1;
    }
    if (!interp_on() || !interp_plausible(addr)) return 0;
    unsigned k = 0;
    while (k < nseen && seen[k] != addr) k++;
    if (k == nseen) {
        if (nseen < sizeof seen / sizeof *seen) seen[nseen++] = addr;
        LOG("ee: interpreting missing function %08x (ra %08x)\n", addr, GW(31));
        FILE *m = fopen("missing_entries.txt", "a");
        if (m) { fprintf(m, "%08x\n", addr); fclose(m); }
    }
    ee_interp(addr);
    return 1;
}

void ee_call(u32 addr) {
    ee_fn f = ee_lookup(addr & 0x1fffffff);
    if (!f) {
        if (discover(addr)) return;
        LOG("ee: call to unknown address %08x (ra %08x)\n", addr, GW(31));
        missing_code(addr, "called");
    }
    f();
}

void call_guest(u32 addr) { ee_call(addr); }

void ee_bad(u32 pc, u32 w) { LOG("ee: bad instruction %08x at %08x\n", w, pc); exit(4); }
void ee_fallthrough(u32 pc) {
    if (discover(pc)) return;
    LOG("ee: fell off function into %08x\n", pc);
    missing_code(pc, "ran into");
}
void ee_break(u32 pc, u32 code) { LOG("ee: break %u at %08x\n", code, pc); }

/* kh.exe opened without arguments (a double-click): the game folder is this one or, from khrecomp/build, ../../disc */
static int is_file(const char *p) { DWORD a = GetFileAttributesA(p); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static char exe_dir[4 * MAX_PATH];
static const char *find_disc(void) {
    static char dir[5 * MAX_PATH]; char elf[6 * MAX_PATH];
    if (is_file(elf_name)) return ".";
    snprintf(dir, sizeof dir, "%s..\\..\\disc", exe_dir);
    snprintf(elf, sizeof elf, "%s\\%s", dir, elf_name);
    return is_file(elf) ? dir : ".";
}
/* the image without --image: beside the game folder, in it, in the disc's own folder, or beside kh.exe */
static void find_image(void) {
    extern const char *g_disc_image; static char p[5 * MAX_PATH];
    const char *dirs[] = { "..\\", "", "..\\Kingdom Hearts (USA)\\", exe_dir };
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%sSLUS-20370 (1.01).iso", dirs[i]);
        if (is_file(p)) { g_disc_image = p; return; }
    }
}

static void load_elf(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        LOG("cannot open %s\n", path);
        if (show_window) MessageBoxA(NULL, "The game files are not in this folder.", "Kingdom Hearts", MB_OK | MB_ICONERROR);
        exit(1);
    }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *d = malloc(n); if (fread(d, 1, n, f) != (size_t)n) exit(1); fclose(f);
    u32 phoff; u16 phnum; memcpy(&phoff, d + 0x1c, 4); memcpy(&phnum, d + 0x2c, 2);
    for (int k = 0; k < phnum; k++) {
        u32 ph[8]; memcpy(ph, d + phoff + 32 * k, 32);
        if (ph[0] != 1) continue;
        memcpy(ee_ram + (ph[2] & 0x1ffffff), d + ph[1], ph[4]);
        memset(ee_ram + (ph[2] & 0x1ffffff) + ph[4], 0, ph[5] - ph[4]);
        if ((ph[2] & 0x1ffffff) + ph[5] > elf_end) elf_end = (ph[2] & 0x1ffffff) + ph[5];
    }
    free(d);
}

#ifdef EE_WATCH
u32 ee_watch_lo = 0xffffffffu, ee_watch_hi;
static int watch_init;
void ee_watch_hit(u32 a, int n, u64 v) {
    static int hits;
    if (hits++ > 400) return;
#ifdef EE_TRACE
    extern u32 ee_trace_buf[1 << 22]; extern u32 ee_trace_pos;
    LOG("watch: frame %llu write%d %08x = %llx  (fn", (unsigned long long)g_frame, n * 8, a, (unsigned long long)v);
    for (int k = 1; k <= 10; k++) LOG(" %08x", ee_trace_buf[(ee_trace_pos - k) & 0x3fffff]);   /* most recent first */
    LOG(") a0 %08x a1 %08x a2 %08x s4 %08x ra %08x\n", GW(4), GW(5), GW(6), GW(20), GW(31));
#else
    LOG("watch: frame %llu write%d %08x = %llx  ra %08x\n", (unsigned long long)g_frame, n * 8, a, (unsigned long long)v, GW(31));
#endif
}
static void watch_setup(void) {
    const char *e = getenv("EE_WATCH");
    if (watch_init++ || !e) return;
    char *c; u32 lo = (u32)strtoul(e, &c, 16), len = *c == ':' ? (u32)strtoul(c + 1, 0, 16) : 8;
    ee_watch_lo = lo & 0x1ffffff; ee_watch_hi = ee_watch_lo + len;
    LOG("watch: EE stores to %08x..%08x\n", ee_watch_lo, ee_watch_hi);
}
#else
static void watch_setup(void) {}
#endif

#ifdef EE_TRACE
u32 ee_trace_buf[1 << 22]; u32 ee_trace_pos;
u32 ee_count_addr[8], ee_count_hits[8]; int ee_count_n;
static void count_init(void) __attribute__((constructor));
static void count_init(void) {
    const char *e = getenv("EE_COUNT");
    while (e && *e && ee_count_n < 8) { char *x; ee_count_addr[ee_count_n++] = (u32)strtoul(e, &x, 16); e = *x == ',' ? x + 1 : x; if (x == e && *e) break; }
}
static void trace_dump(void) {
    for (int i = 0; i < ee_count_n; i++) LOG("count: fn %08x entered %u times\n", ee_count_addr[i], ee_count_hits[i]);
    if (getenv("EE_COUNT")) return;     /* counting only: skip the 4M-line trace file */
    FILE *f = fopen("trace.txt", "w");
    if (!f) return;
    u32 n = ee_trace_pos < (1u << 22) ? ee_trace_pos : (1u << 22);
    for (u32 k = ee_trace_pos - n; k != ee_trace_pos; k++) fprintf(f, "%08x\n", ee_trace_buf[k & 0x3fffff]);
    fclose(f);
    LOG("trace: %u entries written to trace.txt\n", n);
}
#else
static void trace_dump(void) {}
#endif

/* entry hooks: tools/recomp_ee.py emits ee_hook(addr) at the start of the
 * functions in its HOOKS set, so the runtime can look at or adjust arguments
 * (ee_hook below); an unknown hooked function logs its arguments (debug). */
volatile int g_ws_active = -1;
static int ws_last_wide = WS_16_9;   /* the wide ratio to come back to when the game's own option turns widescreen on */
/* what is on screen: WS_OFF while the game's option is off, else the chosen ratio */
static int ws_mode(void) {
    int mode = g_cfg.widescreen, on = g_ws_active < 0 ? mode != WS_OFF : g_ws_active;
    return !on ? WS_OFF : mode != WS_OFF ? mode : ws_last_wide;
}
/* the shape of the picture on screen: wide only while the game draws its 3D view (see ws_sync),
   so the title, menus and story pages, drawn for 4:3, keep their shape */
static volatile int g_ws_2d = 1;
int ws_active(void) { return g_ws_2d ? WS_OFF : ws_mode(); }
void ws_aspect(int mode, int *an, int *ad) {   /* 21:9 is 43:18, the shape of 3440 x 1440 */
    static const int n[WS_COUNT] = { 4, 16, 43, 32 }, d[WS_COUNT] = { 3, 9, 18, 9 };
    *an = n[mode]; *ad = d[mode];
}
/* the game's two camera setters take the aspect in f12: 4/3, or 16/9 with its widescreen option. 21:9 and
   32:9 go in the place of 16/9. The game keeps the value and hands it back (global 0x22df54), so the other
   wide ratios are replaced too: a change in the menu reaches the race view at once. */
static void ws_camera(void) {
    float a = ee.fpr[12].f;
    if (a != 16.0f / 9.0f && a != 43.0f / 18.0f && a != 32.0f / 9.0f) return;
    int mode = g_cfg.widescreen;
    if (mode == WS_OFF) {   /* the game's own option was just turned on and ws_sync has not seen it yet: the
                               chosen ratio (Codex). Else a 16:9 the game still holds after Off: as before */
        u32 p = mr32(0x0022dd84u);
        int on = p >= 0x00100000u && p <= 0x01ffff00u && !(p & 3) && mr32(p) == 0x01000098u && (mr32(p + 0x28) & 1);
        mode = on ? ws_last_wide : WS_16_9;
    }
    int an, ad; ws_aspect(mode, &an, &ad);
    ee.fpr[12].f = (float)an / (float)ad;
}

/* Widescreen (Tenchu has no option of its own: kh.ini / the F1 menu choose it). The game keeps
 * the projection's x and y aspect at 0x4fd8d4 / 0x4fd8d8 (set once by fn 12eef0: 1.0 and 0.625) and
 * its four view builders (fn 12f5c0, 1f7160, 1f8970, 1fe010) read them every frame. A smaller x aspect
 * draws the picture narrower, so a wide presentation shows the right shapes with more on the sides.
 * The main view's clip box (512.0f wide at 0x12f738, a lui the recompiler hands to ws_clip_width)
 * grows by the same factor, or the sides would stay empty. Where to look came from the PCSX2
 * community widescreen patch for this disc (it writes 0.75 and 684.0). Called each vblank (kernel.c). */
static float ws_xaspect(void) {   /* the shape on screen: the title's 3D curtains are drawn behind a 4:3 picture */
    int mode = ws_active(); if (mode == WS_OFF) return 1.0f;
    int an, ad; ws_aspect(mode, &an, &ad);
    return (4.0f * ad) / (3.0f * an);
}
u32 ws_clip_width(void) {
    float w = 512.0f / ws_xaspect(); u32 u; memcpy(&u, &w, 4); return u;
}
void ws_sync(void) {
    static u32 last;                                  /* the value we wrote last */
    g_ws_active = -1;                                 /* no game option: ws_mode() follows g_cfg */
    /* 2D (4:3) once VU1 has not run for 20 frames, wide at once when it runs. VU1 runs only for the
       3D world (from the level's first frame); the 3D view setup itself also runs behind the title
       and menus, so it is no sign (checked along the route, 2026-12-13) */
    extern volatile unsigned g_vu1_starts; static unsigned seen; static u64 vu1_frame;
    if (g_vu1_starts != seen) { seen = g_vu1_starts; if (g_frame > 60) vu1_frame = g_frame + 1; }   /* one run at boot (frame 4) */
    int is2d = 1;   /* Primal: its projection is not widened yet, so a wide picture would only be stretched; was: !vu1_frame || g_frame + 1 - vu1_frame > 20 */
    if (is2d != g_ws_2d) {
        g_ws_2d = is2d;
        if (ws_mode() != WS_OFF) LOG("ws: picture %s at frame %llu\n", is2d ? "4:3 (no 3D view)" : "wide (3D view)", (unsigned long long)g_frame);
    }
    (void)last;   /* Primal: Tenchu wrote its projection aspect at 0x4fd8d4 here; no Primal address known yet */
}

/* debug: tools/recomp_ee.py --bbtrace ADDR logs every basic block of a function */
void ee_bb(u32 a) {
    static long long from = -1, to; if (from < 0) { from = getenv("BB_FROM") ? atoll(getenv("BB_FROM")) : 0; to = getenv("BB_TO") ? atoll(getenv("BB_TO")) : (1ll << 62); }
    if ((long long)g_frame < from || (long long)g_frame > to) return;   /* BB_FROM / BB_TO=<frame>: trace only that range */
    LOG("bb %08x v0 %08x v1 %08x a0 %08x a1 %08x s0 %08x s1 %08x sp %08x\n", a, GW(2), GW(3), GW(4), GW(5), GW(16), GW(17), GW(29));
}

int gs_rowcache_get(u32 bitblt, u32 x0, u32 y, u32 out[32]);
u32 g_cam_runs;   /* runs of the game's camera update (fn 0x001f02f0): pad.c cam_look writes once per run */

static void on_exit_report(void) { trace_dump(); fflush(stdout); fflush(stderr); }

void check_frame_limit(void) {
    {   /* LOG_VIF_AT=<frame>: VIF + DMA tag logging from that frame on (debug, getenv cached) */
        static long long at = -2; if (at == -2) { const char *e = getenv("LOG_VIF_AT"); at = e ? atoll(e) : -1; }
        if (at >= 0 && (long long)g_frame == at) { extern int g_log_vif; g_log_vif = 2; LOG("vif: logging from frame %llu\n", (unsigned long long)g_frame); at = -1; }
    }
    {   /* LOG_GS_AT=<frame>[:level]: GS batch logging from that frame on (use with GS_THREAD=0) */
        static long long at = -2; static int lvl = 2;
        if (at == -2) { const char *e = getenv("LOG_GS_AT"); at = e ? atoll(e) : -1; if (e && strchr(e, ':')) lvl = atoi(strchr(e, ':') + 1); }
        if (at >= 0 && (long long)g_frame == at) { extern int g_log_gs; g_log_gs = lvl; LOG("gs: logging (level %d) from frame %llu\n", lvl, (unsigned long long)g_frame); at = -1; }
    }
    {   /* EE_DUMP_AT=<frame>,<frame>,... in ascending order (debug, parsed once): EE RAM to ee_<frame>.bin in the
           working folder (the game folder: the game changes into it) */
        static u64 at[64]; static int n = -1, k;
        if (n < 0) { n = 0; const char *e = getenv("EE_DUMP_AT"); while (e && *e && n < 64) { char *x; at[n++] = strtoull(e, &x, 10); e = *x == ',' ? x + 1 : x; if (x == e) break; } }
        while (k < n && at[k] < g_frame) k++;
        if (k < n && at[k] == g_frame) { char nm[40]; snprintf(nm, sizeof nm, "ee_%llu.bin", (unsigned long long)g_frame);
            FILE *f = fopen(nm, "wb"); if (f) { fwrite(ee_ram, 1, sizeof ee_ram, f); fclose(f); } k++; }
    }
    {   /* KH_TOUR=<world>:<entrance>-<last>[:<frames each>[:<first frame>]] (debug, numbers in decimal): goes from
           entrance to entrance by the game's own functions. Load a save first. */
        static int on = -1, w, e, last, each = 200, first = 3600;
        if (on < 0) { const char *t = getenv("KH_TOUR"); on = t && sscanf(t, "%d:%d-%d:%d:%d", &w, &e, &last, &each, &first) >= 3; }
        #define TW(a) (*(u32 *)(ee_ram + (a)))
        if (on && g_frame >= (u64)first && (g_frame - first) % each == 0) {
            if (g_frame > (u64)first) LOG("tour: world %u room %u set %u, state %u, at %.0f %.0f %.0f\n", TW(0x2b6568), TW(0x2b6570), TW(0x2b656c), TW(0x2b6220), *(float *)(ee_ram + 0x2c08f0), *(float *)(ee_ram + 0x2c08f4), *(float *)(ee_ram + 0x2c08f8));
            if (e > last) { on = 0; max_frames = g_frame; }
            else { LOG("tour: to world %d entrance %d, frame %llu\n", w, e, (unsigned long long)g_frame);
                extern void kernel_call(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3);
                if (getenv("KH_TOUR_ROOMS")) kernel_call(0x112758, w, e++, atoi(getenv("KH_TOUR_ROOMS")), -1);   /* rooms instead of entrances; its value = the set */
                else if (TW(0x2b6568) != (u32)w) kernel_call(0x112758, w, 0, 0, e++);   /* the event script's map jump */
                else kernel_call(0x1127c8, e++, 0, 0, 0); }                        /* a door */
        }
        #undef TW
    }
    {   /* KH_CALL=<frame>:<function hex>[:a0:a1:a2:a3][,...] (debug): calls game functions, in order, e.g. 112990 = to the world map */
        static const char *c; static int init; u32 fr, f = 0, a[4] = {0};
        if (!init) { init = 1; c = getenv("KH_CALL"); }
        if (c && sscanf(c, "%u:%x:%x:%x:%x:%x", &fr, &f, a, a + 1, a + 2, a + 3) >= 2 && g_frame >= fr) {
            extern void kernel_call(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3);
            c = strchr(c, ','); if (c) c++;
            LOG("call: %08x at frame %llu\n", f, (unsigned long long)g_frame); kernel_call(f, a[0], a[1], a[2], a[3]);
        }
    }
    if (max_frames && g_frame >= max_frames) {
        extern void kernel_dump(void);
        LOG("frame limit reached\n"); kernel_dump(); ipu_stats();
        if (getenv("EE_DUMP")) { FILE *f = fopen(getenv("EE_DUMP"), "wb"); if (f) { fwrite(ee_ram, 1, 32 << 20, f); fwrite(iop_ram, 1, 2 << 20, f); fclose(f); } }   /* EE RAM, then IOP RAM */
        gst_sync(); gst_stats();
        { void gsgl_stats(void), vif_stats(void), vu_stats(void), gs_clut_stats(void); gsgl_stats(); gs_clut_stats(); vif_stats(); vu_stats(); spu2_stats(); }
        { extern u64 n_poll_skips, n_poll_skipped_cycles;
          LOG("hw: %llu poll loops skipped ahead, %.1f s of emulated time\n", (unsigned long long)n_poll_skips, n_poll_skipped_cycles / 294912000.0);
          { extern u64 n_csr_syncs, n_csr_early, n_rb_syncs, n_rb_qw; extern u32 g_csr_spin_ra;
            { u32 *hw_dma_regs(int ch); extern u32 dmac_ctrl, dmac_stat, vif1_dbg_stat(void);
              for (int ch = 0; ch < 3; ch++) { u32 *r = hw_dma_regs(ch);
                  LOG("dma: ch%d chcr %08x madr %08x qwc %04x tadr %08x\n", ch, r[0], r[1], r[2], r[3]); }
              LOG("dma: D_CTRL %08x D_STAT %08x, VIF1_STAT %08x\n", dmac_ctrl, dmac_stat, vif1_dbg_stat());
              extern u64 n_p3_pulses, n_p3_waits, n_p3_timeouts, n_p3_flushes;
              LOG("path3: %llu packets let through by MSKPATH3 0, %llu VIF1 waits for PATH3, %llu ended by a vblank, %llu held chains sent with VIF1 idle\n",
                  (unsigned long long)n_p3_pulses, (unsigned long long)n_p3_waits, (unsigned long long)n_p3_timeouts, (unsigned long long)n_p3_flushes); }
            LOG("hw: GS drains: %llu in CSR spins (last ra %08x), %llu FINISH answered early, %llu read-backs (%llu qw)\n",
                (unsigned long long)n_csr_syncs, g_csr_spin_ra, (unsigned long long)n_csr_early, (unsigned long long)n_rb_syncs, (unsigned long long)n_rb_qw); } }
        exit(0);
    }
}

/* The last run's wrc.log becomes wrc_prev.log, older ones move down to wrc_9.log. It moves aside first
   (wrc_rot.log): if another copy holds it open, that fails and the older logs stay where they are. A move that
   fails (a viewer holds a file) stops the shift, so no newer log goes over an older one; wrc_rot.log waits
   for the next run. */
static int log_move(const char *from, const char *to) {
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) || GetLastError() == ERROR_FILE_NOT_FOUND;
}
static void shift_logs(void) {   /* wrc_rot.log, if there is one, into the row */
    if (GetFileAttributesA("kh_rot.log") == INVALID_FILE_ATTRIBUTES) return;
    for (int n = 8; n >= 2; n--) {
        char from[16], to[16]; snprintf(from, sizeof from, "kh_%d.log", n); snprintf(to, sizeof to, "kh_%d.log", n + 1);
        if (!log_move(from, to)) return;
    }
    if (log_move("kh_prev.log", "kh_2.log")) log_move("kh_rot.log", "kh_prev.log");
}
static void rotate_logs(void) {
    shift_logs();   /* one left by a run that stopped here */
    if (MoveFileExA("kh.log", "kh_rot.log", 0)) shift_logs();   /* never over a waiting one */
    else if (GetFileAttributesA("kh_rot.log") != INVALID_FILE_ATTRIBUTES) log_move("kh.log", "kh_prev.log");
}

int main(int argc, char **argv) {
    log_privacy_init();   /* before anything is logged or another thread starts */
    const char *disc = NULL; int image_given = 0;
    int gs_scale = 2, scale_given = 0;
    int log_level_cli = -1;   /* --log-level normal|verbose */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--log-sys") && i + 1 < argc) g_log_sys = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--log-io")) g_log_io = 1;
        else if (!strcmp(argv[i], "--log-ipu")) { extern int g_log_ipu; g_log_ipu = 1; }
        else if (!strcmp(argv[i], "--no-movies")) { extern int g_no_movies; g_no_movies = 1; }
        else if (!strcmp(argv[i], "--log-iop")) { extern int g_log_iop; g_log_iop = 1; }
        else if (!strcmp(argv[i], "--turbo")) { g_turbo = 1; extern int g_turbo_cli; g_turbo_cli = 1; }
        else if (!strcmp(argv[i], "--no-audio")) g_no_audio = 1;
        else if (!strcmp(argv[i], "--log-mc")) { extern int g_log_mc; g_log_mc = 1; }
        else if (!strcmp(argv[i], "--log-frames")) { extern int g_log_frames; g_log_frames = 2; }   /* 2: presents too */
        else if (!strcmp(argv[i], "--log-level")) {   /* normal | verbose: wins over kh.ini log_level */
            if (i + 1 < argc && (!_stricmp(argv[i + 1], "normal") || !_stricmp(argv[i + 1], "verbose"))) log_level_cli = !_stricmp(argv[++i], "verbose");
            else { LOG("--log-level needs normal or verbose\n"); return 2; }
        }
        else if (!strcmp(argv[i], "--log-spu") && i + 1 < argc) g_log_spu = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--log-pad")) { extern int g_log_pad; g_log_pad = 1; }
        else if (!strcmp(argv[i], "--no-window")) show_window = 0;
        else if (!strcmp(argv[i], "--scale") && i + 1 < argc) { i++; gs_scale = strcmp(argv[i], "auto") ? atoi(argv[i]) : SCALE_MATCH; scale_given = 1; }
        else if (!strcmp(argv[i], "--image") && i + 1 < argc) {
            /* made absolute now: the disc folder below becomes the current directory */
            /* UTF-8 (utf8.manifest) takes up to 3 bytes a letter: room for that; a name still too long fails here,
               not later with a cut path (Codex) */
            static char full[4 * MAX_PATH]; extern const char *g_disc_image;
            DWORD n = GetFullPathNameA(argv[++i], sizeof full, full, NULL);
            if (n == 0 || n >= sizeof full) { LOG("disc image path too long: %s\n", argv[i]); return 1; }
            g_disc_image = full; image_given = 1;
        }
        else if (!strcmp(argv[i], "--log-vif") && i + 1 < argc) { extern int g_log_vif; g_log_vif = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--log-gs") && i + 1 < argc) { extern int g_log_gs; g_log_gs = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) max_frames = strtoull(argv[++i], 0, 10);
        else disc = argv[i];
    }
    setvbuf(stderr, NULL, _IONBF, 0);
    atexit(on_exit_report);
    { void prof_init(void); prof_init(); }
    watch_setup();
    {
        DWORD n = GetModuleFileNameA(NULL, exe_dir, sizeof exe_dir); char *e = n && n < sizeof exe_dir ? strrchr(exe_dir, '\\') : NULL;
        if (e) e[1] = 0; else exe_dir[0] = 0;
    }
    if (!disc) disc = find_disc();
    if (!SetCurrentDirectoryA(disc)) { LOG("cannot enter disc folder %s\n", disc); return 1; }
    if (!image_given) find_image();
    /* above normal: background work (builds, other programs) must not take the
       EE and graphics threads' time; frames late by that were audio underruns */
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    /* A normal launch (stderr is the console, e.g. the Play WRC shortcut with its
       window minimized) keeps the log in the disc folder: wrc.log for this run,
       wrc_prev.log for the one before, then wrc_2.log to wrc_9.log (10 runs).
       Test runs redirect stderr and are left alone. */
    int log_is_file = 0;
    if (GetFileType(GetStdHandle(STD_ERROR_HANDLE)) == FILE_TYPE_CHAR) {
        rotate_logs();
        if (freopen("kh.log", "w", stderr)) { setvbuf(stderr, NULL, _IONBF, 0); log_is_file = 1; }
    }
    crash_install(log_is_file);   /* after the log moved to wrc.log */
    { void gsgl_watch_program(void); gsgl_watch_program(); }   /* WRC_WATCH_PID: close when the launcher's program ends */
    if (!mc_claim()) {
        LOG("another copy of the game is running from this folder\n");
        if (show_window) MessageBoxA(NULL, "The game is already running from this folder. Close that one first.", "Kingdom Hearts", MB_OK | MB_ICONINFORMATION);
        return 8;
    }
    { const char *app_version(void); LOG("version: %s\n", app_version()); }
    config_load("kh.ini");
    {   /* log level (from Mat Hoffman 2 and BMX 2): verbose adds the memory-card calls, pad changes and the
         * frame-timing lines over their thresholds (slow frames, pace and present gaps) a bug report needs;
         * --log-frames (2) also logs presents over 3 ms. Normal leaves the --log-* switches as given. */
        int verbose = log_level_cli >= 0 ? log_level_cli : g_cfg.log_verbose;
        if (verbose) {
            extern int g_log_mc, g_log_pad, g_log_frames;
            g_log_mc = g_log_pad = 1;
            if (g_log_frames < 1) g_log_frames = 1;
        }
        LOG("log: level %s\n", verbose ? "verbose" : "normal");
    }
    /* a scripted run (PAD_SCRIPT) ignores connected controllers: a resting or
       bumped pad would add input the script did not ask for */
    if (getenv("PAD_SCRIPT") && g_cfg.gamepad) { g_cfg.gamepad = 0; LOG("pad: PAD_SCRIPT set, controllers ignored\n"); }
    if (g_cfg.scale && !scale_given) gs_scale = g_cfg.scale;
    if (!g_cfg.frame_limit) g_turbo = 1;
    hw_init();
    { void ipu_init(void); ipu_init(); }
    { void gs_init(int, int); gs_init(show_window, gs_scale); }
    gst_init();
    spu2_init();
    load_elf(elf_name);
    sif_init();
    kernel_init();
    ee.fcr31 = 0x01000001;
    GD(29) = 0x01f00000;
    ee.vf[0].f[3] = 1.0f;       /* vf0 is the constant (0,0,0,1); VMOVE/VMR32 from it read the raw bits */
    ee.intr_enabled = 1;   /* the kernel starts the ELF with EIE set; Tenchu's StartThread wrapper checks it */
    LOG("boot: entry %08x, %u functions\n", ee_entry, ee_table_count);
    ee_call(ee_entry);
    LOG("boot: entry returned\n");
    return 0;
}
