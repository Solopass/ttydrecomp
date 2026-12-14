"""Hand-written replacements for single guest instructions, keyed by guest address (gen.py applies them while lifting).

Paper Mario: The Thousand-Year Door v1.0.1 (main at 0x7000000000, build id 0EFFE4AF1DEC3A79).

Each entry maps an address to a function (gen, address) -> C statement that runs in place of that instruction. Any
change here changes GAMELIB_ID (Makefile): every player's game code is rebuilt after updating.
"""

PATCHES = {}

# The game's allocator (nninitStartup -> 0x70003136b8: nn::mem::StandardAllocator::Initialize(nullptr, size), on the
# SDK's virtual address memory) reserves 62 GB of address space (`mov x2, #0xf80000000`) in the alias region (64 GB on
# a 39-bit console) and backs pages as it uses them. runtime/hle/game.c rt_vamm_reserve gives it 4 GB: more than the
# console's memory, and small enough for the renderer's window onto the game's memory pools.
PATCHES[0x70003136e8] = lambda gen, a: '{ extern uint64_t rt_vamm_reserve(uint64_t); c->x[2] = rt_vamm_reserve(0xf80000000ull); }'

# The game's allocator (0x7000313828), its block from nn::mem::StandardAllocator::Allocate in x0: `mov x20, x0`, then
# runtime/hle/game.c rt_game_alloc_done logs a request that failed (LARECOMP_LOG_ALLOC=<MB>: large ones too).
PATCHES[0x7000313868] = lambda gen, a: '{ c->x[20] = c->x[0]; extern void rt_game_alloc_done(Cpu *); rt_game_alloc_done(c); }'

# The 3D camera's projection (0x700023c304, called from 18 places): its aspect ratio, read from the camera at +0x20
# (`ldr s2, [x19, #0x20]`; set to 16:9 when a room's camera is made, 0x70002f27dc) goes through runtime/hle/game.c
# rt_cam_aspect - wider in an ultrawide window, the window's in a taller one - and s1 there, the tangent of half the
# vertical field of view just worked out (`fdiv s1, s1, s2` before; the near plane's half height is near times it,
# `fmul s3, s0, s1` after, and its half width that times the aspect), through rt_cam_tan: taller with a taller window,
# so the view keeps its width.
PATCHES[0x700023c484] = lambda gen, a: (
    '{ uint64_t ea = c->x[19] + 0x20ull; extern uint32_t rt_cam_aspect(uint64_t, uint32_t), rt_cam_tan(uint32_t); '
    'c->v[2] = rt_cam_aspect(c->x[19], LD32(ea)); c->v[1] = rt_cam_tan((uint32_t)c->v[1]); }')

# The game's world-to-screen projection (0x70002403bc: a camera, a point; the point on the screen as -1..1, through the
# camera's view and projection), its result stored (`str q2, [x1]`): runtime/hle/game.c rt_proj_out puts x in the
# middle 16:9's terms for the UI that places things over characters - prompts, speech bubbles - when the camera is
# widened (the UI is boxed into the middle 16:9, exec.c ui_boxed).
PATCHES[0x70002404dc] = lambda gen, a: (gen.lift(a).code + ' { extern void rt_proj_out(uint64_t, uint64_t, uint64_t); '
                                        'rt_proj_out(c->x[0], c->x[30], c->x[1]); }')
# Another of the game's world-to-screen projections (0x700024061c: the same, clipped at the camera's near plane), the
# one speech bubbles point their tails with: its camera kept at its start (`ldr q17, [x2]`; one of its two ends
# overwrites x0), its result through rt_proj_out at both ends (`str q2, [x1]`, `str q3, [x1]`).
from lifter import emit_asm_batch as _emit_asm_batch
PATCHES[0x700024061c] = lambda gen, a: ('{ extern void rt_proj_enter(uint64_t); rt_proj_enter(c->x[0]); } '
                                        + (_emit_asm_batch([gen.lift(a).asm]) if gen.lift(a).kind == 'asm' else gen.lift(a).code))
for _a in (0x700024085c, 0x70002408e4):
    PATCHES[_a] = lambda gen, a: (gen.lift(a).code + ' { extern void rt_proj_out_entered(uint64_t, uint64_t); '
                                  'rt_proj_out_entered(c->x[30], c->x[1]); }')


def _own(gen, a):  # (the instruction's own code, as gen.py would emit it)
    li = gen.lift(a)
    return _emit_asm_batch([li.asm]) if li.kind == 'asm' else li.code


