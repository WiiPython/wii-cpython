/* grep - a small grep for the Wii (native program for {dev}:/python/bin/).
 *
 * Options: -E -F -G  -e PAT  -f FILE  -i  -v  -w  -x  -c  -l  -L  -n  -H  -h  -q  -s  -o  -m NUM
 *          -r -R (recurse)  --  and the long names --extended-regexp --fixed-strings --regexp=
 *          --ignore-case --invert-match --word-regexp --line-regexp --count --files-with-matches
 *          --files-without-match --line-number --with-filename --no-filename --quiet --silent
 *          --only-matching --max-count= --recursive.
 * Patterns use the C library's POSIX regular expressions (basic by default, extended with -E).
 * Exit status: 0 = some line was selected, 1 = none, 2 = error.  No context options (-A -B -C). */
#include <config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <regex.h>
#include <dirent.h>
#include <sys/stat.h>

#define MAXPAT 64

static int o_i, o_v, o_w, o_x, o_c, o_l, o_L, o_n, o_H, o_h, o_q, o_s, o_o, o_r, o_F, o_E;
static long o_m = -1;
static char *pats[MAXPAT];
static int npats;
static regex_t rx[MAXPAT];
static int selected_any, had_error;

static int is_word(int c) { return isalnum((unsigned char)c) || c == '_'; }

static int ci_eq(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return 0;
    return 1;
}

/* Find pattern number k in line starting at 'from'.  Sets *ms/*me, returns 1 on a match. */
static int find_one(int k, const char *line, size_t from, size_t *ms, size_t *me)
{
    size_t len = strlen(line);
    if (o_F) {
        size_t pl = strlen(pats[k]), i;
        if (pl == 0) { *ms = *me = from; return from <= len; }
        for (i = from; i + pl <= len; i++) {
            if (o_i ? ci_eq(line + i, pats[k], pl) : memcmp(line + i, pats[k], pl) == 0) {
                *ms = i; *me = i + pl; return 1;
            }
        }
        return 0;
    } else {
        regmatch_t m;
        if (from > len) return 0;
        if (regexec(&rx[k], line + from, 1, &m, from > 0 ? REG_NOTBOL : 0) != 0) return 0;
        *ms = from + (size_t)m.rm_so;
        *me = from + (size_t)m.rm_eo;
        return 1;
    }
}

/* Earliest acceptable match (honours -w and -x) of any pattern from 'from'. */
static int find_match(const char *line, size_t from, size_t *bs, size_t *be)
{
    size_t len = strlen(line);
    int best = 0, k;
    for (k = 0; k < npats; k++) {
        size_t pos = from, s, e;
        while (find_one(k, line, pos, &s, &e)) {
            int ok = 1;
            if (o_x) ok = (s == 0 && e == len);
            else if (o_w) ok = (s == 0 || !is_word(line[s - 1])) && (e == len || !is_word(line[e])) && e > s;
            if (ok) {
                if (!best || s < *bs || (s == *bs && e > *be)) { *bs = s; *be = e; best = 1; }
                break;
            }
            if (e > s) pos = s + 1; else pos = e + 1;
            if (pos > len) break;
        }
    }
    return best;
}

static char *read_line(FILE *f, size_t *len)
{
    size_t cap = 256, n = 0;
    char *b = malloc(cap);
    int c;
    if (!b) return NULL;
    while ((c = getc(f)) != EOF) {
        if (n + 2 > cap) {
            char *nb = realloc(b, cap *= 2);
            if (!nb) { free(b); return NULL; }
            b = nb;
        }
        if (c == '\n') break;
        b[n++] = (char)c;
    }
    if (c == EOF && n == 0) { free(b); return NULL; }
    b[n] = 0;
    *len = n;
    return b;
}

