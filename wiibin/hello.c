/* hello - minimal test program for the ELF launcher (dlfcn/wii_spawn.c).
 * Prints its arguments to stdout, a line to stderr and exits with code 3
 * through exit(), so redirection of stdout/stderr and the exit() hook can be
 * verified with:  subprocess.run(["hello", "a", "b"], capture_output=True)  */
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    int i;
    printf("hello from ELF, argc=%d\n", argc);
    for (i = 0; i < argc; i++)
        printf("argv[%d]=%s\n", i, argv[i]);
    fprintf(stderr, "this line goes to stderr\n");
    exit(3);
    return 0;   /* not reached */
}
