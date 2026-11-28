/* wii_log.h - durable, always-on trace log for crash diagnosis.
 *
 * Every wii_log() call appends ONE line to {sd,usb}:/python-trace.log and
 * closes the file again.  libfat only commits written data to the card on
 * close() (fsync is a no-op stub on the Wii), so open/append/close per line is
 * the only way a line survives an assert, a DSI crash or a hang.  The last
 * line in the file therefore shows exactly where the program died.
 *
 * Line format:  [<ms since boot> T<lwp thread handle>] <message>
 * Thread-safe (spin lock, usable from any LWP thread, also non-Python ones).
 * Cost: one FAT open/write/close per call (a few ms) - log milestones, not
 * inner loops.  If neither card can be opened the log silently disables itself
 * after a few failures.
 */
#ifndef WII_LOG_H
#define WII_LOG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* printf-style; a trailing newline is added. */
void wii_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Start a run with a clean trace log.  Call once at start-up, after the card is
 * mounted (fatInitDefault).  The previous log is kept as
 * {sd,usb}:/python-trace.prev.log (one generation), so a quick restart after a
 * hang does not destroy the evidence.  Only logs that already exist are
 * touched. */
void wii_log_reset(void);

/* Append bytes as they are (no timestamp / newline handling). */
void wii_log_raw(const char *data, size_t len);

/* Path of the log file in use ("" until the first successful write). */
const char *wii_log_path(void);

#ifdef __cplusplus
}
#endif
#endif
