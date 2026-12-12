// Achievements (runtime/achievements.h): each one is a moment in play - a chapter's boss beaten, a partner joining, the
// boots or a hammer found, a curse, a level or a count reached - seen as it happens: twice a second the game's own
// state is read, and an achievement is earned when what it asks becomes true. What a file already holds when it's
// loaded isn't earned again: from the title screen into a file (a load, a new game) the next look is the new starting
// point, as RetroAchievements counts them. Cheats don't stop them: they're the player's own. Off by default
// (g_settings.achievements, the Achievements tab): nothing is read or earned until the player turns them on, and
// turning them on in play starts counting from that moment, as a load does.
//
// All read from the game's own data as it runs, nothing changed (runtime/hle/gameflags.c):
// - the story's step (the scripts' GswEvent: "STG3_32"), placed in the game's own list of steps; which script sets
//   which step tells what each one is (gonbaba_win sets STG1_16 then STG1_17: Hooktail beaten, the Diamond Star)
// - the partners in the party and their ranks, Mario's level, the Power Bounce record
// - flags by name: SysItem_<item>_Collected (an item ever had: the boots, the hammers), GSW_ITEM_STARPIECE_NUM (the
//   Star Pieces found), GSW_EVENT_KINOPIO_HOUSE_COUNT (nights at an inn)
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../achievements.h"
#include "../completion.h"
#include "../hle.h"
#include "../paths.h"
#include "../retroach.h"
#include "../settings.h"

// (runtime/hle/gameflags.c)
int flags_step_index(const char *name);
int flags_story_index(void);
int flags_partner_joined(int id);
int flags_partner_rank(int id);
int flags_pouch_u16(unsigned off);
int flags_shop_points(void);
int flags_count_on(const char *prefix, const char *suffix);
int flags_badge_worn(const char *id);
bool flags_minigame_best(unsigned table, float *record, int *coins);
bool flags_read_gswf(const char *const *names, int n, int32_t *out);
bool flags_read_gsw(const char *const *names, int n, int32_t *out);
const char *game_level_name(void);

// ------------------------------------------------------------------ the list
enum Kind {
    K_STEP,       // the story reaches step s
    K_PARTNER,    // partner n joins
    K_ITEM,       // item s is had (its SysItem_<s>_Collected flag)
    K_LEVEL,      // Mario reaches level n
    K_RANK_ALL,   // every partner at rank n or above (1 Super, 2 Ultra)
    K_GSW,        // the number s reaches n
    K_POUCH,      // the pouch's number at offset n2 reaches n
    K_FLAG,       // flag s is on
    K_FLAGS,      // n of the flags named s with 1 to n2 ("GSWF_IRI_COMP_%02d") are on
    K_FLAGS0,     // the same with 0 to n2
    K_RECORD,     // a Pianta Parlor record (n: R_*)
    K_ANY,        // any of the flags s names ("A B C")
    K_SPECIAL,    // a moment special() sees between two looks (n: which)
    K_LOG,        // n entries of log n2 (L_*) on
    K_BATTLE,     // a moment in a battle battle_event() sees (n: which)
    K_WORN,       // the badges s names ("ITEM_BADGE_A ITEM_BADGE_B") all worn at once (n: how many there are)
};
enum { B_GUS, B_EARLY_BIRD, B_TWO_FOR_ONE, B_GOLD_FUZZY, B_MAGNUS_HANDS, B_BOWSER_PIT, B_RAWK_HAWK, B_WINGS, B_ATOMIC_BOO,
       B_BOO_BOO, B_FRIENDS, B_GRODUS, B_AMAZY, B_CRUMP_QUICK, B_MUTED, B_DOUBLE_PAIN, B_CORTEZ_SWORD, B_SHOWSTOPPER,
       B_GULP_POKEY, B_GRUBBA_FAST, B_ALLERGIC, B_POISON_SHROOM, B_SWEET_TREAT, B_SWEET_FEAST, B_POWER_LIFT,
       B_CROWD, B_FAN, B_QUIZ1, B_QUIZ2 };
enum { L_BADGES, L_RECIPES, L_TATTLES, L_COUNT };
enum { R_PLANE_FAR, R_PLANE_COINS, R_TUBE_TIME, R_BOAT_TIME, R_PAPER_FIRST };
enum { S_PUNIS_AT_MAGNUS, S_CAKE_WIN, S_SHOP_300 };
typedef struct {
    AchInfo info;
    int kind;
    const char *s;
    int n, n2;
} Ach;
#define A(id, title, desc, group, badge, kind, s, n, n2) {{id, title, desc, ACH_##group, ACH_BADGE_##badge}, kind, s, n, n2}

enum { P_GOOMBELLA = 1, P_KOOPS, P_BOBBERY, P_YOSHI, P_FLURRIE, P_VIVIAN, P_MOWZ };

