#include "install_layout.h"
#include <string.h>

static uint32_t u32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static void put32(uint8_t *p, uint32_t v)
{ for (unsigned i=0; i<4; i++) p[i] = v >> (8*i); }
static bool overlap(uint32_t a, uint32_t n, uint32_t b, uint32_t m)
{ return a < b+m && b < a+n; }
bool install_writable(uint32_t at,uint32_t size) {
    return at>=0x9000 && at<INSTALL_DATA_END && size && size<=INSTALL_DATA_END-at &&
           !overlap(at,size,PASSPORT_ID_START,PASSPORT_ID_END-PASSPORT_ID_START);
}
bool install_writable_vaulted(uint32_t at,uint32_t size) {
    return at>=0x9000 && at<INSTALL_DATA_END && size && size<=INSTALL_DATA_END-at;
}
static void encode(uint8_t *out, const install_part_t *p)
{
    memset(out, 0, 32); out[0]=0xaa; out[1]=0x50;
    out[2]=p->type; out[3]=p->subtype;
    put32(out+4,p->target); put32(out+8,p->size);
    memcpy(out+12,p->label,strlen(p->label));
    put32(out+28,p->flags);
}

static bool valid_part_type(uint8_t type) {
    return type <= 1 || type >= 0x40;
}

static bool is_trimmable_empty(const install_part_t *p) {
    if (!p->empty) return false;
    return (p->type == 1 && (p->subtype == 0x81 || p->subtype == 0x82 || p->subtype == 0x83 ||
                             (p->subtype >= 0x40 && p->subtype <= 0x4f))) ||
           p->type >= 0x40;
}

static uint32_t min_keep_size(uint32_t orig_size) {
    return orig_size < 0x8000u ? orig_size : 0x8000u;
}

static uint32_t find_slot(const install_part_t *placed, unsigned count, uint32_t size) {
    uint32_t target = 0x10000;
    for (;;) {
        uint32_t next = target;
        for (unsigned j = 0; j < count; j++) {
            const install_part_t *q = &placed[j];
            if (overlap(target, size, q->target, q->size)) {
                if (q->target + q->size > next) next = q->target + q->size;
            }
        }
        if (next == target) break;
        target = next;
        if (target > INSTALL_DATA_END) return 0;
    }
    return size <= INSTALL_DATA_END - target ? target : 0;
}

/* Finds the largest free 4KB-aligned gap in [0x10000..INSTALL_DATA_END] not overlapping placed[]. */
static void largest_free_gap(const install_part_t *placed, unsigned count, uint32_t *out_start, uint32_t *out_len) {
    uint32_t best_start = 0, best_len = 0;
    uint32_t cur = 0x10000;
    while (cur < INSTALL_DATA_END) {
        bool blocked = false;
        uint32_t next_block = INSTALL_DATA_END;
        for (unsigned j = 0; j < count; j++) {
            const install_part_t *q = &placed[j];
            if (q->target + q->size <= cur) continue;
            if (q->target <= cur) {
                cur = q->target + q->size;
                blocked = true;
                break;
            }
            if (q->target < next_block) next_block = q->target;
        }
        if (blocked) continue;
        uint32_t len = next_block - cur;
        if (len > best_len) { best_start = cur; best_len = len; }
        cur = next_block;
    }
    *out_start = best_start;
    *out_len = best_len;
}

/* Sums usable 4KB-aligned free gaps (>= 32 KiB each) in [0x10000..INSTALL_DATA_END]. */
static uint32_t total_usable_free(const install_part_t *placed, unsigned count) {
    uint32_t total = 0;
    uint32_t cur = 0x10000;
    while (cur < INSTALL_DATA_END) {
        bool blocked = false;
        uint32_t next_block = INSTALL_DATA_END;
        for (unsigned j = 0; j < count; j++) {
            const install_part_t *q = &placed[j];
            if (q->target + q->size <= cur) continue;
            if (q->target <= cur) {
                cur = q->target + q->size;
                blocked = true;
                break;
            }
            if (q->target < next_block) next_block = q->target;
        }
        if (blocked) continue;
        uint32_t len = (next_block - cur) & ~0xfffu;
        if (len >= 0x8000u) total += len;
        cur = next_block;
    }
    return total;
}

