/* Wii-Wrapper fuer selectmodule.c
 *
 * Problem: newlib (Python.h) definiert fd_set mit FD_SETSIZE=64.
 * libogc's net_select() erwartet eine eigene fd_set mit FD_SETSIZE=16.
 * Direkte Kompatibilitaet ist nicht moeglich -> Bridge-Funktionen.
 */

/* Python.h zuerst - definiert newlib fd_set/FD_* (FD_SETSIZE=64) */
#include "Python.h"

/* NETWORK_H22 aktiviert net_select/net_poll in libogc's network.h */
#ifndef NETWORK_H22
#define NETWORK_H22 1
#endif
#include <network.h>

/* poll.h vorab einbinden, BEVOR selectmodule.c es via HAVE_POLL_H erneut
 * einbindet und BEVOR "#define poll wii_poll" gesetzt wird.
 *
 * Warum: libogc1 hat ein echtes <poll.h> das struct pollfd und int poll()
 * deklariert. Wuerde selectmodule.c's #include <poll.h> nach dem
 * "#define poll wii_poll" eingebunden, wuerde der Praeprozessor
 * "int poll(...)" zu "int wii_poll(...)" expandieren -> Typkonflikt mit
 * der bereits definierten "static int wii_poll(...)".
 * Durch fruehes Einbinden ist der Include-Guard (_SYS_POLL_H_ oder
 * _WII_POLL_H) gesetzt, sodass der spaetere Include ein No-Op ist. */
#if defined(HAVE_POLL_H)
#  include <poll.h>
#elif defined(HAVE_SYS_POLL_H)
#  include <sys/poll.h>
#endif

#include <unistd.h>   /* usleep() for the empty-set timeout case */
#include <ogc/lwp_watchdog.h>   /* gettime(), ticks_to_millisecs() */
#include "../dlfcn/wii_pipe.h"

/* Descriptors of pipes (os.pipe, dlfcn/wii_pipe.c) are not sockets: net_poll() would reject
 * them.  They are checked by wii_pipe_poll() instead; as soon as a call contains a pipe, the
 * wait becomes a loop of "check the pipes, net_poll(0) the sockets, sleep 1 ms". */
#define PIPE_EV(ev)  ((((ev) & POLLIN) ? WII_PIPE_IN : 0) | (((ev) & POLLOUT) ? WII_PIPE_OUT : 0))

/* select() bridge implemented on top of net_poll().
 *
 * Why not net_select(): on libogc2 net_select() rejects every call -- it
 * returns a negated errno (< 0) without touching any fd_set, so the Python
 * select module saw OSError(0, 'Error').  net_poll() on the other hand works
 * on any socket fd; socketmodule.c's internal_select() already prefers poll()
 * over select() for exactly this reason (and the bundled wii_poll() below is
 * the proven path).  So we translate the fd_sets to a pollsd array, call
 * net_poll(), and translate the revents back.
 *
 * Bonus: this drops the old FD_SETSIZE=16 limit of the net_select bridge;
 * net_poll() is not bound to a 16-slot ogc_fd_set. */
static int wii_select(int nfds, fd_set *rfds, fd_set *wfds, fd_set *efds,
                      struct timeval *tv)
{
    if (nfds < 0 || nfds > FD_SETSIZE) { errno = EINVAL; return -1; }

    struct pollsd psd[FD_SETSIZE];
    int slot[FD_SETSIZE];   /* fd -> index into psd[], or -1 if not watched */
    int pslot[FD_SETSIZE];  /* fd -> index into pfd[], or -1 */
    int pfd[FD_SETSIZE], pev[FD_SETSIZE], prev[FD_SETSIZE];
    int n = 0, np = 0;

    for (int fd = 0; fd < nfds; fd++) {
        u32 ev = 0;
        if (rfds && FD_ISSET(fd, rfds)) ev |= POLLIN;
        if (wfds && FD_ISSET(fd, wfds)) ev |= POLLOUT;
        if (efds && FD_ISSET(fd, efds)) ev |= POLLPRI;
        slot[fd] = -1;
        pslot[fd] = -1;
        if (!ev) continue;
        if (wii_pipe_isfd(fd)) {
            pfd[np] = fd; pev[np] = (int)ev; prev[np] = 0;
            pslot[fd] = np++;
            continue;
        }
        psd[n].socket  = fd;
        psd[n].events  = ev;
        psd[n].revents = 0;
        slot[fd] = n;
        n++;
    }

    /* net_poll() timeout is in milliseconds; < 0 means wait forever. */
    int ms;
    if (tv == NULL) {
        ms = -1;
    } else {
        long long msec = (long long)tv->tv_sec * 1000
                       + (tv->tv_usec + 999) / 1000;   /* round us up to ms */
        ms = (msec > 0x7fffffffLL) ? 0x7fffffff : (int)msec;
    }

