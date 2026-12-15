// Host-side 1-slot-per-item stacking for Mario's consumable pouch (pouch + 0xc50).
// Keeps pouch + 0xc50 as the game's native 20-slot std::string array so vanilla saves and all 154+ read/UI sites
// remain untouched, while tracking per-slot stack counts g_counts[0..19] (1..20 before Strange Sack, 1..99 after)
// in <save_dir>/pouch_stacks.bin.
#include "pouch_stack.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../hle.h"
#include "../platform.h"
#include "../rt.h"
#include "../settings.h"

#define POUCH_GLOBAL_OFF 0xf0c0f0ull
#define POUCH_HEADER_SZ  0x48u
#define POUCH_KEY_OFF    0x50ull
#define POUCH_KEY_SLOTS  128
#define POUCH_ITEMS_OFF  0xc50ull
#define POUCH_MAX_SLOTS  20
#define STRIDE           0x18ull
#define STACK_MAGIC      0x54545944u
#define STACK_VERSION    3u
#define STACK_SLOTS      8

extern const char *g_save_dir;

typedef struct {
    uint32_t crc32;
    uint32_t used;
    uint16_t counts[POUCH_MAX_SLOTS];
} StackSlotRecord;

typedef struct {
    uint32_t magic;
    uint32_t version;
    StackSlotRecord slots[STACK_SLOTS];
} StackSaveFile;

typedef struct {
    char item_id[64];
    uint16_t count;
    bool used;
} SortSnapEntry;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint16_t g_counts[POUCH_MAX_SLOTS];
static char g_slot_ids[POUCH_MAX_SLOTS][64];
static bool g_synced = false;
static uint32_t g_expected_crc = 0;

static SortSnapEntry g_sort_snap[POUCH_MAX_SLOTS];
static uint64_t g_sort_pouch = 0;

static void stack_file_paths(char *path, size_t path_sz, char *tmp, size_t tmp_sz) {
    const char *env = getenv("LARECOMP_SAVE_DIR");
    const char *dir = (env && env[0]) ? env : (g_save_dir && g_save_dir[0]) ? g_save_dir : "user";
    snprintf(path, path_sz, "%s/pouch_stacks.bin", dir);
    if (tmp && tmp_sz) snprintf(tmp, tmp_sz, "%s/pouch_stacks.bin.tmp", dir);
}

static bool guest_ptr_ok(uint64_t p, size_t sz) {
    return p >= GUEST_LO && p + sz <= GUEST_HI;
}

static uint64_t get_pouch_ptr(void) {
    uint64_t slot = MAIN_BASE + POUCH_GLOBAL_OFF;
    if (!guest_ptr_ok(slot, 8)) return 0;
    uint64_t pp = *(const volatile uint64_t *)(uintptr_t)slot;
    if (!guest_ptr_ok(pp, 8)) return 0;
    uint64_t p = *(const volatile uint64_t *)(uintptr_t)pp;
    if (!guest_ptr_ok(p, POUCH_ITEMS_OFF + POUCH_MAX_SLOTS * STRIDE)) return 0;
    return p;
}

static bool read_std_string(uint64_t addr, char *out, size_t out_sz) {
    if (!out_sz || !guest_ptr_ok(addr, 24)) return false;
    const uint8_t *b = (const uint8_t *)(uintptr_t)addr;
    uint8_t tag = b[0];
    size_t len = 0;
    uint64_t src = 0;
    if (!(tag & 1)) {
        len = (size_t)(tag >> 1);
        if (len > 22) return false;
        src = addr + 1;
    } else {
        uint64_t l = *(const uint64_t *)(uintptr_t)(addr + 8);
        uint64_t ptr = *(const uint64_t *)(uintptr_t)(addr + 16);
        if (l > 256 || !guest_ptr_ok(ptr, (size_t)l)) return false;
        len = (size_t)l;
        src = ptr;
    }
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out, (const void *)(uintptr_t)src, len);
    out[len] = '\0';
    return true;
}

