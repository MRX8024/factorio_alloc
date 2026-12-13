// Introspection hooks exported by fa_testing.c
// Test programs define FA_TEST_HOOK as weak before including this header
#ifndef FA_TEST_API_H
#define FA_TEST_API_H

#include <stdint.h>

#ifndef FA_TEST_HOOK
#define FA_TEST_HOOK
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint64_t pool_base;
    uint64_t pool_size;
    uint64_t pool_total_pages;
    uint64_t pool_live_pages;
    uint64_t pool_high_water;
    uint64_t pool_is_1gb;
    uint64_t pool_huge_bytes;
    uint64_t meta_bump;
    uint64_t next_arena;
    uint64_t num_classes;
    uint64_t os_count;
    uint64_t quarantined_slices;
} FaTestInfo;

FA_TEST_HOOK int  fa_test_check_heap(void);
FA_TEST_HOOK int  fa_test_check_heap_after_fork(void);
FA_TEST_HOOK int  fa_test_arena_of(const void *p);
FA_TEST_HOOK int  fa_test_arena_dedicated(int aid);
FA_TEST_HOOK int  fa_test_class_slots(uint32_t *out, int max);
FA_TEST_HOOK void fa_test_info(FaTestInfo *out);

#ifdef __cplusplus
}
#endif

#endif