# The game's 2D projections (0x700023bf8c: an orthographic camera's matrix from its bounds - left at +8, right at +0xc,
# bottom +0x10, top +0x14 of the projection's parameters; Origami King's 0x7000266240, the same code): the UI's
# ("camera2d" in the field, "btlCamera2d" in battles: -960..960 by -540..540, the 1920x1080 screen) go through
# runtime/hle/game.c rt_ortho_x - as wide as the window when it's wider than 16:9 (Video tab "Aspect ratio":
# Unlocked), so the 2D is drawn in the window's shape, not stretched, and not boxed into its 16:9 middle (exec.c
# ui_boxed). Each load of left or right: the first two with their base register's write-back (`ldr s0, [x20, #8]!`,
# `ldr s1, [x21, #0xc]!`), then the reloads (`ldr s0, [x20]` / `ldr s1, [x21]`, and `ldr s2, [x20]` / `ldr s3, [x21]`
# for the planes at its end). Each entry: (float register, base register, write-back, offset of the bound).
# (OrigamiRecomp's approach, 2026-12-02.)
ORTHO_X_LOADS = {
    0x700023bfc0: (0, 20, 8, 8),
    0x700023bfc8: (1, 21, 0xc, 0xc),
    0x700023c05c: (0, 20, 0, 8),
    0x700023c060: (1, 21, 0, 0xc),
    0x700023c154: (2, 20, 0, 8),
    0x700023c158: (3, 21, 0, 0xc),
}


def _ortho_x(gen, a):
    s, b, wb, off = ORTHO_X_LOADS[a]
    # (the instruction must be the one described: `ldr sS, [xB, #wb]!` or `ldr sS, [xB]`)
    want = (0xbc400c00 | (wb & 0x1ff) << 12 | b << 5 | s) if wb else (0xbd400000 | b << 5 | s)
    assert gen.word(a) == want, f'{a:#x}: not ldr s{s}, [x{b}{", #%#x]!" % wb if wb else "]"}'
    base = f'c->x[{b}]' if wb else f'(c->x[{b}] - {off:#x}ull)'
    return (f'{{ extern uint32_t rt_ortho_x(uint64_t, uint32_t); uint64_t p = {base}; '
            + (f'c->x[{b}] += {wb:#x}ull; ' if wb else '')
            + f'c->v[{s}] = rt_ortho_x(p, LD32(p + {off:#x}ull)); }}')


for _a in ORTHO_X_LOADS:
    PATCHES[_a] = _ortho_x

# The same projection's loads of its bottom (+0x10) and top (+0x14) - `ldr s2, [x22, #0x10]!`, `ldr s3, [x23, #0x14]!`,
# their reloads, and the planes' at its end (`ldr s0, [x23]`, `ldr s1, [x22]`) - through runtime/hle/game.c rt_ortho_y:
# the UI's as tall as a taller window (16:10). Each entry: (float register, base register, write-back, bound's offset).
ORTHO_Y_LOADS = {
    0x700023bfd0: (2, 22, 0x10, 0x10),
    0x700023bfd8: (3, 23, 0x14, 0x14),
    0x700023c068: (2, 22, 0, 0x10),
    0x700023c06c: (3, 23, 0, 0x14),
    0x700023c14c: (0, 23, 0, 0x14),
    0x700023c150: (1, 22, 0, 0x10),
}


def _ortho_y(gen, a):
    s, b, wb, off = ORTHO_Y_LOADS[a]
    want = (0xbc400c00 | (wb & 0x1ff) << 12 | b << 5 | s) if wb else (0xbd400000 | b << 5 | s)
    assert gen.word(a) == want, f'{a:#x}: not ldr s{s}, [x{b}{", #%#x]!" % wb if wb else "]"}'
    base = f'c->x[{b}]' if wb else f'(c->x[{b}] - {off:#x}ull)'
    return (f'{{ extern uint32_t rt_ortho_y(uint64_t, uint32_t); uint64_t p = {base}; '
            + (f'c->x[{b}] += {wb:#x}ull; ' if wb else '')
            + f'c->v[{s}] = rt_ortho_y(p, LD32(p + {off:#x}ull)); }}')


for _a in ORTHO_Y_LOADS:
    PATCHES[_a] = _ortho_y

# Which 2D projections are the UI's: the camera being made (0x7000247c4c: x2 its settings, a name first; Origami King's
# 0x70002702b0) is noted as it starts (`mov x20, x2`) and forgotten once its setup (0x700023fef8, which makes its
# projection) has run (`add x22, x19, #0x238`); rt_ortho_x widens the projections made meanwhile for "camera2d" /
# "btlCamera2d" - and later ones of the same projection. Not "fade_camera": the fades are drawn through it, and
# stretched across the window they cover it.
PATCHES[0x7000247c68] = lambda gen, a: ('{ extern void rt_camera_making(uint64_t); rt_camera_making(c->x[2]); } '
                                        + _own(gen, a))
