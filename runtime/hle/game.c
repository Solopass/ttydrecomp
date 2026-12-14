// What the runtime asks about the running game: the renderers' frame logs, frame pacing and the window's framing.
// Paper Mario: The Thousand-Year Door's main has no symbols of its own (57 exports): its hooks are found by address
// in v1.0.1 (build id 0EFFE4AF1DEC3A79) as they're worked out. Until then many answers here are the neutral ones -
// never "in play". Fl4sh's mods are built in (rt_mod), and the Cheats tab's 999 writes Mario's belongings each frame.
// Paper Mario: The Origami King runs on the same engine: several hooks here are that port's (OrigamiRecomp) at TTYD's
// addresses - the frame steps above 60 FPS, the 2D cameras.
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>

#include "../hle.h"
#include "../kernel.h"
#include "../platform.h"
#include "../settings.h"
#include "pouch_stack.h"
#include "atmocheats.h"

int g_start_screen;  // runtime/ui/launcher.mm: the start screen is up - before the first boot nothing is loaded

// Current area, for the logs ("-": none yet): the map the player is in, as the game keeps its name - a C++ string in
// the object [main + 0x2525018] holds, at +0xdd0 ("tou_04" in Glitz Pit's hallway, "tou_03" through its door, in the
// arena; empty on the title screen). There, the name in main's bss at main + 0x25a0920, which is the map an area was
// entered by ("dmo_00", the title's demo) and stays so through its doors. Both found 2026-12-02 with LARECOMP_MEMSCAN
// str: / ptr:. Not the files it reads: entering an area, the remake reads every room's collision and model (Glitz
// Pit: tou_02 to tou_11 at once). Each change is a [state] line, with the region its name's first three letters stand
// for (gor_01 is Rogueport's square), named as the game does (msg/<language>/global.msbt menu_monosiri_*).
// game_pace_present looks each frame.
static char g_area[2][32] = {"-", "-"};
static _Atomic int g_area_cur;
const char *game_level_name(void) { return g_area[g_area_cur]; }

static const char *region_name(const char *map) {
    static const char *const regions[][2] = {
        {"aaa", "Mario's house"}, {"aji", "X-Naut Fortress"}, {"bom", "Fahr Outpost"}, {"dou", "Pirate's Grotto"},
        {"eki", "Riverside Station"}, {"gon", "Hooktail Castle"}, {"gor", "Rogueport"}, {"gra", "Twilight Trail"},
        {"hei", "Petal Meadows"}, {"hom", "Riverside Station"}, {"jin", "Creepy Steeple"},
        {"jon", "Pit of 100 Trials"}, {"kpa", "Playing as Bowser"}, {"las", "Palace of Shadow"}, {"moo", "The Moon"},
        {"mri", "The Great Tree"}, {"muj", "Keelhaul Key"}, {"nok", "Petalburg"}, {"pik", "Poshley Heights"},
        {"rsh", "Excess Express"}, {"tik", "Rogueport Underground"}, {"tou", "Glitz Pit"}, {"usu", "Twilight Town"},
        {"win", "Boggly Woods"}, {"yuu", "Pianta Parlor"},
    };
    if (!strcmp(map, "tou_00") || !strcmp(map, "tou_01")) return "Glitzville";  // (the town outside the Glitz Pit)
    for (unsigned i = 0; i < sizeof regions / sizeof regions[0]; i++)
        if (!strncmp(map, regions[i][0], 3) && map[3] == '_') return regions[i][1];
    return NULL;
}

// A map name of up to 16 letters at m, ended by a zero (0: not one)
static int map_name(const volatile char *m, char out[17]) {
    int n = 0;
    while (n < 16 && m[n] > 0x20 && m[n] < 0x7f) out[n] = m[n], n++;
    if (n < 16 && m[n]) n = 0;  // (not a name: something else there)
    out[n] = 0;
    return n;
}