static const Ach k_ach[] = {
    // The story: each chapter's boss and Crystal Star, and the turns in between (the steps the scripts set there)
    A("blooper", "Calamari Calamity", "Defeat the Blooper in the Rogueport Sewers.", STORY, BOSS, K_STEP, "STG0_19", 0, 0),
    A("red_bones", "Bones in the Castle", "Defeat the Red Bones in Hooktail Castle.", STORY, BOSS, K_STEP, "STG1_11", 0,
      0),
    A("hooktail", "Dragon in the Castle", "Defeat Hooktail and take the Diamond Star.", STORY, STAR, K_STEP, "STG1_17", 0, 0),
    A("magnus", "Big Tree, Bigger Robot", "Defeat Magnus von Grapple in the Great Tree and take the Emerald Star.",
      STORY, STAR, K_STEP, "STG2_25", 0, 0),
    A("grubba", "Title Shot", "Defeat Macho Grubba at the Glitz Pit and take the Gold Star.", STORY, STAR, K_STEP,
      "STG3_32", 0, 0),
    A("doopliss_first", "Who's That?", "Beat the mysterious stranger in Creepy Steeple the first time.", STORY, BOSS,
      K_STEP, "STG4_10_02", 0, 0),
    A("doopliss", "Name Reclaimed", "Defeat Doopliss in Creepy Steeple, take back your name and the Ruby Star.", STORY,
      STAR, K_STEP, "STG4_15_03", 0, 0),
    A("cortez", "Pirate's Treasure", "Defeat Cortez and take the Sapphire Star.", STORY, STAR, K_STEP, "STG5_33", 0, 0),
    A("crump_keelhaul", "Repel Boarders", "Drive Lord Crump and his X-Nauts off Keelhaul Key.", STORY, BOSS, K_STEP,
      "STG5_43", 0, 0),
    A("smorg", "Last Stop", "Defeat the Smorg on top of the Excess Express.", STORY, BOSS, K_STEP, "STG6_48", 0, 0),
    A("garnet", "Garnet in Hand", "Take the Garnet Star in Poshley Heights.", STORY, STAR, K_STEP, "STG6_54", 0, 0),
    A("fahr_cannon", "Fire the Cannon", "Get the mayor of Fahr Outpost to fire the town's cannon.", STORY, BOSS, K_STEP,
      "STG7_04", 0, 0),
    A("magnus2", "Version Two", "Defeat Magnus von Grapple 2.0 at the X-Naut Fortress and take the Crystal Star.",
      STORY, STAR, K_STEP, "STG7_20", 0, 0),
    A("gloomtail", "The Other Dragon", "Defeat Gloomtail in the Palace of Shadow.", STORY, BOSS, K_STEP, "STG8_04", 0, 0),
    A("sirens", "Encore", "Defeat the Shadow Sirens in the Palace of Shadow.", STORY, BOSS, K_STEP, "STG8_07", 0, 0),
    A("bowser_kammy", "Koopa Troubles", "Defeat Bowser and Kammy in the Palace of Shadow.", STORY, BOSS, K_STEP,
      "STG8_15", 0, 0),
    A("ending", "Happily Ever After", "Finish the last chapter and see the story to its end.", STORY, STAR, K_STEP,
      "STG9_01", 0, 0),
    // The partners
    A("goombella", "Student of Ruins", "Goombella joins the party in Rogueport.", PARTNERS, PARTNER, K_PARTNER, NULL,
      P_GOOMBELLA, 0),
    A("koops", "Coming Out of His Shell", "Koops joins the party in Petalburg.", PARTNERS, PARTNER, K_PARTNER, NULL,
      P_KOOPS, 0),
    A("flurrie", "Grand Entrance", "Madame Flurrie joins the party in Boggly Woods.", PARTNERS, PARTNER, K_PARTNER,
      NULL, P_FLURRIE, 0),
    A("yoshi", "Hatched", "The Yoshi kid joins the party at the Glitz Pit.", PARTNERS, PARTNER, K_PARTNER, NULL,
      P_YOSHI, 0),
    A("vivian", "Out of the Shadows", "Vivian joins the party in Twilight Town.", PARTNERS, PARTNER, K_PARTNER, NULL,
      P_VIVIAN, 0),
    A("bobbery", "Back at Sea", "Admiral Bobbery joins the party.", PARTNERS, PARTNER, K_PARTNER, NULL, P_BOBBERY, 0),
    A("rank_super", "All Super", "Raise every partner to Super Rank.", PARTNERS, PARTNER, K_RANK_ALL, NULL, 1, 0),
    A("rank_ultra", "All Ultra", "Raise every partner to Ultra Rank.", PARTNERS, PARTNER, K_RANK_ALL, NULL, 2, 0),
    // Boots, hammers and the black chests' curses
    A("super_boots", "Higher Ground", "Find the Super Boots.", UPGRADES, BOOTS, K_ITEM, "ITEM_KEY_BOOTS_LV2", 0, 0),
    A("super_hammer", "Spin to Win", "Find the Super Hammer.", UPGRADES, HAMMER, K_ITEM, "ITEM_KEY_KAITEN_HAMMER", 0, 0),
    A("ultra_boots", "Spring in the Step", "Find the Ultra Boots.", UPGRADES, BOOTS, K_ITEM, "ITEM_KEY_BELLOWS", 0, 0),
    A("ultra_hammer", "Heavy Hitter", "Find the Ultra Hammer.", UPGRADES, HAMMER, K_ITEM, "ITEM_KEY_HAMMER_LV3", 0, 0),
    A("curse_plane", "Folded", "Take the plane curse from the black chest in the Rogueport Sewers.", UPGRADES, CURSE,
      K_STEP, "STG0_12_02", 0, 0),
    A("curse_paper", "Paper Thin", "Take the paper curse from the black chest in Hooktail Castle.", UPGRADES, CURSE,
      K_STEP, "STG1_13_01_01", 0, 0),
    A("curse_tube", "Rolled Up", "Take the tube curse from the black chest in Twilight Town.", UPGRADES, CURSE, K_STEP,
      "STG4_04_01", 0, 0),
    A("curse_boat", "Paper Sailor", "Take the boat curse from the black chest in Pirate's Grotto.", UPGRADES, CURSE,
      K_STEP, "STG5_21_01", 0, 0),
    // Mario's growth and a few counts
    A("level_10", "B-List", "Reach level 10.", GROWTH, LEVEL, K_LEVEL, NULL, 10, 0),
    A("level_20", "A-List", "Reach level 20.", GROWTH, LEVEL, K_LEVEL, NULL, 20, 0),
    A("level_30", "Superstar", "Reach level 30.", GROWTH, LEVEL, K_LEVEL, NULL, 30, 0),
    A("star_pieces", "Every Last Piece", "Find all 100 Star Pieces.", GROWTH, PIECE, K_GSW, "GSW_ITEM_STARPIECE_NUM", 100,
      0),
    A("inn_50", "Frequent Guest", "Spend 50 nights at inns.", GROWTH, INN, K_GSW, "GSW_EVENT_KINOPIO_HOUSE_COUNT", 50, 0),
    A("power_bounce_15", "Bounce House", "Land 15 Power Bounce jumps in a row.", GROWTH, JUMP, K_POUCH, NULL, 15, 0x46),
    // Along the way (the story's steps where the remake sets them; flags by the events that set them)
    A("punis_at_magnus", "Full Army", "Bring every puni along to Magnus von Grapple in the Great Tree.", STORY, PARTNER,
      K_SPECIAL, NULL, S_PUNIS_AT_MAGNUS, 0),
    A("cake_win", "Sugar Crash", "Win a Glitz Pit fight after eating the poisoned cake.", STORY, BOSS, K_SPECIAL, NULL,
      S_CAKE_WIN, 0),
    A("frankie", "True Love", "Watch Frankie confess his love to Francesca.", STORY, STAR, K_STEP, "STG5_64", 0, 0),
    A("stew", "Stew Sleuth", "Solve the case of the stolen stew on the Excess Express.", STORY, STAR, K_STEP, "STG6_05",
      0, 0),
    A("sticky", "Sticky Business", "Solve the case of the sticky explosion on the Excess Express.", STORY, STAR, K_STEP,
      "STG6_27", 0, 0),
    A("eight_bit", "Retro", "Turn into 8-bit Mario in the X-Naut Fortress.", STORY, LEVEL, K_FLAG,
      "GSWF_AJI_15_ROOM_KEY", 0, 0),
    A("jabble", "Spiky Recruit", "Get Jabble to join the punis.", PARTNERS, PARTNER, K_FLAG, "GSWF_MRI_CHIBITOGE", 0, 0),
    A("mowz", "Anonymous Admirer", "Finish the anonymous trouble: its sender joins the party.", PARTNERS, PARTNER,
      K_PARTNER, NULL, P_MOWZ, 0),
    // Side quests
    A("coins_back", "Change Returned", "Find the thief who took your coins in Rogueport and get them back.", SIDE, COIN,
      K_FLAG, "GSEF_GOR_02_DEARU_EVENT_SKIP", 0, 0),
    A("trouble_1", "Happy to Help", "Finish a trouble from the Trouble Center.", SIDE, NOTE, K_FLAGS, "GSWF_IRI_COMP_%02d",
      1, 30),
    A("trouble_10", "Trouble Shooter", "Finish 10 troubles.", SIDE, NOTE, K_FLAGS, "GSWF_IRI_COMP_%02d", 10, 30),
    A("trouble_20", "In Demand", "Finish 20 troubles.", SIDE, NOTE, K_FLAGS, "GSWF_IRI_COMP_%02d", 20, 30),
    A("trouble_30", "No Trouble Left", "Finish every trouble.", SIDE, NOTE, K_FLAGS, "GSWF_IRI_COMP_%02d", 30, 30),
    A("shop_300", "Loyal Customer", "Collect 300 shop points.", SIDE, COIN, K_SPECIAL, NULL, S_SHOP_300, 0),
    // The Journal's logs: the game's badges (88, romfs data/character/data_character_item.elf), the Tattle log's
    // entries (134, data/battle/data_Monosiri.elf), the recipes (RetroAchievements' 57)
    A("badges_half", "Badge Collector", "Find 44 of the game's 88 badges.", GROWTH, BADGE, K_LOG, NULL, 44, L_BADGES),
    A("badges_all", "Every Badge", "Find all 88 badges.", GROWTH, BADGE, K_LOG, NULL, 88, L_BADGES),
    A("tattles_half", "Field Notes", "Fill half of the Tattle log.", GROWTH, NOTE, K_LOG, NULL, 67, L_TATTLES),
    A("tattles_all", "Know-It-All", "Fill the whole Tattle log.", GROWTH, NOTE, K_LOG, NULL, 134, L_TATTLES),
    A("recipes_all", "Master Chef", "Cook all 57 of Zess T.'s recipes.", SIDE, NOTE, K_LOG, NULL, 57, L_RECIPES),
    // Battles: the enemies' units, as the battle holds them (gameflags.c flags_battle_units)
    A("crump_quick", "Timed Hits", "Defeat Lord Crump at the harbor within two turns.", BATTLE, JUMP, K_BATTLE, NULL,
      B_CRUMP_QUICK, 0),
    A("muted", "No Crickets", "Defeat Hooktail without Attack FX R's chirp to help.", BATTLE, BOSS, K_BATTLE, NULL,
      B_MUTED, 0),
    A("cortez_sword", "Pirate's Way", "Defeat Cortez wearing Hammerman, with Bobbery the only partner in the fight.",
      BATTLE, BOSS, K_BATTLE, NULL, B_CORTEZ_SWORD, 0),
    A("double_pain", "Twice the Pain", "Defeat the Shadow Queen wearing Double Pain.", BATTLE, BOSS, K_BATTLE, NULL,
      B_DOUBLE_PAIN, 0),
    A("showstopper", "Curtain Call", "Defeat Bowser or Kammy Koopa in the Palace of Shadow with Showstopper.", BATTLE,
      STAR, K_BATTLE, NULL, B_SHOWSTOPPER, 0),
    A("gulp_pokey", "Whole Pokey", "Have Yoshi gulp down a Pokey or a Poison Pokey.", BATTLE, JUMP, K_BATTLE, NULL,
      B_GULP_POKEY, 0),
    A("grubba_fast", "Clean Fight", "Defeat Macho Grubba with him going Fast no more than once.", BATTLE, BOSS,
      K_BATTLE, NULL, B_GRUBBA_FAST, 0),
    A("allergic", "Achoo", "Make Mario Allergic in a battle.", BATTLE, JUMP, K_BATTLE, NULL, B_ALLERGIC, 0),
    A("poison_shroom", "Lucky Mushroom", "Have a Poisoned Shroom heal Mario in a battle.", BATTLE, JUMP, K_BATTLE, NULL,
      B_POISON_SHROOM, 0),
    A("sweet_treat", "Sweet Tooth", "Recover at least 10 HP and 6 FP with one Sweet Treat.", BATTLE, STAR, K_BATTLE,
      NULL, B_SWEET_TREAT, 0),
    A("sweet_feast", "Second Helping", "Recover at least 40 HP and 18 FP with one Sweet Feast.", BATTLE, STAR, K_BATTLE,
      NULL, B_SWEET_FEAST, 0),
    A("power_lift", "Pumped Up", "Raise both Attack and Defense by 3 with one Power Lift.", BATTLE, STAR, K_BATTLE, NULL,
      B_POWER_LIFT, 0),
    A("crowd", "Crowd Pleaser", "Earn more than 3 bars of Star Power with one action.", BATTLE, STAR, K_BATTLE, NULL,
      B_CROWD, 0),
    A("fan", "Fan Mail", "Catch an item the audience throws to you.", BATTLE, JUMP, K_BATTLE, NULL, B_FAN, 0),
    A("quiz1", "Wrong Answer", "Miss a question of Petal Meadows' quiz and win the fight it brings.", BATTLE, JUMP,
      K_BATTLE, NULL, B_QUIZ1, 0),
    A("quiz2", "Wrong Again", "Miss a question of the X-Naut Fortress's quiz and win the fight it brings.", BATTLE,
      JUMP, K_BATTLE, NULL, B_QUIZ2, 0),
    A("gus", "Past the Guard", "Defeat Gus in Rogueport.", BATTLE, JUMP, K_BATTLE, NULL, B_GUS, 0),
    A("early_bird", "Early Bird", "Defeat Gus before the Blooper.", BATTLE, JUMP, K_BATTLE, NULL, B_EARLY_BIRD, 0),
    A("two_for_one", "Both Tentacles", "Defeat the Blooper, taking out its tentacles together each time.", BATTLE,
      BOSS, K_BATTLE, NULL, B_TWO_FOR_ONE, 0),
    A("gold_fuzzy", "Golden Guard", "Defeat the Gold Fuzzy while losing less than 3 HP in the fight.", BATTLE, BOSS,
      K_BATTLE, NULL, B_GOLD_FUZZY, 0),
    A("magnus_hands", "Hands Off", "Defeat Magnus von Grapple without destroying his hands.", BATTLE, BOSS, K_BATTLE,
      NULL, B_MAGNUS_HANDS, 0),
    A("wings_of_night", "Night Flight", "Beat the Wings of Night in the Glitz Pit.", BATTLE, JUMP, K_BATTLE, NULL,
      B_WINGS, 0),
    A("bowser_pit", "Surprise Guest", "Defeat Bowser in the Glitz Pit.", BATTLE, BOSS, K_BATTLE, NULL, B_BOWSER_PIT,
      0),
    A("rawk_hawk", "New Champion", "Defeat Rawk Hawk and take the title.", BATTLE, BOSS, K_BATTLE, NULL, B_RAWK_HAWK, 0),
    A("atomic_boo", "Boo Buster", "Defeat the Atomic Boo in Creepy Steeple.", BATTLE, BOSS, K_BATTLE, NULL,
      B_ATOMIC_BOO, 0),
    A("boo_boo", "Solo Scare", "Defeat the Atomic Boo with no partner in the fight.", BATTLE, BOSS, K_BATTLE, NULL,
      B_BOO_BOO, 0),
    A("fight_friends", "Old Friends", "Defeat Doopliss after beating every partner on his side.", BATTLE, BOSS,
      K_BATTLE, NULL, B_FRIENDS, 0),
    A("grodus", "Grounded Grodus", "Defeat Sir Grodus in the Palace of Shadow.", BATTLE, BOSS, K_BATTLE, NULL,
      B_GRODUS, 0),
    A("amazy", "Golden Flower", "Defeat an Amazy Dayzee.", BATTLE, STAR, K_BATTLE, NULL, B_AMAZY, 0),
    A("wahrio", "L and W", "Wear the L Emblem and the W Emblem together.", GROWTH, BADGE, K_WORN,
      "ITEM_BADGE_SUPER_EMBLEM_L ITEM_BADGE_SUPER_EMBLEM_W", 2, 0),
    // (the tales are messages: reading one sets GF_MSG_<its label>; Grifty's 16 in gor_shop, Wonky's 38 in tik_shop -
    // 0000 and 0002 to 0038)
    A("grifty", "Every Tale", "Hear all 16 of Grifty's tales.", SIDE, NOTE, K_FLAGS0, "GF_MSG_jperfect_code_%04d", 16,
      15),
    A("wonky", "Know-a-Lot", "Hear all 38 of Wonky's stories.", SIDE, NOTE, K_FLAGS0, "GF_MSG_jketi_code_%04d", 38, 38),
    A("luigi_books", "Super Reader", "Buy all five Super Luigi books.", SIDE, NOTE, K_FLAGS,
      "SysItem_ITEM_KEY_LUIGI__BOOK%d_Collected", 5, 5),
    // The Pianta Parlor's games: their scoreboards' best results (records only within what the games can give: the
    // units aren't checked against a played game yet)
    A("plane_far", "Long Haul", "Fly farther than 375.14 in the Plane Game.", SIDE, COIN, K_RECORD, NULL, R_PLANE_FAR, 0),
    A("plane_coins", "Token Collector", "Finish the Plane Game with 40 or more Pianta tokens.", SIDE, COIN, K_RECORD,
      NULL, R_PLANE_COINS, 0),
    A("tube_time", "Smooth Roll", "Finish the Tube Game with more than 2:13:20 left.", SIDE, COIN, K_RECORD, NULL,
      R_TUBE_TIME, 0),
    A("boat_time", "Fast Sailing", "Finish the Boat Game with more than 1:33:15 left.", SIDE, COIN, K_RECORD, NULL,
      R_BOAT_TIME, 0),
    // Scenes known by a message only they show (reading one sets GF_MSG_<its label>; romfs msg/US_English_Final)
    A("train_quiz", "Pop Quiz", "Answer the Toad kid's quiz on the Excess Express.", SIDE, NOTE, K_ANY,
      "GF_MSG_stg6_rsh_c_47_01 GF_MSG_stg6_rsh_c_47_02 GF_MSG_stg6_rsh_c_47_03", 0, 0),
    A("shooting_star", "Dinner Is Served", "Get the mother in Twilight Town's thanks for feeding her children.", SIDE,
      NOTE, K_FLAG, "GF_MSG_stg4_usu_68", 0, 0),
    A("diary", "You Looked", "Read the ghost's diary on the Excess Express.", SIDE, CURSE, K_FLAG,
      "GF_MSG_stg6_rsh_diary_05", 0, 0),
    // (a map object with an item records GSWF_<MAP>_$$<its name> when it gives it - romfs data/map/<map>/data_Mobj.elf:
    // hei_13's Mobj_CandyBarD_1 holds the Horsetail)
    A("candy_cane", "Sweet Strike", "Knock the Horsetail out of the candy cane in Petal Meadows.", SIDE, COIN, K_FLAG,
      "GSWF_HEI_13_$$Mobj_CandyBarD_1", 0, 0),
    A("pit_50", "Strange Sack", "Take the Strange Sack from the Pit of 100 Trials' 50th floor.", SIDE, COIN, K_ITEM,
      "ITEM_KEY_POUCH", 0, 0),
    A("paper_first", "Paper Champion", "Take first place in the Paper Game.", SIDE, COIN, K_RECORD, NULL, R_PAPER_FIRST,
      0),
    A("pit_100", "Bottom of the Pit", "Defeat what waits on the 100th floor of the Pit of 100 Trials.", SIDE, BOSS, K_FLAG,
      "GSWF_JON_ZONBABA_DEAD", 0, 0),
};
#define N_ACH ((int)(sizeof k_ach / sizeof *k_ach))

