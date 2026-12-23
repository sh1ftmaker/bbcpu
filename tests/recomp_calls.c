/* SPDX-License-Identifier: MPL-2.0 */
/* A library as bloodborne-recomp would generate for two functions of tests/calls_guest.S, built by
 * hand (tools/cpu/test_calls.sh): target returns 7 here, so test_calls.c sees which one ran. */
#include "../src/recomp/rc.h"
#include <stdlib.h>

static const RcApi *rc;
static RcFn direct_target;
static void target(BbCpu *cpu) {
    cpu->r[RAX] = 7;
    cpu->rip = rc_ld(cpu->r[RSP], 8);
    cpu->r[RSP] += 8;
}
static uint64_t env(const char *name) { return strtoull(getenv(name), NULL, 0); }
static void tail_caller(BbCpu *cpu) {
    cpu->r[RCX] = 3;
    cpu->rip = rc->image_base + env("T_TARGET");
    if (direct_target) direct_target(cpu);
    else rc->tail(cpu);
}
__attribute__((visibility("default"))) const RcFunction *bb_recomp_init(const RcApi *api, size_t *count) {
    static RcFunction functions[2];
    rc = api;
    functions[0] = (RcFunction){env("T_TARGET"), 12, env("T_TARGET_HASH"), target, &direct_target};
    functions[1] = (RcFunction){env("T_TAIL"), 7, env("T_TAIL_HASH"), tail_caller, NULL};
    *count = 2;
    return functions;
}