static void area_frame(void) {
    char now[17];
    int n = 0;
    uint64_t o = *(volatile uint64_t *)(uintptr_t)(MAIN_BASE + 0x2525018);
    if (o >= HEAP_BASE && o + 0xdd0 + 24 <= HEAP_BASE + HEAP_MAX) {
        const volatile uint8_t *s = (const volatile uint8_t *)(uintptr_t)(o + 0xdd0);
        if (!(s[0] & 1) && s[0] >> 1 <= 16)  // (libc++'s short string: its length times 2, then the letters)
            n = map_name((const volatile char *)(s + 1), now);
    }
    // (the field map's name is cleared for a battle: keep the area it's fought in - the fallback below is the map the
    // area was entered by, dmo_00 for a new game - and wait a moment for the battle's units before trusting it)
    static int64_t empty_since;
    if (n) empty_since = 0;
    else if (strcmp(g_area[g_area_cur], "-") && strncmp(g_area[g_area_cur], "dmo", 3)) {
        extern int flags_battle_count(void);  // (runtime/hle/gameflags.c)
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        int64_t ms = (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
        if (flags_battle_count() > 0) { empty_since = ms; return; }
        if (!empty_since) empty_since = ms;
        if (ms - empty_since < 1500) return;
    }
    if (!n) n = map_name((const volatile char *)(uintptr_t)(MAIN_BASE + 0x25a0920), now);
    if (!n) snprintf(now, sizeof now, "-");
    int cur = g_area_cur;
    if (!strcmp(g_area[cur], now)) return;
    snprintf(g_area[!cur], sizeof g_area[0], "%s", now);
    g_area_cur = !cur;
    const char *region = region_name(now);
    LOG("[state] area %s%s%s%s\n", now, region ? " (" : "", region ? region : "", region ? ")" : "");
}

// Where the player is, in words: the area's region ("Glitz Pit", empty for a map without a name) and the story's
// chapter ("Chapter 3"). For the Discord status and RetroAchievements' presence, which ask on threads of their own: the
// game's thread reads them twice a second, since the game's memory goes away under any other thread when it reboots.
static pthread_mutex_t g_place_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { bool in_game; char region[32], chapter[16]; } g_place;

static void place_frame(void) {
    static uint64_t next;
    uint64_t now = plat_now_ns();
    if (now < next) return;
    next = now + 500000000ull;
    extern bool flags_story_step(char *out, size_t cap);  // (runtime/hle/gameflags.c: "STG3_31")
    const char *map = game_level_name(), *region = region_name(map);
    bool in_game = strcmp(map, "-") && strncmp(map, "dmo", 3);  // (dmo_00: the title screen)
    char step[64], chapter[16] = "";
    if (in_game && flags_story_step(step, sizeof step) && !strncmp(step, "STG", 3) && step[3] >= '0' &&
        step[3] <= '9') {
        int c = step[3] - '0';
        if (c == 0 || c == 9) snprintf(chapter, sizeof chapter, "%s", c ? "Epilogue" : "Prologue");
        else snprintf(chapter, sizeof chapter, "Chapter %d", c);
    }
    pthread_mutex_lock(&g_place_lock);
    g_place.in_game = in_game;
    snprintf(g_place.region, sizeof g_place.region, "%s", in_game && region ? region : "");
    snprintf(g_place.chapter, sizeof g_place.chapter, "%s", chapter);
    pthread_mutex_unlock(&g_place_lock);
}

// From any thread; false on the title screen and before a map is loaded (both are empty then)
bool game_place(char *region, size_t rcap, char *chapter, size_t ccap) {
    pthread_mutex_lock(&g_place_lock);
    bool in_game = g_place.in_game;
    snprintf(region, rcap, "%s", g_place.region);
    snprintf(chapter, ccap, "%s", g_place.chapter);
    pthread_mutex_unlock(&g_place_lock);
    return in_game;
}

// The same in one line, for RetroAchievements (runtime/retroach.c): "Glitz Pit, Chapter 3"
bool game_presence(char *out, size_t cap) {
    char region[32], chapter[16];
    if (!game_place(region, sizeof region, chapter, sizeof chapter)) return false;
    if (!region[0] && !chapter[0]) snprintf(out, cap, "In the game");
    else snprintf(out, cap, "%s%s%s", region, region[0] && chapter[0] ? ", " : "", chapter);
    return true;
}

RT_ON_RESET(area_reset) {  // (a reboot: back to the title screen, no map yet)
    snprintf(g_area[!g_area_cur], sizeof g_area[0], "-");
    g_area_cur = !g_area_cur;
    pthread_mutex_lock(&g_place_lock);
    memset(&g_place, 0, sizeof g_place);
    pthread_mutex_unlock(&g_place_lock);
}

// Frame rate (Video tab "Frame rate", LARECOMP_FPS): the game's frames per second - 30, its own; 60 with Fl4sh's
// 60 FPS mod built in (rt_mod MOD_FPS60: the game presents every vsync and steps its world one 60 Hz vsync a frame);
// 90, 120 or 144 (MOD_FPS_FREE too: its step the time since the last frame, a fraction of a vsync, and
// game_pace_present paces the frames at that rate - as Origami King's port, the same engine).
static bool fps_valid(int f) { return f == 30 || f == 60 || f == 90 || f == 120 || f == 144; }
int game_frame_rate(void) {
    static int env = -2;
    if (env == -2) {
        int e = getenv("LARECOMP_FPS") ? atoi(getenv("LARECOMP_FPS")) : -1;
        env = fps_valid(e) ? e : -1;
    }
    return env > 0 ? env : fps_valid(g_settings.frame_rate) ? g_settings.frame_rate : 30;
}

// Fl4sh's mods for this game (Fl4sh9174, GameBanana 515215), built in: tools/patches.py VARIANTS puts each mod's
// instructions in the game's code beside the game's own, and the game runs the mod's while this says so - checked
// each time, so a setting applies at once. The ids are patches.py's MOD_*.
enum { MOD_FPS60 = 1, MOD_LOD, MOD_LIGHT, MOD_TEXT, MOD_NO_COLOR_FILTER, MOD_NO_SHARPEN, MOD_SUPERGUARD, MOD_FPS_FREE,
       MOD_RES, MOD_RES4K, MOD_RES720, MOD_RES1440, MOD_RES3440, MOD_RES8K, MOD_N };
// The instructions those mods put in the game's code (as tools/patches.py VARIANTS has them): a mod folder in mods/
// whose code patches are all among these turns their mods on (runtime/mods.c mods_code_mask) - Lighting Fix V3 only
// that way, as it needs its own lamp files too (its code alone took the light off Glitz Pit's hallway walls).
static const struct { uint64_t addr; uint32_t word; int id; } known_patches[] = {
    {0x7000204740, 0x52800035, MOD_FPS60}, {0x70002e77d0, 0x1a88c108, MOD_FPS60}, {0x700059b864, 0x72a820a8, MOD_FPS60},
    {0x700020451c, 0x1e35d000, MOD_LOD},
    {0x700037ccd8, 0x52ad8388, MOD_LIGHT}, {0x700037cce8, 0xb9000308, MOD_LIGHT}, {0x7000375dc8, 0xaa1f03e9, MOD_LIGHT},
    {0x70002967c8, 0x1e211000, MOD_TEXT}, {0x7000299ed4, 0x52800020, MOD_TEXT},
    {0x700032d74c, 0xd503201f, MOD_NO_COLOR_FILTER}, {0x7000385084, 0x528000a3, MOD_NO_SHARPEN},
    {0x700072472c, 0x528000b4, MOD_SUPERGUARD},
    {0x700030eecc, 0x52808709, MOD_RES}, {0x700030eed0, 0x5280f008, MOD_RES}, {0x700030f044, 0x52808709, MOD_RES},
    {0x700030f048, 0x5280f008, MOD_RES}, {0x700030ee84, 0x5280f009, MOD_RES}, {0x700030ee90, 0x5280870a, MOD_RES},
    {0x700030ef80, 0x5280f009, MOD_RES}, {0x700030ef8c, 0x5280870a, MOD_RES}, {0x700030ede0, 0x52805a09, MOD_RES},
    {0x700030ede4, 0x5280a008, MOD_RES}, {0x700030f080, 0x52805a09, MOD_RES}, {0x700030f084, 0x5280a008, MOD_RES},
    {0x700030ed98, 0x5280a009, MOD_RES}, {0x700030eda4, 0x52805a0a, MOD_RES}, {0x700030effc, 0x5280a009, MOD_RES},
    {0x700030f008, 0x52805a0a, MOD_RES},
};
int rt_known_patch(uint64_t addr, uint32_t word) {
    for (unsigned i = 0; i < sizeof known_patches / sizeof known_patches[0]; i++)
        if (known_patches[i].addr == addr && known_patches[i].word == word) return known_patches[i].id;
    return 0;
}

int rt_pouch_20_start(void) { return g_settings.pouch_20_start ? 1 : 0; }

// The game's own resolution (Video: Game resolution, GAME_RES_*) as this run started: the game sizes its targets once,
// and a change halfway would mix sizes - the setting applies from the next start
int game_resolution(void) {
    static int at_start = -1;
    if (at_start < 0) at_start = g_settings.mod_res;
    return at_start;
}

// The game's light lists - a 2 KB list of the lights on each 16 x 16 tile of its 3D image, which its compute shaders
// fill - are two buffers of 0xff0000 bytes in its 61 MB graphics memory pool: 120 x 68 tiles, 1920 x 1080's. Fl4sh's
// bigger resolutions draw more tiles (3840 x 2160: 240 x 135), and the lists ran on ~50 MB past each buffer, over what
// follows it in the pool - the Save Block's shadow volume among it, two corners of its box broken: the shadow, meant
// for everything under the block, fell on part of Mario as a black triangle (user's Steam clip, 2026-12-03). The
// buffers are as big as the tiles need instead, the pool bigger by the difference (tools/patches.py).
uint64_t rt_light_list_size(void) {
    static uint64_t size;
    if (!size) {
        extern uint32_t mods_code_mask(void);
        int r = game_resolution();
        uint32_t m = mods_code_mask();  // (or a mod folder's code patches: the biggest size on)
        int w = 1920, h = 1080;
        if (r == GAME_RES_8K || (m & 1u << MOD_RES8K)) w = 7680, h = 4320;
        else if (r == GAME_RES_4K || (m & 1u << MOD_RES4K)) w = 3840, h = 2160;
        else if (r == GAME_RES_3440 || (m & 1u << MOD_RES3440)) w = 3440, h = 1440;
        else if (r == GAME_RES_1440 || (m & 1u << MOD_RES1440)) w = 2560, h = 1440;
        uint64_t need = (uint64_t)((w + 15) / 16) * (uint64_t)((h + 15) / 16) * 2048;
        size = need > 0xff0000 ? need : 0xff0000;
        LOG("[mods] light lists: %llu tiles, two buffers of %#llx bytes\n", (unsigned long long)(size / 2048),
            (unsigned long long)size);
    }
    return size;
}

int rt_mod(int id) {
    static _Atomic int seen;  // (each mod's first look, logged: the game reached that code)
    int on;
    extern uint32_t mods_code_mask(void);
    switch (id) {
    // (a cutscene run to its end out of sight - runtime/hle/skip.c - steps 2 vsyncs a frame, whatever the rate)
    case MOD_FPS60: { extern bool skip_fast(void); on = game_frame_rate() >= 60 && !skip_fast(); break; }
    case MOD_FPS_FREE: { extern bool skip_fast(void); on = game_frame_rate() > 60 && !skip_fast(); break; }
    case MOD_LOD: on = g_settings.mod_lod; break;
    case MOD_LIGHT: on = g_settings.mod_light_fix; break;  // (settings file only: see known_patches)
    case MOD_TEXT: {  // (60 FPS alone halves the text speed; a scene run out of sight: each line done at A)
        extern bool skip_fast(void);
        on = g_settings.fast_text || game_frame_rate() >= 60 || skip_fast();
        break;
    }
    case MOD_NO_COLOR_FILTER: on = !g_settings.color_filter; break;
    case MOD_NO_SHARPEN: on = !g_settings.sharpening; break;
    case MOD_SUPERGUARD: on = g_settings.easy_superguard; break;
    case MOD_RES: on = game_resolution() == GAME_RES_1080; break;
    case MOD_RES4K: on = game_resolution() == GAME_RES_4K; break;
    case MOD_RES720: on = game_resolution() == GAME_RES_720; break;
    case MOD_RES1440: on = game_resolution() == GAME_RES_1440; break;
    case MOD_RES3440: on = game_resolution() == GAME_RES_3440; break;
    case MOD_RES8K: on = game_resolution() == GAME_RES_8K; break;
    default: return 0;
    }
    if (mods_code_mask() & (1u << id)) on = 1;  // (a mod folder's code patches)
    if (!(seen & (1 << id))) {
        static const char *const names[MOD_N] = {"", "60 FPS", "level of detail", "lighting fix", "faster text",
                                                 "color filter off", "sharpening off", "easy Superguard",
                                                 "frame step as measured (above 60 FPS)", "1920x1080",
                                                 "3840x2160", "1280x720", "2560x1440", "3440x1440", "7680x4320"};
        seen |= 1 << id;
        LOG("[mods] built-in %s: the game's code reached, %s\n", names[id], on ? "on" : "off");
    }
    return on;
}

// The 60 FPS mod's game file change (services/fs.c builtin_file_changes, when the game opens its RomFS): the party's
// battle moves' timings for 60 frames a second - ten counts of 3 frames made 1, one rate of 0.8 made 45.56 - words of
// the game's own file (decompressed), each checked against what it was.
static const RtWordChange fps60_party[] = {
    {0x19d0, 3, 1}, {0x2678, 3, 1}, {0x35a8, 3, 1}, {0x46b4, 0x3f4ccccd, 0x423638e4}, {0x4760, 3, 1}, {0x6338, 3, 1},
    {0x65c0, 3, 1}, {0x6848, 3, 1}, {0x6ad0, 3, 1}, {0x6d58, 3, 1}, {0x74f0, 3, 1},
};
int rt_file_changes(const char *path, const RtWordChange **out) {
    while (*path == '/') path++;
    if (game_frame_rate() >= 60 && !strcmp(path, "data/battle/weapon/data_battle_weapon_party.elf.zst")) {
        *out = fps60_party;
        return (int)(sizeof fps60_party / sizeof fps60_party[0]);
    }
    return 0;
}

// Whole frame steps (tools/patches.py WHOLE_STEP_SITES): the game's clocks (the frame-step object [main + 0x2525028]:
// five at +0x20, +0x58, +0x90, +0xc8, +0x100, each with the frame number at +8, a speed at +0xc and the frame's step
// at +0x10, in 60 Hz vsyncs) give a step of 2 at 30 FPS and 1 at 60, and some timers take it as a whole number
// (`fcvtzs`). Above 60 FPS the step is a fraction (0.5 at 120) and that whole number 0 - they stood still. There, each
// clock's steps add up from frame to frame and each frame's whole ones are given (at 120: 0, 1, 0, 1, ...; one sum per
// clock and frame, the same to every reader of it that frame). At 30 and 60 FPS the game's own number, as it was.
// (Origami King's port found these first: its runtime/hle/game.c.)
int32_t rt_whole_steps(uint64_t key, float step, uint64_t site) {
    int32_t own = step != step ? 0 : step >= 2147483647.0f ? INT32_MAX : step <= -2147483648.0f ? INT32_MIN
                : (int32_t)step;
    static int off = -1;  // (test) LARECOMP_NO_WHOLE_STEPS=1: the game's own number, to compare
    if (off < 0) off = getenv("LARECOMP_NO_WHOLE_STEPS") != NULL;
    static _Atomic uint32_t seen;  // (each site's first use, logged with the frame rate: where the timers run; 32 at most)
    {
        static const uint64_t sites[] = {0x70002bd408, 0x7000526450, 0x70006b107c, 0x700099367c, 0x70009936ec,
                                         0x70006a2910, 0x7000275634, 0x700049fc2c, 0x700049fcc4, 0x700049fd88,
                                         0x700049fe40, 0x700049fe84, 0x700049ff3c, 0x700049ffe4, 0x70004a031c,
                                         0x7000a62484, 0x7000a70034, 0x7000316e80};
        for (unsigned s = 0; s < sizeof sites / sizeof sites[0]; s++)
            if (sites[s] == site && !(atomic_fetch_or(&seen, 1u << s) & (1u << s)))
                LOG("[steps] whole-step site %llx first used (%s, step %.3f, area %s)\n", (unsigned long long)site,
                    rt_mod(MOD_FPS_FREE) ? "steps added up" : "the game's own", (double)step, game_level_name());
    }
    if (off || !(step >= 0 && step < 1000) || !rt_mod(MOD_FPS_FREE)) return own;
    static struct { uint64_t key; uint32_t frame; float acc; int32_t whole; } slot[32];
    uint32_t frame = *(volatile uint32_t *)(uintptr_t)(MAIN_BASE + 0x2520810);  // (the game's frame number)
    unsigned i = 0;
    while (i < 32 && slot[i].key && slot[i].key != key) i++;
    if (i == 32) return own;
    if (!slot[i].key) slot[i].key = key, slot[i].frame = frame - 1;
    if (slot[i].frame != frame) {
        slot[i].frame = frame;
        slot[i].acc += step;
        slot[i].whole = (int32_t)slot[i].acc;
        slot[i].acc -= (float)slot[i].whole;
        static int log = -1;  // (test) LARECOMP_LOG_STEPS=1: each clock's sums, every 1000 of its frames
        if (log < 0) log = getenv("LARECOMP_LOG_STEPS") != NULL;
        if (log) {
            static struct { uint32_t frames; double steps; uint64_t whole, ns0; } sum[32];
            if (!sum[i].frames) sum[i].ns0 = plat_now_ns();
            sum[i].frames++, sum[i].steps += step, sum[i].whole += (uint64_t)slot[i].whole;
            if (sum[i].frames == 1000) {
                double s = (plat_now_ns() - sum[i].ns0) / 1e9;
                LOG("[steps] clock %llx: %u frames in %.2f s, steps %.1f, whole %llu (%.1f a second)\n",
                    (unsigned long long)key, sum[i].frames, s, sum[i].steps, (unsigned long long)sum[i].whole,
                    sum[i].whole / s);
                sum[i].frames = 0, sum[i].steps = 0, sum[i].whole = 0;
            }
        }
    }
    return slot[i].whole;
}

// The GameCube-style pad's key repeat (tools/patches.py PAD_REPEAT_LOADS): its counters count 30-FPS frames, not
// calls. A counter's value as loaded before the game's `subs #1`: + 1 - the 30-FPS frames this game frame (clock 0's
// step, in 60 Hz vsyncs, halved and added up from frame to frame; one sum a frame for both counters), never past the
// counter, so it still stops at 0 and the game repeats the key there. A counter at 0 or below (no key held) as it was.
uint32_t rt_pad_repeat_load(uint32_t v) {
    static uint32_t frame_seen;
    static float acc;
    static int32_t ticks = 1;
    uint32_t frame = *(volatile uint32_t *)(uintptr_t)(MAIN_BASE + 0x2520810);  // (the game's frame number)
    if (frame != frame_seen) {
        frame_seen = frame;
        uint64_t o = *(volatile uint64_t *)(uintptr_t)(MAIN_BASE + 0x2525028);
        float step = o >= HEAP_BASE && o < HEAP_BASE + HEAP_MAX ? *(volatile float *)(uintptr_t)(o + 0x30) : 2.0f;
        if (!(step > 0 && step < 1000)) step = 2.0f;
        acc += step * 0.5f;
        ticks = (int32_t)acc;
        acc -= (float)ticks;
    }
    int32_t n = (int32_t)v;
    if (n <= 0) return v;
    int32_t t = ticks < n ? ticks : n;
    return (uint32_t)(n + 1 - t);
}

// Characters' vertical motion (tools/patches.py _vmotion, 0x70005050ec's loop): the motion at st (+4 speed, +8, +0xc
// and +0x10 its changes, +0x14 the counter in vsyncs, +0x20 a scale), n > 0 passes (the step, or twice it), mode bit 0
// a constant speed. Each pass a vsync: the counter + 1, the speed changed on entering an odd one, the speed times the
// scale added; a last partial pass (above 60 FPS) by its fraction, split where it enters a new vsync. Returns the
// distance.
float rt_vmotion(uint64_t st, float n, uint32_t mode) {
    float *v = (float *)(uintptr_t)(st + 4), *acc = (float *)(uintptr_t)(st + 8), *jerk = (float *)(uintptr_t)(st + 0xc);
    float *count = (float *)(uintptr_t)(st + 0x14);
    float scale = *(float *)(uintptr_t)(st + 0x20), dy = 0;
    if (!(n < 1000)) n = 1000;  // (as the game's loop would end, near enough)
    if (mode & 1) {  // (a constant speed)
        float sv = scale * *v;
        for (; n > 0; n -= 1) {
            float d = n < 1 ? sv * n : sv;  // (separate from the sum: no fused multiply-add, the game's rounding)
            dy = d + dy;
        }
        return dy;
    }
    float k = *count, snap = *(float *)(uintptr_t)(st + 0x10);
    for (; n > 0; n -= 1) {
        float f = n < 1 ? n : 1, k1 = k + f;
        int32_t in0 = (int32_t)ceilf(k), in1 = (int32_t)ceilf(k1);  // (the vsync the counter is in: entered a new one?)
        if (in1 > in0) {
            float pre = (float)in0 - k;  // (the pass's part still in the vsync before, at its speed: 0 at whole steps)
            if (pre > 0) {
                float d = scale * *v;
                d *= pre;
                dy = d + dy;
                f -= pre;
            }
            if (in1 & 1) {
                float j = snap + *jerk, a = j + *acc;
                *jerk = j, *acc = a, *v = a + *v;
            }
        }
        float d = scale * *v;
        if (f < 1) d *= f;
        dy = d + dy;
        k = k1;
    }
    *count = k;
    return dy;
}

// Cheats tab "999 of everything" (Fl4sh's 999+ Everything): each frame, through the game's pointer to Mario's
// belongings (main + 0x2525040), 999 coins, BP, Star Pieces and Pianta coins and 99 Star Points and Shine Sprites.
static void cheat_999(void) {
    if (!g_settings.cheat_999) return;
    uint64_t p = *(volatile uint64_t *)(uintptr_t)(0x7000000000ull + 0x2525040);
    if (p < HEAP_BASE || p >= HEAP_BASE + HEAP_MAX - 0x6000) return;  // (not made yet: the title screen)
    static const struct { uint32_t off; uint16_t v; } w[] = {
        {0x20, 999}, {0x3c, 999}, {0x3e, 99}, {0x42, 999}, {0x44, 99}, {0x54e0, 999}};
    for (unsigned i = 0; i < sizeof w / sizeof w[0]; i++) *(volatile uint16_t *)(uintptr_t)(p + w[i].off) = w[i].v;
}

// The simulation's stats (runtime/nvn/vulkan/exec.c renderer_stats): not hooked yet, so presented frames stand in
static _Atomic uint64_t g_ticks_total, g_sim_ns;
uint64_t game_ticks_total(void) { return g_ticks_total; }
uint64_t game_sim_ns(void) { return g_sim_ns; }

// The update thread's work per frame (the FPS overlay: runtime/nvn/vulkan/exec.c vk_pace_frame): not known yet
uint64_t game_update_busy_ns(void) { return 0; }

// The Switch presents at the display's vsync times the window's present interval and blocks until then; the host
// waits for the frame's deadline the same way (runtime/nvn/objects.c nvnQueuePresentTexture). A frame later than a
// few periods starts the schedule over instead of rushing to catch up. The present is also the game's one known
// per-frame point on its own thread: the mods' Atmosphere cheats run there (runtime/hle/atmocheats.c).
void game_pace_present(Cpu *c, int interval) {
    static int once;
    if (!once++) {
        extern KThread *kernel_current_thread(void);
        KThread *t = kernel_current_thread();
        LOG("[pace] frames presented by thread %x\n", t ? t->handle : 0);
    }
    atmo_cheats_frame();
    cheat_999();
    { extern void run_fast_frame(void); run_fast_frame(); }  // (holding Y runs faster: runtime/hle/runfast.c)
    rt_pouch_tick();
    area_frame();
    place_frame();
    { extern void achievements_ttyd_frame(void); achievements_ttyd_frame(); }  // (runtime/hle/achievements.c)
    extern void skip_frame(Cpu *c);  // (cutscene skipping: runtime/hle/skip.c)
    extern bool skip_fast(void);
    skip_frame(c);
    {   // (test) LARECOMP_MEMSCAN: runtime/hle/memscan.c
        extern void memscan_frame(uint64_t);
        extern uint64_t renderer_present_count(void);
        memscan_frame(renderer_present_count());
        extern void flags_debug_frame(uint64_t);  // (test) LARECOMP_DUMP_FLAGS: runtime/hle/gameflags.c
        flags_debug_frame(renderer_present_count());
    }
    // (the Switch's display: 60 Hz; the game presents every second vsync, or every one with the 60 FPS mod. Before
    // 2026-11-29 the vsync rate was the Frame rate setting, so 90 and 120 sped the whole game up. Above 60 the game
    // steps its world by the time each frame took - MOD_FPS_FREE - so the frames are paced at that rate.)
    static uint64_t next;
    int fps = game_frame_rate();
    static int log_steps = -1;  // (test) LARECOMP_LOG_STEPS=1: the game's frame steps (clock 0's, in vsyncs), how even
    if (log_steps < 0) log_steps = getenv("LARECOMP_LOG_STEPS") != NULL;
    if (log_steps) {
        uint64_t o = *(volatile uint64_t *)(uintptr_t)(MAIN_BASE + 0x2525028);
        if (o >= HEAP_BASE && o < HEAP_BASE + HEAP_MAX) {
            static uint32_t n, off25, off50;
            static double sum;
            static uint64_t t0;
            static float lo = 1e9f, hi;
            float s = *(volatile float *)(uintptr_t)(o + 0x30);
            float want = 60.0f / (fps > 60 ? fps : 60 / (interval > 0 ? interval : 1));
            if (!n) t0 = plat_now_ns();
            n++, sum += s;
            if (s < lo) lo = s;
            if (s > hi) hi = s;
            if (s < want * 0.75f || s > want * 1.25f) off25++;
            if (s < want * 0.5f || s > want * 1.5f) off50++;
            if (n == 1200) {
                double secs = (plat_now_ns() - t0) / 1e9;
                LOG("[steps] frame steps: %u in %.2f s, mean %.3f (want %.3f), %.3f to %.3f, %.1f vsyncs a second, "
                    "%u off by over 25%%, %u by over 50%%\n", n, secs, sum / n, (double)want, (double)lo, (double)hi,
                    sum / secs, off25, off50);
                n = off25 = off50 = 0, sum = 0, lo = 1e9f, hi = 0;
            }
        }
    }
    uint64_t period = fps > 60 ? (uint64_t)(1e9 / fps) : (uint64_t)(1e9 * (interval > 0 ? interval : 1) / 60);
    {   // (test) LARECOMP_TEST_SPEED=<n>: frames n times as often - the game n times as fast below 60 FPS, for long
        // scripted runs (its frames step by a fixed time there); its audio and movies don't follow
        static double speed = -1;
        if (speed < 0) speed = getenv("LARECOMP_TEST_SPEED") ? atof(getenv("LARECOMP_TEST_SPEED")) : 0;
        if (speed > 1 && speed <= 16) period = (uint64_t)(period / speed);
    }
    if (skip_fast()) period = 0;  // (a cutscene run to its end out of sight: as fast as the frames come)
    {   // (debug) LARECOMP_WATCH_STEP=<present no.>: from then on, which code reads clock 1's step (the frame-step object
        // + 0x68), all five clocks - dispatch.c's page watch, each function + offset logged once ([watch])
        static long at = -2;
        if (at == -2) at = getenv("LARECOMP_WATCH_STEP") ? atol(getenv("LARECOMP_WATCH_STEP")) : -1;
        extern uint64_t renderer_present_count(void);
        uint64_t o = *(volatile uint64_t *)(uintptr_t)(MAIN_BASE + 0x2525028);
        if (at >= 0 && renderer_present_count() >= (uint64_t)at && o >= HEAP_BASE && o < HEAP_BASE + HEAP_MAX) {
            extern uint64_t g_watch_lo, g_watch_hi;
            extern void watch_arm(void);
            g_watch_lo = o + 0x20, g_watch_hi = o + 0x138;  // (all five clocks)
            watch_arm();
            LOG("[watch] the clocks at %llx\n", (unsigned long long)g_watch_lo);
            at = -1;
        }
    }
    {   // (debug) LARECOMP_QUANT_CLOCK=<i>: clock i's speed 0 and 2 on alternate frames (whole steps at 120 FPS) - which
        // clock a whole-step use rides on
        static int q = -2;
        if (q == -2) q = getenv("LARECOMP_QUANT_CLOCK") ? atoi(getenv("LARECOMP_QUANT_CLOCK")) : -1;
        uint64_t o = *(volatile uint64_t *)(uintptr_t)(MAIN_BASE + 0x2525028);
        if (q >= 0 && q < 5 && o >= HEAP_BASE && o < HEAP_BASE + HEAP_MAX) {
            static uint32_t n;
            *(volatile float *)(uintptr_t)(o + 0x20 + 0x38 * (uint64_t)q + 0xc) = (++n & 1) ? 2.0f : 0.0f;
        }
    }
    uint64_t now = plat_now_ns();
    if (!next || now > next + 4 * period) next = now;
    else plat_sleep_until_ns(next);
    // (idle, not work: the frame pacing's busy time - runtime/nvn/vulkan/exec.c vk_pace_frame - leaves it out)
    extern __thread uint64_t g_blocked_ns;
    g_blocked_ns += plat_now_ns() - now;
    next += period;
    g_ticks_total++;
    g_sim_ns += period;
}

// (Prime's cutscene skipping: none here - TTYD's own skip below)
int rt_skip_cinematics(void) { return 0; }

// The game's own "+ Skip" prompt, logged: each time a scene offers it, a [skip] line with the area. The scripts run
// their skippable scenes through helper::evt_skip (romfs script/wld/fld/helper/helper_evt_skip.bin; every map script
// imports it): a scene with an abort callback (89 of them: boss scenes, ship / blimp / train / gondola trips, the
// inn, cooking results, Glitz Pit match openings, the Game Over scene...) calls helper::evt_skip::Enable() from its
// own main function, and the runner (StepRunEx) then shows the prompt, once the cutscene bars are in, through the
// AngelScript function ui::hud::SkipOn() - 0x7000984510, registered at main + 0x2605d50 by 0x7000990710; the scripts
// call it through that pointer, so an override sees it (dispatch.c hle_override). The game's own code runs as it is.
static GuestFn g_skip_on;
static void rt_skip_on(Cpu *c) {
    static _Atomic int n;
    if (atomic_fetch_add(&n, 1) < 200) LOG("[skip] the game's Skip prompt shown (area %s)\n", game_level_name());
    extern void skip_game_offered(void);  // (runtime/hle/skip.c: this scene is the game's to skip)
    skip_game_offered();
    g_skip_on(c);
}
static void evt_skip_hook(void) {
    static bool hooked;
    if (hooked) return;
    g_skip_on = dispatch_lookup(0x7000984510);
    if (!g_skip_on) return;
    hle_override(0x7000984510, rt_skip_on, "ui::hud::SkipOn");
    hooked = true;
}

// Field of view: the game's own until its camera is found
int rt_fov(void) { return g_settings.fov; }

// In play (not a menu, the map, a cutscene or loading): not known yet, so never - the menus' face buttons and keys
// (runtime/hle/input.c) and the mouse left alone
bool game_in_play(void) { return false; }
bool game_played_recently(uint64_t frames) { (void)frames; return false; }

// The game's own screens (Prime's in-game GUI states): none known
uint64_t game_screens_seen_ns(void) { return 0; }
void game_gui_screen(int *now, int *before) { *now = *before = 0; }
bool game_message_screen(void) { return false; }
bool game_map_screen(void) { return false; }

// (Prime's arm cannon field of view: no such draw here)
float rt_gun_view_scale(void) { return 1.0f; }

// The player object, for debug tools: not known yet
uint64_t game_player(void) { return 0; }

// Ultrawide: the render targets widen only once the game's projection follows (not found yet), else the picture
// would be stretched. LARECOMP_NO_WIDE=1 keeps 16:9 then too.
// The picture as wide as the window (Video tab "Aspect ratio": Unlocked, the default): the 3D camera's projection is
// widened (rt_cam_aspect) and the game's 2D boxed into the 16:9 middle (exec.c ui_boxed). Original: 16:9 with bars.
bool widescreen_allowed(void) { return g_settings.aspect == ASPECT_UNLOCKED; }

// The game's 2D with the wider picture (Video tab "HUD and menus"): Stretched - with it to the window, as Fl4sh's
// ultrawide mods have it on an emulator, the HUD, menus, text and speech bubbles included (exec.c ui_boxed); or
// True proportions (the default) - the UI cameras' projections as wide as the window (rt_ortho_x), the HUD's corner
// pieces out at its sides (exec.c ui_piece_side). Always stretched on the start screens (start_screens: the title's
// 3D isn't widened there). Never boxed into the middle 16:9: that put some of the game's 3D effects there too - a
// second Save Block beside it, a guard as a dark ghost, the wall lamps' light cut off at the box's sides (user,
// 2026-12-02). (test) LARECOMP_UI_BOX=1: boxed, as before; LARECOMP_UI_STRETCH=0 / 1: instead of the setting.
static bool start_screens(void);
static bool ui_boxed_test(void) {
    static int box = -1;
    if (box < 0) box = getenv("LARECOMP_UI_BOX") != NULL;
    return box;
}
bool ui_stretched(void) {
    if (ui_boxed_test() || !widescreen_allowed()) return false;
    static int env = -2;
    if (env == -2) env = getenv("LARECOMP_UI_STRETCH") ? atoi(getenv("LARECOMP_UI_STRETCH")) != 0 : -1;
    return start_screens() || (env >= 0 ? env : g_settings.ui == UI_STRETCHED);
}

void game_hooks_init(void) {  // (each boot, after dispatch_init)
    extern void motion_hooks_init(void);  // runtime/hle/motion.c
    motion_hooks_init();
    { extern void script_step_hooks_init(void); script_step_hooks_init(); }  // (runtime/hle/scriptstep.c)
    evt_skip_hook();
    extern void achievements_hooks_init(void);  // runtime/hle/achievements.c (the battles' weapons)
    achievements_hooks_init();
}

// The game's allocator reserves `want` bytes of address space for itself at startup (tools/patches.py, 62 GB): it
// gets 4 GB. The Switch gives the game about 3.2 GB of memory in all, so that holds whatever it allocates; and the
// allocator puts its fixed blocks at the bottom of the reservation and everything else top-down from the top, so the
// memory the GPU addresses (the renderer's window onto the heap, exec.c gmem_want: the span of the game's memory
// pools) is as large as the reservation - with 10 GB, the pools spanned 9.8 GB. (test) LARECOMP_VAMM_MB=<n>.
uint64_t rt_vamm_reserve(uint64_t want) {
    uint64_t fit = ALIAS_SIZE - (2ull << 30), cap = 4ull << 30;
    const char *e = getenv("LARECOMP_VAMM_MB");
    if (e && atoi(e) > 0) cap = (uint64_t)atoi(e) << 20;
    if (cap < fit) fit = cap;
    uint64_t got = want < fit ? want : fit;
    LOG("[game] allocator reserves %llu MB of address space (asked for %llu MB)\n", (unsigned long long)(got >> 20),
        (unsigned long long)(want >> 20));
    return got;
}

// The game's allocator (0x7000313828: heaps, size, alignment, heap index - 0 the address-space one, 1-3 the fixed
// blocks nninitStartup carves from it), right after its nn::mem::StandardAllocator::Allocate (tools/patches.py):
// every request that fails is logged (the game crashes on most of them), and with LARECOMP_LOG_ALLOC=<MB> each one of
// at least that many MB. x22 the size, w21 the heap, x0 the block.
void rt_game_alloc_done(Cpu *c) {
    static int64_t min = -2;
    if (min == -2) min = getenv("LARECOMP_LOG_ALLOC") ? (int64_t)atoi(getenv("LARECOMP_LOG_ALLOC")) << 20 : -1;
    uint64_t size = c->x[22];
    if (!size || (c->x[0] && (min < 0 || size < (uint64_t)min))) return;
    static _Atomic int failed;
    if (!c->x[0] && failed++ >= 20) return;
    uint64_t caller = *(uint64_t *)(uintptr_t)(c->x[29] + 8);  // (the function's frame: its caller's lr)
    LOG("[alloc] heap %u: %llu bytes -> %llx%s, from %llx\n", (unsigned)c->x[21], (unsigned long long)size,
        (unsigned long long)c->x[0], c->x[0] ? "" : " (out of memory)", (unsigned long long)caller);
}

// The 3D camera's aspect ratio as its projection is made (tools/patches.py, each time a camera's projection is
// worked out): a camera with the game's 16:9 (1.7777778f, what a room's camera is given) gets the window's shape when
// the picture is wider (Video tab "Aspect ratio": Unlocked; runtime/nvn/output_scale.c widens the render targets to
// match). Other shapes - cameras of the game's own for something else - stay as they are. A change of the widening is
// logged, and (test) LARECOMP_LOG_CAM=1 logs how many projections are worked out, every 300 frames.
static double g_cam_k = 1.0;  // (the widening rt_cam_aspect last applied: rt_proj_out)
static double g_cam_t = 1.0;  // (and the heightening, in a taller window)
static _Thread_local float g_cam_tan = 1.0f;  // (this projection's: rt_cam_tan)

// The picture's shape (width / height): the game's presented image's (16:9; 2.389 with Fl4sh's 3440x1440 game
// resolution), times the window's widening when the picture is wider (Video tab "Aspect ratio": Unlocked) - what the
// game's 16:9 becomes at the 20 places it gives its cameras their shape (tools/patches.py; what Fl4sh's ultrawide mods
// change, made the window's), and what rt_cam_aspect gives a camera's projection. *k: the widening alone.
static uint32_t g_pic_bits[16];  // (shapes handed out: rt_cam_aspect and rt_proj_out know a camera that has one)
static _Atomic int g_pic_n;
// The window against the game's picture (Video tab "Aspect ratio": Unlocked): *k how much wider (1.33 at 21:9), *t
// how much taller (1.11 at 16:10, the Steam Deck's 1280x800); 1 and 1 when it's the game's shape or locked
static void window_shape(double *k, double *t) {
    extern double output_scale_shape(void);
    double sh = widescreen_allowed() ? output_scale_shape() : 1.0;
    *k = sh > 1.005 ? sh : 1.0;
    *t = sh > 0.1 && sh < 1 / 1.005 ? 1 / sh : 1.0;
}
static uint32_t pic_aspect(double *kout, double *tout) {
    extern double output_scale_image_aspect(void);
    double k, t;
    window_shape(&k, &t);
    double img = output_scale_image_aspect();
    if (!(img > 0.5 && img < 8.0) || fabs(img - 16.0 / 9.0) < 1e-3) img = 16.0 / 9.0;
    if (kout) *kout = k;
    if (tout) *tout = t;
    float a = (float)(img * k / t);
    uint32_t bits;
    memcpy(&bits, &a, sizeof bits);
    return bits;
}
// The intro, the title and the file select (no map yet, or the title's demo map dmo_00): pictures painted for 16:9 -
// the title's Mario and friends a backdrop in a 3D scene, the intro's story pictures too. Widened, the view went past
// their edges (black beside them at 21:9): there the 3D isn't widened and stretches with the 2D instead, as on an
// emulator with Fl4sh's ultrawide mods (user, 2026-12-03: what can't be drawn wider is stretched).
static bool start_screens(void) {
    const char *a = game_level_name();
    return !strcmp(a, "-") || !strncmp(a, "dmo_", 4);
}
static bool is_pic(uint32_t bits) {  // (a shape rt_pic_aspect handed out: a camera made with it)
    int n = atomic_load(&g_pic_n);
    for (int i = 0; i < n && i < 16; i++) if (g_pic_bits[i] == bits) return true;
    return false;
}
uint32_t rt_pic_aspect(void) {
    static int keep = -1;  // (test) LARECOMP_PIC_16_9=1: the game's 16:9 there, as before 2026-12-02 (v0.0.1x)
    if (keep < 0) keep = getenv("LARECOMP_PIC_16_9") != NULL;
    if (keep || start_screens()) return 0x3FE38E39u;
    uint32_t bits = pic_aspect(NULL, NULL);
    if (bits != 0x3FE38E39u && !is_pic(bits)) {  // (each new shape, once: kept for the cameras made with it)
        int n = atomic_load(&g_pic_n);
        g_pic_bits[n % 16] = bits;
        if (n < 16) atomic_store(&g_pic_n, n + 1);
        float a;
        memcpy(&a, &bits, sizeof a);
        LOG("[camera] the game's 16:9 given as %.4f:1 where its cameras get their shape\n", a);
    }
    return bits;
}
// 16:9 within a hair: cameras blended between two of them (a door's transition) work out 1.7777779 (0x3fe38e3a), one
// float step past the game's 16:9 - taken as exactly 16:9, that frame wasn't widened and the picture jumped to 16:9
// and back as a room was entered at 21:9 (user report, 2026-12-02; Origami King's port found it first)
static bool is_16_9(uint32_t bits) {
    static int exact = -1;  // (test) LARECOMP_EXACT_16_9=1: only the game's own 16:9, as before 2026-12-02
    if (exact < 0) exact = getenv("LARECOMP_EXACT_16_9") != NULL;
    if (exact) return bits == 0x3FE38E39u;
    float a;
    memcpy(&a, &bits, 4);
    return fabsf(a - 16.0f / 9.0f) < 1e-4f;
}
uint32_t rt_cam_aspect(uint64_t cam, uint32_t aspect) {
    extern uint64_t renderer_present_count(void);
    g_cam_tan = 1.0f;
    static int log_cam = -1;
    static uint64_t counted_at, n;
    static double last_k = 1.0, last_t = 1.0;
    if (log_cam < 0) log_cam = getenv("LARECOMP_LOG_CAM") != NULL;
    if (log_cam) {
        uint64_t fr = renderer_present_count();
        n++;
        if (fr >= counted_at + 300) {
            LOG("[camera] frames %llu-%llu: %llu projections (camera %#llx)\n", (unsigned long long)counted_at,
                (unsigned long long)fr, (unsigned long long)n, (unsigned long long)cam);
            counted_at = fr, n = 0;
        }
    }
    if (log_cam) {  // (each camera once: its values from +0, as floats)
        static uint64_t said[64];
        int i = 0;
        while (i < 64 && said[i] && said[i] != cam) i++;
        if (i < 64 && !said[i]) {
            said[i] = cam;
            const float *f = (const float *)(uintptr_t)cam;
            LOG("[camera] new camera %#llx (frame %llu): aspect %08x | %g %g %g %g %g %g %g %g %g %g\n",
                (unsigned long long)cam, (unsigned long long)renderer_present_count(), aspect, f[0], f[1], f[2], f[3],
                f[4], f[5], f[6], f[7], f[8], f[9]);
        }
    }
    {   // (test) LARECOMP_LOG_CAM_FRAMES=<from>:<to>: the cameras projected each frame of those, once each
        static long from = -2, to;
        if (from == -2) {
            const char *e = getenv("LARECOMP_LOG_CAM_FRAMES");
            if (!e || sscanf(e, "%ld:%ld", &from, &to) != 2) from = -1;
        }
        long fr = (long)renderer_present_count();
        if (from >= 0 && fr >= from && fr <= to) {
            static long at = -1;
            static uint64_t seen[64];
            static int nseen;
            if (fr != at) at = fr, nseen = 0;
            int i = 0;
            while (i < nseen && seen[i] != cam) i++;
            if (i == nseen && nseen < 64) {
                seen[nseen++] = cam;
                LOG("[camera] frame %ld: camera %#llx aspect %08x\n", fr, (unsigned long long)cam, aspect);
            }
        }
    }
    bool ours = is_pic(aspect);  // (made with the picture's shape: the window's now, if that changed since)
    if (!ours && !is_16_9(aspect)) return aspect;
    if (start_screens()) return 0x3FE38E39u;  // (stretched there, not widened)
    if (!ours && aspect != 0x3FE38E39u && log_cam) {  // (test) LARECOMP_LOG_CAM=1: near-16:9 shapes taken as it, once each
        static uint32_t told[16];
        static int ntold;
        int i = 0;
        while (i < ntold && told[i] != aspect) i++;
        if (i == ntold && ntold < 16) {
            told[ntold++] = aspect;
            LOG("[camera] aspect %08x (frame %llu) taken as 16:9\n", aspect, (unsigned long long)renderer_present_count());
        }
    }
    {   // (test) LARECOMP_CAM_KEEP=<camera>,...: those cameras not widened
        static uint64_t keep[16];
        static int nkeep = -1;
        if (nkeep < 0) {
            nkeep = 0;
            for (const char *p = getenv("LARECOMP_CAM_KEEP"); p && *p && nkeep < 16;) {
                keep[nkeep++] = strtoull(p, (char **)&p, 16);
                while (*p == ',') p++;
            }
        }
        for (int i = 0; i < nkeep; i++) if (keep[i] == cam || keep[i] == 1) return aspect;  // (1: every camera)
    }
    double k, t;
    uint32_t pic = pic_aspect(&k, &t);
    if (k != last_k || t != last_t) {  // (a new window shape or setting: once)
        if (k > 1.0) LOG("[camera] 16:9 projections widened by %.3f (to %.3f:1; camera %#llx)\n", k, 16.0 / 9.0 * k,
                         (unsigned long long)cam);
        else if (t > 1.0) LOG("[camera] 16:9 projections made taller by %.3f (to %.3f:1, as wide a view; camera %#llx)\n",
                              t, 16.0 / 9.0 / t, (unsigned long long)cam);
        else LOG("[camera] 16:9 projections as the game has them\n");
        last_k = k, last_t = t;
    }
    g_cam_k = k, g_cam_t = t;
    g_cam_tan = (float)t;
    return pic;
}

// The same projection's height at the near plane: the tangent of half its vertical field of view (tools/patches.py,
// alongside rt_cam_aspect). In a taller window it grows with the window (rt_cam_aspect's t) while the aspect becomes
// the window's: the view as wide as the game's, more of it above and below - not narrowed at the sides (Vert+).
uint32_t rt_cam_tan(uint32_t bits) {
    if (g_cam_tan == 1.0f) return bits;
    float v;
    memcpy(&v, &bits, 4);
    v *= g_cam_tan;
    memcpy(&bits, &v, 4);
    return bits;
}

// The game's world-to-screen projections, as they store their result (tools/patches.py; the point's x and y on the screen,
// -1..1, through the camera's view and projection): for the UI that places things over characters - the A prompts
// ("Talk"), speech bubbles' tails and the rest of the 59 callers below (56 turn the result into the screen's 1920x1080
// or 960x540, 3 are in the speech bubbles' code), x goes into the middle 16:9's terms when the camera's projection is
// widened (rt_cam_aspect). The UI is boxed into that middle (exec.c ui_boxed), so a bubble over someone out to the
// side was pulled in toward the middle by the widening (1.33 at 21:9, 2 at 32:9); now it's over them, past the box if
// need be. The game's other callers (no sign of UI in them: game logic, maybe) keep the wider picture's values.
// (Found with a probe of the callers' return addresses during a conversation, and by what each does with the result.)
static const uint32_t proj_ui_callers[] = {  // (return addresses, less 0x7000000000; sorted)
    0x2312dc, 0x231f5c, 0x28b0b8, 0x29c00c, 0x29c250, 0x29d754, 0x29f0e4, 0x2a1dd0, 0x2a3e74, 0x3654ac, 0x3bfb40,
    0x454cd8, 0x4ce5b4, 0x61abb0, 0x68e684, 0x6a1828, 0x6a1888, 0x6a1ebc, 0x6a2358, 0x6a23b8, 0x762d4c, 0x78c1fc,
    0x7cd42c, 0x7cd498, 0x7cd698, 0x7cd9e4, 0x7d0800, 0x7d087c, 0x7d8b70, 0x7d8e64, 0x7dbffc, 0x7e583c, 0x7e8b70,
    0x7e8d4c, 0x7f177c, 0x80036c, 0x80050c, 0x8007b0, 0x80093c, 0x800b9c, 0x80dabc, 0x80db4c, 0x81ff58, 0x832bd0,
    0x833710, 0x833f18, 0x834ff0, 0x83dcc4, 0x83ddac, 0x83de08, 0x86c808, 0x86dc78, 0x9673d4, 0x96ff94, 0x979f2c,
    0x98e5f0, 0x9b1054, 0x9e02e4, 0xabe22c
};

static _Thread_local uint64_t g_proj_cam;  // (the camera of the projection running: tools/patches.py)

void rt_proj_out(uint64_t cam, uint64_t ret, uint64_t out_addr) {
    double k = g_cam_k, t = g_cam_t;
    if ((k == 1.0 && t == 1.0) || ui_stretched()) return;  // (the UI stretched with the picture: already over them)
    uint64_t lr = ret - 0x7000000000ull;
    size_t lo = 0, hi = sizeof proj_ui_callers / sizeof proj_ui_callers[0];
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        if (proj_ui_callers[m] < lr) lo = m + 1;
        else hi = m;
    }
    if (lo == sizeof proj_ui_callers / sizeof proj_ui_callers[0] || proj_ui_callers[lo] != lr) return;
    uint64_t params = cam ? *(uint64_t *)(uintptr_t)(cam + 0x200) : 0;  // (the camera's: near, far, field of view, aspect)
    float *out = (float *)(uintptr_t)out_addr;
    static int log_proj = -1;  // (test) LARECOMP_LOG_PROJ=1: the first few of each caller
    if (log_proj < 0) log_proj = getenv("LARECOMP_LOG_PROJ") != NULL;
    if (log_proj) {
        static uint8_t said[sizeof proj_ui_callers / sizeof proj_ui_callers[0]];
        if (said[lo] < 3) {
            said[lo]++;
            LOG("[proj] from %llx: camera %llx aspect %08x, x %.4f y %.4f\n", (unsigned long long)lr, (unsigned long long)cam,
                params ? *(uint32_t *)(uintptr_t)(params + 0x20) : 0u, out[0], out[1]);
        }
    }
    uint32_t asp = params ? *(uint32_t *)(uintptr_t)(params + 0x20) : 0;
    if (!params || !(is_16_9(asp) || is_pic(asp))) return;  // (not a widened camera)
    out[0] = (float)(out[0] * k);
    out[1] = (float)(out[1] * t);  // (a taller window: the UI's as tall as it - rt_ortho_y)
}

