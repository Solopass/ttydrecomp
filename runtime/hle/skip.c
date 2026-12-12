// Cutscene skipping (Gameplay tab "Skip cutscenes", on by default; user 2026-12-09: "fast skipping cutscenes").
//
// The game skips 89 of its scenes itself - "+ Skip", helper::evt_skip (romfs script/wld/fld/helper/
// helper_evt_skip.bin), each scene with an abort callback that sets where it ends. The story's other scenes have no
// end to jump to, so here the port offers the game's own prompt in them too and, on +, runs the scene to its end out
// of sight: the screen covered, the sound off, the game's frames as fast as the PC runs them at a fixed step (the 60
// FPS and free-step mods off meanwhile: game.c rt_mod), and A pressed for each line of text, until the cinema bars
// have been gone a moment (or a battle starts, or the area changes). Then the cover lifts where the scene left off.
//
// A scene is the game's cinema bars: sys::IsCinemaOut (0x7000871900) reads a byte at [main + 0x2525098] + 0x203. The
// prompt is the HUD's (ui::hud::SkipOn 0x7000984510: [main + 0x2525050] + 0xb0, shown by 0x70009b704c; SkipOff
// 0x70009845e0 hides its pieces - flag 4 on each part, 1 on two more). The scripts' own wrappers can't be called from
// here (they look up the calling script's context), so the same work is done directly.
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../hle.h"
#include "../rt.h"
#include "../settings.h"
#include "gameflags_battle.h"

#define BTN_A_BIT (1ull << 0)
#define BTN_PLUS_BIT (1ull << 10)

enum { SK_IDLE, SK_OFFERED, SK_COVERING, SK_FAST, SK_HANDOFF, SK_UNCOVERING };
static _Atomic int g_state = SK_IDLE;
static _Atomic bool g_plus;              // (+ pressed since the last frame: input.c's read)
static _Atomic int64_t g_cover_t0;       // (ms: the cover started fading in / out)
static bool g_game_offered;              // the game showed its own prompt in this scene (its own skip then)
static bool g_we_offered;                // ours is up
static int64_t g_bars_on_since;          // ms (0: no bars)
static uint32_t g_frame, g_fast_frames, g_bars_off_frames, g_held_frames;
static int64_t g_held_since;             // ms (0: Mario not held still)
static int64_t g_fast_t0;
static char g_fast_area[32];
static int g_fast_step;

static int64_t ms_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static bool ptr_ok(uint64_t p, uint64_t n) {
    return (p >= HEAP_BASE && p + n <= HEAP_BASE + HEAP_MAX) || (p >= 0x7000000000ull && p + n <= 0x7003000000ull);
}
const char *game_level_name(void);  // (game.c: the area)
int flags_battle_count(void);       // (gameflags.c: the battle's units now)

// The cinema bars: 1 on, 0 off, -1 not known yet
static int cinema(void) {
    uint64_t o = LD64(0x7002525098ull);
    if (!ptr_ok(o, 0x204)) return -1;
    return LD8(o + 0x203) != 0;
}
// Mario held still by the game (player::IsStop, 0x700063f870): the actor named "mario" in the actor list at
// [main + 0x2578e60] (nodes from +0x10, linked at +8, the name the letters at +0x6e8 - strcmp -, the actor at node -
// 0x10); its
// stop state [actor + 0x1028]: +0x3d stopped, +0x3e (not while set). 1 stopped, 0 free, -1 not known
static bool str_is(uint64_t s, const char *want) {
    size_t n = strlen(want);
    if (!ptr_ok(s, n + 1)) return false;
    return !memcmp((const void *)(uintptr_t)s, want, n + 1);
}
static uint64_t g_mario;
uint64_t player_actor(void) {  // (the actor, 0: none - also runfast.c's)
    uint64_t list = LD64(0x7002578e60ull);
    if (!ptr_ok(list, 0x18)) return 0;
    if (g_mario) {  // (the one found before, if it's still in the list's first place it was)
        uint64_t st = ptr_ok(g_mario, 0x1030) ? LD64(g_mario + 0x1028) : 0;
        if (!ptr_ok(st, 0x40) || !str_is(g_mario + 0x10 + 0x6e8, "mario")) g_mario = 0;
    }
    if (!g_mario) {
        uint64_t n = LD64(list + 0x10);
        for (int k = 0; k < 4096 && n && n != list + 8 && ptr_ok(n, 0x700); k++, n = LD64(n + 8))
            if (str_is(n + 0x6e8, "mario")) { g_mario = n - 0x10; break; }
    }
    return g_mario;
}
static int player_stopped(void) {
    if (!player_actor()) return -1;
    uint64_t st = LD64(g_mario + 0x1028);
    if (!ptr_ok(st, 0x40)) return -1;
    return LD8(st + 0x3d) && !LD8(st + 0x3e);
}

