/* SPDX-License-Identifier: MPL-2.0 */
/* Calls with every System V argument, guest calls made inside trap handlers and host imports, and
 * guest code rewritten while it runs (tools/cpu/test_calls.sh runs it translated and interpreted). */
#include "../src/cpu/bbcpu.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

uint64_t bb_image_base;
uint64_t bbcpu_recomp_hash(uint64_t start, uint64_t size);

void *runtime_low_map(size_t size, int prot) {
    void *p = mmap(NULL, size, prot, MAP_PRIVATE | MAP_ANON, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}

enum { STATE_PROBE, STATE_TRAP, STATE, SUM12, AL_VALUE, FP_MIXED, CLOBBER_ALL, CALL_POINTER, TRAPPING,
       TRAPPING_SITE, CALLER, TARGET, TAIL_CALLER, LOOPER, LOOPER_BODY, LOOPER_FLAG, CODE_END, TABLE };
static uint8_t *guest;
static uint64_t at(int name) {
    uint64_t offset;
    memcpy(&offset, guest + 8 * name, 8);
    return (uint64_t)(uintptr_t)guest + offset;
}

static uint64_t call_sum12(uint64_t base) {
    const uint64_t stack[6] = {base + 7, base + 8, base + 9, base + 10, base + 11, base + 12};
    BbCall c = {.gpr = {base + 1, base + 2, base + 3, base + 4, base + 5, base + 6}, .stack_count = 6, .stack = stack};
    bbcpu_call_sysv(at(SUM12), &c);
    return c.rax;
}
static uint64_t sum12_of(uint64_t base) {
    uint64_t sum = 0;
    for (uint64_t i = 1; i <= 12; ++i) sum += i * (base + i);
    return sum;
}

static double call_fp_mixed(double d0, int i0, float f1, int i1, double d2) {
    BbCall c = {.gpr = {(uint32_t)i0, (uint32_t)i1}, .vectors = 3};
    memcpy(c.xmm[0], &d0, 8);
    memcpy(c.xmm[1], &f1, 4);
    memcpy(c.xmm[2], &d2, 8);
    bbcpu_call_sysv(at(FP_MIXED), &c);
    double r;
    memcpy(&r, c.xmm0, 8);
    return r;
}

/* ---- host functions the guest and bbcpu_call_sysv call ---- */
static uint64_t host_twelve(uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g,
                            uint64_t h, uint64_t i, uint64_t j, uint64_t k, uint64_t l) {
    return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9 * i + 10 * j + 11 * k + 12 * l;
}
static uint64_t host_calls_guest(uint64_t a) { /* a host import that calls the guest back */
    assert(call_sum12(a) == sum12_of(a));
    BbCall c = {.gpr = {21}};
    bbcpu_call_sysv(at(TRAPPING), &c); /* and reaches a trap there */
    assert(c.rax == 42);
    return a * 3;
}

/* ---- traps ---- */
static int depth, deepest, state_traps, inner_traps;
static int on_trap(BbGuestRegs *regs) {
    const uint64_t site = regs->rip - 1;
    if (site != at(STATE_TRAP) && site != at(TRAPPING_SITE)) return 0;
    if (++depth > deepest) deepest = depth;
    BbTrapState state, again;
    assert(bbcpu_trap_state(&state));
    const BbGuestRegs before = *regs;
    const uint64_t flags = *state.flags;
    uint8_t ymm[16][32];
    memcpy(ymm, state.ymm, sizeof(ymm));
    if (site == at(STATE_TRAP)) {
        ++state_traps;
        BbCall c = {.vectors = 5};
        bbcpu_call_sysv(at(AL_VALUE), &c);
        assert(c.rax == 5);
        bbcpu_call_sysv(at(CLOBBER_ALL), &c);
        assert(c.rax == 5);
        assert(call_sum12(1000) == sum12_of(1000));
        assert(call_fp_mixed(1, 2, 3, 4, 5) == 54321);
        /* a guest call that reaches another trap, whose handler calls the guest again */
        c = (BbCall){.gpr = {8}};
        bbcpu_call_sysv(at(TRAPPING), &c);
        assert(c.rax == 16);
        /* guest -> trap -> guest -> host import -> guest -> trap */
        c = (BbCall){.gpr = {(uint64_t)(uintptr_t)&host_calls_guest, 5}};
        bbcpu_call_sysv(at(CALL_POINTER), &c);
        assert(c.rax == 16);
    } else {
        ++inner_traps;
        BbCall c = {.vectors = 3};
        bbcpu_call_sysv(at(CLOBBER_ALL), &c);
        assert(c.rax == 5);
    }
    assert(bbcpu_trap_state(&again) && again.flags == state.flags);
    assert(*state.flags == flags && !memcmp(state.ymm, ymm, sizeof(ymm)));
    assert(!memcmp(regs, &before, sizeof(before)));
    --depth;
    return 1;
}

static void check_state(void) {
    memset((void *)(at(STATE) + 512), 0, 800);
    BbCall c = {.gpr = {0}};
    bbcpu_call_sysv(at(STATE_PROBE), &c);
    assert(c.rax == 77);
    const uint8_t *s = (const uint8_t *)at(STATE);
    uint64_t v;
    for (uint64_t i = 0; i < 15; ++i) {
        memcpy(&v, s + 512 + 8 * i, 8);
        if (v != UINT64_C(0xa000000000000001) + i) { printf("register %d is %#llx\n", (int)i, (unsigned long long)v); abort(); }
    }
    for (uint64_t i = 1; i <= 16; ++i) {
        memcpy(&v, s + 640 + 8 * i, 8);
        if (v != 0x1111000 + i) { printf("red zone word %d is %#llx\n", (int)i, (unsigned long long)v); abort(); }
    }
    memcpy(&v, s + 632, 8);
    if ((v & 0x8d5) != 0x895) { printf("flags %#llx\n", (unsigned long long)v); abort(); }
    assert(!memcmp(s, s + 800, 512));
}

/* ---- code rewritten while it runs ---- */
static void write_code(uint64_t address, const uint8_t *bytes, size_t size, int slowly) {
    bbcpu_code_write_begin();
    for (size_t i = 0; i < size; ++i) {
        ((volatile uint8_t *)address)[i] = bytes[i];
        if (slowly) for (volatile int n = 0; n < 40; ++n) {}
    }
    bbcpu_code_write_end(address, size);
}
static const uint8_t returns_1[] = {0xb8, 1, 0, 0, 0, 0x83, 0xc0, 0, 0x90, 0x90, 0x90, 0xc3};
static const uint8_t returns_2[] = {0x90, 0x90, 0xb8, 0, 0, 0, 0, 0x48, 0x83, 0xc0, 2, 0xc3};

static uint64_t call1(int name, uint64_t a) { return bbcpu_call(at(name), 1, &a); }

static int stop_callers;
static void *keep_calling(void *unused) {
    (void)unused;
    uint64_t calls = 0;
    while (!__atomic_load_n(&stop_callers, __ATOMIC_ACQUIRE)) {
        const uint64_t sum = call1(CALLER, 100);
        assert(sum >= 100 && sum <= 200);
        const uint64_t one = call1(TAIL_CALLER, 0);
        assert(one == 1 || one == 2);
        ++calls;
    }
    return (void *)(uintptr_t)calls;
}
static uint64_t loops;
static void *run_looper(void *unused) {
    (void)unused;
    loops = call1(LOOPER, 0);
    return NULL;
}

/* Guards: each call takes its own once, whoever makes it, and holds it until the function returned. */
static char guard_log[64];
static uint64_t guard_enter(const uint64_t regs[16], uint32_t tag) {
    assert(regs[4]); /* rsp: the caller's return address */
    strncat(guard_log, (char[]){(char)tag, 0}, sizeof(guard_log) - strlen(guard_log) - 1);
    return tag;
}
static void guard_leave(uint64_t cookie) {
    uint64_t held[4];
    const size_t others = bbcpu_guard_cookies(guard_leave, held, 4); /* the ones around it */
    strncat(guard_log, (char[]){(char)(cookie + 32), (char)('0' + others), 0}, sizeof(guard_log) - strlen(guard_log) - 1);
}
static uint64_t no_guard(const uint64_t regs[16], uint32_t tag) { (void)regs; (void)tag; return 0; }
static void check_guards(const char *what, uint64_t target_returns) {
    static const struct { int name; uint64_t arg; const char *log; } calls[] = {
        {TARGET, 0, "Tt0"},            /* from the host */
        {CALLER, 10, NULL},            /* ten calls from translated code */
        {TAIL_CALLER, 0, "CTt1c0"}};   /* a tail call: inside its caller's guard */
    for (int round = 0; round < 3; ++round)
        for (int i = 0; i < 3; ++i) {
            char want[64] = "";
            if (calls[i].log) strcpy(want, calls[i].log);
            else for (int k = 0; k < 10; ++k) strcat(want, "Tt0");
            guard_log[0] = 0;
            const uint64_t got = call1(calls[i].name, calls[i].arg);
            if (strcmp(guard_log, want) || got != (i == 1 ? 10 * target_returns : target_returns)) {
                printf("%s, call %d: %d, guards %s, not %s\n", what, i, (int)got, guard_log, want);
                abort();
            }
        }
}

/* A library with a version of `target` returning 7, called directly by its version of
 * `tail_caller` (tests/recomp_calls.c): rewritten code takes both back to the translator. */
static void check_recomp(const char *library) {
    char text[32];
    static const char *const names[4] = {"T_TARGET", "T_TARGET_HASH", "T_TAIL", "T_TAIL_HASH"};
    const uint64_t values[4] = {at(TARGET) - (uintptr_t)guest, bbcpu_recomp_hash(at(TARGET), 12),
                                at(TAIL_CALLER) - (uintptr_t)guest, bbcpu_recomp_hash(at(TAIL_CALLER), 7)};
    for (int i = 0; i < 4; ++i) {
        snprintf(text, sizeof(text), "%#llx", (unsigned long long)values[i]);
        setenv(names[i], text, 1);
    }
    /* Translated above, before the library was there: forgotten, as a game loads it first. */
    bbcpu_invalidate((uintptr_t)guest, 1 << 12);
    bbcpu_set_guard(at(TARGET), guard_enter, guard_leave, 'T');
    bbcpu_set_guard(at(TAIL_CALLER), guard_enter, guard_leave, 'C');
    check_guards("translated", 1);
    bbcpu_invalidate((uintptr_t)guest, 1 << 12);
    setenv("BB_RECOMP_LIB", library, 1);
    bbcpu_recomp_load((uintptr_t)guest);
    check_guards("recompiled", 7);
    assert(bbcpu_recomp_functions() == 2);
    for (int i = 0; i < 3; ++i) {
        const uint64_t sum = call1(CALLER, 10), tail = call1(TAIL_CALLER, 0);
        if (sum != 70 || tail != 7) { printf("recompiled: %d %d\n", (int)sum, (int)tail); abort(); }
    }
    write_code(at(TARGET), returns_2, sizeof(returns_2), 0);
    for (int i = 0; i < 3; ++i) {
        assert(call1(TARGET, 0) == 2);
        assert(call1(CALLER, 10) == 20);
        assert(call1(TAIL_CALLER, 0) == 2);
    }
    check_guards("rewritten", 2);
    write_code(at(TARGET), returns_1, sizeof(returns_1), 0);
    check_guards("rewritten again", 1);
    /* A guard set once the library runs: its function goes to the translator, where both are taken. */
    bbcpu_set_guard(at(TAIL_CALLER), no_guard, guard_leave, 0);
    check_guards("guarded late", 1);
    assert(call1(CALLER, 10) == 10 && call1(TAIL_CALLER, 0) == 1);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    setvbuf(stdout, NULL, _IONBF, 0);
    FILE *f = fopen(argv[1], "rb");
    assert(f);
    guest = mmap(NULL, 1 << 16, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    assert(guest != MAP_FAILED);
    const size_t size = fread(guest, 1, 1 << 16, f);
    fclose(f);
    assert(size > 8 * TABLE && at(CODE_END) <= (uintptr_t)guest + size);
    bbcpu_add_guest_code((uintptr_t)guest, 1 << 16);
    bbcpu_set_trap_handler(on_trap);

    /* Arguments. */
    assert(call_sum12(0) == sum12_of(0) && call_sum12(UINT64_C(1) << 40) == sum12_of(UINT64_C(1) << 40));
    assert(call_fp_mixed(0.5, -1, 2.25f, 3, -4) == 0.5 - 10 + 225 + 3000 - 40000);
    for (int n = 0; n <= 8; ++n) {
        BbCall c = {.vectors = n};
        bbcpu_call_sysv(at(AL_VALUE), &c);
        assert(c.rax == (uint64_t)n);
    }
    const uint64_t stack[6] = {7, 8, 9, 10, 11, 12};
    BbCall c = {.gpr = {1, 2, 3, 4, 5, 6}, .stack_count = 6, .stack = stack};
    bbcpu_call_sysv((uintptr_t)&host_twelve, &c);
    assert(c.rax == sum12_of(0));
    puts("ok: arguments");

    /* Calls inside traps and imports. */
    for (int i = 0; i < 200; ++i) check_state();
    assert(state_traps == 200 && inner_traps == 400 && deepest == 2 && depth == 0);
    for (uint64_t i = 0; i < 200; ++i) {
        c = (BbCall){.gpr = {(uint64_t)(uintptr_t)&host_calls_guest, i}};
        bbcpu_call_sysv(at(CALL_POINTER), &c);
        assert(c.rax == 3 * i + 1);
    }
    puts("ok: guest calls inside traps and imports");

    /* Rewritten code: reached at once by calls and by chained jumps already translated. */
    for (int i = 0; i < 50; ++i) {
        assert(call1(CALLER, 10) == 10 && call1(TAIL_CALLER, 0) == 1);
        write_code(at(TARGET), returns_2, sizeof(returns_2), 0);
        assert(call1(CALLER, 10) == 20 && call1(TAIL_CALLER, 0) == 2);
        write_code(at(TARGET), returns_1, sizeof(returns_1), 0);
    }
    /* A thread that never leaves translated code meets the new code too. */
    pthread_t thread;
    assert(pthread_create(&thread, NULL, run_looper, NULL) == 0);
    while (!__atomic_load_n((const uint32_t *)at(LOOPER_FLAG), __ATOMIC_ACQUIRE)) {}
    write_code(at(LOOPER_BODY), (const uint8_t[]){0xc3}, 1, 0);
    pthread_join(thread, NULL);
    assert(loops > 0);
    /* Threads calling it all the while, the bytes written one by one. */
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i) assert(pthread_create(&threads[i], NULL, keep_calling, NULL) == 0);
    struct timespec pause = {0, 200000};
    for (int i = 0; i < 2000; ++i) {
        write_code(at(TARGET), returns_2, sizeof(returns_2), 1);
        nanosleep(&pause, NULL);
        write_code(at(TARGET), returns_1, sizeof(returns_1), 1);
        nanosleep(&pause, NULL);
    }
    __atomic_store_n(&stop_callers, 1, __ATOMIC_RELEASE);
    for (int i = 0; i < 4; ++i) {
        void *calls;
        pthread_join(threads[i], &calls);
        assert(calls);
    }
    assert(call1(CALLER, 10) == 10);
    puts("ok: code rewritten while it runs");

    check_recomp(argv[2]);
    puts("ok: recompiled functions guarded and rewritten");

    struct timespec from, to;
    enum { N = 1000000 };
    clock_gettime(CLOCK_MONOTONIC, &from);
    for (int i = 0; i < N; ++i) call1(AL_VALUE, 0);
    clock_gettime(CLOCK_MONOTONIC, &to);
    printf("a guest call from the host: %.0f ns\n",
           ((double)(to.tv_sec - from.tv_sec) * 1e9 + (double)(to.tv_nsec - from.tv_nsec)) / N);
    puts("PASS: full calls, calls inside traps and imports, rewritten code");
    return 0;
}