static void write_short_item_null(uint64_t addr) {
    if (!guest_ptr_ok(addr, 24)) return;
    uint8_t *b = (uint8_t *)(uintptr_t)addr;
    memset(b, 0, 24);
    b[0] = (uint8_t)(9u << 1);  // "ITEM_NULL" (len 9)
    memcpy(b + 1, "ITEM_NULL", 9);
}

static bool read_cstr(uint64_t addr, char *out, size_t out_sz) {
    if (!out_sz || !guest_ptr_ok(addr, 1)) return false;
    const char *s = (const char *)(uintptr_t)addr;
    size_t i = 0;
    while (i + 1 < out_sz && guest_ptr_ok(addr + i, 1)) {
        char c = s[i];
        out[i] = c;
        if (!c) return true;
        i++;
    }
    out[out_sz - 1] = '\0';
    return i > 0;
}

static uint32_t crc32_feed(uint32_t crc, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1u));
    }
    return crc;
}

static uint32_t crc32_items(uint64_t pouch) {
    uint32_t crc = 0xFFFFFFFFu;
    char buf[64];
    for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
        if (!read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, buf, sizeof buf))
            buf[0] = '\0';
        crc = crc32_feed(crc, (const uint8_t *)buf, strlen(buf));
        uint8_t sep = 0xFFu;
        crc = crc32_feed(crc, &sep, 1);
    }
    return ~crc;
}

static uint32_t crc32_pouch(uint64_t pouch) {
    uint32_t crc = 0xFFFFFFFFu;
    if (guest_ptr_ok(pouch + 0x18ull, 0x2c)) {
        crc = crc32_feed(crc, (const uint8_t *)(uintptr_t)(pouch + 0x18ull), 0x2c);
    }
    char buf[64];
    for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
        if (!read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, buf, sizeof buf))
            buf[0] = '\0';
        crc = crc32_feed(crc, (const uint8_t *)buf, strlen(buf));
        uint8_t sep = 0xFFu;
        crc = crc32_feed(crc, &sep, 1);
    }
    return ~crc;
}

static int has_strange_sack(uint64_t pouch) {
    char buf[64];
    for (int i = 0; i < POUCH_KEY_SLOTS; i++) {
        if (read_std_string(pouch + POUCH_KEY_OFF + (uint64_t)i * STRIDE, buf, sizeof buf)) {
            if (!strcmp(buf, "ITEM_KEY_POUCH")) return 1;
        }
    }
    return 0;
}

static int get_stack_cap(uint64_t pouch) {
    return has_strange_sack(pouch) ? 99 : 20;
}

static void refresh_slot_ids_locked(uint64_t pouch) {
    for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
        char id[64];
        if (read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, id, sizeof id) && id[0] &&
            strcmp(id, "ITEM_NULL")) {
            snprintf(g_slot_ids[i], sizeof g_slot_ids[i], "%s", id);
            if (g_counts[i] == 0) g_counts[i] = 1;
        } else {
            g_slot_ids[i][0] = '\0';
            g_counts[i] = 0;
        }
    }
}

static void coalesce_pouch_locked(uint64_t pouch) {
    int cap = get_stack_cap(pouch);
    char ids[POUCH_MAX_SLOTS][64];
    uint8_t raw[POUCH_MAX_SLOTS][24];
    uint16_t cnts[POUCH_MAX_SLOTS];
    int n_out = 0;
    int occupied = 0;

    for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
        uint64_t addr = pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE;
        char id[64];
        if (!read_std_string(addr, id, sizeof id) || !id[0] || !strcmp(id, "ITEM_NULL")) continue;
        occupied++;
        uint16_t add_cnt = g_counts[i] > 0 ? g_counts[i] : 1;

        for (int j = 0; j < n_out && add_cnt > 0; j++) {
            if (!strcmp(ids[j], id) && cnts[j] < cap) {
                uint16_t room = (uint16_t)(cap - cnts[j]);
                uint16_t take = add_cnt < room ? add_cnt : room;
                cnts[j] += take;
                add_cnt -= take;
            }
        }
        while (add_cnt > 0 && n_out < POUCH_MAX_SLOTS) {
            uint16_t take = add_cnt <= cap ? add_cnt : (uint16_t)cap;
            snprintf(ids[n_out], sizeof ids[n_out], "%s", id);
            memcpy(raw[n_out], (const void *)(uintptr_t)addr, 24);
            cnts[n_out] = take;
            n_out++;
            add_cnt -= take;
        }
    }

    if (n_out < occupied) {
        for (int i = 0; i < n_out; i++) {
            memcpy((void *)(uintptr_t)(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE), raw[i], 24);
        }
        for (int i = n_out; i < POUCH_MAX_SLOTS; i++) {
            write_short_item_null(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE);
        }
        LOG("[pouch] coalesced %d vanilla slots into %d stacked slots\n", occupied, n_out);
    }

    memset(g_counts, 0, sizeof g_counts);
    for (int i = 0; i < n_out; i++) g_counts[i] = cnts[i];
    refresh_slot_ids_locked(pouch);
    g_expected_crc = crc32_items(pouch);
}