static void grep_stream(FILE *f, const char *name, int with_name)
{
    char *line;
    size_t len, lineno = 0;
    long count = 0;
    while ((line = read_line(f, &len)) != NULL) {
        size_t s = 0, e = 0;
        int hit;
        lineno++;
        hit = find_match(line, 0, &s, &e) != 0;
        if (hit != o_v) {
            count++;
            selected_any = 1;
            if (o_q) { free(line); return; }
            if (!o_c && !o_l && !o_L) {
                if (o_o && !o_v) {
                    size_t pos = 0;
                    while (pos <= len && find_match(line, pos, &s, &e)) {
                        if (e > s) {
                            if (with_name) printf("%s:", name);
                            if (o_n) printf("%lu:", (unsigned long)lineno);
                            fwrite(line + s, 1, e - s, stdout);
                            putchar('\n');
                        }
                        pos = e > s ? e : e + 1;
                    }
                } else {
                    if (with_name) printf("%s:", name);
                    if (o_n) printf("%lu:", (unsigned long)lineno);
                    fputs(line, stdout);
                    putchar('\n');
                }
            }
            if (o_l || o_L) { free(line); break; }
            if (o_m >= 0 && count >= o_m) { free(line); break; }
        }
        free(line);
    }
    if (o_c) {
        if (with_name) printf("%s:", name);
        printf("%ld\n", count);
    }
    if (o_l && count > 0) printf("%s\n", name);
    if (o_L && count == 0) printf("%s\n", name);
}

static void grep_path(const char *path, int with_name, int top)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        if (!o_s) fprintf(stderr, "grep: %s: %s\n", path, strerror(errno));
        had_error = 1;
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        DIR *d;
        struct dirent *de;
        if (!o_r) {
            if (!o_s) fprintf(stderr, "grep: %s: Is a directory\n", path);
            return;
        }
        d = opendir(path);
        if (!d) {
            if (!o_s) fprintf(stderr, "grep: %s: %s\n", path, strerror(errno));
            had_error = 1;
            return;
        }
        while ((de = readdir(d)) != NULL) {
            size_t pl, nl;
            char *sub;
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            pl = strlen(path);
            nl = strlen(de->d_name);
            sub = malloc(pl + nl + 2);
            if (!sub) break;
            memcpy(sub, path, pl);
            if (pl && path[pl - 1] != '/') sub[pl++] = '/';
            memcpy(sub + pl, de->d_name, nl + 1);
            grep_path(sub, 1, 0);
            free(sub);
        }
        closedir(d);
        return;
    }
    {
        FILE *f = fopen(path, "r");
        if (!f) {
            if (!o_s) fprintf(stderr, "grep: %s: %s\n", path, strerror(errno));
            had_error = 1;
            return;
        }
        grep_stream(f, path, with_name);
        fclose(f);
    }
    (void)top;
}

static void add_patterns(const char *text)
{
    /* newline separated list */
    char *copy = strdup(text), *p, *nl;
    if (!copy) return;
    p = copy;
    for (;;) {
        nl = strchr(p, '\n');
        if (nl) *nl = 0;
        if (npats < MAXPAT) pats[npats++] = strdup(p);
        if (!nl) break;
        p = nl + 1;
    }
    free(copy);
}

static void add_pattern_file(const char *fn)
{
    FILE *f = fopen(fn, "r");
    char *line;
    size_t len;
    if (!f) { fprintf(stderr, "grep: %s: %s\n", fn, strerror(errno)); exit(2); }
    while ((line = read_line(f, &len)) != NULL) {
        if (npats < MAXPAT) pats[npats++] = line; else free(line);
    }
    fclose(f);
}

static int takes_arg(char c) { return c == 'e' || c == 'f' || c == 'm'; }

