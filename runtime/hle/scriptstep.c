// Scripts that count frames in whole numbers, above 60 FPS (issue #13).
//
// The game's AngelScript scripts read the frame's step (in 60 Hz vsyncs: 2 at 30 FPS, 1 at 60) with
// get_field_frame_count() (0x7000316e80). Nearly all keep it a float; a few add it to a whole number -
// `count = int(count + get_field_frame_count())` -, and above 60 FPS, where the step is a fraction (0.67 at 90), that
// count is cut back to 0 every frame and never ends:
//   npc_default enemy_action_stamp_env   an enemy stomped on the field, its squashed pose held for some frames. A battle
//                                        cuts it short; with the First Attack badge and a weaker enemy there is none,
//                                        and the script waited for the pose for good: Mario hung in the air over it.
//   las_29_Rousoku (3 places)            the candles of a room in the Palace of Shadow
// A script about to make the step whole gets whole steps instead, added up from frame to frame (game.c rt_whole_steps:
// 0, 1, 1, 0, 1, 1 at 90 FPS). Every other script gets the step as it is.
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "../hle.h"
#include "../rt.h"

#define FIELD_STEP 0x7000316e80ull

int32_t rt_whole_steps(uint64_t key, float step, uint64_t site);  // (game.c)

static GuestFn g_field_step;

// AngelScript's instructions here, the low byte of each 32-bit word (the version's asEBCInstr)
enum { BC_CALLSYS = 61, BC_CpyRtoV4 = 85, BC_fTOi = 102, BC_ADDf = 120 };

static bool in_heap(uint64_t p, uint64_t n) { return !(p & 3) && p >= HEAP_BASE && p + n <= HEAP_BASE + HEAP_MAX; }

// The script running on this thread, as the game's own natives find it: the context of thread manager ([main +
// 0xf0be98])'s thread number in the table at +0x1120 of [main + 0xf0c400]. 0: none
static uint64_t script_context(Cpu *c) {
    uint64_t manager = LD64(LD64(0x7000f0be98ull)), contexts = LD64(LD64(0x7000f0c400ull));
    if (!manager || !contexts) return 0;
    c->x[0] = manager;
    guest_call(c, LD64(LD64(manager) + 0x48));
    uint64_t ctx = LD64(contexts + 0x1120 + (uint64_t)(uint32_t)c->x[0] * 8);
    return in_heap(ctx, 0x200) ? ctx : 0;
}

// The script's next instructions put the step in a variable (CpyRtoV4) and make it - or a sum with it (ADDf, two
// words) - whole (fTOi). The context's program pointer (+0x1f8) is still at the call itself, two words.
static bool step_made_whole(Cpu *c) {
    uint64_t ctx = script_context(c), pc = ctx ? LD64(ctx + 0x1f8) : 0;
    if (!in_heap(pc, 6 * 4) || (LD32(pc) & 0xff) != BC_CALLSYS || (LD32(pc + 8) & 0xff) != BC_CpyRtoV4) return false;
    uint32_t next = LD32(pc + 12) & 0xff;
    return next == BC_fTOi || (next == BC_ADDf && (LD32(pc + 20) & 0xff) == BC_fTOi);
}

static void rt_field_step(Cpu *c) {
    g_field_step(c);
    float step;  // (returned in s0)
    memcpy(&step, &c->v[0], sizeof step);
    if (step == truncf(step)) return;  // (whole already: 30 and 60 FPS, a field that stands still)
    if (step_made_whole(c)) step = (float)rt_whole_steps(FIELD_STEP, step, FIELD_STEP);
    uint32_t bits;
    memcpy(&bits, &step, sizeof bits);
    c->v[0] = bits;  // (written again either way: the guest call may have changed it)
}

void script_step_hooks_init(void) {  // (each boot: game.c game_hooks_init)
    static bool hooked;
    if (hooked) return;
    g_field_step = dispatch_lookup(FIELD_STEP);
    if (!g_field_step) return;
    hle_override(FIELD_STEP, rt_field_step, "get_field_frame_count");
    hooked = true;
}