static bool is_single_vanilla_append(uint64_t pouch) {
    int diffs = 0;
    for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
        char id[64];
        bool has_now = read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, id, sizeof id) && id[0] &&
                       strcmp(id, "ITEM_NULL");
        bool had = g_slot_ids[i][0] != '\0';
        if (has_now != had || (has_now && strcmp(id, g_slot_ids[i]))) {
            if (!had && has_now && diffs == 0) diffs++;
            else return false;
        }
    }
    return diffs == 1;
}

static void ensure_synced_locked(uint64_t pouch) {
    uint32_t cur_items = crc32_items(pouch);
    if (g_synced) {
        if (cur_items == g_expected_crc) return;
        if (is_single_vanilla_append(pouch)) {
            refresh_slot_ids_locked(pouch);
            g_expected_crc = crc32_items(pouch);
            return;
        }
    }
    g_synced = true;
    memset(g_counts, 0, sizeof g_counts);

    uint32_t crc = crc32_pouch(pouch);
    char stack_path[1100];
    stack_file_paths(stack_path, sizeof stack_path, NULL, 0);
    FILE *f = fopen(stack_path, "rb");
    if (f) {
        StackSaveFile sf;
        if (fread(&sf, sizeof sf, 1, f) == 1 && sf.magic == STACK_MAGIC && sf.version == STACK_VERSION) {
            for (int s = 0; s < STACK_SLOTS; s++) {
                if (sf.slots[s].used && sf.slots[s].crc32 == crc) {
                    memcpy(g_counts, sf.slots[s].counts, sizeof g_counts);
                    break;
                }
            }
        }
        fclose(f);
    }
    coalesce_pouch_locked(pouch);
}

void rt_pouch_on_load(void) {
    pthread_mutex_lock(&g_lock);
    memset(g_counts, 0, sizeof g_counts);
    memset(g_slot_ids, 0, sizeof g_slot_ids);
    g_synced = false;
    g_expected_crc = 0;
    pthread_mutex_unlock(&g_lock);
}

RT_ON_RESET(pouch_stack_reset) {
    rt_pouch_on_load();
}

