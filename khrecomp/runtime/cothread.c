/* The game's two cooperative schedulers, each guest task on its own host fiber. The game switches tasks by loading
 * sp and ra from a task block, which compiled C cannot follow. Registers go through the task blocks as in the game.
 * 1. src/sa_task.c: fn 002486d0 runs a group once in priority order, fn 00248968 is the task's "wait a0 rounds".
 * 2. the script tasks: fn 001bdd38 gives the CPU to the next task of a ring; entry 0 is the main program. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "ee.h"
#include "rt.h"

void ee_call(u32 addr);

typedef struct { u32 tcb, ra; void *fiber, *caller; int own, ring, ended; } task;
static task tasks[1024], *starting;
static void *pool[1024]; static int ntask, npool;

static void ring_next(void);

static void lq(int r, u32 a) { memcpy(&ee.r[r], ee_ptr(a), 16); }
static void sq(int r, u32 a) { memcpy(ee_ptr(a), &ee.r[r], 16); }

static task *find(u32 tcb) {
    for (int i = 0; i < ntask; i++) if (tasks[i].tcb == tcb) return &tasks[i];
    if (ntask == 1024) { LOG("cothread: more than 1024 task blocks\n"); exit(3); }
    tasks[ntask].tcb = tcb;
    return &tasks[ntask++];
}

static void WINAPI fiber_main(void *unused) {
    (void)unused;
    for (;;) {
        task *t = starting;
        ee_call(t->ra);
        t->fiber = 0; t->ended = 1;
        pool[npool++] = GetCurrentFiber();   /* never full: at most one fiber per task block */
        if (t->ring) {
            u32 ring = mr32(0x373a00);
            lq(29, mr32(ring) + 0xd0);
            GD(4) = (u64)(s64)(s32)mr32(0x3739f8);
            ee_call(0x001be170);             /* takes the finished task out of the ring */
            ring_next();
        } else SwitchToFiber(t->caller);
    }
}

/* go on with a task whose registers are loaded; its block still holds the ra of its last wait, or else it is new */
static void enter(task *t, u32 ra, int ring) {
    if (!t->fiber || t->ra != ra) {
        if (t->fiber && t->own && t->fiber != GetCurrentFiber()) DeleteFiber(t->fiber);   /* the block was reused */
        t->fiber = npool ? pool[--npool] : CreateFiberEx(256 << 10, 8 << 20, FIBER_FLAG_FLOAT_SWITCH, fiber_main, 0);
        if (!t->fiber) { LOG("cothread: no fiber (error %lu)\n", GetLastError()); exit(3); }
        t->own = 1; t->ra = ra; t->ring = ring; starting = t;
    }
    t->ended = 0;
    if (t->fiber != GetCurrentFiber()) SwitchToFiber(t->fiber);
}

static void group_run(void) {   /* fn 002486d0 */
    u32 frame = mr32(0x4637b0), pool0 = mr32(0x4637ac), n = mr32(0x4637b8), list[1024], k = 0;
    ee_state save = ee;
    if (n > 1024) { LOG("cothread: group of %u tasks\n", n); exit(3); }
    for (u32 p = 0; p < 16; p++) for (u32 i = 0; i < n; i++) {
        u32 b = pool0 + i * 0x10320;
        if (mr32(b + 0xb0) && mr32(b + 0x20) == p) list[k++] = b;
    }
    for (u32 i = 0; i < k; i++) {
        u32 b = list[i], left = mr32(b + 0x310) - 1, ra = mr32(b + 0xb0);
        mw32(b + 0x310, left);
        if (left || !ra) continue;
        mw32(frame + 0x2d0, b);
        for (int r = 0; r < 32; r++) ee.fpr[r].u = mr32(b + 0x100 + 16 * r);
        for (int r = 0; r < 8; r++) lq(16 + r, b + 0x30 + 16 * r);
        if (!mr32(b + 0x300)) { lq(30, b + 0xd0); lq(28, b + 0xe0); lq(27, b + 0xf0); }
        lq(29, b + 0xc0); lq(31, b + 0xb0);
        GD(4) = GD(9) = (u64)(s64)(s32)b;
        task *t = find(b);
        t->caller = GetCurrentFiber();
        enter(t, ra, 0);
        if (t->ended) mw32(b + 0xb0, 0);
    }
    for (int r = 16; r < 24; r++) ee.r[r] = save.r[r];
    for (int r = 27; r < 32; r++) ee.r[r] = save.r[r];
    memcpy(ee.fpr, save.fpr, sizeof ee.fpr);
    GD(2) = k;
}

static void group_wait(void) {   /* fn 00248968 */
    u32 b = mr32(mr32(0x4637b0) + 0x2d0);
    for (int r = 0; r < 32; r++) mw32(b + 0x100 + 16 * r, ee.fpr[r].u);
    for (int r = 0; r < 8; r++) sq(16 + r, b + 0x30 + 16 * r);
    mw32(b + 0x300, 0);
    sq(31, b + 0xb0); sq(29, b + 0xc0); sq(30, b + 0xd0); sq(28, b + 0xe0); sq(27, b + 0xf0); sq(4, b + 0x310);
    task *t = find(b);
    t->ra = GW(31);
    SwitchToFiber(t->caller);
}

static void ring_next(void) {
    u32 ring = mr32(0x373a00), k = mr32(0x3739f4) + 1, b = mr32(ring + 8 * k);
    if (!b) {   /* once round */
        lq(29, mr32(ring) + 0xd0);
        ee_call(0x001be548);
        ring = mr32(0x373a00); k = 0; b = mr32(ring);
    }
    mw32(0x3739f4, k); mw32(0x3739f8, mr32(ring + 8 * k + 4));
    for (int r = 0; r < 8; r++) lq(16 + r, b + 16 * r);
    for (int r = 0; r < 4; r++) { lq(24 + r, b + 0x80 + 16 * r); lq(4 + r, b + 0x140 + 16 * r); lq(8 + r, b + 0x180 + 16 * r); }
    lq(29, b + 0xd0); lq(30, b + 0xe0);
    for (int r = 20; r < 32; r++) ee.fpr[r].u = mr32(b + 0x100 + 4 * (r - 20));
    enter(find(b), mr32(b + 0xf0), 1);
}

static void ring_wait(void) {   /* fn 001bdd38 */
    u32 b = mr32(mr32(0x373a00) + 8 * mr32(0x3739f4));
    for (int r = 0; r < 8; r++) sq(16 + r, b + 16 * r);
    for (int r = 0; r < 4; r++) sq(24 + r, b + 0x80 + 16 * r);
    sq(29, b + 0xd0); sq(30, b + 0xe0); sq(31, b + 0xf0);
    for (int r = 20; r < 32; r++) mw32(b + 0x100 + 4 * (r - 20), ee.fpr[r].u);
    task *t = find(b);
    if (t->fiber != GetCurrentFiber()) { t->fiber = GetCurrentFiber(); t->own = 0; }   /* the main program's own fiber */
    t->ra = GW(31);
    ring_next();
}

/* functions of the HOOKS set in tools/recomp_ee.py; nonzero = done here */
int ee_hook(u32 a) {
    switch (a) {
    case 0x002486d0: group_run(); return 1;
    case 0x00248968: group_wait(); return 1;
    case 0x001bdd38: ring_wait(); return 1;
    }
    return 0;
}