static uint64_t prompt_widget(void) {
    uint64_t h = LD64(0x7002525050ull);
    if (!ptr_ok(h, 0xb8)) return 0;
    uint64_t w = LD64(h + 0xb0);
    return ptr_ok(w, 0x1a0) ? w : 0;
}
static void prompt_on(Cpu *c) {
    uint64_t w = prompt_widget();
    if (!w || !c) return;
    Cpu *saved = malloc(sizeof *saved);
    if (!saved) return;
    *saved = *c;
    c->x[0] = w;
    guest_call(c, 0x70009b704c);
    *c = *saved;
    free(saved);
}
static void prompt_off(void) {
    uint64_t w = prompt_widget();
    if (!w) return;
    uint64_t p = LD64(w + 0xd8), e = LD64(w + 0xe0);
    for (int n = 0; p != e && n < 64 && ptr_ok(p, 8); p += 8, n++) {
        uint64_t part = LD64(p);
        if (!ptr_ok(part, 0x10)) continue;
        uint64_t x = LD64(part + 8);
        if (ptr_ok(x, 0x6c)) ST32(x + 0x68, LD32(x + 0x68) | 4);
    }
    for (int k = 0; k < 2; k++) {
        uint64_t x = LD64(w + 0x190 + 8 * k);
        if (ptr_ok(x, 0x6c)) ST32(x + 0x68, LD32(x + 0x68) | 1);
    }
}

// ------------------------------------------------------------------ what the rest of the port asks
// (a new area: its map and HUD load as they would - in real time - before the scene goes fast again; at 8 times the
// speed the harbor's arrival scene got to the HUD's Skip prompt before its layout had loaded, and crashed)
static _Atomic int64_t g_settle_until;
static int64_t ms_now(void);
// The game's files being read (services/fs.c): its loads run on their own threads at their own pace, and a scene's
// script that waits a set time for one - an off-screen scene for the Prologue card - got there first at full speed
// (Offscreen_BlendCaptureTex on a scene not made yet: a crash). While anything was read in the last 200 ms, the
// game runs at its own speed.
_Atomic uint64_t g_romfs_read_ms;
static bool loading(void) { return (uint64_t)ms_now() < g_romfs_read_ms + 200; }
bool skip_fast(void) { return g_state == SK_FAST && ms_now() >= g_settle_until && !loading(); }  // (game.c)
bool skip_muted(void) { int s = g_state; return s == SK_COVERING || s == SK_FAST || s == SK_HANDOFF; }  // (audio.c)
// The cover over the game (0 to 1): runtime/ui/menu.mm draws it, with "Skipping..." while it's up
float skip_cover(void) {
    static int show = -1;  // (test) LARECOMP_SKIP_SHOW=1: no cover - the scene seen as it runs
    if (show < 0) show = getenv("LARECOMP_SKIP_SHOW") != NULL;
    if (show) return 0;
    int s = g_state;
    if (s != SK_COVERING && s != SK_FAST && s != SK_HANDOFF && s != SK_UNCOVERING) return 0;
    if (s == SK_FAST || s == SK_HANDOFF) return 1;
    float t = (float)(ms_now() - g_cover_t0) / (s == SK_COVERING ? 200.0f : 350.0f);
    if (t > 1) t = 1;
    return s == SK_COVERING ? t : 1 - t;
}
// The game's own prompt came up (game.c's hook on ui::hud::SkipOn): this scene is its to skip
void skip_game_offered(void) { g_game_offered = true, g_we_offered = false; }

// The controller as the game reads it (input.c fill_state): + taken while our prompt is up; while a scene runs out
// of sight, the player's buttons and sticks held back and A held 2 frames of every 4 while the scene is on (each line
// of text: a 1-frame press was sometimes missed, 3 is slower); + pressed for the game's own Skip when handing over.
// True when the sticks are to be zeroed too.
static _Atomic bool g_scene_now;           // (this frame: the bars on or Mario held still - skip_frame)
static _Atomic uint32_t g_handoff_frames;  // (frames since the game's own Skip came up)
bool skip_input(uint64_t *b) {
    int s = g_state;
    static bool plus_was;  // (the player's + a read ago: a press is its going down)
    bool plus = (*b & BTN_PLUS_BIT) != 0, down = plus && !plus_was;
    plus_was = plus;
    if (s == SK_OFFERED) {
        if (down) g_plus = true;
        *b &= ~BTN_PLUS_BIT;
        return false;
    }
    if (s == SK_HANDOFF) {  // (the game's own Skip: + pressed for it, a moment after its prompt came up)
        *b = g_handoff_frames >= 20 && g_handoff_frames < 26 ? BTN_PLUS_BIT : 0;
        return true;
    }
    if (s == SK_COVERING || s == SK_FAST) {
        if (s == SK_FAST && down) g_plus = true;  // (+ again: stop here, the cover lifts)
        static int on_f = -1, off_f;  // (test) LARECOMP_SKIP_A=<frames held>,<frames let go>
        if (on_f < 0) {
            on_f = 2, off_f = 2;
            if (getenv("LARECOMP_SKIP_A")) sscanf(getenv("LARECOMP_SKIP_A"), "%d,%d", &on_f, &off_f);
            if (on_f < 1) on_f = 1;
            if (off_f < 1) off_f = 1;
        }
        *b = s == SK_FAST && g_frame % (uint32_t)(on_f + off_f) < (uint32_t)on_f && g_scene_now ? BTN_A_BIT : 0;
        return true;
    }
    return false;
}