PATCHES[0x7000247c78] = lambda gen, a: '{ extern void rt_camera_making(uint64_t); rt_camera_making(0); } ' + _own(gen, a)

# Whole frame steps above 60 FPS. The game's frame-step object (made at 0x70002e7678, kept at main + 0x2525028 and
# reached through the GOT; updated each frame at 0x70002e7750) has five clocks at +0x20, +0x58, +0x90, +0xc8, +0x100,
# each with its step at +0x10, in 60 Hz vsyncs: 2 a frame at 30 FPS, 1 at 60 (the same object as Origami King's).
# Some timers take a clock's step as a whole number - `ldr s0, [xB, #off]` and `fcvtzs wD, s0` right after - and get
# 0 from a step of 0.5 (120 FPS): they stood still. These go through runtime/hle/game.c rt_whole_steps, which adds the
# fractional steps up from frame to frame (the step's address names the clock): 0x70002bd408 and 0x700099367c /
# 0x70009936ec (countdowns, +0x68), 0x70006b107c (a countdown, +0x68), 0x7000526450 (a counter, +0xa0). Found with
# private/tools/step_uses_got.py. Each entry: (destination w, base x, offset).
WHOLE_STEP_SITES = {
    0x70002bd408: (8, 8, 0x68),
    0x7000526450: (8, 8, 0xa0),
    0x70006b107c: (9, 9, 0x68),
    0x700099367c: (9, 9, 0x68),
    0x70009936ec: (9, 9, 0x68),
    0x70006a2910: (9, 9, 0x68),  # (a 180-frame timer at +0xf0 in Mario's code, 0x70006a2770; found 2026-12-10 by
                                 #  watching which code reads clock 1's step at 120 FPS - issue #8)
}


