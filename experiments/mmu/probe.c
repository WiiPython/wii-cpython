/* probe.c - print BAT setup, arenas and malloc locations (measurement only). */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
extern char __bss_end[], __sbss_start[];
static void say(const char *fmt, ...)
{
    char b[200]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    fputs(b, stdout); fflush(stdout); SYS_Report("%s", b);
}
#define RD(n) ({ uint32_t v_; __asm__ volatile("mfspr %0," #n : "=r"(v_)); v_; })
int main(void)
{
    void *a = malloc(1000), *b = malloc(2*1024*1024), *c = malloc(64*1024);
    VIDEO_Init();
    say("\nIBAT0 %08x %08x  1 %08x %08x\n", RD(528), RD(529), RD(530), RD(531));
    say("IBAT2 %08x %08x  3 %08x %08x\n", RD(532), RD(533), RD(534), RD(535));
    say("DBAT0 %08x %08x  1 %08x %08x\n", RD(536), RD(537), RD(538), RD(539));
    say("DBAT2 %08x %08x  3 %08x %08x\n", RD(540), RD(541), RD(542), RD(543));
    say("IBAT4 %08x %08x  5 %08x %08x\n", RD(560), RD(561), RD(562), RD(563));
    say("IBAT6 %08x %08x  7 %08x %08x\n", RD(564), RD(565), RD(566), RD(567));
    say("DBAT4 %08x %08x  5 %08x %08x\n", RD(568), RD(569), RD(570), RD(571));
    say("DBAT6 %08x %08x  7 %08x %08x\n", RD(572), RD(573), RD(574), RD(575));
    say("bss_end %p\n", __bss_end);
    say("malloc 1000=%p 2MB=%p 64K=%p\n", a, b, c);
    say("arena1 %p..%p  arena2 %p..%p\n", SYS_GetArena1Lo(), SYS_GetArena1Hi(), SYS_GetArena2Lo(), SYS_GetArena2Hi());
    say("sp ~ %p\n", &a);
    return 0;
}
