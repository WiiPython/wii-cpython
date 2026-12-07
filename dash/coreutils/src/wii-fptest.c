/* Diagnostics for the Wii port: floating point helpers of gnulib as used by sleep/seq/numfmt. */
#include <config.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include "xstrtod.h"
#include "cl-strtod.h"
#include "timespec.h"
#include "dtimespec-bound.h"

int
main (void)
{
  double s = -1, t;
  bool ok = xstrtod ("0.1", NULL, &s, cl_strtod);
  printf ("xstrtod 0.1 -> ok=%d value*1000=%d\n", (int) ok, (int) (s * 1000));
  ok = xstrtod ("0", NULL, &s, cl_strtod);
  printf ("xstrtod 0 -> ok=%d value*1000=%d\n", (int) ok, (int) (s * 1000));
  t = dtimespec_bound (s + 0, 0);
  printf ("bound -> %d\n", (int) (t * 1000));
  struct timespec ts = dtotimespec (t);
  printf ("dtotimespec -> sec=%d nsec=%ld sizeof(time_t)=%d\n", (int) ts.tv_sec, ts.tv_nsec,
          (int) sizeof (time_t));
  struct timespec two = dtotimespec (2.5);
  printf ("dtotimespec 2.5 -> sec=%d nsec=%ld\n", (int) two.tv_sec, two.tv_nsec);
  errno = 0;
  int r = nanosleep (&ts, &ts);
  printf ("nanosleep -> %d errno=%d\n", r, errno);
  {
    volatile double sv = 2.5;
    volatile long long m = 0x7fffffffffffffffLL, lo = -0x7fffffffffffffffLL - 1;
    double mx = 1.0 + (double) m;
    double mn = (double) lo;
    long long v = (long long) sv;
    printf ("mx>1e18=%d mn<-1e18=%d (2.5<mx)=%d (mn<2.5)=%d v=%d\n", mx > 1e18, mn < -1e18,
            sv < mx, mn < sv, (int) v);
    printf ("TYPE_MIN<2.5=%d 2.5<1+TYPE_MAX=%d\n", (int) (((time_t) -1 < 0) && (-9223372036854775807LL - 1 < sv)),
            (int) (sv < 1.0 + 9223372036854775807LL));
    double fr = 1000000000 * (sv - v);
    long ns = fr;
    printf ("frac=%d ns=%ld ns/HZ=%ld ns%%HZ=%ld\n", (int) (fr / 1000), ns, ns / 1000000000L,
            ns % 1000000000L);
  }
  long double ld = 0;
  ok = xstrtold ("2000", NULL, &ld, cl_strtold);
  printf ("xstrtold 2000 -> ok=%d %d\n", (int) ok, (int) ld);
  return 0;
}