def _whole_step(gen, a):
    d, b, off = WHOLE_STEP_SITES[a]
    # (the instructions must be the ones described: `fcvtzs wD, s0` here, `ldr s0, [xB, #off]` before it)
    assert gen.word(a) == 0x1e380000 | d, f'{a:#x}: not fcvtzs w{d}, s0'
    assert gen.word(a - 4) == 0xbd400000 | (off // 4) << 10 | b << 5, f'{a - 4:#x}: not ldr s0, [x{b}, #{off:#x}]'
    return (f'{{ extern int32_t rt_whole_steps(uint64_t, float, uint64_t); '
            f'c->x[{d}] = (uint32_t)rt_whole_steps(c->x[{b}] + {off:#x}ull, VSF32(0), {a:#x}ull); }}')


for _a in WHOLE_STEP_SITES:
    PATCHES[_a] = _whole_step

# The same for the copy of clock 1's step the frame-step update keeps in the work object (0x70002e7750 stores it at
# [main + 0x2525040] + 0x4a78 each frame): the menus and their timers read it there, mostly as a float, and these
# take it as a whole number - `ldr s0, [xB, xO]` (xO holding 0x4a78) and `fcvtzs wD, s0` right after. At 90 FPS and
# above the pause screen's eight (0x700049fc2c...) stood still: no cursor, nothing but the right stick answered
# (issue #8). Found 2026-12-10 with a debug game library reporting each fraction made whole (private/tools/
# build_trace_lib.sh) at 30 and 120 FPS, then a search for every fcvtzs of a load from that field.
# The destination w of each (the load is a few instructions before: the value is still in s0, and all read the
# same field, so one sum - keyed by the field's place - serves them).
WHOLE_STEP_REG_SITES = {
    0x7000275634: 8,
    0x700049fc2c: 9,
    0x700049fcc4: 8,
    0x700049fd88: 8,
    0x700049fe40: 8,
    0x700049fe84: 8,
    0x700049ff3c: 8,
    0x700049ffe4: 8,
    0x70004a031c: 8,
    0x7000a62484: 9,
    0x7000a70034: 9,
}
WORK_STEP_KEY = 0x7002525040 + 0x4a78  # (the sum's key: the field, named by the pointer's place and its offset)


def _whole_step_reg(gen, a):
    d = WHOLE_STEP_REG_SITES[a]
    assert gen.word(a) == 0x1e380000 | d, f'{a:#x}: not fcvtzs w{d}, s0'
    return (f'{{ extern int32_t rt_whole_steps(uint64_t, float, uint64_t); '
            f'c->x[{d}] = (uint32_t)rt_whole_steps({WORK_STEP_KEY:#x}ull, VSF32(0), {a:#x}ull); }}')


for _a in WHOLE_STEP_REG_SITES:
    PATCHES[_a] = _whole_step_reg

# The GameCube-style pad (0x70003ffa90, each game frame: the Switch buttons as the old game's key bits in the work
# object at +0x4a7c) repeats a held key with its own counters, by calls: the first after 12, then every 3 - 400 and
# 100 ms at the game's 30 FPS, half that at 60, a quarter at 120 (the pause screen's cursor ran down the list).
# The counter's load before each `subs wN, wN, #1` gets the counter + 1 - the 30-FPS frames that went by (runtime
# rt_pad_repeat_load: clock 0's step / 2 added up, never past the counter), so the game's subtraction and its test
# for 0 stay its own. At 30 FPS one a frame, as before.
PAD_REPEAT_LOADS = {0x70003ffaec: (11, 0x80, 0xb940812b), 0x70003ffba4: (13, 0x30, 0xb940312d)}


def _pad_repeat_load(gen, a):
    d, off, enc = PAD_REPEAT_LOADS[a]
    assert gen.word(a) == enc, f'{a:#x}: not ldr w{d}, [x9, #{off:#x}]'
    assert gen.word(a + 4) == 0x71000400 | d << 5 | d, f'{a + 4:#x}: not subs w{d}, w{d}, #1'
    return (f'{{ extern uint32_t rt_pad_repeat_load(uint32_t); '
            f'c->x[{d}] = rt_pad_repeat_load(LD32(c->x[9] + {off:#x})); }}')


for _a in PAD_REPEAT_LOADS:
    PATCHES[_a] = _pad_repeat_load

# Characters' vertical motion (0x70005050ec: Mario's jumps and falls, and others'): a loop of one pass per vsync of
# the step (or half-vsync, by the motion's +0x40) - `n -= 1` while n > 0, so ceil(step) passes - each advancing the
# motion's counter (+0x14) by 1, its speed (+4, from +8, +0xc, +0x10) every second count, and adding the speed. Above
# 60 FPS the step is a fraction and its one pass still a whole vsync: the speed curve ran at 2x at 120 FPS, a shorter,
# lower jump that fell twice as fast (issue #8). Here the loop (from 0x7000505118, once n > 0) is runtime
# rt_vmotion's: the same, but a last partial pass counts its fraction (the counter by it, the speed added times it)
# and the speed changes when the counter enters a new odd vsync - at whole steps exactly the game's - then on at
# 0x70005051ac with the distance in s1, where the game's own caps and phase change follow.
def _vmotion(gen, a):
    assert gen.word(a) == 0xbd402003, f'{a:#x}: not ldr s3, [x0, #0x20]'
    assert gen.word(a - 4) == 0x540004cd, f'{a - 4:#x}: not b.le 0x70005051ac'
    assert gen.word(0x70005051ac) == 0x1e2c1002, '0x70005051ac: not fmov s2, #0.5'
    return ('{ extern float rt_vmotion(uint64_t, float, uint32_t); '
            'FP_SETS(1, rt_vmotion(c->x[0], VSF32(2), (uint32_t)c->x[3])); goto L_70005051ac; }')


PATCHES[0x7000505118] = _vmotion

# TTYD's movie draw (0x7000953054) shows its oldest queued frame every game frame - the movies' 30 a second at the
# Switch's 30 FPS, twice their speed (then a stall) at 60 (issue #6). The queue's count it reads, after its lock, is
# runtime rt_movie_pop_count's: 0 while the oldest frame isn't due by the movie's own clock above 30 FPS (movie.c).
def _movie_pop(gen, a):
    assert gen.word(a) == 0xf9459668, f'{a:#x}: not ldr x8, [x19, #0xb28]'
    assert gen.word(a + 4) == 0xb4002608, f'{a + 4:#x}: not cbz x8, 0x7000953588'
    return '{ extern uint64_t rt_movie_pop_count(uint64_t); c->x[8] = rt_movie_pop_count(c->x[19]); }'


PATCHES[0x70009530c4] = _movie_pop


# ------------------------------------------------------------ built-in mods (the Video and Gameplay tabs)
# Fl4sh's mods for this game (Fl4sh9174 on GitHub, GameBanana mod 515215), made for emulators as code patches to v1.0.1,
# here as switches: each entry is the instruction a mod puts at that address, and the game runs it while the mod's
# setting is on (runtime/hle/game.c rt_mod), its own instruction otherwise - no rebuild to turn one on or off.
# gen.py emits `if (rt_mod(<id>)) { <the mod's instruction> } else { <the game's> }` (VARIANTS: address ->
# (id, instruction word)). The ids are runtime/hle/game.c's MOD_*.
MOD_FPS60, MOD_LOD, MOD_LIGHT, MOD_TEXT, MOD_NO_COLOR_FILTER, MOD_NO_SHARPEN, MOD_SUPERGUARD = 1, 2, 3, 4, 5, 6, 7
MOD_FPS_FREE = 8
MOD_RES, MOD_RES4K = 9, 10
# (an address several mods change: a list, the first one on runs)
VARIANTS = {
    # The game's own resolution (Fl4sh's resolution mods), from the next start: MOD_RES his 1920x1080 mod - the 3D
    # image's targets, 1600 x 900 docked and 1152 x 648 handheld, made 1920 x 1080 and 1280 x 720 like the rest of the
    # picture; MOD_RES4K his 3840x2160 mod - the 3D and the 1920 x 1080 targets 3840 x 2160 (handheld 1280 x 720), the
    # 1920.0 / 1080.0 the game divides by with them, and its graphics memory pool 0x14180000 -> 0x41400000 bytes for
    # the bigger targets. Each a `movz` / `movk` of a width, height or size; the comments say what the game has there.
    0x700030eecc: (MOD_RES, 0x52808709), 0x700030eed0: (MOD_RES, 0x5280f008),  # 900, 1600
    0x700030f044: [(MOD_RES, 0x52808709), (MOD_RES4K, 0x52810e09)],  # 900
    0x700030f048: [(MOD_RES, 0x5280f008), (MOD_RES4K, 0x5281e008)],  # 1600
    0x700030ee84: [(MOD_RES, 0x5280f009), (MOD_RES4K, 0x5281e009)],  # 1600
    0x700030ee90: [(MOD_RES, 0x5280870a), (MOD_RES4K, 0x52810e0a)],  # 900
    0x700030ef80: [(MOD_RES, 0x5280f009), (MOD_RES4K, 0x5281e009)],  # 1600
    0x700030ef8c: [(MOD_RES, 0x5280870a), (MOD_RES4K, 0x52810e0a)],  # 900
    0x700030ede0: (MOD_RES, 0x52805a09), 0x700030ede4: (MOD_RES, 0x5280a008),  # 648, 1152
    0x700030f080: (MOD_RES, 0x52805a09), 0x700030f084: (MOD_RES, 0x5280a008),  # 648, 1152
    0x700030ed98: [(MOD_RES, 0x5280a009), (MOD_RES4K, 0x5280a009)],  # 1152
    0x700030eda4: [(MOD_RES, 0x52805a0a), (MOD_RES4K, 0x52805a0a)],  # 648
    0x700030effc: [(MOD_RES, 0x5280a009), (MOD_RES4K, 0x5280a009)],  # 1152
    0x700030f008: [(MOD_RES, 0x52805a0a), (MOD_RES4K, 0x52805a0a)],  # 648
    0x700030a220: (MOD_RES4K, 0x52a82808),  # memory pool 0x14180000
    0x700030e4ac: (MOD_RES4K, 0x52810e02), 0x700030e4b0: (MOD_RES4K, 0x5281e001),  # 1080, 1920
    0x700030e768: (MOD_RES4K, 0x52810e04), 0x700030e774: (MOD_RES4K, 0x5281e003),  # 1080, 1920
    0x7000364a54: (MOD_RES4K, 0x5281e008), 0x7000364a5c: (MOD_RES4K, 0x52810e0a),  # 1920, 1080
    0x700030fc20: (MOD_RES4K, 0x5281e009), 0x700030fc28: (MOD_RES4K, 0x52810e0a),  # 1920, 1080
    0x700030aa7c: (MOD_RES4K, 0xd281e008), 0x700030aa88: (MOD_RES4K, 0xf2c10e08),  # 1920, 1080 << 32
    0x700030a24c: (MOD_RES4K, 0x52810e08), 0x700030a25c: (MOD_RES4K, 0xf2c1e009),  # 1080, 1920 << 32
    0x700030fc1c: (MOD_RES4K, 0x52a8ae0b), 0x700030fc2c: (MOD_RES4K, 0x52a8a0eb),  # 1920.0, 1080.0
    # 60 FPS: the game presents every vsync instead of every second (`mov w21, w2` -> `mov w21, #1`: the present
    # interval it sets), a clamp of its frame step left out (`csel w8, w8, w9, gt` -> `csel w8, w8, w8, gt`) and a
    # frame time of 16.67 ms halved (`movk w8, #0x4185, lsl #16` -> `#0x4105`)
    0x7000204740: (MOD_FPS60, 0x52800035),
    0x70002e77d0: (MOD_FPS60, 0x1a88c108),
    0x700059b864: (MOD_FPS60, 0x72a820a8),
    # 90, 120, 144 FPS (with the 60 FPS mod): the frame step as measured - the vsyncs since the last frame as a
    # fraction (0.5 at 120), not rounded to whole ones (`fcvtas w8, s0` then, after the clamp, `scvtf s0, w8`: that one
    # left out, so s0 keeps the fraction). The checks after it (more than the step's limit at [x19 + 0x138] + 10: 2;
    # more than the limit: the limit) stay. Origami King's same code adds 0.1 and truncates instead of rounding.
    0x70002e77d4: (MOD_FPS_FREE, 0xd503201f),
    # Level of detail: objects always drawn at their most detailed (`ldr s0, [x20, #0x10]` -> `fmov s0, #-15.0`)
    0x700020451c: (MOD_LOD, 0x1e35d000),
    # Lighting fix (the code of Lighting Fix V3; its lamp and model files are a mod's own): a light record's first
    # value made unbounded (`ldr q0, [x8, #0x30]` -> `mov w8, #0x6c1c0000`, `str q0, [x24]` -> `str w8, [x24]`) and a
    # pair of 1.0 factors zero (`mov x9, #0x3f8000003f800000` -> `mov x9, xzr`)
    0x700037ccd8: (MOD_LIGHT, 0x52ad8388),
    0x700037cce8: (MOD_LIGHT, 0xb9000308),
    0x7000375dc8: (MOD_LIGHT, 0xaa1f03e9),
    # Faster text: the text's step per frame fixed (`fadd s0, s0, s1` -> `fmov s0, #3.0`; at 60 FPS it otherwise
    # crawls) and text skippable (`tbz w0, #0, ...` -> `mov w0, #1`)
    0x70002967c8: (MOD_TEXT, 0x1e211000),
    0x7000299ed4: (MOD_TEXT, 0x52800020),
    # The game's color filter off (`bl 0x700032ed44` -> `nop`)
    0x700032d74c: (MOD_NO_COLOR_FILTER, 0xd503201f),
    # The game's sharpening filter off (`mov w3, #4` -> `mov w3, #5`: the pass it picks)
    0x7000385084: (MOD_NO_SHARPEN, 0x528000a3),
    # Easy Superguard: a guard counts as a Superguard (`mov w20, #4` -> `mov w20, #5`)
    0x700072472c: (MOD_SUPERGUARD, 0x528000b4),
}

# Fl4sh's other resolution and aspect mods (the same GameBanana page), word for word as his .pchtxt files have them;
# an address another mod changes too gets them all (a list: one resolution and one aspect at a time is ever on).
# MOD_RES720 his 1280x720 Docked mod: the docked 3D targets 1280 x 720, the graphics pool 0x40d50000 bytes, and the
# function at 0x700030eef8 (next to the one setting that size) returning at once (`ret` for its first instruction:
# gen.py lifts it as `return;`). MOD_RES1440,
# MOD_RES3440, MOD_RES8K his 2560x1440, 3440x1440 and 7680x4320 mods: the same sites as his 3840x2160 one (1440p and
# 3440 x 1440 two more, 8K four: a width and a height elsewhere). (His ultrawide mods are the port's own way: below.)
MOD_RES720, MOD_RES1440, MOD_RES3440, MOD_RES8K = 11, 12, 13, 14
_FL4SH_MORE = {
    MOD_RES720: {  # [1280x720 Docked]: 4 words
        0x700030a220: 0x52a81aa8, 0x700030eecc: 0x52805a09, 0x700030eed0: 0x5280a008, 0x700030eef8: 0xd65f03c0,
    },
    MOD_RES1440: {  # [2560x1440]: 27 words
        0x700030a220: 0x52a81aa8, 0x700030f044: 0x5280b409, 0x700030f048: 0x52814008, 0x700030ee84: 0x52814009,
        0x700030ee90: 0x5280b40a, 0x700030ef80: 0x52814009, 0x700030ef8c: 0x5280b40a, 0x700030ed98: 0x5280a009,
        0x700030eda4: 0x52805a0a, 0x700030effc: 0x5280a009, 0x700030f008: 0x52805a0a, 0x700030e4ac: 0x5280b402,
        0x700030e4b0: 0x52814001, 0x700030e768: 0x5280b404, 0x700030e774: 0x52814003, 0x7000364a54: 0x52814008,
        0x7000364a5c: 0x5280b40a, 0x700030fc20: 0x52814009, 0x700030fc28: 0x5280b40a, 0x700030aa7c: 0xd2814008,
        0x700030aa88: 0xf2c0b408, 0x700030a24c: 0x5280b408, 0x700030a25c: 0xf2c14009, 0x700030fc1c: 0x52a8a40b,
        0x700030fc2c: 0x52a8968b, 0x7000331584: 0x5281400a, 0x70003315d4: 0x5280b40a,
    },
    MOD_RES3440: {  # [3440x1440]: 27 words
        0x700030a220: 0x52a81aa8, 0x700030f044: 0x5280b409, 0x700030f048: 0x5281ae08, 0x700030ee84: 0x5281ae09,
        0x700030ee90: 0x5280b40a, 0x700030ef80: 0x5281ae09, 0x700030ef8c: 0x5280b40a, 0x700030ed98: 0x5280a009,
        0x700030eda4: 0x52805a0a, 0x700030effc: 0x5280a009, 0x700030f008: 0x52805a0a, 0x700030e4ac: 0x5280b402,
        0x700030e4b0: 0x5281ae01, 0x700030e768: 0x5280b404, 0x700030e774: 0x5281ae03, 0x7000364a54: 0x5281ae08,
        0x7000364a5c: 0x5280b40a, 0x700030fc20: 0x5281ae09, 0x700030fc28: 0x5280b40a, 0x700030aa7c: 0xd281ae08,
        0x700030aa88: 0xf2c0b408, 0x700030a24c: 0x5280b408, 0x700030a25c: 0xf2c1ae09, 0x700030fc1c: 0x52a8aaeb,
        0x700030fc2c: 0x52a8968b, 0x7000331584: 0x5281ae0a, 0x70003315d4: 0x5280b40a,
    },
    MOD_RES8K: {  # [7680x4320]: 29 words
        0x700030a220: 0x52a82808, 0x700030f044: 0x52821c09, 0x700030f048: 0x5283c008, 0x700030ee84: 0x5283c009,
        0x700030ee90: 0x52821c0a, 0x700030ef80: 0x5283c009, 0x700030ef8c: 0x52821c0a, 0x700030ed98: 0x5280a009,
        0x700030eda4: 0x52805a0a, 0x700030effc: 0x5280a009, 0x700030f008: 0x52805a0a, 0x700030e4ac: 0x52821c02,
        0x700030e4b0: 0x5283c001, 0x700030e768: 0x52821c04, 0x700030e774: 0x5283c003, 0x7000364a54: 0x5283c008,
        0x7000364a5c: 0x52821c0a, 0x700030fc20: 0x5283c009, 0x700030fc28: 0x52821c0a, 0x700030aa7c: 0xd283c008,
        0x700030aa88: 0xf2c21c08, 0x700030a24c: 0x52821c08, 0x700030a25c: 0xf2c3c009, 0x700030fc1c: 0x52a8be0b,
        0x700030fc2c: 0x52a8b0eb, 0x7000331558: 0xd503201f, 0x700033155c: 0x7283c008, 0x70003315a8: 0xd503201f,
        0x70003315ac: 0x72821c08,
    },
}
for _id, _t in _FL4SH_MORE.items():
    for _a, _w in _t.items():
        _v = VARIANTS.get(_a)
        VARIANTS[_a] = (_id, _w) if _v is None else (_v if isinstance(_v, list) else [_v]) + [(_id, _w)]

# The game's 16:9 (1.7777778f: `mov wN, #0x8e39`, then `movk wN, #0x3fe3, lsl #16`) at the 20 places it gives its
# cameras and their companions their shape - a room's camera as it's made (0x70002f27d8), battles', and the rest Fl4sh's
# ultrawide mods change to a fixed 16:10, 20:9, 21:9 or 32:9 - is the picture's own shape instead (the `movk`:
# runtime/hle/game.c rt_pic_aspect): the window's when the picture is wider (Video tab "Aspect ratio": Unlocked),
# 3440x1440's with that game resolution, else the game's 16:9. So everything reading it - not only the projection
# rt_cam_aspect widens - has the shape the picture is drawn in.
for _a, _r in ((0x70009db71c, 9), (0x7000359d1c, 9), (0x70009db458, 8), (0x70009be164, 8), (0x700035aa08, 8),
               (0x700035b98c, 9), (0x70002cadc4, 9), (0x700023ffb8, 9), (0x700022dfd4, 9), (0x7000a846a8, 8),
               (0x700035d12c, 8), (0x700035aca4, 8), (0x700035a698, 8), (0x700035a084, 8), (0x7000359d7c, 8),
               (0x70002f291c, 8), (0x70002f27dc, 8), (0x700035b698, 25), (0x70009bdff0, 20), (0x70003fc6e4, 10)):
    PATCHES[_a] = (lambda r: lambda gen, a: '{ extern uint32_t rt_pic_aspect(void); c->x[%d] = rt_pic_aspect(); }' % r)(_r)

# The game's light lists (2 KB a 16 x 16 tile of its 3D image) as big as the game resolution's tiles need, and the
# 61 MB memory pool they're made in bigger by the difference: its two buffers of 0xff0000 bytes hold 1920 x 1080's
# 120 x 68 tiles, and with Fl4sh's bigger resolutions the lists ran past them over the Save Block's shadow volume
# (runtime/hle/game.c rt_light_list_size). Each site the game's constant (checked: the lift has it).
def _light_lists(const, code):
    def patch(gen, a):
        assert const in gen.lift(a).code, '%x: expected %s there' % (a, const)
        return '{ extern uint64_t rt_light_list_size(void); %s }' % code
    return patch
PATCHES[0x700030a1c8] = _light_lists('0x3d00000', 'c->x[8] = (uint32_t)(0x3d00000ull + 2 * (rt_light_list_size() - 0xff0000ull));')  # pool
PATCHES[0x700037afdc] = _light_lists('0xff0000', 'c->x[8] = (uint32_t)rt_light_list_size();')        # the size it keeps
PATCHES[0x700037afec] = _light_lists('0xff0000', 'c->x[8] = rt_light_list_size();')                  # the buffer's
PATCHES[0x700037b02c] = _light_lists('0xff0000', 'c->x[8] = c->x[4] + rt_light_list_size();')       # the pool's next free byte
PATCHES[0x700037f3e4] = _light_lists('0xff0000', 'c->x[2] = (uint32_t)rt_light_list_size();')       # emptied (0xff) each time

# 20-slot pouch from Chapter 1 (all 12 ITEM_KEY_POUCH Strange Sack checks: 15/14 -> 20/19 when pouch_20_start is on).
def _pouch_limit(want_word, fallback_val, new_val):
    def patch(gen, a):
        assert gen.word(a) == want_word, f'{a:#x}: expected {want_word:#x}, got {gen.word(a):#x}'
        return (
            '{ extern int rt_pouch_20_start(void); '
            f'c->x[9] = rt_pouch_20_start() ? {new_val:#x}ull : {fallback_val:#x}ull; }}'
        )
    return patch

for _a in (0x70002abc68, 0x70002ac46c, 0x70002ac86c, 0x70002acb70,
           0x70004b1010, 0x70004b207c, 0x70006540d8, 0x7000681be0,
           0x70006e6e50, 0x70009a5cac):
    PATCHES[_a] = _pouch_limit(0x528001e9, 0xf, 0x14)
for _a in (0x70002abf4c, 0x70002ac320):
    PATCHES[_a] = _pouch_limit(0x528001c9, 0xe, 0x13)

# 1-slot-per-item stacking (Phase 2): keep pouch + 0xc50 as 20 native std::string slots with per-slot counts.
PATCHES[0x70002ac47c] = lambda gen, a: (
    '{ extern int rt_pouch_try_add(uint64_t, uint64_t, int); '
    'if (rt_pouch_try_add(c->x[19], c->x[20], (int)c->x[8])) { c->x[0] = 1; goto L_70002ac5c0; } } '
    + _own(gen, a)
)
PATCHES[0x70002ac9ec] = lambda gen, a: (
    '{ extern int rt_pouch_try_consume_at(uint64_t, int); '
    'if (rt_pouch_try_consume_at(c->x[25], (int)c->x[27])) { c->x[0] = 1; goto L_70002acaa4; } } '
    + _own(gen, a)
)
PATCHES[0x70002acc78] = lambda gen, a: (
    '{ extern int rt_pouch_try_consume_at(uint64_t, int); '
    'if (rt_pouch_try_consume_at(c->x[24], (int)c->x[26])) { c->x[0] = 1; goto L_70002acd60; } } '
    + _own(gen, a)
)
def _pouch_free_check(gen, a):
    assert gen.word(a) == 0x7100041f, f'{a:#x}: expected cmp w0, #1 (0x7100041f), got {gen.word(a):#x}'
    return (
        '{ extern int rt_pouch_can_stack_item(uint64_t); '
        'if (!c->x[0] && rt_pouch_can_stack_item(c->x[23])) c->x[0] = 1; } '
        + _own(gen, a)
    )
PATCHES[0x70006e56bc] = _pouch_free_check
PATCHES[0x70002a9a30] = lambda gen, a: (
    '{ extern void rt_pouch_sort_enter(uint64_t); rt_pouch_sort_enter(c->x[0]); } ' + _own(gen, a)
)
def _pouch_sort_ret(gen, a):
    assert gen.word(a) == 0xd65f03c0, f'{a:#x}: expected ret (0xd65f03c0), got {gen.word(a):#x}'
    return '{ extern void rt_pouch_sort_exit(void); rt_pouch_sort_exit(); } ' + _own(gen, a)
PATCHES[0x70002ab998] = _pouch_sort_ret
