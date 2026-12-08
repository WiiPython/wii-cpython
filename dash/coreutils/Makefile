# GNU coreutils for the Wii: PPC-ELF programs for {dev}:/python/bin/ (see dlfcn/wii_spawn.c).
#
# Sources: a trimmed copy of https://github.com/coreutils/coreutils (src/, lib/ = gnulib).
# lib/config.h and the gnulib wrapper headers in lib/ were generated once by coreutils'
# ./configure (cross build for powerpc-eabi); lib/signal.h, lib/sys/time.h and lib/sys/select.h were
# replaced by a plain #include_next because gnulib's wrappers collide with newlib.
# gnulib modules that do not port (getprogname, getdtablesize, pipe, mountlist, ...) are
# replaced by wii_shim.c.  There is no autotools run: this Makefile drives the compiler directly.
#
# Called from the top-level Makefile (target coreutils-bin, part of bin-modules):
#   $(MAKE) -C dash/coreutils CC=... OUT=<dir> WII_INC=...
# Every program is linked like wiibin/*.c: -shared, exports main, __eabi stub, -lgcc LAST.

CC      ?= powerpc-eabi-gcc
OUT     ?= out
WII_INC ?= -I$(DEVKITPRO)/libogc/include
B       := build
HERE    := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

# Same flags as the other Wii programs (top Makefile: SO_CFLAGS / BIN_STACK_CHECK).  The stack
# check register r14 must be reserved in EVERY object (a library function that reuses r14 would
# break the prologue check of the program functions it calls back).
CFLAGS  := -Os -fPIC -fno-plt -msecure-plt -ffixed-r14 -fstack-limit-register=r14 \
           -DWII_BUILD -D__WII__ -D__wii__ -DHAVE_CONFIG_H -DWII_COREUTILS -DSA_NODEFER=0 -DSA_RESETHAND=0 -DHAVE_LCHOWN=0 \
           -w -I$(HERE)lib -I$(HERE)src $(WII_INC) -MMD -MP
LDFLAGS := -shared -nostdlib -Wl,-z,notext

LIBSRCS := $(shell cat $(HERE)libsrcs.txt)
# gnulib's socket helpers need <sys/socket.h>, which libogc has but libogc2 does not (it only has <network.h>).
# No coreutils program in this build uses them, so they are left out when the header is missing.
NETSRCS := arpa_inet.c getaddrinfo.c pselect.c select.c sockets.c sys_socket.c canon-host.c servent.c
HASH := \#
ifeq ($(shell echo '$(HASH)include <sys/socket.h>' | $(CC) -E -x c - $(WII_INC) >/dev/null 2>&1 && echo yes),)
LIBSRCS := $(filter-out $(NETSRCS),$(LIBSRCS))
endif
LIBOBJS := $(patsubst %.c,$(B)/lib/%.o,$(LIBSRCS)) $(B)/lib/wii_shim.o
LIBA    := $(B)/libcu.a
EABI    := $(HERE)../../wiibin/support/eabi.c

# ---- programs: name = list of sources in src/ (+ optional per-program defines) ----------------
# Programs whose sources are missing here are simply skipped.
P_basename := basename
P_cat      := cat
P_chmod    := chmod
P_comm     := comm
P_csplit   := csplit
P_cut      := cut set-fields
P_date     := date show-date
P_dd       := dd
P_dircolors := dircolors
P_dirname  := dirname
P_du       := du show-date
P_echo     := echo
P_env      := env operand2sig
P_expand   := expand expand-common
P_unexpand := unexpand expand-common
P_expr     := expr
P_factor   := factor
P_false    := true true-false
P_fmt      := fmt
P_fold     := fold
P_groups   := groups group-list
P_head     := head
P_id       := id group-list
P_join     := join
P_link     := link
P_logname  := logname
P_mkdir    := mkdir prog-fprintf selinux
P_mkfifo   := mkfifo selinux
P_mknod    := mknod selinux
P_mktemp   := mktemp
P_nl       := nl
P_nohup    := nohup
P_nproc    := nproc
P_numfmt   := numfmt set-fields
P_od       := od
P_paste    := paste
P_pathchk  := pathchk
P_pr       := pr
P_printenv := printenv
P_printf   := printf
P_ptx      := ptx
P_pwd      := pwd
P_readlink := readlink
P_realpath := realpath relpath
P_rm       := rm remove
P_rmdir    := rmdir prog-fprintf
P_seq      := seq
P_shred    := shred
P_shuf     := shuf
P_sleep    := sleep
P_sort     := sort
P_split    := split temp-stream
P_sync     := sync
P_tac      := tac temp-stream
P_tail     := tail iopoll
P_tee      := tee iopoll
P_test     := test test-test
P_lbracket := test test-lbracket       # becomes "[" (the top Makefile renames it)
P_grep     := grep                     # src/grep.c: a small grep of our own (POSIX regex from gnulib)
P_touch    := touch
P_tr       := tr
P_true     := true true-true
P_truncate := truncate
P_tsort    := tsort
P_tty      := tty
P_uname    := uname uname-uname
P_uniq     := uniq
P_unlink   := unlink
P_wc       := wc
P_whoami   := whoami
P_yes      := yes
P_fptest   := wii-fptest

