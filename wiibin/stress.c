/* stress - deliberately misbehaving child program, for the stress tests in
 * wiitest/data/test.py ("stress" menu entries).
 *
 * SAFE modes (the parent must survive and see a sane result):
 *   stress mem      allocate 256 KB blocks (max 8 MB) until malloc fails, free them
 *   stress flood    write ~1 MB to stdout
 *   stress exit N   exit(N)
 *
 * DANGEROUS modes - a CPU fault in a child thread is NOT contained: libogc shows
 * its crash dump and stops the whole console.  They exist to look at that
 * behaviour on purpose (menu: "DANGER: ..."):
 *   stress segv     write through a NULL pointer
 *   stress stack    infinite recursion (stack overflow)
 *   stress illegal  unconditional trap instruction (Program exception)
 *   stress jump     jump to a data address (undefined opcode; real hardware only)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLOCK (256 * 1024)
#define MAXBLOCKS 32          /* 8 MB */

static volatile int sink;

static int recurse(int depth)
{
    volatile char pad[256];
    pad[0] = (char)depth;
    sink += pad[0];
    return recurse(depth + 1) + pad[1];
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "mem";

    if (strcmp(mode, "mem") == 0) {
        void *blocks[MAXBLOCKS];
        int n = 0, i;
        while (n < MAXBLOCKS && (blocks[n] = malloc(BLOCK)) != NULL) {
            memset(blocks[n], 0xA5, BLOCK);
            n++;
        }
        printf("allocated %d blocks of %d bytes (%s)\n", n, BLOCK,
               n == MAXBLOCKS ? "cap reached" : "malloc returned NULL");
        for (i = 0; i < n; i++)
            free(blocks[i]);
        return 0;
    }
    if (strcmp(mode, "flood") == 0) {
        int i;
        for (i = 0; i < 16384; i++)
            printf("%06d 0123456789012345678901234567890123456789012345678901234567890\n", i);
        return 0;
    }
    if (strcmp(mode, "exit") == 0)
        exit(argc > 2 ? atoi(argv[2]) : 0);

    fprintf(stderr, "stress: DANGEROUS mode '%s' - expecting a crash\n", mode);
    fflush(stderr);
    if (strcmp(mode, "segv") == 0) {
        volatile int *p = NULL;
        *p = 42;
    }
    if (strcmp(mode, "stack") == 0)
        return recurse(0);
    if (strcmp(mode, "illegal") == 0) {
        /* An unconditional trap (tw 31,0,0): a Program exception on the Wii AND in
         * Dolphin.  Executing an undefined opcode (e.g. jumping to zeroed data) is
         * a Program exception on real hardware, but Dolphin only shows "Unknown
         * instruction ... Ignore and continue?" and keeps running garbage, so that
         * variant cannot be tested there. */
        __asm__ volatile("tw 31,0,0");
    }
    if (strcmp(mode, "jump") == 0) {
        static const int data[4] = { 0, 0, 0, 0 };   /* 0x00000000 is an illegal opcode */
        ((void (*)(void))data)();                    /* real hardware only, see above */
    }
    fprintf(stderr, "stress: unknown mode '%s'\n", mode);
    return 2;
}
