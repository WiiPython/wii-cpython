/* which - print where a command lives ({dev}:/python/bin/<name>, also with .elf/.py/.sh).
 * The directory is taken from TMPDIR ({dev}:/python/tmp) like the other programs find their prefix;
 * a name with a path is checked as it is.  Exit status 1 if one of the names was not found. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

int main(int argc, char **argv)
{
    const char *tmp = getenv("TMPDIR");
    char dir[256], path[320];
    static const char *const ext[] = { "", ".elf", ".py", ".sh" };
    int i, e, rc = 0;

    strcpy(dir, "sd:/python/bin");
    if (tmp && strlen(tmp) > 4 && !strcmp(tmp + strlen(tmp) - 4, "/tmp") && strlen(tmp) < 200) {
        strcpy(dir, tmp);
        strcpy(dir + strlen(dir) - 4, "/bin");
    }
    if (argc < 2) return 1;
    for (i = 1; i < argc; i++) {
        int found = 0;
        if (strchr(argv[i], '/') || strchr(argv[i], ':')) {
            if (is_file(argv[i])) { printf("%s\n", argv[i]); continue; }
            rc = 1;
            continue;
        }
        for (e = 0; e < 4 && !found; e++) {
            snprintf(path, sizeof path, "%s/%s%s", dir, argv[i], ext[e]);
            if (is_file(path)) { printf("%s\n", path); found = 1; }
        }
        if (!found) rc = 1;
    }
    return rc;
}