static const char *const k_groups[ACH_GROUPS] = {"Story", "Partners", "Boots, hammers and curses", "Mario", "Side quests",
                                                    "Battles"};

// ------------------------------------------------------------------ earned: achievements.txt
// One line per achievement earned: its id and when (Unix time). Read once; each new one appended.
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int64_t g_earned[N_ACH];
static bool g_loaded, g_file_bad;
static int g_popup[16], g_npopup;  // earned, waiting for the popup

static void file_path(char *out, size_t n) {
    const char *e = getenv("LARECOMP_ACHIEVEMENTS_FILE");  // (tests)
    if (e && *e) snprintf(out, n, "%s", e);
    else snprintf(out, n, "%s/achievements.txt", rt_data_root());
}

static void load_locked(void) {
    if (g_loaded) return;
    g_loaded = true;
    char path[1100], line[256], id[64];
    file_path(path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return;  // (none yet)
    while (fgets(line, sizeof line, f)) {
        long long when;
        if (sscanf(line, "%63s %lld", id, &when) != 2 || when <= 0) continue;
        for (int i = 0; i < N_ACH; i++)
            if (!strcmp(id, k_ach[i].info.id) && !g_earned[i]) g_earned[i] = when;
    }
    if (ferror(f)) g_file_bad = true;
    fclose(f);
}

static void award(int i, const char *why) {
    pthread_mutex_lock(&g_lock);
    load_locked();
    if (g_earned[i]) { pthread_mutex_unlock(&g_lock); return; }
    int64_t now = (int64_t)time(NULL);
    g_earned[i] = now;
    char path[1100];
    file_path(path, sizeof path);
    FILE *f = fopen(path, "ab");
    bool ok = f && fprintf(f, "%s %lld\n", k_ach[i].info.id, (long long)now) > 0;
    if (f && fclose(f)) ok = false;
    if (!ok) g_file_bad = true;
    if (g_settings.ach_popups && g_npopup < (int)(sizeof g_popup / sizeof *g_popup)) g_popup[g_npopup++] = i;
    pthread_mutex_unlock(&g_lock);
    LOG("[achievements] earned \"%s\" (%s)%s\n", k_ach[i].info.title, why, ok ? "" : " - achievements.txt not written");
    ra_earned();  // (logged in to RetroAchievements: sent to the account, runtime/retroach.c)
}

// ------------------------------------------------------------------ the look, twice a second
// The flags the list asks about, by name (sorted, for gameflags.c's one walk), and the steps' places
#define MAX_NAMES 512
static const char *g_gswf[MAX_NAMES], *g_gsw[MAX_NAMES];
static char g_name_pool[MAX_NAMES][80];
static int g_ngswf, g_ngsw, g_npool, g_step_at[N_ACH];
static bool g_prepared;
static int cmp_str(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }
static const char *pooled(const char *fmt, int k) {  // (a name made from a pattern, kept for the run)
    if (g_npool == MAX_NAMES) return "";
    snprintf(g_name_pool[g_npool], sizeof g_name_pool[0], fmt, k);
    return g_name_pool[g_npool++];
}
static const char *pooled_s(const char *fmt, const char *v) {
    if (g_npool == MAX_NAMES) return "";
    snprintf(g_name_pool[g_npool], sizeof g_name_pool[0], fmt, v);
    return g_name_pool[g_npool++];
}
static const char *g_item_flag[N_ACH];  // (K_ITEM: its SysItem_<item>_Collected)
static void want_gswf(const char *name) { if (g_ngswf < MAX_NAMES) g_gswf[g_ngswf++] = name; }
static void want_gsw(const char *name) { if (g_ngsw < MAX_NAMES) g_gsw[g_ngsw++] = name; }
static void prepare(void) {
    g_prepared = true;
    for (int i = 0; i < N_ACH; i++) {
        const Ach *a = &k_ach[i];
        g_step_at[i] = a->kind == K_STEP ? flags_step_index(a->s) : -1;
        if (a->kind == K_STEP && g_step_at[i] < 0) LOG("[achievements] \"%s\": no step %s in the game's list\n", a->info.title, a->s);
        if (a->kind == K_ITEM) want_gswf(g_item_flag[i] = pooled_s("SysItem_%s_Collected", a->s));
        if (a->kind == K_GSW) want_gsw(a->s);
        if (a->kind == K_FLAG) want_gswf(a->s);
        if (a->kind == K_ANY) {  // (each name pooled: s holds them apart by spaces)
            const char *p = a->s;
            while (*p) {
                const char *e = strchr(p, ' ');
                size_t n = e ? (size_t)(e - p) : strlen(p);
                char one[80];
                if (n < sizeof one) memcpy(one, p, n), one[n] = 0, want_gswf(pooled_s("%s", one));
                p += n;
                while (*p == ' ') p++;
            }
        }
        if (a->kind == K_FLAGS || a->kind == K_FLAGS0)
            for (int k = a->kind == K_FLAGS0 ? 0 : 1; k <= a->n2; k++) want_gswf(pooled(a->s, k));
    }
    want_gsw("GSW_MRI_PUNI_NUM_NOW"), want_gsw("GSW_MRI_PUNI_MAX_NOW");  // (special: all the punis at Magnus)
    want_gswf("GSWF_TOU_08_DOKU_CAKE_EAT");                           // (special: a win after the poisoned cake)
    qsort(g_gswf, (size_t)g_ngswf, sizeof *g_gswf, cmp_str);
    qsort(g_gsw, (size_t)g_ngsw, sizeof *g_gsw, cmp_str);
}
static int find_name(const char *const *list, int n, const char *name) {
    const char *const *hit = bsearch(&name, list, (size_t)n, sizeof *list, cmp_str);
    return hit ? (int)(hit - list) : -1;
}

// One look: each achievement's count (have) and whether it's met; false when the game isn't in a file yet
typedef struct {
    bool ok;
    int step, level, ranks_at[3];  // ranks_at[r]: partners at rank r or above
    int star_points, shop_points, logs[L_COUNT];
    int32_t gswf[MAX_NAMES], gsw[MAX_NAMES];
} Look;
static int gswf_of(const Look *l, const char *name) { int k = find_name(g_gswf, g_ngswf, name); return k >= 0 ? l->gswf[k] : 0; }
static int gsw_of(const Look *l, const char *name) { int k = find_name(g_gsw, g_ngsw, name); return k >= 0 ? l->gsw[k] : 0; }
static bool look(Look *l) {
    memset(l, 0, sizeof *l);
    const char *map = game_level_name();
    if (!strcmp(map, "-") || !strncmp(map, "dmo", 3)) return false;  // (the title screen: no file yet)
    l->step = flags_story_index();
    l->level = flags_pouch_u16(0x32);
    if (l->step < 0 || l->level < 0) return false;
    for (int r = 0; r < 3; r++)
        for (int id = 1; id < 8; id++) l->ranks_at[r] += flags_partner_joined(id) > 0 && flags_partner_rank(id) >= r;
    if (!flags_read_gswf(g_gswf, g_ngswf, l->gswf) || !flags_read_gsw(g_gsw, g_ngsw, l->gsw)) return false;
    l->star_points = flags_pouch_u16(0x3e);
    l->logs[L_BADGES] = flags_count_on("SysItem_ITEM_BADGE_", "_Collected");  // (the badge log: every badge ever had)
    l->logs[L_RECIPES] = flags_count_on("GSWF_COOKED_", "");                  // (gor_01_Cooking's cooking_flag)
    l->logs[L_TATTLES] = flags_count_on("GSWF_BTL_MONOSIRI_", "");            // (the Tattle log's, 0x7000790f50)
    l->shop_points = flags_shop_points();
    l->ok = true;
    return true;
}
static int count_of(const Look *l, int i, int *need) {
    const Ach *a = &k_ach[i];
    *need = 1;
    switch (a->kind) {
    case K_STEP: return g_step_at[i] >= 0 && l->step >= g_step_at[i];
    case K_PARTNER: return flags_partner_joined(a->n) > 0;
    case K_ITEM: return gswf_of(l, g_item_flag[i]) != 0;
    case K_FLAG: return gswf_of(l, a->s) != 0;
    case K_ANY: {
        const char *p = a->s;
        while (*p) {
            const char *e = strchr(p, ' ');
            size_t n = e ? (size_t)(e - p) : strlen(p);
            char one[80];
            if (n < sizeof one) {
                memcpy(one, p, n), one[n] = 0;
                if (gswf_of(l, one)) return 1;
            }
            p += n;
            while (*p == ' ') p++;
        }
        return 0;
    }
    case K_FLAGS: case K_FLAGS0: {
        int c = 0;
        char name[80];
        for (int k = a->kind == K_FLAGS0 ? 0 : 1; k <= a->n2; k++) snprintf(name, sizeof name, a->s, k), c += gswf_of(l, name) != 0;
        *need = a->n;
        return c;
    }
    case K_SPECIAL: case K_BATTLE: return 0;  // (earned at a moment, not by a count)
    case K_RECORD: {
        float r;
        int coins;
        *need = 1;
        switch (a->n) {
        case R_PLANE_FAR: return flags_minigame_best(0x54f0, &r, &coins) && r > 375.14f && r < 2000;
        case R_PLANE_COINS: return flags_minigame_best(0x54f0, &r, &coins) && coins >= 40 && coins < 500;
        case R_TUBE_TIME: return flags_minigame_best(0x5690, &r, &coins) && r > 133.33f && r < 400;  // (seconds)
        case R_BOAT_TIME: return flags_minigame_best(0x55c0, &r, &coins) && r > 93.25f && r < 400;
        case R_PAPER_FIRST: { extern int flags_paper_best_rank(void); return flags_paper_best_rank() == 1; }
        }
        return 0;
    }
    case K_WORN: {  // (how many of the badges are worn)
        *need = a->n;
        int have = 0;
        char ids[160], *save = NULL;
        snprintf(ids, sizeof ids, "%s", a->s);
        for (char *t = strtok_r(ids, " ", &save); t; t = strtok_r(NULL, " ", &save)) have += flags_badge_worn(t) > 0;
        return have;
    }
    case K_LOG: *need = a->n; return l->logs[a->n2] > 0 ? l->logs[a->n2] : 0;
    case K_LEVEL: *need = a->n; return l->level;
    case K_RANK_ALL: *need = 7; return l->ranks_at[a->n < 3 ? a->n : 2];
    case K_GSW: *need = a->n; return gsw_of(l, a->s);
    case K_POUCH: { int v = flags_pouch_u16((unsigned)a->n2); *need = a->n; return v > 0 ? v : 0; }
    }
    return 0;
}

// The moments a count can't show, between the last look (p) and this one (l)
static bool special(int which, const Look *p, const Look *l) {
    switch (which) {
    case S_PUNIS_AT_MAGNUS: {  // the story reaches Magnus von Grapple (STG2_24) with every puni in the party
        int at = flags_step_index("STG2_24"), n = gsw_of(l, "GSW_MRI_PUNI_NUM_NOW"), max = gsw_of(l, "GSW_MRI_PUNI_MAX_NOW");
        return at >= 0 && p->step < at && l->step >= at && max > 0 && n >= max;
    }
    case S_CAKE_WIN:  // Star Points from a fight at the Glitz Pit while the poisoned cake's in effect (STG3_20_12)
        return gswf_of(l, "GSWF_TOU_08_DOKU_CAKE_EAT") && l->step == flags_step_index("STG3_20_12") &&
               p->star_points >= 0 && l->star_points > p->star_points;
    case S_SHOP_300:  // 300 shop points: seen there, or taken back down for the prize since the last look
        return (p->shop_points < 300 && l->shop_points >= 300) ||
               (p->shop_points >= 280 && l->shop_points >= 0 && l->shop_points < p->shop_points - 200);
    }
    return false;
}

static bool g_met[N_ACH];        // what each asked at the last look (the starting point after a load)
static Look g_prev;              // (the last look, for special())
static bool g_base_ok;           // g_met holds a look from this file
static char g_last_map[32] = "-";
static bool g_was_on;
static struct { bool ok; int have[N_ACH], need[N_ACH]; } g_shown;  // (the tab's counts: the latest look)

// ------------------------------------------------------------------ battles, every frame
// A battle's units come and go in the 64 slots; a unit of the enemy's whose HP goes from above 0 to 0 is defeated
// (one that leaves with HP left ran or was taken off). Per battle: what was seen, what fell, the HP Mario and the
// partner lost.
#include "gameflags_battle.h"
static struct {
    bool on;                          // units are there
    uint64_t ptr[64];
    int32_t hp[64];
    char kind[64][48];
    int party_lost, partners_seen;    // HP Mario and the partner lost; UNITKIND_PARTY_* units seen
    bool other_partner;               // (a partner other than Bobbery, UNITKIND_PARTY_BARREL, seen)
    int grubba_fast;                  // (Macho Grubba going Fast: his Fast turns from 0 to more)
    int enemies_seen, enemies_fell;   // (every enemy unit of the fight, and those defeated)
    int32_t fast_was[64];
    uint32_t action_seq;              // (the action - a weapon asked for - the sums below are for)
    int action_hp, action_fp, action_ap;  // (HP Mario and the partner, FP and Star Power gained in it)
    int32_t fp_was, ap_was;
    char action_weapon[64];
    bool bobbery;
    int seen[2], fell[2];             // [0] the Gullible partners (Doopliss's side), [1] Swoopers
    int hands_fell;                   // Magnus von Grapple's hands (ROCKET_PUNCH) destroyed
    bool arm_alone_fail;              // a Blooper tentacle down while the other stood (longer than half a second)
    int64_t arm_alone_since;          // (ms; 0: not now)
} g_btl;
static int64_t ms_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static bool enemy_is(const char *kind, const char *name) {  // UNITKIND_ENEMY_<name>
    return !strncmp(kind, "UNITKIND_ENEMY_", 15) && !strcmp(kind + 15, name);
}
static bool enemy_starts(const char *kind, const char *name) {
    return !strncmp(kind, "UNITKIND_ENEMY_", 15) && !strncmp(kind + 15, name, strlen(name));
}
static bool party_kind(const char *kind) { return !strcmp(kind, "UNITKIND_MARIO") || !strncmp(kind, "UNITKIND_PARTY_", 15); }
// Each attack's weapon: the attack scripts ask btl::command::GetWeaponAddress (0x700075e320: the unit id in w0, the
// std::string it returns through x8) for the attacker's weapon - its name, MARIO_WEAPON_SUKI (Showstopper),
// PARTY_WEAPON_PYS_LV1_* (Yoshi's Gulp), ITEM_WEAPON_* ... The last one asked for is the one hitting now.
static GuestFn g_get_weapon;
static char g_weapon[64];
static uint32_t g_weapon_seq;  // (a count: each weapon asked for)
static bool std_str(uint64_t s, char *out, size_t cap) {
    if (!((s >= HEAP_BASE && s + 24 <= HEAP_BASE + HEAP_MAX) || (s >= 0x7000000000ull && s + 24 <= 0x7100000000ull))) return false;
    uint8_t b = *(volatile uint8_t *)(uintptr_t)s;
    uint64_t len = b & 1 ? *(volatile uint64_t *)(uintptr_t)(s + 8) : b >> 1;
    uint64_t data = b & 1 ? *(volatile uint64_t *)(uintptr_t)(s + 16) : s + 1;
    if (!len || len >= cap) return false;
    memcpy(out, (const void *)(uintptr_t)data, len);
    out[len] = 0;
    for (uint64_t i = 0; i < len; i++) if (out[i] < 0x20 || out[i] > 0x7e) return false;
    return true;
}
static void rt_get_weapon(Cpu *c) {
    uint64_t res = c->x[8];
    g_get_weapon(c);
    char w[64];
    if (!std_str(res, w, sizeof w)) return;
    g_weapon_seq++;
    if (!strcmp(w, g_weapon)) return;
    snprintf(g_weapon, sizeof g_weapon, "%s", w);
    static unsigned logged;
    if (logged < 300) logged++, LOG("[battle] weapon %s\n", w);
}
// The audience's gifts: btl_audience's btlataudevtPresentItem_Get - the event for one caught - is the only script that
// asks _get_present_item (0x7000769c50, the item's name returned through x8). Hearts, flowers and coins aren't items.
static GuestFn g_get_present;
static void battle_award(int which, const char *kind);
static void rt_get_present(Cpu *c) {
    uint64_t res = c->x[8];
    g_get_present(c);
    char w[64];
    if (!std_str(res, w, sizeof w)) return;
    static unsigned logged;
    if (logged < 100) logged++, LOG("[battle] the audience's gift caught: %s\n", w);
    if (strncmp(w, "ITEM_", 5) || !strcmp(w, "ITEM_NULL") || !strcmp(w, "ITEM_USE_HEART") || !strcmp(w, "ITEM_USE_FLOWER") ||
        !strcmp(w, "ITEM_USE_COIN"))
        return;
    extern void battle_award_fan(void);
    battle_award_fan();
}
// Action commands' results: SetResultAC (0x700077c2a0, the result in w0) - (debug) logged to learn its values
static GuestFn g_set_result_ac;
static void rt_set_result_ac(Cpu *c) {
    int32_t r = (int32_t)c->x[0];
    static unsigned logged;
    if (logged < 300) logged++, LOG("[battle] action command result %d (weapon %s)\n", r, g_weapon);
    g_set_result_ac(c);
}
// ... and GetResultPrizeLv (0x700077c070: (id, offset), the result's level returned in w0) - (debug) logged
static GuestFn g_prize_lv;
static void rt_prize_lv(Cpu *c) {
    int32_t id = (int32_t)c->x[0], off = (int32_t)c->x[1];
    g_prize_lv(c);
    static unsigned logged;
    if (logged < 300) logged++, LOG("[battle] action command prize level %d (id %d offset %d, weapon %s)\n", (int32_t)c->x[0], id, off, g_weapon);
}
// An enemy met or hit on the field: the scripts' CallBattle (0x700065b530: (enemy, encounter type, attack, flags)).
// 0: a battle starts; 1: none, the enemy is beaten at once (a weaker one, with the First Attack or Bump Attack badge)
static GuestFn g_call_battle;
static void rt_call_battle(Cpu *c) {
    uint32_t type = (uint32_t)c->x[1];  // (0: touched, 0x20000: jumped on, others: the hammer, partners, items)
    g_call_battle(c);
    static unsigned logged;
    if (logged < 200)
        logged++, LOG("[battle] an enemy %s on the field (area %s, encounter type %#x): %s\n",
                      !type ? "touched" : type == 0x20000 ? "jumped on" : "hit", game_level_name(), type,
                      (uint32_t)c->x[0] & 1 ? "beaten at once, no battle (a badge)" : "a battle");
}
void achievements_hooks_init(void) {
    static bool hooked;
    if (hooked) return;
    g_get_weapon = dispatch_lookup(0x700075e320);
    g_get_present = dispatch_lookup(0x7000769c50);
    if (g_get_weapon) hle_override(0x700075e320, rt_get_weapon, "btl::command::GetWeaponAddress");
    if (g_get_present) hle_override(0x7000769c50, rt_get_present, "btl audience _get_present_item");
    g_prize_lv = dispatch_lookup(0x700077c070);
    if (g_prize_lv) hle_override(0x700077c070, rt_prize_lv, "btl GetResultPrizeLv");
    g_call_battle = dispatch_lookup(0x700065b530);
    if (g_call_battle) hle_override(0x700065b530, rt_call_battle, "CallBattle");
    g_set_result_ac = dispatch_lookup(0x700077c2a0);
    if (g_set_result_ac) hle_override(0x700077c2a0, rt_set_result_ac, "btl SetResultAC");
    hooked = true;
}

static void battle_award(int which, const char *kind) {
    if (!g_base_ok || !g_settings.achievements) return;
    for (int i = 0; i < N_ACH; i++)
        if (k_ach[i].kind == K_BATTLE && k_ach[i].n == which) {
            char why[128];
            snprintf(why, sizeof why, "%s defeated, area %s", kind + (strncmp(kind, "UNITKIND_", 9) ? 0 : 9),
                     game_level_name());
            award(i, why);
        }
}
void battle_award_fan(void) { battle_award(B_FAN, "UNITKIND_MARIO"); }
static void battle_defeated(const char *kind) {
    static unsigned logged;
    const char *area = game_level_name();  // (the field's: game.c keeps it through a battle)
    int turn = flags_battle_turn();
    if (logged < 200) logged++, LOG("[battle] %s defeated (turn %d, party lost %d HP so far)\n", kind, turn, g_btl.party_lost);
    if (enemy_is(kind, "KANBU1") && !strncmp(area, "gor", 3) && turn >= 0 && turn <= 2) battle_award(B_CRUMP_QUICK, kind);
    if (enemy_starts(kind, "GULLIBLE_")) g_btl.fell[0]++;
    g_btl.enemies_fell++;
    {   // (the quizzes: a wrong answer brings a fight - Petal Meadows' hei_07 at STG1_05, the X-Naut Fortress's aji_04
        //  at STG7_12, the steps before each quiz_end; all its enemies defeated)
        int at = flags_story_index();
        if (g_btl.enemies_fell >= g_btl.enemies_seen) {
            if (!strcmp(area, "hei_07") && at == flags_step_index("STG1_05")) battle_award(B_QUIZ1, kind);
            if (!strcmp(area, "aji_04") && at == flags_step_index("STG7_12")) battle_award(B_QUIZ2, kind);
        }
    }
    if (enemy_is(kind, "BASABASA")) g_btl.fell[1]++;
    if (enemy_starts(kind, "ROCKET_PUNCH")) g_btl.hands_fell++;
    if (enemy_is(kind, "MONBAN")) {
        battle_award(B_GUS, kind);
        int at = flags_story_index();
        if (at >= 0 && at <= 20) battle_award(B_EARLY_BIRD, kind);  // (before STG0_19 passes: the Blooper)
    }
    if (enemy_is(kind, "GESSO") && !g_btl.arm_alone_fail) battle_award(B_TWO_FOR_ONE, kind);
    if (enemy_is(kind, "GOLD_CHOROBON") && g_btl.party_lost < 3) battle_award(B_GOLD_FUZZY, kind);
    if (enemy_is(kind, "MAHORN") && !g_btl.hands_fell) battle_award(B_MAGNUS_HANDS, kind);
    if (enemy_is(kind, "BASABASA") && !strncmp(area, "tou", 3) && g_btl.fell[1] >= g_btl.seen[1] && g_btl.seen[1] >= 2)
        battle_award(B_WINGS, kind);
    if (enemy_is(kind, "KOOPA_TOU")) battle_award(B_BOWSER_PIT, kind);
    if (enemy_is(kind, "CHAMPION")) battle_award(B_RAWK_HAWK, kind);
    if (enemy_is(kind, "ATMIC_TERESA")) {
        battle_award(B_ATOMIC_BOO, kind);
        if (!g_btl.partners_seen) battle_award(B_BOO_BOO, kind);
    }
    if (enemy_is(kind, "RAMPELL") && g_btl.seen[0] > 0 && g_btl.fell[0] >= g_btl.seen[0]) battle_award(B_FRIENDS, kind);
    if (enemy_is(kind, "BATTEN_LEADER")) battle_award(B_GRODUS, kind);
    if (enemy_is(kind, "TWINKLING_PANSY")) battle_award(B_AMAZY, kind);
    if ((enemy_is(kind, "KOOPA") || enemy_is(kind, "KAMEC_OBABA")) && !strncmp(area, "las", 3) &&
        !strcmp(g_weapon, "MARIO_WEAPON_SUKI"))  // (Showstopper)
        battle_award(B_SHOWSTOPPER, kind);
    if ((enemy_is(kind, "SAMBO") || enemy_is(kind, "SAMBO_MUMMY")) &&
        (!strncmp(g_weapon, "PARTY_WEAPON_PYS_LV1", 20) || !strncmp(g_weapon, "PARTY_WEAPON_SWALLOW", 20)))  // (Gulp)
        battle_award(B_GULP_POKEY, kind);
    if (enemy_is(kind, "MACHO_GANCE") && g_btl.grubba_fast <= 1) battle_award(B_GRUBBA_FAST, kind);
    if (enemy_is(kind, "GONBABA") && flags_badge_worn("ITEM_BADGE_PIKKYORO_R") == 0) battle_award(B_MUTED, kind);
    if (enemy_is(kind, "SHADOW_QUEEN") && flags_badge_worn("ITEM_BADGE_2BAI_DAMAGE") > 0) battle_award(B_DOUBLE_PAIN, kind);
    if (enemy_is(kind, "CORTEZ") && flags_badge_worn("ITEM_BADGE_HAMMER_ONLY") > 0 && g_btl.bobbery && !g_btl.other_partner)
        battle_award(B_CORTEZ_SWORD, kind);
}
static void battle_frame(void) {
    static BattleUnit u[64];
    int n = flags_battle_units(u);
    if (n <= 0) { g_btl.on = false; return; }
    if (!g_btl.on) {  // a new battle
        memset(&g_btl, 0, sizeof g_btl);
        g_btl.on = true;
        g_btl.fp_was = g_btl.ap_was = -1;
        char kinds[512] = "";
        size_t at = 0;
        for (int i = 0; i < 64; i++)
            if (u[i].ptr) {
                int w = snprintf(kinds + at, sizeof kinds - at, "%s%s", at ? " " : "",
                                 u[i].kind + (strncmp(u[i].kind, "UNITKIND_", 9) ? 0 : 9));
                if (w > 0 && at + (size_t)w < sizeof kinds) at += (size_t)w;
            }
        static unsigned logged;
        if (logged < 100) logged++, LOG("[battle] begins (area %s): %s\n", game_level_name(), kinds);
    }
    bool arm_up[2] = {false, false}, arm_seen[2] = {false, false}, gesso_up = false;
    for (int i = 0; i < 64; i++) {
        if (u[i].ptr != g_btl.ptr[i] || strcmp(u[i].kind, g_btl.kind[i])) {  // a unit comes in (or the slot empties)
            g_btl.ptr[i] = u[i].ptr;
            snprintf(g_btl.kind[i], sizeof g_btl.kind[i], "%s", u[i].ptr ? u[i].kind : "");
            g_btl.hp[i] = u[i].ptr ? u[i].hp : 0;
            if (!u[i].ptr) continue;
            if (!strncmp(u[i].kind, "UNITKIND_PARTY_", 15)) {
                g_btl.partners_seen++;
                if (!strcmp(u[i].kind + 15, "BARREL")) g_btl.bobbery = true;
                else g_btl.other_partner = true;
            }
            if (enemy_starts(u[i].kind, "GULLIBLE_")) g_btl.seen[0]++;
            if (!strncmp(u[i].kind, "UNITKIND_ENEMY_", 15)) g_btl.enemies_seen++;
            if (enemy_is(u[i].kind, "BASABASA")) g_btl.seen[1]++;
        } else if (u[i].ptr) {
            if (party_kind(u[i].kind) && u[i].hp < g_btl.hp[i]) g_btl.party_lost += g_btl.hp[i] - u[i].hp;
            if (party_kind(u[i].kind) && u[i].hp > g_btl.hp[i] && g_btl.hp[i] > 0) {
                g_btl.action_hp += u[i].hp - g_btl.hp[i];
                if (!strcmp(u[i].kind, "UNITKIND_MARIO") && !strcmp(g_weapon, "ITEM_WEAPON_POISON_KINOKO"))
                    battle_award(B_POISON_SHROOM, "UNITKIND_MARIO");
            }
            if (g_btl.hp[i] > 0 && u[i].hp <= 0 && !strncmp(u[i].kind, "UNITKIND_ENEMY_", 15)) battle_defeated(u[i].kind);
            g_btl.hp[i] = u[i].hp;
        }
        if (!u[i].ptr) continue;
        if (enemy_is(u[i].kind, "MACHO_GANCE") && u[i].fast > 0 && g_btl.fast_was[i] <= 0) g_btl.grubba_fast++;
        g_btl.fast_was[i] = u[i].fast;
        if (!strcmp(u[i].kind, "UNITKIND_MARIO")) {
            if (u[i].allergic > 0) battle_award(B_ALLERGIC, "UNITKIND_MARIO");
            if (!strcmp(g_weapon, "MARIO_WEAPON_MUKI") && u[i].atk >= 3 && u[i].def >= 3)  // (Power Lift)
                battle_award(B_POWER_LIFT, "UNITKIND_MARIO");
        }
        if (enemy_is(u[i].kind, "GESSO") && u[i].hp > 0) gesso_up = true;
        int arm = enemy_is(u[i].kind, "GESSO_LEFT_ARM") ? 0 : enemy_is(u[i].kind, "GESSO_RIGHT_ARM") ? 1 : -1;
        if (arm >= 0) arm_seen[arm] = true, arm_up[arm] = arm_up[arm] || u[i].hp > 0;
    }
    // (each action's gains: FP and Star Power from the pouch - work + 0x1c and + 0x22, pouch::SetFP / GetAP)
    {
        extern int flags_pouch_u16(unsigned off);
        int32_t fp = flags_pouch_u16(0x1c), ap = flags_pouch_u16(0x22);
        if (g_btl.action_seq != g_weapon_seq) {
            static unsigned logged;
            if ((g_btl.action_hp || g_btl.action_fp || g_btl.action_ap) && logged < 200)
                logged++, LOG("[battle] that action (%s): +%d HP, +%d FP, +%d Star Power\n", g_btl.action_weapon,
                              g_btl.action_hp, g_btl.action_fp, g_btl.action_ap);
            g_btl.action_seq = g_weapon_seq, g_btl.action_hp = g_btl.action_fp = g_btl.action_ap = 0;
            snprintf(g_btl.action_weapon, sizeof g_btl.action_weapon, "%s", g_weapon);
        }
        else {
            if (fp > g_btl.fp_was && g_btl.fp_was >= 0) g_btl.action_fp += fp - g_btl.fp_was;
            if (ap > g_btl.ap_was && g_btl.ap_was >= 0) g_btl.action_ap += ap - g_btl.ap_was;
        }
        g_btl.fp_was = fp, g_btl.ap_was = ap;
        if (!strcmp(g_weapon, "MARIO_WEAPON_GENKI0") && g_btl.action_hp >= 10 && g_btl.action_fp >= 6)
            battle_award(B_SWEET_TREAT, "UNITKIND_MARIO");
        if (!strcmp(g_weapon, "MARIO_WEAPON_GENKI1") && g_btl.action_hp >= 40 && g_btl.action_fp >= 18)
            battle_award(B_SWEET_FEAST, "UNITKIND_MARIO");
        if (g_btl.action_ap >= 300) battle_award(B_CROWD, "UNITKIND_MARIO");  // (100 a bar: 3 at Chapter 3's 300)
    }
    // (the Blooper's tentacles: one down - its unit at 0 HP or gone - while the other still stands)
    bool alone = gesso_up && (arm_seen[0] || arm_seen[1]) && arm_up[0] != arm_up[1];
    if (!alone) g_btl.arm_alone_since = 0;
    else if (!g_btl.arm_alone_since) g_btl.arm_alone_since = ms_now();
    else if (ms_now() - g_btl.arm_alone_since > 500) g_btl.arm_alone_fail = true;
}

void achievements_ttyd_frame(void) {
    static unsigned frame;
    battle_frame();
    if (++frame % 15) return;  // (twice a second at 30 FPS)
    {   // (the Pianta Parlor's scoreboards, logged as they change: their units, for the records' achievements)
        static const struct { unsigned table; const char *game; } t[] = {
            {0x54f0, "Plane"}, {0x55c0, "Boat"}, {0x5690, "Tube"}, {0x5760, "Paper"}};
        static float last[4];
        static int last_coins[4];
        for (int i = 0; i < 4; i++) {
            float r;
            int coins;
            if (!flags_minigame_best(t[i].table, &r, &coins)) continue;
            if (r != last[i] || coins != last_coins[i]) {
                extern int flags_paper_best_rank(void);
                char place[32] = "";
                if (i == 3) snprintf(place, sizeof place, ", best place %d", flags_paper_best_rank());
                LOG("[achievements] Pianta Parlor %s Game scoreboard: best record %.3f, most tokens %d%s\n", t[i].game,
                    (double)r, coins, place);
                last[i] = r, last_coins[i] = coins;
            }
        }
    }
    if (!g_prepared) prepare();
    // from the title screen into a file (a load, a new game, back to the title): a new starting point
    const char *map = game_level_name();
    bool title = !strcmp(map, "-") || !strncmp(map, "dmo", 3), was_title = !strcmp(g_last_map, "-") ||
                 !strncmp(g_last_map, "dmo", 3);
    if (title != was_title) g_base_ok = false;
    snprintf(g_last_map, sizeof g_last_map, "%s", map);
    if (!g_settings.achievements) { g_was_on = false, g_base_ok = false; return; }
    if (!g_was_on) g_was_on = true, g_base_ok = false;  // (turned on: from now on)
    Look l;
    if (!look(&l)) return;
    bool met[N_ACH];
    pthread_mutex_lock(&g_lock);
    g_shown.ok = true;
    for (int i = 0; i < N_ACH; i++) {
        int need, have = count_of(&l, i, &need);
        met[i] = have >= need;
        g_shown.have[i] = have, g_shown.need[i] = need;
    }
    pthread_mutex_unlock(&g_lock);
    if (!g_base_ok) {
        memcpy(g_met, met, sizeof met);
        g_prev = l;
        g_base_ok = true;
        int already = 0;
        char ids[1024] = "";
        size_t at = 0;
        for (int i = 0; i < N_ACH; i++)
            if (met[i]) {
                already++;
                int w = snprintf(ids + at, sizeof ids - at, "%s%s", at ? " " : "", k_ach[i].info.id);
                if (w > 0 && at + (size_t)w < sizeof ids) at += (size_t)w;
            }
        LOG("[achievements] counting from here (area %s, step %d, level %d): %d of %d already met by this file%s%s\n",
            map, l.step, l.level, already, N_ACH, already ? ": " : "", ids);
        const char *t = getenv("LARECOMP_ACH_TEST_FORGET");  // (test) that one as if not met yet: earned next look
        for (int i = 0; t && i < N_ACH; i++)
            if (!strcmp(t, k_ach[i].info.id)) g_met[i] = false;
        return;
    }
    for (int i = 0; i < N_ACH; i++) {
        bool now = k_ach[i].kind == K_SPECIAL ? special(k_ach[i].n, &g_prev, &l) : met[i] && !g_met[i];
        if (now) {
            char why[96];
            snprintf(why, sizeof why, "area %s, step %d", map, l.step);
            award(i, why);
        }
        g_met[i] = met[i];
    }
    g_prev = l;
}

RT_ON_RESET(achievements_reset) {
    g_base_ok = false;
    snprintf(g_last_map, sizeof g_last_map, "-");
}

// (Metroid Prime's hooks: nothing here)
void achievements_frame(uint64_t gs, uint64_t ps, uint64_t sm) { (void)gs, (void)ps, (void)sm; }
void achievements_room(const uint8_t id[16], const char *name) { (void)id, (void)name; }
void achievements_save_read(void) {}

// ------------------------------------------------------------------ for the UI
int ach_count(void) { return N_ACH; }
const AchInfo *ach_info(int i) { return i >= 0 && i < N_ACH ? &k_ach[i].info : NULL; }
const char *ach_group_name(int g) { return g >= 0 && g < ACH_GROUPS ? k_groups[g] : ""; }

int64_t ach_earned(int i) {
    if (i < 0 || i >= N_ACH) return 0;
    pthread_mutex_lock(&g_lock);
    load_locked();
    int64_t t = g_earned[i];
    pthread_mutex_unlock(&g_lock);
    return t;
}

bool ach_file_error(void) {
    pthread_mutex_lock(&g_lock);
    load_locked();
    bool bad = g_file_bad;
    pthread_mutex_unlock(&g_lock);
    return bad;
}

bool ach_progress(int i, int *have, int *need, bool *percent) {
    if (i < 0 || i >= N_ACH) return false;
    int k = k_ach[i].kind;
    if (k != K_LEVEL && k != K_RANK_ALL && k != K_GSW && k != K_POUCH && k != K_FLAGS && k != K_FLAGS0 && k != K_LOG &&
        k != K_WORN)
        return false;
    *percent = false;
    pthread_mutex_lock(&g_lock);
    bool ok = g_shown.ok;
    *have = g_shown.have[i], *need = g_shown.need[i];
    pthread_mutex_unlock(&g_lock);
    if (ok && *have > *need) *have = *need;
    return ok;
}

int ach_next_popup(void) {
    pthread_mutex_lock(&g_lock);
    int i = -1;
    if (g_npopup) {
        i = g_popup[0];
        memmove(g_popup, g_popup + 1, sizeof *g_popup * --g_npopup);
    }
    pthread_mutex_unlock(&g_lock);
    return i;
}

// ------------------------------------------------------------------ completion (Metroid Prime's: none here)
bool completion_get(Completion *out) { (void)out; return false; }
const char *completion_area_name(int a) { (void)a; return ""; }
int completion_upgrade_count(void) { return 0; }
const char *completion_upgrade_name(int i) { (void)i; return ""; }
const char *completion_artifact_name(int i) { (void)i; return ""; }