# programs built from shared sources with per-program defines (D_<name>) -- as in coreutils' Makefile.am
COPY      := copy copy-file-data cp-hash force-link selinux
P_ls      := ls ls-ls
P_dir     := ls ls-dir
P_vdir    := ls ls-vdir
P_cp      := cp $(COPY)
P_mv      := mv remove $(COPY)
P_ginstall := install prog-fprintf $(COPY)
P_ln      := ln force-link relpath
P_chown   := chown chown-core chown-chown
P_chgrp   := chown chown-core chown-chgrp
P_base64  := basenc
D_base64  := -DBASE_TYPE=64
P_base32  := basenc
D_base32  := -DBASE_TYPE=32
P_basenc  := basenc
D_basenc  := -DBASE_TYPE=42
P_md5sum  := cksum
D_md5sum  := -DHASH_ALGO_MD5=1
P_sha1sum := cksum
D_sha1sum := -DHASH_ALGO_SHA1=1
P_sha224sum := cksum
D_sha224sum := -DHASH_ALGO_SHA224=1
P_sha256sum := cksum
D_sha256sum := -DHASH_ALGO_SHA256=1
P_sha384sum := cksum
D_sha384sum := -DHASH_ALGO_SHA384=1
P_sha512sum := cksum
D_sha512sum := -DHASH_ALGO_SHA512=1
P_sum     := sum cksum
D_sum     := -DHASH_ALGO_SUM=1
BLAKE2    := blake2/blake2b-ref blake2/b2sum
P_b2sum   := cksum $(BLAKE2)
D_b2sum   := -DHASH_ALGO_BLAKE2=1
P_cksum   := cksum $(BLAKE2) sum cksum_crc crctab
D_cksum   := -DHASH_ALGO_CKSUM=1

PROGS := $(sort $(patsubst P_%,%,$(filter P_%,$(.VARIABLES))))
PROGS := $(foreach p,$(PROGS),$(if $(filter-out undefined,$(origin P_$(p))),$(p)))
# Not shipped by default (they still compile: `make SKIP=` builds them):
#  factor  -- prints nothing (not understood yet);  fptest -- diagnostics for the port
# rm cp mv du chmod chown chgrp ginstall work: lib/fts.c walks with full paths (WII_COREUTILS: FTS_NOCHDIR, no
# fchdir()/directory descriptors, which libsysbase does not have), wii_shim.c has opendirat()/chmod()/chown().
SKIP ?= factor fptest
PROGS := $(filter-out $(SKIP),$(PROGS))
TARGETS := $(addprefix $(OUT)/,$(PROGS))

all: $(TARGETS)
	@echo "coreutils: $(words $(PROGS)) programs -> $(OUT)"

# one object directory per program: the same .c (ls.c, cksum.c, ...) may need different defines
define PROG_RULES
$(B)/$(1)/%.o: $(HERE)src/%.c
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS) $(D_$(1)) -c $$< -o $$@
$(OUT)/$(1): $(addprefix $(B)/$(1)/,$(addsuffix .o,$(P_$(1)) version)) $(LIBA) $(B)/eabi.o
	@mkdir -p $(OUT)
	$(CC) $(LDFLAGS) $$(filter %.o,$$^) $(LIBA) -o $$@ -lgcc
endef
$(foreach p,$(PROGS),$(eval $(call PROG_RULES,$(p))))

# newlib's <sys/utime.h> uses time_t without including it; renameatu.c misses <string.h>
X_utime     := -include config.h -include time.h
X_renameatu := -include config.h -include string.h

$(B)/lib/%.o: $(HERE)lib/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(X_$*) -c $< -o $@
$(B)/lib/wii_shim.o: $(HERE)wii_shim.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@
$(B)/eabi.o: $(EABI)
	@mkdir -p $(B)
	$(CC) -Os -fPIC -msecure-plt -w -c $< -o $@

$(LIBA): $(LIBOBJS) $(HERE)libsrcs.txt
	@rm -f $@
	$(patsubst %gcc,%ar,$(CC)) rcs $@ $(LIBOBJS)

clean:
	rm -rf $(B)

-include $(shell find $(B) -name '*.d' 2>/dev/null)
.PHONY: all clean
