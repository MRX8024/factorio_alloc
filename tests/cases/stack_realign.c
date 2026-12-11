// Entry points called through a thin wrapper like gnulib xrealloc, so the
// epilogue unwrapper reads the caller's caller above the frame pointer.
// An entry point that realigns its stack must not read garbage there.
// The stack is poisoned first and every alignment is tried.
#include "common.h"

#define WRAPPER(name, target)                    \
    ".globl " name "\n"                          \
    ".type " name ", @function\n"                \
    name ":\n"                                   \
    "    sub $8, %rsp\n"                         \
    "    call " target "@PLT\n"                  \
    "    test %rax, %rax\n"                      \
    "    je 1f\n"                                \
    "    add $8, %rsp\n"                         \
    "    ret\n"                                  \
    "1:  call abort@PLT\n"

// Same for posix_memalign, which reports failure as a nonzero return value
#define WRAPPER_RC(name, target)                 \
    ".globl " name "\n"                          \
    ".type " name ", @function\n"                \
    name ":\n"                                   \
    "    sub $8, %rsp\n"                         \
    "    call " target "@PLT\n"                  \
    "    test %eax, %eax\n"                      \
    "    jne 1f\n"                               \
    "    add $8, %rsp\n"                         \
    "    ret\n"                                  \
    "1:  call abort@PLT\n"

__asm__(".text\n"
        WRAPPER("wrap_malloc", "malloc")
        WRAPPER("wrap_calloc", "calloc")
        WRAPPER("wrap_realloc", "realloc")
        WRAPPER("wrap_reallocarray", "reallocarray")
        WRAPPER("wrap_aligned_alloc", "aligned_alloc")
        WRAPPER("wrap_memalign", "memalign")
        WRAPPER("wrap_valloc", "valloc")
        WRAPPER("wrap_pvalloc", "pvalloc")
        WRAPPER_RC("wrap_posix_memalign", "posix_memalign"));

void *wrap_malloc(size_t n);
void *wrap_calloc(size_t n, size_t size);
void *wrap_realloc(void *p, size_t n);
void *wrap_reallocarray(void *p, size_t n, size_t size);
void *wrap_aligned_alloc(size_t align, size_t n);
void *wrap_memalign(size_t align, size_t n);
void *wrap_valloc(size_t n);
void *wrap_pvalloc(size_t n);
int wrap_posix_memalign(void **p, size_t align, size_t n);

#define POISON 0x00000badbad00000ULL

__attribute__((noinline)) static void poison_stack(void) {
    volatile uintptr_t junk[1024];
    for (int i = 0; i < 1024; i++) junk[i] = POISON + (uintptr_t)i * 64;
    (void)junk[0];
}

static int which;

__attribute__((noinline)) static void call_entry(void) {
    void *p = NULL;
    switch (which) {
    case 0: p = wrap_malloc(100); break;
    case 1: p = wrap_calloc(10, 10); break;
    case 2: p = wrap_realloc(NULL, 100); poison_stack(); p = wrap_realloc(p, 5000); break;
    case 3: p = wrap_reallocarray(NULL, 10, 10); poison_stack(); p = wrap_reallocarray(p, 50, 100); break;
    case 4: p = wrap_aligned_alloc(64, 100); break;
    case 5: p = wrap_memalign(256, 100); break;
    case 6: p = wrap_valloc(100); break;
    case 7: p = wrap_pvalloc(100); break;
    case 8: wrap_posix_memalign(&p, 128, 100); break;
    }
    free(p);
}

static int shift;

// Moves the stack by shift * 8 bytes, poisons what lies below, then allocates
__attribute__((noinline)) static void shifted_call(void) {
    volatile char *pad = (volatile char *)__builtin_alloca((size_t)shift * 8 + 8);
    pad[0] = 0;
    poison_stack();
    call_entry();
    pad[0] = 1;
}

static void run_all_shifts(void) {
    for (shift = 0; shift < 8; shift++) {
        for (int rep = 0; rep < 50; rep++) shifted_call();
    }
}

int main(void) {
    static const char *names[] = {
        "malloc", "calloc", "realloc", "reallocarray", "aligned_alloc", "memalign", "valloc",
        "pvalloc", "posix_memalign",
    };
    for (which = 0; which < (int)(sizeof(names) / sizeof(names[0])); which++) {
        int r = run_in_child(run_all_shifts, 30);
        CHECK(r == CHILD_EXITED_OK, "%s through a thin wrapper with a poisoned stack: child %s",
              names[which], child_result_name(r));
    }
    return test_finish("stack_realign");
}
