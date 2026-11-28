/* fail - deliberately fails, to prove that a failing child program does not
 * take the whole system down:
 *   fail assert  -> assert(0)        -> returncode 134, message on stderr
 *   fail abort   -> abort()          -> returncode 134
 *   fail exit    -> exit(7)          -> returncode 7                         */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "assert";
    fprintf(stderr, "fail: mode=%s\n", mode);
    if (strcmp(mode, "abort") == 0)
        abort();
    if (strcmp(mode, "exit") == 0)
        exit(7);
    assert(argc > 100 && "deliberate assert in child program");
    return 0;
}