static bool pack_layout(const install_part_t *all, unsigned count, unsigned main_idx,
                        uint32_t app_cap, uint32_t min_app_bytes,
                        bool compact_all, bool trim_empty_tail, bool allow_vault, install_layout_t *plan)
{
    memset(plan, 0, sizeof(*plan));
    plan->vault_identity = allow_vault;
    bool nvs = false, identity = false;
    uint32_t hard_cap = allow_vault ? INSTALL_APP_LIMIT : INSTALL_DIRECT_APP_LIMIT;
    uint32_t main_size = all[main_idx].size;
    if (main_size > app_cap) main_size = app_cap;
    if (main_size > hard_cap) main_size = hard_cap;
    if (min_app_bytes && main_size < min_app_bytes) return false;
    plan->app_size = main_size;

    install_part_t fixed_reloc[INSTALL_MAX_PARTS];
    install_part_t trim_reloc[INSTALL_MAX_PARTS];
    unsigned fixed_count = 0, trim_count = 0;

    for (unsigned i = 0; i < count; i++) {
        install_part_t p = all[i];
        if (!strcmp(p.label, "recovery")) {
            if (p.type != 0 || p.subtype != 0x20) return false;
            continue;
        }
        if (!strcmp(p.label, "netcfg")) {
            if (p.type != 1 || p.subtype != 2) return false;
            continue;
        }
        if (i == main_idx) {
            p.subtype = 0;
            p.target = 0x10000;
            p.size = main_size;
            plan->parts[plan->count++] = p;
            continue;
        }
        if (p.type == 0) {
            if (!compact_all && p.subtype >= 0x10 && p.subtype <= 0x1f &&
                p.target + p.size <= INSTALL_DATA_END &&
                !overlap(p.target, p.size, 0x10000, main_size) &&
                (allow_vault || !overlap(p.target, p.size, PASSPORT_ID_START, PASSPORT_ID_END - PASSPORT_ID_START))) {
                plan->parts[plan->count++] = p;
            }
            continue;
        }
        if (p.type == 1 && p.subtype == 2 && !strcmp(p.label, "nvs")) nvs = true;
        if (p.source == PASSPORT_ID_START && p.size == PASSPORT_ID_END - PASSPORT_ID_START && p.type == 1) {
            if (!allow_vault) {
                p.preserve = true; p.copy = false; identity = true;
                plan->parts[plan->count++] = p;
                continue;
            }
            if (!strcmp(p.label, "legacy_cardid") || !strcmp(p.label, "cardid")) continue;
            p.copy = false;
            p.target = 0;
            fixed_reloc[fixed_count++] = p;
            continue;
        }
        if (!strcmp(p.label, "legacy_cardid")) return false;
        if ((p.type == 1 && p.subtype == 0) || p.empty) p.copy = false;

        /* Keep standard pre-0x10000 partitions (nvs/otadata/phy_init) in place when they fit below 0x10000;
           otherwise relocate them after factory @ 0x10000 so apps starting at 0x20000+ work cleanly. */
        if (p.source < 0x10000 && p.target + p.size <= 0x10000) {
            plan->parts[plan->count++] = p;
            continue;
        }

        bool collides = compact_all ||
                        p.source < 0x10000 ||
                        p.target + p.size > INSTALL_DATA_END ||
                        overlap(p.target, p.size, 0x10000, main_size) ||
                        (!allow_vault && overlap(p.target, p.size, PASSPORT_ID_START, PASSPORT_ID_END - PASSPORT_ID_START));
        if (collides) {
            p.target = 0;
            if (trim_empty_tail && is_trimmable_empty(&p)) {
                trim_reloc[trim_count++] = p;
            } else {
                fixed_reloc[fixed_count++] = p;
            }
        } else {
            plan->parts[plan->count++] = p;
        }
    }

    unsigned extra = 2 + (!allow_vault && !identity ? 1 : 0);
    if (!nvs || plan->count + fixed_count + trim_count + extra >= INSTALL_MAX_PARTS) return false;
    if (!allow_vault && !identity) {
        plan->parts[plan->count++] = (install_part_t){
            .target = PASSPORT_ID_START, .size = PASSPORT_ID_END - PASSPORT_ID_START,
            .type = 1, .subtype = 2, .label = "legacy_cardid", .preserve = true
        };
    }

    /* Place non-empty and non-trimmable partitions first (largest-first) at full declared size. */
    for (unsigned i = 0; i < fixed_count; i++) {
        for (unsigned j = i + 1; j < fixed_count; j++) {
            bool swap = (fixed_reloc[i].empty && !fixed_reloc[j].empty) ||
                        (fixed_reloc[i].empty == fixed_reloc[j].empty && fixed_reloc[j].size > fixed_reloc[i].size);
            if (swap) {
                install_part_t tmp = fixed_reloc[i]; fixed_reloc[i] = fixed_reloc[j]; fixed_reloc[j] = tmp;
            }
        }
    }
    for (unsigned i = 0; i < fixed_count; i++) {
        install_part_t p = fixed_reloc[i];
        uint32_t target = find_slot(plan->parts, plan->count, p.size);
        if (!target) return false;
        p.target = target;
        plan->parts[plan->count++] = p;
    }

    /* Place 100%-empty trimmable runtime/FS partitions: first try full size; if they don't all fit,
       proportionally share the remaining usable free space (>= 32 KiB each, 4KB-aligned). */
    if (trim_count > 0) {
        unsigned base_count = plan->count;
        bool all_fit_full = true;
        /* Sort largest-first for full-size attempt */
        for (unsigned i = 0; i < trim_count; i++) {
            for (unsigned j = i + 1; j < trim_count; j++) {
                if (trim_reloc[j].size > trim_reloc[i].size) {
                    install_part_t tmp = trim_reloc[i]; trim_reloc[i] = trim_reloc[j]; trim_reloc[j] = tmp;
                }
            }
        }
        for (unsigned i = 0; i < trim_count; i++) {
            install_part_t p = trim_reloc[i];
            uint32_t target = find_slot(plan->parts, plan->count, p.size);
            if (!target) { all_fit_full = false; break; }
            p.target = target;
            p.copy = false;
            plan->parts[plan->count++] = p;
        }
        if (!all_fit_full) {
            plan->count = base_count;
            /* Sort smallest-first for proportional scaling so small caches never get starved. */
            for (unsigned i = 0; i < trim_count; i++) {
                for (unsigned j = i + 1; j < trim_count; j++) {
                    if (trim_reloc[j].size < trim_reloc[i].size) {
                        install_part_t tmp = trim_reloc[i]; trim_reloc[i] = trim_reloc[j]; trim_reloc[j] = tmp;
                    }
                }
            }
            uint32_t rem_free = total_usable_free(plan->parts, plan->count);
            uint64_t rem_req = 0;
            uint32_t min_sum = 0;
            for (unsigned i = 0; i < trim_count; i++) {
                rem_req += trim_reloc[i].size;
                min_sum += min_keep_size(trim_reloc[i].size);
            }
            if (rem_free < min_sum) return false;
            for (unsigned i = 0; i < trim_count; i++) {
                install_part_t p = trim_reloc[i];
                uint32_t orig_sz = p.size;
                uint32_t mk = min_keep_size(orig_sz);
                uint32_t rem_min_after = 0;
                for (unsigned j = i + 1; j < trim_count; j++) rem_min_after += min_keep_size(trim_reloc[j].size);
                if (rem_free < mk + rem_min_after) return false;
                uint32_t max_allowed = rem_free - rem_min_after;
                uint32_t budget;
                if (i == trim_count - 1) {
                    budget = rem_free;
                } else {
                    budget = (uint32_t)(((uint64_t)rem_free * orig_sz) / rem_req);
                }
                budget &= ~0xfffu;
                if (budget < mk) budget = mk;
                if (budget > orig_sz) budget = orig_sz;
                if (budget > max_allowed) budget = max_allowed & ~0xfffu;
                if (budget < mk) return false;

                uint32_t target = find_slot(plan->parts, plan->count, budget);
                if (!target) {
                    uint32_t gap_start = 0, gap_len = 0;
                    largest_free_gap(plan->parts, plan->count, &gap_start, &gap_len);
                    gap_len &= ~0xfffu;
                    if (gap_start && gap_len >= mk) {
                        if (gap_len > budget) gap_len = budget;
                        budget = gap_len;
                        target = gap_start;
                    }
                }
                if (!target) return false;
                p.size = budget;
                p.target = target;
                p.copy = false;
                plan->parts[plan->count++] = p;
                rem_free = total_usable_free(plan->parts, plan->count);
                rem_req -= orig_sz;
            }
        }
    }

    /* Final defensive invariant verification: zero overlaps & strict write bounds. */
    for (unsigned i = 0; i < plan->count; i++) {
        const install_part_t *a = &plan->parts[i];
        bool ok = allow_vault ? install_writable_vaulted(a->target, a->size)
                              : install_writable(a->target, a->size);
        if (!a->preserve && !ok) return false;
        for (unsigned j = i + 1; j < plan->count; j++) {
            const install_part_t *b = &plan->parts[j];
            if (overlap(a->target, a->size, b->target, b->size)) return false;
        }
    }

    memset(plan->table, 0xff, sizeof(plan->table));
    for (unsigned i = 0; i < plan->count; i++) encode(plan->table + i * 32, &plan->parts[i]);
    const install_part_t net = {.target = 0x6bc000, .size = 0x4000, .type = 1, .subtype = 2, .label = "netcfg"};
    const install_part_t rec = {.target = 0x6c0000, .size = 0x140000, .type = 0, .subtype = 0x20, .label = "recovery"};
    encode(plan->table + plan->count * 32, &net);
    encode(plan->table + (plan->count + 1) * 32, &rec);
    plan->table[(plan->count + 2) * 32] = 0xeb;
    plan->table[(plan->count + 2) * 32 + 1] = 0xeb;
    return true;
}

