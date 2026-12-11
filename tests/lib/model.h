// Shadow model of live blocks.
// Blocks are kept in a treap ordered by address, so every new block is checked
// against its neighbours and two live allocations that overlap are caught at
// the moment the second one appears. A dense index array gives O(1) random
// picks. All storage comes from mmap, never from the allocator under test.
#ifndef FA_TESTS_MODEL_H
#define FA_TESTS_MODEL_H

#include "common.h"

typedef struct {
    uintptr_t addr;
    size_t    size;    // bytes requested by the caller
    size_t    extent;  // malloc_usable_size, the whole range the caller may write
    uint64_t  seed;    // pattern seed of the current contents
    uint32_t  align;
    uint32_t  origin;  // which API produced the block, for messages
} Block;

typedef struct {
    Block    block;
    uint32_t left;
    uint32_t right;
    uint32_t priority;
    uint32_t dense_pos;
} BlockNode;

typedef struct {
    BlockNode *nodes;       // index 0 is the null node
    uint32_t  *dense;       // live node ids, for random picks and iteration
    uint32_t  *free_ids;
    uint32_t   free_len;
    uint32_t   next_id;
    uint32_t   cap;
    uint32_t   root;
    uint32_t   len;
    size_t     live_bytes;
    uint64_t   prio_rng;
} BlockSet;

static const char *const origin_names[] = {
    "malloc", "calloc", "posix_memalign", "aligned_alloc", "memalign",
    "valloc", "pvalloc", "realloc", "reallocarray", "site_malloc", "site_calloc",
    "new", "new_aligned",
};

enum {
    ORIGIN_MALLOC, ORIGIN_CALLOC, ORIGIN_POSIX_MEMALIGN, ORIGIN_ALIGNED_ALLOC, ORIGIN_MEMALIGN,
    ORIGIN_VALLOC, ORIGIN_PVALLOC, ORIGIN_REALLOC, ORIGIN_REALLOCARRAY, ORIGIN_SITE_MALLOC,
    ORIGIN_SITE_CALLOC, ORIGIN_NEW, ORIGIN_NEW_ALIGNED,
};

static inline void bs_init(BlockSet *bs, uint32_t cap) {
    memset(bs, 0, sizeof(*bs));
    bs->nodes = (BlockNode *)test_mmap((size_t)(cap + 1U) * sizeof(BlockNode));
    bs->dense = (uint32_t *)test_mmap((size_t)cap * sizeof(uint32_t));
    bs->free_ids = (uint32_t *)test_mmap((size_t)cap * sizeof(uint32_t));
    bs->cap = cap;
    bs->next_id = 1;
    bs->prio_rng = 0x1234567ULL;
}

static inline Block *bs_get(BlockSet *bs, uint32_t id) {
    return &bs->nodes[id].block;
}

// Splits the tree into keys below addr and keys at or above addr
static void bs_split(BlockSet *bs, uint32_t t, uintptr_t addr, uint32_t *lo, uint32_t *hi) {
    if (!t) {
        *lo = *hi = 0;
        return;
    }
    BlockNode *n = &bs->nodes[t];
    if (n->block.addr < addr) {
        bs_split(bs, n->right, addr, &n->right, hi);
        *lo = t;
    } else {
        bs_split(bs, n->left, addr, lo, &n->left);
        *hi = t;
    }
}

static uint32_t bs_merge(BlockSet *bs, uint32_t a, uint32_t b) {
    if (!a) return b;
    if (!b) return a;
    if (bs->nodes[a].priority > bs->nodes[b].priority) {
        bs->nodes[a].right = bs_merge(bs, bs->nodes[a].right, b);
        return a;
    }
    bs->nodes[b].left = bs_merge(bs, a, bs->nodes[b].left);
    return b;
}

// Largest block with address <= addr, or 0
static inline uint32_t bs_floor(const BlockSet *bs, uintptr_t addr) {
    uint32_t t = bs->root, best = 0;
    while (t) {
        if (bs->nodes[t].block.addr <= addr) {
            best = t;
            t = bs->nodes[t].right;
        } else {
            t = bs->nodes[t].left;
        }
    }
    return best;
}

// Smallest block with address >= addr, or 0
static inline uint32_t bs_ceil(const BlockSet *bs, uintptr_t addr) {
    uint32_t t = bs->root, best = 0;
    while (t) {
        if (bs->nodes[t].block.addr >= addr) {
            best = t;
            t = bs->nodes[t].left;
        } else {
            t = bs->nodes[t].right;
        }
    }
    return best;
}

static inline uint32_t bs_find(const BlockSet *bs, uintptr_t addr) {
    uint32_t t = bs_floor(bs, addr);
    return (t && bs->nodes[t].block.addr == addr) ? t : 0;
}

