/* spin - runs forever, to test killing a child program:
 *   spin print  -> endless output loop      (killed at its next stdout write)
 *   spin read   -> blocks reading stdin     (killed while blocked in a read)
 *   spin busy   -> pure compute loop, no I/O (needs the forced stop)
 * Expected from the parent:  p.kill(); p.wait()  ->  returncode == -9          */
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "print";
    volatile unsigned long n = 0;

    if (strcmp(mode, "busy") == 0) {
        fprintf(stderr, "spin: busy loop\n");
        for (;;)
            n++;                         /* never touches stdio */
    }
    if (strcmp(mode, "read") == 0) {
        int c;
        fprintf(stderr, "spin: waiting for stdin\n");
        while ((c = getchar()) != EOF)
            n += (unsigned long)c;
        return 0;
    }
    for (;;) {                           /* "print" */
        printf("tick %lu\n", n++);
        fflush(stdout);
    }
    return 0;
}