bool install_layout_build_for_app_ex(const uint8_t *table, uint32_t app_offset, uint32_t app_bytes,
                                     uint32_t total_size, uint32_t non_ff_mask, bool has_non_ff_mask,
                                     install_layout_t *plan)
{
    memset(plan, 0, sizeof(*plan));
    if (app_offset < 0x10000 || (app_offset % 0x10000u) != 0) return false;
    if (app_bytes > INSTALL_APP_LIMIT) return false;

    install_part_t all[INSTALL_MAX_PARTS];
    unsigned count = 0;
    int main_idx = -1;

    for (unsigned idx = 0, at = 0; at < INSTALL_TABLE_SIZE; idx++, at += 32) {
        const uint8_t *e = table + at;
        if (e[0] == 0xeb && e[1] == 0xeb) break;
        if (e[0] != 0xaa || e[1] != 0x50 || count == INSTALL_MAX_PARTS) return false;
        uint32_t flags = u32(e + 28);
        bool is_empty = has_non_ff_mask ? ((non_ff_mask & (1u << idx)) == 0)
                                        : (total_size > 0 && u32(e + 4) >= total_size);
        install_part_t p = {.source = u32(e + 4), .target = u32(e + 4), .size = u32(e + 8),
                            .flags = flags, .type = e[2], .subtype = e[3], .copy = true, .empty = is_empty};
        memcpy(p.label, e + 12, 16); p.label[16] = 0;
        /* Allow ESP-IDF 5.x PART_FLAG_READONLY (bit 1 = 0x02); still reject encrypted/unknown bits. */
        if (!p.label[0] || !memchr(e + 12, 0, 16) || (flags & ~2u) != 0 ||
            !valid_part_type(p.type) || p.source < 0x9000 || p.source >= 0x1000000 ||
            !p.size || p.size > 0x1000000 - p.source || p.source % 0x1000 || p.size % 0x1000 ||
            (p.type == 0 && p.source % 0x10000)) return false;
        /* Drop 16MB-table trailing empty partitions located past 8MB flash. */
        if (p.source >= 0x800000 || p.size > 0x800000 - p.source) {
            if (p.type != 0 && p.empty) continue;
            return false;
        }
        for (unsigned i = 0; i < count; i++) {
            if (!strcmp(p.label, all[i].label) ||
                overlap(p.source, p.size, all[i].source, all[i].size)) return false;
        }
        if (p.type == 0 && p.source == app_offset && (p.subtype == 0 || (p.subtype >= 0x10 && p.subtype <= 0x1f))) {
            main_idx = (int)count;
        }
        all[count++] = p;
    }
    if (main_idx < 0) return false;

    uint32_t shrunk = app_bytes > 0 ? ((app_bytes + 0xfffu) & ~0xfffu) : 0;
    bool can_trim = has_non_ff_mask || total_size > 0;

    /* Stages 1-4: keep legacy_cardid in-place at 0x356000 whenever app <= 3.27 MiB. */
    if (app_bytes <= INSTALL_DIRECT_APP_LIMIT) {
        if (pack_layout(all, count, (unsigned)main_idx, INSTALL_DIRECT_APP_LIMIT, app_bytes, false, false, false, plan)) return true;
        if (pack_layout(all, count, (unsigned)main_idx, INSTALL_DIRECT_APP_LIMIT, app_bytes, true, false, false, plan)) return true;
        if (shrunk > 0 && shrunk <= INSTALL_DIRECT_APP_LIMIT &&
            pack_layout(all, count, (unsigned)main_idx, shrunk, app_bytes, true, false, false, plan)) return true;
        if (can_trim) {
            uint32_t cap = shrunk > 0 && shrunk < INSTALL_DIRECT_APP_LIMIT ? shrunk : INSTALL_DIRECT_APP_LIMIT;
            if (pack_layout(all, count, (unsigned)main_idx, cap, app_bytes, true, true, false, plan)) return true;
        }
    }

    /* Stages 5-6: vault legacy_cardid into 0x6b4000..0x6b7fff and allow single apps up to 6.64 MiB. */
    if (pack_layout(all, count, (unsigned)main_idx, INSTALL_APP_LIMIT, app_bytes, true, false, true, plan)) return true;
    if (shrunk > 0 && shrunk <= INSTALL_APP_LIMIT &&
        pack_layout(all, count, (unsigned)main_idx, shrunk, app_bytes, true, false, true, plan)) return true;
    if (can_trim) {
        uint32_t cap = shrunk > 0 && shrunk < INSTALL_APP_LIMIT ? shrunk : INSTALL_APP_LIMIT;
        if (pack_layout(all, count, (unsigned)main_idx, cap, app_bytes, true, true, true, plan)) return true;
    }
    return false;
}

bool install_layout_build_for_app(const uint8_t *table, uint32_t app_offset, uint32_t app_bytes,
                                  uint32_t total_size, install_layout_t *plan)
{
    return install_layout_build_for_app_ex(table, app_offset, app_bytes, total_size, 0, false, plan);
}

bool install_layout_build(const uint8_t *table, install_layout_t *plan)
{
    return install_layout_build_for_app(table, 0x10000u, 0, 0, plan);
}