static inline void report_overlap(const Block *a, const Block *b) {
    CHECK(0, "live blocks overlap: %s %#lx+%zu and %s %#lx+%zu",
          origin_names[a->origin], (unsigned long)a->addr, a->extent,
          origin_names[b->origin], (unsigned long)b->addr, b->extent);
}

// Returns the new node id, or 0 when the block overlaps a live one
static inline uint32_t bs_insert(BlockSet *bs, const Block *b) {
    uint32_t below = bs_floor(bs, b->addr);
    if (below) {
        const Block *prev = &bs->nodes[below].block;
        // Equal addresses also catch a duplicate of a zero sized block
        if (prev->addr == b->addr || b->addr - prev->addr < prev->extent) {
            report_overlap(prev, b);
            return 0;
        }
    }
    uint32_t above = bs_ceil(bs, b->addr);
    if (above) {
        const Block *next = &bs->nodes[above].block;
        if (next->addr - b->addr < b->extent) {
            report_overlap(b, next);
            return 0;
        }
    }
    uint32_t id;
    if (bs->free_len) {
        id = bs->free_ids[--bs->free_len];
    } else {
        if (bs->next_id > bs->cap) {
            fprintf(stderr, "shadow model full (%u blocks)\n", bs->cap);
            exit(2);
        }
        id = bs->next_id++;
    }
    BlockNode *n = &bs->nodes[id];
    n->block = *b;
    n->left = n->right = 0;
    n->priority = (uint32_t)rng_next(&bs->prio_rng);
    n->dense_pos = bs->len;
    bs->dense[bs->len++] = id;
    bs->live_bytes += b->extent;

    uint32_t lo, hi;
    bs_split(bs, bs->root, b->addr, &lo, &hi);
    bs->root = bs_merge(bs, bs_merge(bs, lo, id), hi);
    return id;
}

static inline void bs_remove(BlockSet *bs, uint32_t id) {
    BlockNode *n = &bs->nodes[id];
    uintptr_t addr = n->block.addr;
    uint32_t lo, mid, hi;
    bs_split(bs, bs->root, addr, &lo, &mid);
    bs_split(bs, mid, addr + 1, &mid, &hi);
    if (mid != id) {
        fprintf(stderr, "shadow model inconsistent for %#lx\n", (unsigned long)addr);
        exit(2);
    }
    bs->root = bs_merge(bs, lo, hi);

    uint32_t pos = n->dense_pos;
    uint32_t last = bs->dense[--bs->len];
    bs->dense[pos] = last;
    bs->nodes[last].dense_pos = pos;
    bs->live_bytes -= n->block.extent;
    bs->free_ids[bs->free_len++] = id;
}

static inline uint32_t bs_random(BlockSet *bs, uint64_t *rng) {
    return bs->len ? bs->dense[rng_below(rng, bs->len)] : 0;
}

static inline int block_verify(const Block *b, const char *where) {
    size_t bad = check_pattern((const void *)b->addr, b->extent, b->seed);
    CHECK(bad == SIZE_MAX, "%s: %s block %#lx+%zu corrupted at offset %zu",
          where, origin_names[b->origin], (unsigned long)b->addr, b->extent, bad);
    return bad == SIZE_MAX;
}

static inline void bs_verify_all(BlockSet *bs, const char *where) {
    for (uint32_t i = 0; i < bs->len; i++) block_verify(bs_get(bs, bs->dense[i]), where);
}

// Registers a fresh allocation and checks its size and alignment
static inline uint32_t model_insert(BlockSet *bs, void *p, size_t size, size_t align, uint32_t origin, uint64_t seed) {
    Block b;
    b.addr = (uintptr_t)p;
    b.size = size;
    b.extent = malloc_usable_size(p);
    b.seed = seed;
    b.align = (uint32_t)align;
    b.origin = origin;
    CHECK(b.extent >= size, "%s(%zu) usable size %zu too small", origin_names[origin], size, b.extent);
    CHECK(align == 0 || (b.addr & (align - 1)) == 0, "%s(%zu) returned %p not aligned to %zu",
          origin_names[origin], size, p, align);
    return bs_insert(bs, &b);
}

// Registers a fresh allocation and fills its usable range
static inline uint32_t model_add(BlockSet *bs, void *p, size_t size, size_t align, uint32_t origin, uint64_t seed) {
    uint32_t id = model_insert(bs, p, size, align, origin, seed);
    if (id) fill_pattern(p, malloc_usable_size(p), seed);
    return id;
}

// Verifies and frees every block in the set
static inline void model_free_all(BlockSet *bs, const char *where) {
    while (bs->len) {
        uint32_t id = bs->dense[bs->len - 1];
        Block b = *bs_get(bs, id);
        block_verify(&b, where);
        bs_remove(bs, id);
        free((void *)b.addr);
    }
}

#endif
