/* upper - copy stdin to stdout in upper case (tests the stdin redirection):
 *   subprocess.run(["upper"], input="abc\n", capture_output=True, text=True) */
#include <stdio.h>
#include <ctype.h>

int main(void)
{
    int c;
    while ((c = getchar()) != EOF)
        putchar(toupper(c));
    return 0;
}