void rt_pouch_on_save(void) {
    pthread_mutex_lock(&g_lock);
    uint64_t pouch = get_pouch_ptr();
    if (pouch) {
        uint16_t save_counts[POUCH_MAX_SLOTS] = {0};
        if (g_settings.item_stacking) {
            ensure_synced_locked(pouch);
            memcpy(save_counts, g_counts, sizeof save_counts);
        } else {
            for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
                char id[64];
                if (read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, id, sizeof id) && id[0] &&
                    strcmp(id, "ITEM_NULL")) {
                    save_counts[i] = 1;
                }
            }
        }

        uint32_t crc = crc32_pouch(pouch);
        char stack_path[1100], stack_tmp[1100];
        stack_file_paths(stack_path, sizeof stack_path, stack_tmp, sizeof stack_tmp);
        StackSaveFile sf = {0};
        FILE *rf = fopen(stack_path, "rb");
        if (!g_settings.item_stacking && !rf) {
            pthread_mutex_unlock(&g_lock);
            return;
        }
        if (rf) {
            StackSaveFile prev;
            if (fread(&prev, sizeof prev, 1, rf) == 1 && prev.magic == STACK_MAGIC && prev.version == STACK_VERSION) {
                sf = prev;
            }
            fclose(rf);
        }
        sf.magic = STACK_MAGIC;
        sf.version = STACK_VERSION;

        int match = -1;
        for (int s = 0; s < STACK_SLOTS; s++) {
            if (sf.slots[s].used && sf.slots[s].crc32 == crc) {
                match = s;
                break;
            }
        }
        int move_from = match >= 0 ? match : STACK_SLOTS - 1;
        for (int s = move_from; s > 0; s--) {
            sf.slots[s] = sf.slots[s - 1];
        }
        sf.slots[0].crc32 = crc;
        sf.slots[0].used = 1;
        memcpy(sf.slots[0].counts, save_counts, sizeof save_counts);

        FILE *wf = fopen(stack_tmp, "wb");
        if (wf) {
            bool ok = fwrite(&sf, sizeof sf, 1, wf) == 1;
            if (fclose(wf) != 0) ok = false;
            if (ok) {
                if (!plat_replace_file(stack_tmp, stack_path)) remove(stack_tmp);
            } else {
                remove(stack_tmp);
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
}

int rt_pouch_try_add(uint64_t pouch, uint64_t item_id_ptr, int max_slots) {
    if (!g_settings.item_stacking) return 0;
    uint64_t main_pouch = get_pouch_ptr();
    if (!main_pouch || pouch != main_pouch) return 0;
    char item_id[64];
    if (!read_cstr(item_id_ptr, item_id, sizeof item_id) || !strcmp(item_id, "ITEM_NULL")) return 0;

    pthread_mutex_lock(&g_lock);
    ensure_synced_locked(pouch);
    int cap = get_stack_cap(pouch);
    int limit = max_slots > POUCH_MAX_SLOTS ? POUCH_MAX_SLOTS : max_slots;
    for (int i = 0; i < limit; i++) {
        char slot_id[64];
        if (read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, slot_id, sizeof slot_id) &&
            !strcmp(slot_id, item_id) && g_counts[i] < cap) {
            g_counts[i] = (uint16_t)((g_counts[i] > 0 ? g_counts[i] : 1) + 1);
            pthread_mutex_unlock(&g_lock);
            return 1;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return 0;  // No existing non-full stack: let vanilla TryAddItem insert into next free slot
}

int rt_pouch_try_consume_at(uint64_t arr_ptr, int slot_idx) {
    if (!g_settings.item_stacking) return 0;
    if (slot_idx < 0 || slot_idx >= POUCH_MAX_SLOTS) return 0;

    pthread_mutex_lock(&g_lock);
    uint64_t pouch = get_pouch_ptr();
    if (!pouch || arr_ptr != pouch + POUCH_ITEMS_OFF) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    ensure_synced_locked(pouch);
    if (g_counts[slot_idx] > 1) {
        g_counts[slot_idx]--;
        pthread_mutex_unlock(&g_lock);
        return 1;
    }
    for (int i = slot_idx; i < POUCH_MAX_SLOTS - 1; i++) {
        g_counts[i] = g_counts[i + 1];
        memcpy(g_slot_ids[i], g_slot_ids[i + 1], sizeof g_slot_ids[i]);
    }
    g_counts[POUCH_MAX_SLOTS - 1] = 0;
    g_slot_ids[POUCH_MAX_SLOTS - 1][0] = '\0';
    // Update expected CRC to match the post-shift array after vanilla RemoveItem completes
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
        const char *s = g_slot_ids[i][0] ? g_slot_ids[i] : "ITEM_NULL";
        crc = crc32_feed(crc, (const uint8_t *)s, strlen(s));
        uint8_t sep = 0xFFu;
        crc = crc32_feed(crc, &sep, 1);
    }
    g_expected_crc = ~crc;
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int rt_pouch_can_stack_item(uint64_t item_obj_ptr) {
    if (!g_settings.item_stacking) return 0;
    if (!guest_ptr_ok(item_obj_ptr + 0x10, 8)) return 0;
    uint64_t item_id_ptr = *(const uint64_t *)(uintptr_t)(item_obj_ptr + 0x10);
    char item_id[64];
    if (!read_cstr(item_id_ptr, item_id, sizeof item_id) || !strcmp(item_id, "ITEM_NULL")) return 0;

    pthread_mutex_lock(&g_lock);
    uint64_t pouch = get_pouch_ptr();
    if (!pouch) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    ensure_synced_locked(pouch);
    int cap = get_stack_cap(pouch);
    int limit = (g_settings.pouch_20_start || has_strange_sack(pouch)) ? POUCH_MAX_SLOTS : 15;
    for (int i = 0; i < limit; i++) {
        char slot_id[64];
        if (read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, slot_id, sizeof slot_id) &&
            !strcmp(slot_id, item_id) && g_counts[i] < cap) {
            pthread_mutex_unlock(&g_lock);
            return 1;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return 0;
}

void rt_pouch_sort_enter(uint64_t pouch) {
    if (!g_settings.item_stacking) return;
    uint64_t main_pouch = get_pouch_ptr();
    if (!main_pouch || pouch != main_pouch) return;
    pthread_mutex_lock(&g_lock);
    if (guest_ptr_ok(pouch, POUCH_ITEMS_OFF + POUCH_MAX_SLOTS * STRIDE)) {
        ensure_synced_locked(pouch);
        g_sort_pouch = pouch;
        memset(g_sort_snap, 0, sizeof g_sort_snap);
        for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
            if (g_slot_ids[i][0]) {
                snprintf(g_sort_snap[i].item_id, sizeof g_sort_snap[i].item_id, "%s", g_slot_ids[i]);
                g_sort_snap[i].count = g_counts[i] > 0 ? g_counts[i] : 1;
                g_sort_snap[i].used = true;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void rt_pouch_sort_exit(void) {
    if (!g_settings.item_stacking) return;
    pthread_mutex_lock(&g_lock);
    uint64_t pouch = g_sort_pouch;
    g_sort_pouch = 0;
    if (pouch && guest_ptr_ok(pouch, POUCH_ITEMS_OFF + POUCH_MAX_SLOTS * STRIDE)) {
        memset(g_counts, 0, sizeof g_counts);
        for (int i = 0; i < POUCH_MAX_SLOTS; i++) {
            char id[64];
            if (read_std_string(pouch + POUCH_ITEMS_OFF + (uint64_t)i * STRIDE, id, sizeof id) && id[0] &&
                strcmp(id, "ITEM_NULL")) {
                uint16_t cnt = 1;
                for (int j = 0; j < POUCH_MAX_SLOTS; j++) {
                    if (g_sort_snap[j].used && !strcmp(g_sort_snap[j].item_id, id)) {
                        cnt = g_sort_snap[j].count;
                        g_sort_snap[j].used = false;
                        break;
                    }
                }
                g_counts[i] = cnt;
            }
        }
        refresh_slot_ids_locked(pouch);
        g_expected_crc = crc32_items(pouch);
    }
    pthread_mutex_unlock(&g_lock);
}

void rt_pouch_tick(void) {
    if (!g_settings.item_stacking || g_synced) return;
    pthread_mutex_lock(&g_lock);
    if (g_settings.item_stacking && !g_synced) {
        uint64_t pouch = get_pouch_ptr();
        if (pouch) ensure_synced_locked(pouch);
    }
    pthread_mutex_unlock(&g_lock);
}

int rt_pouch_get_stacked_snapshot(PouchStackView *out, int max_out) {
    if (!g_settings.item_stacking || !out || max_out <= 0) return 0;
    pthread_mutex_lock(&g_lock);
    if (!g_synced) {
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    int n = 0;
    for (int i = 0; i < POUCH_MAX_SLOTS && n < max_out; i++) {
        if (g_counts[i] > 1 && g_slot_ids[i][0]) {
            snprintf(out[n].item_id, sizeof out[n].item_id, "%s", g_slot_ids[i]);
            out[n].count = g_counts[i];
            n++;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return n;
}
