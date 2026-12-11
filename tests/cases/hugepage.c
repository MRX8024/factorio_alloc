// 1 GiB HugeTLB backing. Run as hugepage with one of these modes
//   real        FA_POOL_GB=1, the pool front must be a real 1 GiB page and
//               allocations must spill past it into THP memory
//   lazy0       FA_POOL_GB=1 FA_LAZY=0, the page is mapped at startup
//   fail        FA_POOL_GB=2 FA_TEST_FAIL_HUGE=1, simulated HugeTLB failure
//   quarantine  FA_POOL_GB=2 FA_TEST_FAIL_HUGE=2, simulated failure of the
//               THP restore, slice 0 must be fenced off
// Uses at most one 1 GiB page, never forks.
#include "model.h"

static BlockSet live;
static uint64_t rng = 3;

static int smaps_has_1g_page(void) {
    FILE *f = fopen("/proc/self/smaps", "r");
    if (!f) return 0;
    char line[512];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "KernelPageSize:", 15) == 0 && strstr(line, "1048576 kB")) found = 1;
    }
    fclose(f);
    return found;
}

static void workload(size_t target_bytes) {
    while (live.live_bytes < target_bytes) {
        uint64_t r = rng_below(&rng, 100);
        size_t n = r < 60 ? 16 + rng_below(&rng, 4000) : r < 90 ? 32833 + rng_below(&rng, 300000) : (1U << 20) + rng_below(&rng, 4U << 20);
        void *p = malloc(n);
        REQUIRE(p, "malloc(%zu)", n);
        model_add(&live, p, n, 16, ORIGIN_MALLOC, rng_next(&rng));
    }
    bs_verify_all(&live, "workload");
    heap_check("workload");
}

static void free_all(void) {
    model_free_all(&live, "free");
}

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "real";
    bs_init(&live, 1U << 20);
    if (!has_test_hooks()) {
        printf("hugepage: needs an FA_TESTING build, skipping\n");
        return test_finish("hugepage");
    }
    // Read before the first allocation, so lazy0 proves the page was mapped at startup
    FaTestInfo early = test_info();
    void *first = malloc(100);
    REQUIRE(first, "malloc(100)");
    FaTestInfo info = test_info();
    uintptr_t base = (uintptr_t)info.pool_base;

    if (!strcmp(mode, "real") || !strcmp(mode, "lazy0")) {
        CHECK(info.pool_is_1gb == 1, "pool is not backed by a 1 GiB page");
        CHECK(info.pool_huge_bytes == ((uint64_t)1 << 30), "huge bytes %lu", (unsigned long)info.pool_huge_bytes);
        CHECK(smaps_has_1g_page(), "no 1 GiB mapping in /proc/self/smaps");
        CHECK((uintptr_t)first - base < ((uintptr_t)1 << 30), "first block outside the 1 GiB slice");
        if (!strcmp(mode, "lazy0")) {
            CHECK(early.pool_huge_bytes == ((uint64_t)1 << 30), "FA_LAZY=0 mapped %lu huge bytes before the first malloc",
                  (unsigned long)early.pool_huge_bytes);
        } else {
            CHECK(early.pool_huge_bytes == 0, "FA_LAZY=1 mapped %lu huge bytes before the first malloc",
                  (unsigned long)early.pool_huge_bytes);
        }
        // About 1.1 GiB live spills past the huge page into THP memory
        workload((size_t)1100 << 20);
        info = test_info();
        CHECK(info.pool_high_water > (1U << 14), "pool never grew past the 1 GiB slice (high water %lu pages)",
              (unsigned long)info.pool_high_water);
        CHECK(info.pool_huge_bytes == ((uint64_t)1 << 30), "more than one huge page was mapped");
    } else if (!strcmp(mode, "fail")) {
        CHECK(info.pool_is_1gb == 0, "simulated failure still reports a 1 GiB pool");
        CHECK(info.quarantined_slices == 0, "nothing should be quarantined");
        workload((size_t)300 << 20);
        info = test_info();
        CHECK(info.pool_live_pages > 0, "workload never used the pool");
    } else if (!strcmp(mode, "quarantine")) {
        CHECK(info.pool_is_1gb == 0, "simulated failure still reports a 1 GiB pool");
        CHECK(info.quarantined_slices == 1, "expected slice 0 quarantined, got %lu", (unsigned long)info.quarantined_slices);
        CHECK((uintptr_t)first - base >= ((uintptr_t)1 << 30), "block %p placed in the quarantined slice", first);
        workload((size_t)300 << 20);
        for (uint32_t i = 0; i < live.len; i++) {
            uintptr_t a = bs_get(&live, live.dense[i])->addr;
            if (a - base < ((uintptr_t)1 << 30)) {
                CHECK(0, "block %#lx placed in the quarantined slice", (unsigned long)a);
                break;
            }
        }
        // Slice 0 ends at page 16384, so the pool must have served the workload above it
        info = test_info();
        CHECK(info.pool_live_pages > 0 && info.pool_high_water > (1U << 14),
              "workload never used the pool past slice 0 (live %lu pages, high water %lu)",
              (unsigned long)info.pool_live_pages, (unsigned long)info.pool_high_water);
    } else {
        fprintf(stderr, "unknown mode %s\n", mode);
        return 2;
    }
    free(first);
    free_all();
    heap_check("end");
    return test_finish("hugepage");
}
