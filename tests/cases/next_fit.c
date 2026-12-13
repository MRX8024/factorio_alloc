// Slot order inside a dedicated arena.
// With FA_NEXT_FIT=1 an arena continues after the slot of its previous
// allocation while that slab has room, wraps around inside it, then moves to
// the lowest slab with a free slot. An emptied slab starts again at slot 0.
// With FA_NEXT_FIT=0 every allocation takes the lowest free slot of the
// lowest slab. The checks need a dedicated arena and are skipped otherwise.
#include "common.h"
#include "sites.h"

FA_SITE_MALLOC_DEF(1)
FA_SITE_MALLOC_DEF(2)

#define SIZE 40
#define MAXB 32768

static uintptr_t *blocks;
static uint32_t nblocks;

static void *take(site_fn site) {
    void *p = site(SIZE);
    REQUIRE(p, "malloc(%d)", SIZE);
    REQUIRE(nblocks < MAXB, "too many blocks");
    blocks[nblocks++] = (uintptr_t)p;
    return p;
}

static void give(uintptr_t p) {
    for (uint32_t i = 0; i < nblocks; i++) {
        if (blocks[i] == p) {
            blocks[i] = blocks[--nblocks];
            free((void *)p);
            return;
        }
    }
    REQUIRE(0, "block %#lx not tracked", (unsigned long)p);
}

// Allocates until the next block does not follow the previous one, which is
// the first block of another slab. Returns the last block of the run and that next block.
static void fill_slab(site_fn site, uintptr_t first, uintptr_t *last, uintptr_t *next, size_t slot) {
    uintptr_t prev = first;
    for (;;) {
        uintptr_t p = (uintptr_t)take(site);
        if (p != prev + slot) {
            *last = prev;
            *next = p;
            return;
        }
        prev = p;
    }
}

static int in_range(uintptr_t p, uintptr_t lo, uintptr_t hi) {
    return p >= lo && p <= hi;
}

// Scenario on one arena, see the header comment
static void slot_order(int next_fit) {
    for (int i = 0; i < 64; i++) free(site_malloc_1(SIZE));
    void *probe = take(site_malloc_1);
    int aid = fa_test_arena_of(probe);
    if (aid < 0 || !fa_test_arena_dedicated(aid)) {
        printf("next_fit: site 1 has no dedicated arena, skipping slot order checks\n");
        return;
    }
    size_t slot = malloc_usable_size(probe);

    // Fill the slab of the probe, then a whole fresh low slab, then start the current one
    uintptr_t probe_last, low_first, low_last, cur_first;
    fill_slab(site_malloc_1, (uintptr_t)probe, &probe_last, &low_first, slot);
    fill_slab(site_malloc_1, low_first, &low_last, &cur_first, slot);
    // Walk 100 slots into the current slab, so the cursor crosses a bitmap word boundary
    uintptr_t prev = cur_first;
    for (int i = 1; i < 100; i++) {
        uintptr_t p = (uintptr_t)take(site_malloc_1);
        CHECK(p == prev + slot, "fresh slab not filled in slot order at %d", i);
        prev = p;
    }
    uintptr_t lower_hole = low_first + 7 * slot;
    uintptr_t wrap_hole = cur_first + 5 * slot;
    give(lower_hole);
    give(wrap_hole);

    uintptr_t p = (uintptr_t)take(site_malloc_1);
    if (!next_fit) {
        uintptr_t lowest = low_first < cur_first ? lower_hole : wrap_hole;
        CHECK(p == lowest, "first fit took %#lx instead of the lowest hole %#lx", (unsigned long)p,
              (unsigned long)lowest);
        return;
    }
    CHECK(p == prev + slot, "next fit left the current slab for a hole in a lower slab");

    // Run to the end of the current slab, the next block must wrap to its hole at slot 5
    uintptr_t cur_last, after;
    fill_slab(site_malloc_1, p, &cur_last, &after, slot);
    CHECK(after == wrap_hole, "next fit did not wrap around to slot 5 of the current slab");
    // The current slab is full now, the lowest slab with room is the low one
    p = (uintptr_t)take(site_malloc_1);
    CHECK(p == lower_hole, "next fit did not move to the lowest slab with a free slot");
    p = (uintptr_t)take(site_malloc_1);
    CHECK(!in_range(p, low_first, low_last) && !in_range(p, cur_first, cur_last),
          "full slabs handed out %#lx again", (unsigned long)p);
}

// A slab that empties must start again at slot 0, retained or recycled
static void restart_at_slot0(void) {
    for (int i = 0; i < 64; i++) free(site_malloc_2(SIZE));
    void *a = site_malloc_2(SIZE);
    REQUIRE(a, "malloc(%d)", SIZE);
    int aid = fa_test_arena_of(a);
    if (aid < 0 || !fa_test_arena_dedicated(aid) || aid == fa_test_arena_of((void *)blocks[0])) {
        free(a);
        printf("next_fit: site 2 has no arena of its own, skipping the restart check\n");
        return;
    }
    // Drain the arena so the next allocation lands on an empty slab
    free(a);
    void *first = site_malloc_2(SIZE);
    REQUIRE(first, "malloc(%d)", SIZE);
    uintptr_t slab_off = (uintptr_t)first & 0xFFFFU;
    for (int round = 0; round < 3; round++) {
        void *q = site_malloc_2(SIZE);
        REQUIRE(q, "malloc(%d)", SIZE);
        free(first);
        free(q);
        first = site_malloc_2(SIZE);
        REQUIRE(first, "malloc(%d)", SIZE);
        CHECK(((uintptr_t)first & 0xFFFFU) == slab_off, "emptied slab restarted at offset %#lx instead of %#lx",
              (unsigned long)((uintptr_t)first & 0xFFFFU), (unsigned long)slab_off);
    }
    free(first);
}

int main(void) {
    blocks = (uintptr_t *)test_mmap(MAXB * sizeof(uintptr_t));
    if (!has_test_hooks()) {
        printf("next_fit: needs an FA_TESTING build, skipping\n");
        return test_finish("next_fit");
    }
    int next_fit = env_int("FA_NEXT_FIT", 1) != 0;
    slot_order(next_fit);
    heap_check("after slot order");
    restart_at_slot0();
    while (nblocks) give(blocks[nblocks - 1]);
    heap_check("end");
    return test_finish("next_fit");
}