// (the clipped projection: its camera as it starts, its result as it ends)
void rt_proj_enter(uint64_t cam) { g_proj_cam = cam; }
void rt_proj_out_entered(uint64_t ret, uint64_t out_addr) { rt_proj_out(g_proj_cam, ret, out_addr); }


// The game's 2D projections as their matrices are made (tools/patches.py ORTHO_X_LOADS: each load of an orthographic
// camera's left or right bound): the UI's - "camera2d" (the field) and "btlCamera2d" (battles), -960..960 by
// -540..540, the 1920x1080 screen - are as wide as the window when the picture is wider (Video tab "Aspect ratio":
// Unlocked), their bounds times the window's widening (1.33 at 21:9). The UI is then drawn in the window's shape, its
// middle where it was: not stretched, and with what the game places past the 16:9 screen's sides in view.
// runtime/nvn/vulkan/exec.c ui_boxed stops boxing the 2D into the 16:9 middle once they are (game_ui_widened); the 2D
// the game draws through its other 16:9 projection, "fade_camera" - fades - is then stretched across the window.
// Which projections are the UI's: the ones made while those cameras are (rt_camera_making, from their creation:
// tools/patches.py). (OrigamiRecomp's, 2026-12-02.)
// Always, with the aspect ratio unlocked (not with LARECOMP_UI_BOX=1 or LARECOMP_UI_WIDEN=0): exec.c then moves the
// HUD's corner pieces out to the window's sides (ui_piece_side) - the area name's bar reaching its right edge, the
// button guide its left, pieces parked past the 16:9 screen's sides past the window's - or, with "HUD and menus"
// Stretched and on the start screens (ui_stretched), draws the 2D stretched back across the window (ui_stretch).
static _Atomic uint32_t g_ui_k_bits;  // (the widening last given to a 2D projection, as float bits: 0 none)
static _Atomic uint32_t g_ui_t_bits;  // (the heightening, in a taller window: rt_ortho_y)
static _Atomic int g_making_ui_camera;  // (0 no camera being made, 1 a UI one, 2 another)
static uint64_t g_ui_projections[8];  // (the UI cameras' projection parameters; areas make theirs anew: the last 8)
static _Atomic int g_n_ui_projections;