// ------------------------------------------------------------------ each frame (game.c game_pace_present)
static void clocks_speed(bool on);
static uint32_t g_load_frames;  // (frames of the run at the game's own speed: loading)
static void finish(const char *why) {
    clocks_speed(false);
    LOG("[skip] %u of the frames at the game's own speed while it loaded\n", g_load_frames);
    char step[64] = "-";
    extern bool flags_story_step(char *, size_t);
    flags_story_step(step, sizeof step);
    extern int flags_story_index(void);
    LOG("[skip] cutscene run to its end (%s): %u frames in %.1f s, area %s -> %s, step %d -> %s\n", why, g_fast_frames,
        (ms_now() - g_fast_t0) / 1000.0, g_fast_area, game_level_name(), g_fast_step, step);
    g_cover_t0 = ms_now();
    g_state = SK_UNCOVERING;
}

// The game's frame clocks ([main + 0x2525028] + 0x20 + 0x38 i, five: the frame number at +8, a speed at +0xc, the
// frame's step at +0x10 in vsyncs; each clock's step its parent's times its own speed - the first is the root):
// while a scene runs out of sight the root goes at g_speed if it's at 1 (and back to 1 after, if the game hasn't set
// a speed of its own meanwhile)
static float g_speed;
static uint8_t g_sped;  // (the clocks set: a bit each)
static void clocks_speed(bool on) {
    uint64_t o = LD64(0x7002525028ull);
    if (!ptr_ok(o, 0x140)) return;
    for (int i = 0; i < 1; i++) {
        volatile float *sp = (volatile float *)(uintptr_t)(o + 0x20 + 0x38 * (uint64_t)i + 0xc);
        if (on && *sp == 1.0f) *sp = g_speed, g_sped |= 1u << i;
        else if (!on && (g_sped & (1u << i)) && *sp == g_speed) *sp = 1.0f;
    }
    if (!on) g_sped = 0;
}

// The opening after New Game - the storybook, Peach in Rogueport, the voyage: areas dmo_* and muj_20 - is all
// scenes, with no play between them
static bool in_opening(void) {
    const char *a = game_level_name();
    return !strncmp(a, "dmo", 3) || !strcmp(a, "muj_20");
}

static bool auto_accept(void) {  // (test) LARECOMP_SKIP_AUTO=1: each offer taken at once, as if + were pressed
    static int on = -1;
    if (on < 0) on = getenv("LARECOMP_SKIP_AUTO") != NULL;
    return on;
}