int main(int argc, char **argv)
{
    int i, files_start, k;
    int have_pat = 0;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "--")) { i++; break; }
        if (a[0] != '-' || a[1] == 0) break;
        if (a[1] == '-') {
            const char *v = strchr(a, '=');
            size_t n = v ? (size_t)(v - a) : strlen(a);
#define IS(x) (strlen(x) == n && !strncmp(a, x, n))
            if (IS("--extended-regexp")) o_E = 1;
            else if (IS("--fixed-strings")) o_F = 1;
            else if (IS("--basic-regexp")) { o_E = 0; o_F = 0; }
            else if (IS("--ignore-case")) o_i = 1;
            else if (IS("--invert-match")) o_v = 1;
            else if (IS("--word-regexp")) o_w = 1;
            else if (IS("--line-regexp")) o_x = 1;
            else if (IS("--count")) o_c = 1;
            else if (IS("--files-with-matches")) o_l = 1;
            else if (IS("--files-without-match")) o_L = 1;
            else if (IS("--line-number")) o_n = 1;
            else if (IS("--with-filename")) o_H = 1;
            else if (IS("--no-filename")) o_h = 1;
            else if (IS("--quiet") || IS("--silent")) o_q = 1;
            else if (IS("--no-messages")) o_s = 1;
            else if (IS("--only-matching")) o_o = 1;
            else if (IS("--recursive") || IS("--dereference-recursive")) o_r = 1;
            else if (IS("--regexp") && v) { add_patterns(v + 1); have_pat = 1; }
            else if (IS("--max-count") && v) o_m = atol(v + 1);
            else if (IS("--file") && v) { add_pattern_file(v + 1); have_pat = 1; }
            else { fprintf(stderr, "grep: unrecognized option '%s'\n", a); return 2; }
#undef IS
            continue;
        }
        for (k = 1; a[k]; k++) {
            char c = a[k];
            if (takes_arg(c)) {
                const char *val = a[k + 1] ? a + k + 1 : (i + 1 < argc ? argv[++i] : NULL);
                if (!val) { fprintf(stderr, "grep: option requires an argument -- '%c'\n", c); return 2; }
                if (c == 'e') { add_patterns(val); have_pat = 1; }
                else if (c == 'f') { add_pattern_file(val); have_pat = 1; }
                else o_m = atol(val);
                break;
            }
            switch (c) {
            case 'E': o_E = 1; break;
            case 'F': o_F = 1; break;
            case 'G': o_E = 0; o_F = 0; break;
            case 'i': case 'y': o_i = 1; break;
            case 'v': o_v = 1; break;
            case 'w': o_w = 1; break;
            case 'x': o_x = 1; break;
            case 'c': o_c = 1; break;
            case 'l': o_l = 1; break;
            case 'L': o_L = 1; break;
            case 'n': o_n = 1; break;
            case 'H': o_H = 1; break;
            case 'h': o_h = 1; break;
            case 'q': o_q = 1; break;
            case 's': o_s = 1; break;
            case 'o': o_o = 1; break;
            case 'r': case 'R': o_r = 1; break;
            default:
                fprintf(stderr, "grep: invalid option -- '%c'\n", c);
                fprintf(stderr, "Usage: grep [OPTION]... PATTERNS [FILE]...\n");
                return 2;
            }
        }
    }
    if (!have_pat) {
        if (i >= argc) {
            fprintf(stderr, "Usage: grep [OPTION]... PATTERNS [FILE]...\n");
            return 2;
        }
        add_patterns(argv[i++]);
    }
    files_start = i;
    if (!o_F) {
        for (k = 0; k < npats; k++) {
            int rc = regcomp(&rx[k], pats[k], (o_E ? REG_EXTENDED : 0) | (o_i ? REG_ICASE : 0));
            if (rc != 0) {
                char msg[128];
                regerror(rc, &rx[k], msg, sizeof msg);
                fprintf(stderr, "grep: %s\n", msg);
                return 2;
            }
        }
    }
    if (files_start >= argc) {
        if (o_r) grep_path(".", 1, 1);
        else grep_stream(stdin, "(standard input)", o_H);
    } else {
        int multi = (argc - files_start > 1) || o_r;
        int with_name = o_h ? 0 : (o_H || multi);
        for (i = files_start; i < argc; i++) {
            if (!strcmp(argv[i], "-")) grep_stream(stdin, "(standard input)", with_name);
            else grep_path(argv[i], with_name, 1);
            if (o_q && selected_any) return 0;
        }
    }
    fflush(stdout);
    if (o_q && selected_any) return 0;
    if (had_error) return 2;
    return selected_any ? 0 : 1;
}
