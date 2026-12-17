#ifndef LOONS_XBE_H
#define LOONS_XBE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LOONS_XBE_MAX_SECTIONS  64
#define LOONS_XBE_MAX_LIBRARIES 64

typedef struct loons_xbe_section {
    char     name[16];
    uint32_t vaddr, vsize;
    uint32_t raw_addr, raw_size;
} loons_xbe_section;

typedef struct loons_xbe_library {
    char     name[9];
    uint16_t build;             /* XDK build, e.g. 4134 */
} loons_xbe_library;

typedef struct loons_xbe_info {
    uint32_t base;
    uint32_t entry;             /* decoded (un-XORed) entry point VA */
    uint32_t kernel_thunk;      /* decoded kernel thunk table VA */
    uint32_t title_id;
    char     title[41];         /* ASCII rendering of the certificate title */
    uint32_t num_sections;
    loons_xbe_section sections[LOONS_XBE_MAX_SECTIONS];
    uint32_t num_libraries;
    loons_xbe_library libraries[LOONS_XBE_MAX_LIBRARIES];
    uint16_t xdk_build;         /* highest library build: the XDK version */
    uint8_t  file_sha256[32];   /* whole file */
    uint8_t  image_sha256[32];  /* section contents only; ignores the certificate */
} loons_xbe_info;

typedef enum loons_xbe_verdict {
    LOONS_XBE_KNOWN,          /* a dump we have seen before */
    LOONS_XBE_LAYOUT_MATCH,   /* Mad Dash (NTSC-U) section layout, not a known dump */
    LOONS_XBE_WRONG_GAME,     /* a valid XBE, but not the game we recompile */
    LOONS_XBE_INVALID,        /* not an XBE */
} loons_xbe_verdict;

/* Parse an in-memory XBE. On failure writes a reason to err and returns false. */
bool loons_xbe_parse(const uint8_t *data, size_t size, loons_xbe_info *out,
                   char *err, size_t err_len);

loons_xbe_verdict loons_xbe_identify(const loons_xbe_info *info);

/* Human-readable explanation of a verdict, for dialogs and logs. */
const char *loons_xbe_verdict_text(loons_xbe_verdict v);

#endif
