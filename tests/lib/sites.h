// Generates many distinct allocation call sites.
// Each site is its own 256 B aligned function, so with the default FA_PC_SHIFT=8
// every site lands in its own PC bucket. The pointer is stored to a volatile
// after the call, which keeps the site from looking like a thin malloc wrapper
// to the epilogue unwrapper, so the site itself is what gets promoted.
// The site id goes into the store too, so identical code folding cannot
// merge the sites into one body.
#ifndef FA_TESTS_SITES_H
#define FA_TESTS_SITES_H

#include <stdint.h>
#include <stdlib.h>

static volatile uintptr_t site_sink;

typedef void *(*site_fn)(size_t size);

#define FA_D10(X, p)   X(p##0) X(p##1) X(p##2) X(p##3) X(p##4) X(p##5) X(p##6) X(p##7) X(p##8) X(p##9)
#define FA_D100(X, p)  FA_D10(X, p##0) FA_D10(X, p##1) FA_D10(X, p##2) FA_D10(X, p##3) FA_D10(X, p##4) \
                       FA_D10(X, p##5) FA_D10(X, p##6) FA_D10(X, p##7) FA_D10(X, p##8) FA_D10(X, p##9)
#define FA_D1000(X, p) FA_D100(X, p##0) FA_D100(X, p##1) FA_D100(X, p##2) FA_D100(X, p##3) FA_D100(X, p##4) \
                       FA_D100(X, p##5) FA_D100(X, p##6) FA_D100(X, p##7) FA_D100(X, p##8) FA_D100(X, p##9)

#define FA_SITE_MALLOC_DEF(n)                                       \
    __attribute__((noinline, aligned(256)))                         \
    static void *site_malloc_##n(size_t size) {                     \
        void *p = malloc(size);                                     \
        site_sink = (uintptr_t)p ^ (uintptr_t)(n);                  \
        return p;                                                   \
    }

#define FA_SITE_CALLOC_DEF(n)                                       \
    __attribute__((noinline, aligned(256)))                         \
    static void *site_calloc_##n(size_t size) {                     \
        void *p = calloc(1, size);                                  \
        site_sink = (uintptr_t)p ^ (uintptr_t)(n);                  \
        return p;                                                   \
    }

#define FA_SITE_MALLOC_PTR(n) site_malloc_##n,
#define FA_SITE_CALLOC_PTR(n) site_calloc_##n,

#endif
