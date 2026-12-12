// Gameplay tab "Hold Y to run faster" (discussion #9; off by default): while Y is held, Mario walks and runs at 1.5 or
// 2 times his speed.
//
// The actor named "mario" (skip.c player_actor) has a pointer at +0x1000 to its form's record in the game's player data
// (romfs data/param/data_param_player: 18 records of 0x60 bytes - NormalMario, MarioShipMode, MarioYoshiRide, Peach,
// Koopa, ...). Three of its numbers are speeds, in units a vsync: +0x40 walking (0.25 for Mario), +0x44 running (0.45,
// read by 0x7000539428 with the water's and the slow floors' factors after it) and +0x48 (0.45, read by 0x7000539590).
// The rest are the form's sizes. Riding Yoshi runs at 0.675 (1.5 times), so the game itself moves at such speeds.
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include "../hle.h"
#include "../rt.h"
#include "../settings.h"

#define BTN_Y_BIT (1ull << 3)
#define SPEEDS 3

extern _Atomic uint64_t g_input_buttons;  // (input.c: the Switch buttons the game was last given)
uint64_t player_actor(void);              // (skip.c; 0: none)

// The record changed now: the game's own numbers, and what was written over them
static uint64_t g_rec;
static float g_own[SPEEDS], g_set[SPEEDS];
RT_ON_RESET(runfast_reset) { g_rec = 0; }  // (guest memory, wiped by the reboot)

static bool rec_ok(uint64_t r) { return !(r & 3) && r >= HEAP_BASE && r + 0x60 <= HEAP_BASE + HEAP_MAX; }
static volatile float *speeds(uint64_t r) { return (volatile float *)(uintptr_t)(r + 0x40); }

static void put_back(void) {
    if (!g_rec) return;
    volatile float *v = speeds(g_rec);
    for (int i = 0; i < SPEEDS; i++)
        if (v[i] == g_set[i]) v[i] = g_own[i];  // (only what is still ours: the data may have been loaded again)
    g_rec = 0;
}

// Each presented frame, on the game's own thread (game.c game_pace_present)
void run_fast_frame(void) {
    static int log_every = -1;  // (test) LARECOMP_LOG_MARIO=<n>: where Mario is, every n frames
    if (log_every < 0) log_every = getenv("LARECOMP_LOG_MARIO") ? atoi(getenv("LARECOMP_LOG_MARIO")) : 0;
    static unsigned frame;
    if (log_every > 0 && frame++ % (unsigned)log_every == 0) {
        extern uint64_t renderer_present_count(void);
        uint64_t a = player_actor();
        const volatile float *p = (const volatile float *)(uintptr_t)(a + 0x30);
        if (a) LOG("[mario] frame %llu at %.3f %.3f %.3f%s\n", (unsigned long long)renderer_present_count(), p[0], p[1],
                   p[2], g_rec ? " (running faster)" : "");
    }
    const int percent = g_settings.run_fast;
    const bool held = percent > 100 && (atomic_load(&g_input_buttons) & BTN_Y_BIT);
    if (!held && !g_rec) return;
    const uint64_t actor = held ? player_actor() : 0;
    const uint64_t rec = actor ? LD64(actor + 0x1000) : 0;
    if (!rec || !rec_ok(rec)) { put_back(); return; }
    if (rec != g_rec) {  // (Y pressed, or another form: the boat, a ride)
        put_back();
        volatile float *v = speeds(rec);
        for (int i = 0; i < SPEEDS; i++)
            if (!(v[i] >= 0 && v[i] < 4)) return;  // (not the record this knows)
        for (int i = 0; i < SPEEDS; i++) g_own[i] = v[i], g_set[i] = v[i] * (float)percent / 100;
        g_rec = rec;
        static unsigned n;
        if (n++ < 20) LOG("[run] Y held: running at %.3f, not %.3f\n", g_set[1], g_own[1]);
    }
    volatile float *v = speeds(g_rec);
    for (int i = 0; i < SPEEDS; i++) v[i] = g_set[i];
}