void rt_camera_making(uint64_t settings) {
    if (!settings) { g_making_ui_camera = 0; return; }
    uint64_t name = *(volatile uint64_t *)(uintptr_t)settings;
    char n[24] = "";
    if (name >= MAIN_BASE && name < HEAP_BASE + HEAP_MAX) snprintf(n, sizeof n, "%s", (const char *)(uintptr_t)name);
    g_making_ui_camera = !strcmp(n, "camera2d") || !strcmp(n, "btlCamera2d") ? 1 : 2;
    static int log_cam = -1;  // (test) LARECOMP_LOG_CAM=1: each camera made
    if (log_cam < 0) log_cam = getenv("LARECOMP_LOG_CAM") != NULL;
    if (log_cam) LOG("[camera] making \"%s\"%s\n", n, g_making_ui_camera == 1 ? " (UI)" : "");
}

uint32_t rt_ortho_x(uint64_t params, uint32_t bits) {
    static int off = -1;  // (test) LARECOMP_UI_WIDEN=0: never widened
    if (off < 0) off = getenv("LARECOMP_UI_WIDEN") && atoi(getenv("LARECOMP_UI_WIDEN")) == 0;
    if (off || ui_boxed_test()) {  // (as the game has them: the 2D boxed. Stretched, it's widened all the same - the
        // game makes these projections once, on the start screen, where it's stretched: exec.c ui_boxed stretches it)
        if (g_ui_k_bits || g_ui_t_bits) g_ui_k_bits = g_ui_t_bits = 0, LOG("[camera] 2D projections as the game has them\n");
        return bits;
    }
    int making = g_making_ui_camera, n = g_n_ui_projections, i = 0;
    while (i < n && i < 8 && g_ui_projections[i] != params) i++;
    bool known = i < n && i < 8;
    if (known && making == 2) g_ui_projections[i] = 0, known = false;  // (its memory is another camera's now)
    if (!known) {
        if (making != 1) return bits;
        g_ui_projections[n % 8] = params;
        g_n_ui_projections = n + 1;
        static int said;
        if (said++ < 8) LOG("[camera] UI camera %d's 2D projection: %llx\n", n + 1, (unsigned long long)params);
    }
    float l, r, b, t;
    memcpy(&l, (void *)(uintptr_t)(params + 8), 4), memcpy(&r, (void *)(uintptr_t)(params + 0xc), 4);
    memcpy(&b, (void *)(uintptr_t)(params + 0x10), 4), memcpy(&t, (void *)(uintptr_t)(params + 0x14), 4);
    if (!(r > 0 && t > 0 && l == -r && b == -t && fabsf(r / t - 16.0f / 9.0f) < 1e-3f)) return bits;
    double k, tt;
    window_shape(&k, &tt);
    float kf = (float)k, tf = (float)tt;
    uint32_t kb, tb;
    memcpy(&kb, &kf, 4), memcpy(&tb, &tf, 4);
    if ((atomic_exchange(&g_ui_k_bits, kb) != kb) | (atomic_exchange(&g_ui_t_bits, tb) != tb)) {
        if (k > 1.0) LOG("[camera] 2D projections widened by %.3f (%.0f by %.0f)\n", k, 2 * r * k, 2 * t);
        else if (tt > 1.0) LOG("[camera] 2D projections made taller by %.3f (%.0f by %.0f)\n", tt, 2 * r, 2 * t * tt);
        else LOG("[camera] 2D projections as the game has them\n");
    }
    if (k == 1.0) return bits;
    float v;
    memcpy(&v, &bits, 4);
    v *= kf;
    memcpy(&bits, &v, 4);
    return bits;
}