void skip_frame(Cpu *c) {
    g_frame++;
    int s = g_state, bars = cinema();
    int64_t now = ms_now();
    int held = player_stopped();
    {   // (the log: Mario held still or free - each change)
        static int last_stop = -2;
        static unsigned n_stop;
        int st = held;
        if (st != last_stop && s != SK_FAST && n_stop < 400) {
            n_stop++;
            if (st >= 0) LOG("[state] Mario %s (area %s)\n", st ? "held still" : "free", game_level_name());
        }
        if (s != SK_FAST) last_stop = st;
    }
    static int last_bars = -2;
    static unsigned n_bars;
    if (bars != last_bars && s != SK_FAST && n_bars < 400) {  // (the log: where the player is - a scene or play)
        n_bars++;
        if (bars >= 0) LOG("[state] %s (area %s)\n", bars ? "cutscene" : "cutscene over", game_level_name());
    }
    if (s != SK_FAST) last_bars = bars;
    if (held == 1 && !g_held_since) g_held_since = now;
    if (held != 1) g_held_since = 0;
    if (bars == 1 && !g_bars_on_since) g_bars_on_since = now;
    if (bars != 1 && s != SK_FAST && s != SK_COVERING) g_bars_on_since = 0, g_game_offered = false;
    switch (s) {
    case SK_IDLE: {
        // (a second into a scene the game didn't offer to skip itself: ours. A scene: the cinema bars; in the opening -
        // dmo_00, the storybook and the voyage, mostly without bars - Mario held still too)
        bool opening = in_opening();
        bool scene = (bars == 1 && now - g_bars_on_since > 1000) || (opening && held == 1 && now - g_held_since > 1000);
        if (scene && g_settings.skip_cutscenes && !g_game_offered && flags_battle_count() == 0 && prompt_widget()) {
            g_plus = false;
            prompt_on(c);
            g_we_offered = true;
            g_state = SK_OFFERED;
            static unsigned n;
            if (n++ < 100) LOG("[skip] Skip offered (area %s)\n", game_level_name());
        }
        break;
    }
    case SK_OFFERED: {
        bool opening = in_opening();
        bool scene = bars == 1 || (opening && held == 1);
        if (!scene || g_game_offered || !g_settings.skip_cutscenes || flags_battle_count() > 0) {
            if (g_we_offered && !g_game_offered) prompt_off();
            g_we_offered = false;
            g_state = SK_IDLE;
        } else if (g_plus || auto_accept()) {
            g_plus = false;
            prompt_off();
            g_we_offered = false;
            g_cover_t0 = now;
            g_state = SK_COVERING;
        }
        break;
    }
    case SK_COVERING:
        if (now - g_cover_t0 >= 200) {
            extern int flags_story_index(void);
            snprintf(g_fast_area, sizeof g_fast_area, "%s", game_level_name());
            g_fast_step = flags_story_index();
            g_fast_frames = 0, g_bars_off_frames = 0, g_held_frames = 0, g_fast_t0 = now, g_load_frames = 0;
            g_plus = false;
            if (!g_speed) {  // (test) LARECOMP_SKIP_SPEED=<1 to 8>: the clocks' speed meanwhile
                const char *e = getenv("LARECOMP_SKIP_SPEED");
                g_speed = e ? (float)atof(e) : 4.0f;
                if (!(g_speed >= 1 && g_speed <= 8)) g_speed = 4.0f;
            }
            g_state = SK_FAST;
            LOG("[skip] running the cutscene to its end (area %s, step %d)\n", g_fast_area, g_fast_step);
        }
        break;
    case SK_FAST: {
        clocks_speed(now >= g_settle_until && !loading());
        if (loading() || now < g_settle_until) g_load_frames++;
        // (on through the scene's parts - the bars come and go, Mario held still between them - until neither for 1.5
        // s of the game's time; a hold without bars past 10 s, outside the opening, is the game's to play)
        bool opening = in_opening();
        g_fast_frames++;
        g_bars_off_frames = bars == 1 || held == 1 ? 0 : g_bars_off_frames + 1;
        g_held_frames = bars != 1 && held == 1 && !opening ? g_held_frames + 1 : 0;
        // (the opening's parts have no play between them: one skip carries on to Rogueport's harbor. A new area - a
        // scene going on in the next map - gets 3 s of the game's time to bring its bars in.)
        static char area[32];
        static uint32_t grace;
        if (strcmp(area, game_level_name())) {
            if (area[0] && g_fast_frames > 1) g_settle_until = now + 1500, clocks_speed(false);
            snprintf(area, sizeof area, "%s", game_level_name()), grace = 90;
        }
        if (grace) grace--;
        if (g_game_offered) {  // (a scene the game skips itself: + for it, the cover kept up)
            clocks_speed(false);
            g_handoff_frames = 0;
            g_state = SK_HANDOFF;
            LOG("[skip] the game's own Skip came up (area %s): pressing + for it\n", game_level_name());
        } else if (!opening && !grace && g_bars_off_frames >= 45) finish("the scene over");
        else if (g_held_frames >= 300) finish("Mario held still without the cinema bars for 10 s");
        else if (flags_battle_count() > 0) finish("a battle");
        else if (g_plus) g_plus = false, finish("+ pressed again");
        else if (g_fast_frames > 30 * 60 * 5) finish("5 minutes of the game's time");
        break;
    }
    case SK_HANDOFF:
        g_handoff_frames++;
        g_bars_off_frames = bars == 1 || held == 1 ? 0 : g_bars_off_frames + 1;
        if (g_handoff_frames > 30 && g_bars_off_frames >= 45) finish("the game's own skip done");
        else if (g_handoff_frames > 30 * 20) finish("20 s after the game's own Skip");
        break;
    case SK_UNCOVERING:
        if (now - g_cover_t0 >= 350) g_state = SK_IDLE, g_bars_on_since = bars == 1 ? now : 0, g_held_since = held == 1 ? now : 0;
        break;
    }
    g_scene_now = bars == 1 || held == 1;
}

RT_ON_RESET(skip_reset) {  // (back to the title screen)
    g_state = SK_IDLE;
    g_game_offered = g_we_offered = false;
    g_bars_on_since = 0;
}