    if (n == 0 && np == 0) {
        /* No fds to watch: net_poll() rejects nfds==0, so emulate select()'s
           pure-timeout behaviour with a sleep. */
        /* Sleep in short pieces: a thread that is killed (SIGKILL of a forked child, which
         * suspends its threads) while asleep with a long timer armed leaves a stale timer
         * behind, and libogc's scheduler crashes on it later.  A short piece is gone fast. */
        if (ms > 0) {
            u64 end = gettime() + millisecs_to_ticks((u64)ms);
            for (;;) {
                u64 now = gettime();
                u32 left;
                if (now >= end) break;
                left = (u32)ticks_to_millisecs(end - now);
                if (left == 0) left = 1;
                usleep(left > 10 ? 10000u : left * 1000u);
            }
        }
        if (rfds) FD_ZERO(rfds);
        if (wfds) FD_ZERO(wfds);
        if (efds) FD_ZERO(efds);
        return 0;
    }

    if (np == 0) {
        int ret = net_poll(psd, n, ms);
        if (ret < 0) { errno = -ret; return -1; }   /* libogc: negated errno */
    } else {
        for (;;) {
            int ready = 0;
            for (int i = 0; i < np; i++) {
                int r = wii_pipe_poll(pfd[i], PIPE_EV(pev[i]));
                prev[i] = r < 0 ? 0 : r;
                if (prev[i]) ready = 1;
            }
            if (n > 0) {
                int ret = net_poll(psd, n, 0);
                if (ret < 0) { errno = -ret; return -1; }
                if (ret > 0) ready = 1;
            }
            if (ready || ms == 0) break;
            usleep(1000);
            if (ms > 0) ms--;
        }
    }

    /* Rebuild the fd_sets from revents.  Standard select()-over-poll mapping:
       read  = POLLIN|POLLHUP|POLLERR, write = POLLOUT|POLLERR, except = POLLPRI.
       select() counts every set bit, so a fd ready in two sets counts twice. */
    if (rfds) FD_ZERO(rfds);
    if (wfds) FD_ZERO(wfds);
    if (efds) FD_ZERO(efds);

    int count = 0;
    for (int fd = 0; fd < nfds; fd++) {
        int k = slot[fd], pk = pslot[fd];
        if (k >= 0) {
            u32 re = (u32)psd[k].revents;
            if (rfds && (re & (POLLIN | POLLHUP | POLLERR))) { FD_SET(fd, rfds); count++; }
            if (wfds && (re & (POLLOUT | POLLERR)))          { FD_SET(fd, wfds); count++; }
            if (efds && (re & POLLPRI))                      { FD_SET(fd, efds); count++; }
        } else if (pk >= 0) {
            int re = prev[pk];
            if (rfds && (pev[pk] & POLLIN)  && (re & (WII_PIPE_IN | WII_PIPE_HUP))) { FD_SET(fd, rfds); count++; }
            if (wfds && (pev[pk] & POLLOUT) && (re & (WII_PIPE_OUT | WII_PIPE_ERR))) { FD_SET(fd, wfds); count++; }
        }
    }
    return count;
}
#define select wii_select

/* poll Bridge: struct pollfd kommt bereits von poll.h (oben eingebunden) */
static int wii_poll(struct pollfd *fds, unsigned int nfds, int timeout) {
    struct pollsd mapped[32];
    int idx[32], nm = 0, np = 0;
    if (nfds == 0) return 0;   /* IOS rejects nfds=0; empty set has no events */
    if (nfds > 32u) return -1;
    for (unsigned int i = 0; i < nfds; i++) {
        fds[i].revents = 0;
        if (wii_pipe_isfd(fds[i].fd)) { idx[i] = -1; np++; continue; }
        idx[i] = nm;
        mapped[nm].socket  = (s32)fds[i].fd;
        mapped[nm].events  = (u32)fds[i].events;
        mapped[nm].revents = 0;
        nm++;
    }
    if (np == 0) {
        int ret = net_poll(mapped, (s32)nfds, (s32)timeout);
        if (ret < 0) { errno = -ret; return -1; }
    } else {
        int ms = timeout;
        for (;;) {
            int ready = 0;
            for (unsigned int i = 0; i < nfds; i++) {
                if (idx[i] >= 0) continue;
                int r = wii_pipe_poll(fds[i].fd, PIPE_EV(fds[i].events));
                int rev = 0;
                if (r > 0) {
                    if (r & (WII_PIPE_IN)) rev |= POLLIN;
                    if (r & (WII_PIPE_OUT)) rev |= POLLOUT;
                    if (r & WII_PIPE_HUP) rev |= POLLHUP;
                    if (r & WII_PIPE_ERR) rev |= POLLERR;
                    ready = 1;
                }
                fds[i].revents = (short)rev;
            }
            if (nm > 0) {
                int ret = net_poll(mapped, nm, 0);
                if (ret < 0) return -1;
                if (ret > 0) ready = 1;
            }
            if (ready || ms == 0) break;
            usleep(1000);
            if (ms > 0) ms--;
        }
    }
    /* poll() returns the NUMBER of descriptors with events: select.poll().poll() builds its
     * result list from that count (it used to get 0 here and always returned []). */
    int count = 0;
    for (unsigned int i = 0; i < nfds; i++) {
        if (idx[i] >= 0) fds[i].revents = (short)mapped[idx[i]].revents;
        if (fds[i].revents) count++;
    }
    return count;
}
#define poll wii_poll

#include "selectmodule.c"