// The widening the game's UI was last drawn with (1: none, or not yet)
double game_ui_widened(void) {
    uint32_t kb = g_ui_k_bits;
    float k;
    memcpy(&k, &kb, 4);
    return kb && k > 1.0f ? k : 1.0;
}

// The same projections' bottom and top as they're loaded (tools/patches.py ORTHO_Y_LOADS, after the left / right ones
// of the same projection: rt_ortho_x knows it by then): a UI camera's, 540 each way, times how much taller the window
// is than the game's picture (1.11 at 16:10) - its middle where it was, more of the UI's plane above and below
// (exec.c moves the HUD's top and bottom pieces out to the window's: ui_piece_side)
uint32_t rt_ortho_y(uint64_t params, uint32_t bits) {
    uint32_t tb = g_ui_t_bits;
    float t;
    memcpy(&t, &tb, 4);
    if (!tb || !(t > 1.0f)) return bits;
    int n = g_n_ui_projections, i = 0;
    while (i < n && i < 8 && g_ui_projections[i] != params) i++;
    if (!(i < n && i < 8)) return bits;
    float l, r, b, tp;
    memcpy(&l, (void *)(uintptr_t)(params + 8), 4), memcpy(&r, (void *)(uintptr_t)(params + 0xc), 4);
    memcpy(&b, (void *)(uintptr_t)(params + 0x10), 4), memcpy(&tp, (void *)(uintptr_t)(params + 0x14), 4);
    if (!(r > 0 && tp > 0 && l == -r && b == -tp && fabsf(r / tp - 16.0f / 9.0f) < 1e-3f)) return bits;
    float v;
    memcpy(&v, &bits, 4);
    v *= t;
    memcpy(&bits, &v, 4);
    return bits;
}

// How much taller than the game's the UI was last drawn (1: not, or not yet)
double game_ui_tall(void) {
    uint32_t tb = g_ui_t_bits;
    float t;
    memcpy(&t, &tb, 4);
    return tb && t > 1.0f ? t : 1.0;
}

// Reboot: the UI cameras are made again
RT_ON_RESET(ui_cameras_reset) {
    g_n_ui_projections = 0;
    g_making_ui_camera = 0;
    g_ui_k_bits = g_ui_t_bits = 0;
}
