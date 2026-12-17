/*
 * Which recompiled program runs. Loons has one (default.xbe).
 *
 * The generated code and our sources are compiled with
 * src/guest/loons_names.h force-included, so the dispatch is
 * loons_recomp_lookup and friends. The kernel layer and the host's shared
 * code call the unprefixed names; they are defined here.
 */

#include "guest/program.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef void (*recomp_func_t)(void);

extern recomp_func_t loons_recomp_lookup(uint32_t xbox_va);
extern recomp_func_t loons_recomp_lookup_manual(uint32_t xbox_va);
extern int loons_recomp_dispatch_init(void);
extern size_t loons_recomp_dispatch_flat_bytes(void);
extern const char *loons_built_from(void);

static loons_program active = LOONS_PROGRAM_MAIN;

static const char *const names[LOONS_PROGRAM_COUNT] = { "loons" };
static const char *const xbes[LOONS_PROGRAM_COUNT] = { "default.xbe" };

const char *loons_program_name(loons_program p) { return names[p]; }
const char *loons_program_xbe(loons_program p) { return xbes[p]; }

bool loons_program_from_name(const char *name, loons_program *out)
{
    int i;

    for (i = 0; i < LOONS_PROGRAM_COUNT; i++) {
        if (strcmp(name, names[i]) == 0) {
            *out = (loons_program)i;
            return true;
        }
    }
    return false;
}

const char *loons_program_built_from(loons_program p)
{
    return p == LOONS_PROGRAM_MAIN ? loons_built_from() : NULL;
}

void loons_program_select(loons_program p) { active = p; }
loons_program loons_program_active(void) { return active; }

recomp_func_t recomp_lookup(uint32_t xbox_va) { return loons_recomp_lookup(xbox_va); }
recomp_func_t recomp_lookup_manual(uint32_t xbox_va) { return loons_recomp_lookup_manual(xbox_va); }
int recomp_dispatch_init(void) { return loons_recomp_dispatch_init(); }
size_t recomp_dispatch_flat_bytes(void) { return loons_recomp_dispatch_flat_bytes(); }

/* F11 and hangs: the guest threads' waits. Orta Recomp lists them from
 * hooks on XAPI's waits (its src/hle/wait_trace.c); not ported to Mad
 * Dash's addresses, so there is nothing to list. */
void loons_dump_guest_waits(void) {}
