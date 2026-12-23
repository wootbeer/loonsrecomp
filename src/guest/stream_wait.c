/*
 * The game's file stream reader, waited on without a kernel call.
 *
 * Mad Dash reads its .bgx files through a reader object (vtable 0x002B6980)
 * that keeps up to 8 overlapped 32 KB reads in flight, done by a worker
 * thread (0x00180D10). Its consumer (0x00180800) waits for data by calling
 * the reader's slot 3 (0x001814F0: collect finished reads, queue new ones,
 * return how far the buffer is filled) in a loop until the answer moves.
 * While reads are in flight that loop makes no kernel call. On the console
 * the scheduler preempts it and the worker, at a higher priority, finishes
 * its read; under the guest CPU lock (one guest thread at a time, switching
 * at kernel calls) the worker could never get the CPU back from its
 * ReadFile and the two would wait for each other for good. So when a call
 * made no progress, the CPU is handed over for a moment, as a quantum
 * ending would.
 */

#include "recomp_types.h"

#include <SDL3/SDL.h>

int guest_cpu_yield_begin(void);       /* xboxrecomp, patch 0023 */
void guest_cpu_yield_end(int held);

/* Reader::slot 3 (thiscall, the reader in ecx; `ret`): returns the filled
 * position (+0x10); reads collected so far at +0xC8. */
#if LOONS_PARKED /* Loons: re-find in Loons (XDK 4531); Mad Dash address */
extern void sub_001814F0_gen(void);
void sub_001814F0(void)
{
    uint32_t self = g_ecx;
    uint32_t filled = MEM32(self + 0x10), collected = MEM32(self + 0xC8);

    sub_001814F0_gen();
    if (g_eax == filled && MEM32(self + 0xC8) == collected) {
        int held = guest_cpu_yield_begin();
        SDL_DelayNS(100000);
        guest_cpu_yield_end(held);
    }
}
#endif

/* The same reader's "is this read done" (cdecl, the request at [esp+4]:
 * 0 while its OVERLAPPED's status is STATUS_PENDING, 0x103), which
 * 0x00181280 (draining every read in flight, on a seek or a close) calls in
 * a loop with no kernel call: the same wait for the worker as above, met
 * on the next race's loading screen (the main thread spinning here holding
 * the guest CPU, the worker waiting to take it). Not done yet, from that
 * loop (its other callers poll once): the CPU handed over for a moment.
 * Also from 0x0016C890's loop (returning to 0x0016C8C5): leaving a race
 * through the pause menu, it waits for each stream's reads to finish the
 * same way -- the game froze there, the worker waiting for the CPU. */
#if LOONS_PARKED /* Loons: re-find in Loons (XDK 4531); Mad Dash address */
extern void sub_00180C00_gen(void);
void sub_00180C00(void)
{
    uint32_t ret = MEM32(g_esp);         /* only the draining loops' calls spin */

    sub_00180C00_gen();
    if (!g_eax && (ret == 0x001812B6u || ret == 0x0016C8C5u)) {
        int held = guest_cpu_yield_begin();
        SDL_DelayNS(100000);
        guest_cpu_yield_end(held);
    }
}
#endif

/* The loading screens. A thread of its own animates each: 0x000198D0 (a
 * picture, then Sleep(33), until its state word is 1) and 0x00019E40 (the
 * 3D one, presenting frames of its own). When the level is loaded the main
 * thread sets the word to 1 and spins until the thread answers with 2, with
 * no kernel call in the loop. The console's scheduler gives the thread its
 * turn; under the guest CPU lock it never got one, and the game froze after
 * the load. Same steps here, the CPU handed over while waiting. These two
 * are the only loops in the program that spin on a word another thread
 * sets (the others test hardware registers). */
extern void sub_000193A0(void);          /* cdecl: note the time (a name) */
extern void sub_0001E6C4(void);          /* stdcall: CloseHandle */

static void stop_loading_thread(uint32_t state)
{
    MEM32(state) = 1;
    while (*(volatile uint32_t *)&MEM32(state) != 2) {
        int held = guest_cpu_yield_begin();
        SDL_DelayNS(100000);
        guest_cpu_yield_end(held);
    }
}

static void note_time(uint32_t name)
{
    PUSH32(g_esp, name);
    PUSH32(g_esp, 0u);
    sub_000193A0();
    g_esp += 4;
}

/* The picture's: state 0x002F2C40, handle 0x002F2C3C. */
void sub_000199F0(void)
{
    note_time(0x00287D08u);
    if (MEM32(0x002F2C3Cu)) {
        stop_loading_thread(0x002F2C40u);
        PUSH32(g_esp, MEM32(0x002F2C3Cu));
        PUSH32(g_esp, 0u);
        sub_0001E6C4();
    }
    note_time(0x00287CA8u);
    g_esp += 4;
}

/* The 3D one's: state 0x002F2C80, handle 0x002F2C8C, in use when
 * 0x002F2BDE is set. */
void sub_00019530(void)
{
    if (MEM8(0x002F2BDEu) && MEM32(0x002F2C8Cu))
        stop_loading_thread(0x002F2C80u);
    g_esp += 4;
}
