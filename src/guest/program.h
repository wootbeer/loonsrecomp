#ifndef LOONS_PROGRAM_H
#define LOONS_PROGRAM_H

#include <stdbool.h>

/* The programs this build can run. Loons has one, default.xbe;
 * the table is kept (from Orta Recomp, which had two) so a second program
 * would slot in the same way. Its generated code links in under
 * loons_recomp_lookup... (src/guest/loons_names.h). */
typedef enum loons_program {
    LOONS_PROGRAM_MAIN,   /* default.xbe: Loons */
    LOONS_PROGRAM_COUNT
} loons_program;

/* "loons": --program and the logs. */
const char *loons_program_name(loons_program p);
/* Parse a name; false if it is none of them. */
bool loons_program_from_name(const char *name, loons_program *out);
/* Its XBE in the game files: "default.xbe". */
const char *loons_program_xbe(loons_program p);
/* Image hash of the XBE it was generated from, or NULL when this build does
 * not have it. */
const char *loons_program_built_from(loons_program p);

/* The program the guest runs: recomp_lookup and recomp_lookup_manual, which
 * the kernel layer calls (thread starts, APCs, callbacks), go to its tables.
 * Set before loons_guest_init. */
void loons_program_select(loons_program p);
loons_program loons_program_active(void);

#endif
