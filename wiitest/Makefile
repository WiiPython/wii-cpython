#CRT0 := $(DEVKITPPC)/powerpc-eabi/lib/crt0.o
CRTM := $(DEVKITPPC)/powerpc-eabi/lib/crtmain.o

TARGET     := hello_world
BUILD      := build
SOURCES    := source
DATA       := data
INCLUDES   :=

MAKEFILE_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
WII_SD_SYNC ?= ~/Dokumente/wii/dolphin/sd-karte/WiiSDSync
WII_SD_SYNC_PY_GLOB := $(MAKEFILE_DIR)files/*.py

INCLUDE += -I../build-wii
INCLUDE += -I$(MAKEFILE_DIR)../build-wii
INCLUDE += -I$(MAKEFILE_DIR)../Include
INCLUDE += -I$(LIBOGC_INC)
INCLUDE += -I$(LIBOGC_INC)/ogc


CFLAGS     += -Os -g -std=c99 -Wall -Wextra -fdata-sections -ffunction-sections -D__wii__ -DGEKKO
CXXFLAGS   := $(CFLAGS)
CPPFLAGS   += -Os -g -D__wii__ -DGEKKO
CFLAGS     += $(INCLUDE)
CPPFLAGS   += $(INCLUDE)

# libogc2's headers take the Wii clock constants from HW_RVL (devkitPPC's -mrvl would define it)
ifeq ($(LIBOGC),2)
CFLAGS     += -DHW_RVL
CPPFLAGS   += -DHW_RVL
endif

# Emulated processes with a real os.fork() (dlfcn/wii_fork.c): libpython's data, heap and
# the stack of the program live in a private address space and are copied
# copy-on-write by fork().  Needs libogc with tuxedo (LIBOGC=1) and a libpython built
# with the same setting (top Makefile: WII_FORK).  `make WII_FORK=0` links the old way.
WII_FORK ?= 1
ifeq ($(LIBOGC),2)
  WII_FORK := 0
endif

# Linker script of a program with private (per-process) libpython data.  It is devkitPPC's
# rvl.ld + libogc_common.ld (tuxedo libogc) plus two sections: .pydata (initialised) and
# .pybss (zero) hold everything writable of libpython3.15.a and are LINKED at 0x10000000
# (the window translated by dlfcn/wii_mmu.c) but STORED in the .dol right behind .bss;
# wii_proc_boot() copies the image from __pydata_load into the private space, like a ROM
# copies .data to RAM.  The script is written to $(BUILD)/fork.ld by the $(file ...) below,
# so nothing but this Makefile and libpython3.15.a is needed.
define FORK_LD
OUTPUT_ARCH(powerpc:common)
ENTRY(__app_start)

PHDRS {
	stub PT_LOAD FLAGS(5);
	text PT_LOAD FLAGS(5);
	data PT_LOAD FLAGS(6);
	pydata PT_LOAD FLAGS(6);
	bss  PT_LOAD;
}

SECTIONS {
	. = 0x00003400;
	.stub : {
		KEEP(*(.stub))
	} :stub = 0
	. = 0x80003f00;
}

PROVIDE_HIDDEN( __Arena2Lo    = 0x90002000 );
PROVIDE_HIDDEN( __Arena2Hi    = 0x933e0000 );
PROVIDE_HIDDEN( __ipcbufferLo = 0x933e0000 );
PROVIDE_HIDDEN( __ipcbufferHi = 0x93400000 );

PROVIDE_HIDDEN( __isIPL = 0 );
PROVIDE_HIDDEN( __ppc_excpt_buf   = 0x800000d0 );
PROVIDE_HIDDEN( __ppc_excpt_table = 0x80003000 );

SECTIONS {
	.init : {
		*(.crt0 .crt0.*)
	} :text = 0

	.text : ALIGN_WITH_INPUT {
		KEEP( *(SORT_NONE(.init)) )
		*(.text.unlikely .text.*_unlikely .text.unlikely.*)
		*(.text.exit .text.exit.*)
		*(.text.startup .text.startup.*)
		*(.text.hot .text.hot.*)
		*(SORT(.text.sorted.*))
		*(.text .iplt .stub .text.* .gnu.linkonce.t.*)
		KEEP( *(SORT_NONE(.fini)) )
		. = ALIGN(32);
	} :text = 0

	.rodata : {
		KEEP( *(.rodata.__sys_versioninfo) )
		*(.rodata .rodata.* .gnu.linkonce.r.*)
		*(.rodata1)
		*(.fixup)
		*(.got1)
		*(.got2)
		*(.branch_lt)
		*(.got)
		*(.plt)
	} :data = 0

	.sdata2 : ALIGN_WITH_INPUT {
		*(.sdata2 .sdata2.* .gnu.linkonce.s2.*)
		*(.sbss2 .sbss2.* .gnu.linkonce.sb2.*)
	} :data = 0

	.eh_frame_hdr : ALIGN_WITH_INPUT {
		*(.eh_frame_hdr)
		*(.eh_frame_entry .eh_frame_entry.*)
	} :data = 0

	.eh_frame : ALIGN_WITH_INPUT {
		KEEP( *(.eh_frame) )
		*(.eh_frame.*)
	} :data = 0

	.gcc_except_table : ALIGN_WITH_INPUT {
		*(.gcc_except_table .gcc_except_table.*)
	} :data = 0

	.gnu_extab : ALIGN_WITH_INPUT {
		*(.gnu_extab*)
	} :data = 0

	.ctors : ALIGN_WITH_INPUT {
		KEEP( *ecrti.o(.ctors) )
		KEEP( *crtbegin.o(.ctors) )
		KEEP( *crtbegin?.o(.ctors) )
		KEEP( *(EXCLUDE_FILE(*ecrtn.o *crtend.o *crtend?.o) .ctors) )
		KEEP( *(SORT_BY_NAME(.ctors.*)) )
		KEEP( *(SORT_NONE(.ctors)) )
	} :data = 0

	.dtors : ALIGN_WITH_INPUT {
		KEEP( *ecrti.o(.dtors) )
		KEEP( *crtbegin.o(.dtors) )
		KEEP( *crtbegin?.o(.dtors) )
		KEEP( *(EXCLUDE_FILE(*ecrtn.o *crtend.o *crtend?.o) .dtors) )
		KEEP( *(SORT_BY_NAME(.dtors.*)) )
		KEEP( *(SORT_NONE(.dtors)) )
	} :data = 0

	/* Everything from libpython3.15.a is private (see .pydata below). */
	.data : ALIGN_WITH_INPUT {
		*(EXCLUDE_FILE(*libpython3.15.a:*) .data EXCLUDE_FILE(*libpython3.15.a:*) .data.* .gnu.linkonce.d.*)
		*(.data1)
		SORT(CONSTRUCTORS)
	} :data = 0

	.sdata : ALIGN_WITH_INPUT {
		*(EXCLUDE_FILE(*libpython3.15.a:*) .sdata EXCLUDE_FILE(*libpython3.15.a:*) .sdata.* .gnu.linkonce.s.*)
		*(.lit8)
		*(.lit4)
		. = ALIGN(32);
	} :data = 0

	/* .sbss must stay next to .sdata (r13 reaches only +-32 KB), so the shared bss comes first;
	   libpython's own .sbss/.bss go to .pybss instead (EXCLUDE_FILE, first match wins). */
	.sbss . (NOLOAD) : {
		*(.dynsbss)
		*(EXCLUDE_FILE(*libpython3.15.a:*) .sbss EXCLUDE_FILE(*libpython3.15.a:*) .sbss.* .gnu.linkonce.sb.*)
		*(EXCLUDE_FILE(*libpython3.15.a:*) .scommon)
	} :bss
	PROVIDE_HIDDEN( __sbss_start = ADDR(.sbss)                 );
	PROVIDE_HIDDEN( __sbss_end   = ADDR(.sbss) + SIZEOF(.sbss) );

	.bss . (NOLOAD) : {
		*(.dynbss)
		*(EXCLUDE_FILE(*libpython3.15.a:*) .bss EXCLUDE_FILE(*libpython3.15.a:*) .bss.* .gnu.linkonce.b.*)
		*(EXCLUDE_FILE(*libpython3.15.a:*) COMMON)
		. = ALIGN(32);
	} :bss
	PROVIDE_HIDDEN( __bss_start = ADDR(.bss)                );
	PROVIDE_HIDDEN( __bss_end   = ADDR(.bss) + SIZEOF(.bss) );

	/* ---- private data: LINKED in segment 1, STORED behind the shared .bss ----------- */
	/* AT(): the image sits in the .dol right after .bss (above the program, below the heap). */
	.pydata 0x10000000 : AT(ALIGN(ADDR(.bss) + SIZEOF(.bss), 32)) {
		__pydata_start = .;
		*(.pydata .pydata.*)
		*libpython3.15.a:*(.data .data.* .sdata .sdata.*)
		. = ALIGN(32);
		__pydata_end = .;
	} :pydata = 0
	PROVIDE_HIDDEN( __pydata_load = LOADADDR(.pydata) );

	/* Not in any program header: nothing to load, the space hands out zero pages. */
	.pybss . (NOLOAD) : {
		__pybss_start = .;
		*(.bss.priv .bss.priv.*)
		*libpython3.15.a:*(.bss .bss.* .sbss .sbss.* COMMON .scommon)
		. = ALIGN(32);
		__pybss_end = .;
	} :NONE
	/* The private data + bss must leave room for the heap of the window. */
	ASSERT(__pybss_end - 0x10000000 < 0x400000, "private data+bss of libpython exceeds 4 MB")

	/* the heap of libogc starts behind the stored image, not behind segment 1 */
	. = LOADADDR(.pydata) + SIZEOF(.pydata);

	. = .;
	PROVIDE_HIDDEN( __Arena1Lo = (. + 0x1f) &~ 0x1f );
	PROVIDE_HIDDEN( __Arena1Hi = 0x81800000         );

	.stab           0 : { *(.stab) }
	.stabstr        0 : { *(.stabstr) }
	.comment 0 (INFO) : { *(.comment); LINKER_VERSION; }
	.debug          0 : { *(.debug) }
	.line           0 : { *(.line) }
	.debug_aranges  0 : { *(.debug_aranges) }
	.debug_pubnames 0 : { *(.debug_pubnames) }
	.debug_info     0 : { *(.debug_info .gnu.linkonce.wi.*) }
	.debug_abbrev   0 : { *(.debug_abbrev) }
	.debug_line     0 : { *(.debug_line .debug_line.* .debug_line_end) }
	.debug_frame    0 : { *(.debug_frame) }
	.debug_str      0 : { *(.debug_str) }
	.debug_loc      0 : { *(.debug_loc) }
	.debug_macinfo  0 : { *(.debug_macinfo) }
	.debug_pubtypes 0 : { *(.debug_pubtypes) }
	.debug_ranges   0 : { *(.debug_ranges) }
	.debug_macro    0 : { *(.debug_macro) }
	.debug_addr     0 : { *(.debug_addr) }
	.debug_line_str 0 : { *(.debug_line_str) }
	.debug_loclists 0 : { *(.debug_loclists) }
	.debug_names    0 : { *(.debug_names) }
	.debug_rnglists 0 : { *(.debug_rnglists) }
	.debug_str_offsets 0 : { *(.debug_str_offsets) }
	.debug_sup      0 : { *(.debug_sup) }
	/DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) }
}
endef

# os.pipe (dlfcn/wii_pipe.c): with real fork() each process holds its own descriptors
# of a pipe, so close/dup/dup2 must go through the wrappers there.
LDFLAGS += -Wl,--wrap=close -Wl,--wrap=dup -Wl,--wrap=dup2

ifeq ($(WII_FORK),1)
  CFLAGS  += -DWII_FORK
  LDSCRIPT := $(MAKEFILE_DIR)$(BUILD)/fork.ld
  $(shell mkdir -p $(MAKEFILE_DIR)$(BUILD))
  $(file >$(LDSCRIPT),$(FORK_LD))
  LDFLAGS += -Wl,--wrap=fork -Wl,--wrap=exit -Wl,--wrap=_exit
else
  LDSCRIPT := $(DEVKITPPC)/powerpc-eabi/lib/rvl.ld
endif

# Includes & Libs
LDFLAGS += -T$(LDSCRIPT) -Wl,--gc-sections
# Force-retain private CPython symbols referenced by .so modules but not
# by the main program (--gc-sections would otherwise remove them).
LDFLAGS += -Wl,-u,_PyOS_URandomNonblock
# _Py_c_neg is not called inside complexobject.c (complex_neg inlines it),
# so --gc-sections removes it. cmath.so needs it at runtime.
LDFLAGS += -Wl,-u,_Py_c_neg
# CPython API symbols referenced by SD-card .so modules (_ctypes, _sqlite3, ...)
# but not by the main program.  --gc-sections would drop them from the .elf, so
# they'd be absent from symbols.map and the dlopen loader would fail with
# "unresolved symbol".  Force-retain every such symbol here.
#
# To regenerate this list after adding/changing .so modules:
#   for so in wii-folder/python/lib/*.so; do \
#     powerpc-eabi-objdump -R "$so"; done | awk '{print $NF}' | grep -E '^_?Py' | \
#   sort -u > /tmp/need.txt
#   comm -23 /tmp/need.txt <(awk '{print $3}' wiitest/symbols.map | sort -u)
#   # keep only names defined in libpython3.15.a (not intra-.so symbols)
# (last block: symbols needed by _interpreters/_interpqueues/_interpchannels .so)
WII_SO_SYMS := \
	PyObject_GetTypeData PyGILState_Check \
	_PyArg_ParseStack _Py_IncRef PyUnicode_InternInPlace \
	PyExc_ArithmeticError \
	PyLong_AsUInt32 PyLong_AsUnsignedLongMask PyLong_FromInt32 \
	wii_dlclose localtime geteuid \
	pthread_mutex_trylock \
	pthread_mutexattr_init pthread_mutexattr_settype pthread_mutexattr_destroy \
	_PyBuffer_ReleaseInInterpreterAndRawFree _PyCode_GetScriptXIData _PyInterpreterConfig_AsDict \
	_PyInterpreterConfig_InitFromDict _PyInterpreterConfig_InitFromState _PyInterpreterConfig_UpdateFromDict \
	_PyInterpreterState_GetIDObject _PyInterpreterState_GetWhence _PyInterpreterState_IDDecref \
	_PyInterpreterState_IDIncref _PyInterpreterState_IsReady _PyInterpreterState_LookUpIDObject \
	_PyInterpreterState_RequireIDRef _PyObject_CheckXIData PyObject_HasAttrStringWithError \
	PyObject_Init PyThread_acquire_lock_timed_with_retries PyThread_ParseTimeoutArg \
	PyUnstable_AtExit _PyXI_ClearResult _PyXIData_FormatNotShareableError \
	_PyXIData_GetNotShareableErrorType _PyXIData_RegisterClass _PyXIData_UnregisterClass \
	_PyXI_EndInterpreter _PyXI_Enter _PyXI_ExcInfoAsObject \
	_PyXI_Exit _PyXI_FormatExcInfo _PyXI_FreeExcInfo \
	_PyXI_FreeFailure _PyXI_FreeSession _PyXI_GetMainNamespace \
	_PyXI_GetPreserved _PyXI_InitFailure _PyXI_NewExcInfo \
	_PyXI_NewFailure _PyXI_NewInterpreter _PyXI_NewSession \
	_PyXI_Preserve _PyXI_UnwrapNotShareableError
LDFLAGS += $(foreach s,$(WII_SO_SYMS),-Wl,-u,$(s))

# wii_rules ueberschreibt LIBOGC_LIB immer auf libogc-v1 — direkt von LIBOGC ableiten
ifeq ($(LIBOGC),2)
LDFLAGS    += -L$(DEVKITPRO)/libogc2/wii/lib
else
LDFLAGS    += -L$(DEVKITPRO)/libogc/lib/wii
endif
# libpython, libwiidl, libbitmap, curl, mbedTLS ... of the chosen libogc variant (top Makefile: LIB_DIR = libs / libs2)
LIBS_DIR   := $(MAKEFILE_DIR)../libs$(if $(filter 2,$(LIBOGC)),2)
LDFLAGS    += -L$(LIBS_DIR)
LDFLAGS    += -L$(MAKEFILE_DIR)..+
LDFLAGS    += -L$(MAKEFILE_DIR)../gdbm/install-wii/lib
LDFLAGS    += -L$(MAKEFILE_DIR)../xz/install-wii/lib
LDFLAGS    += -L$(MAKEFILE_DIR)../uuid/install-wii/lib

CPYTHON_BUILD := $(LIBS_DIR)


#LIBS       := -lpython3.15 -lfat -lwiiuse -lbte -lbitmap -logc -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -ltfpsacrypto
LIBS := -lpython3.15 -lwiidl -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -ltfpsacrypto -lz -lgdbm_compat -lgdbm -llzma -lbz2 -luuid -lfat -lwiiuse -lbte -lwiikeyboard -lbitmap -logc -lm
LDFLAGS    += -L$(DEVKITPRO)/portlibs/ppc/lib

# Unique id of this link: baked into the .dol as the absolute symbol
# wii_build_id_sym (its ADDRESS is the id) and stamped into symbols.map by
# Tools/wii/sign_symbols.py.  The loader refuses a map with another id.
WII_BUILD_ID := $(shell date +%s%N | md5sum | cut -c1-8)
LDFLAGS += -Wl,--defsym,wii_build_id_sym=0x$(WII_BUILD_ID)

# Auto-keep every libc/libm/libogc/libpython symbol that the loadable modules
# (wii-folder/python/lib/*.so) and ELF programs (wii-folder/python/bin/*) need
# at runtime.  --gc-sections would otherwise drop them (e.g. getchar) and the
# dlopen loader would fail with "unresolved symbol".  Build the .so/bin files
# first (make so-modules); a dol built before that simply keeps fewer symbols.
# See Tools/wii/need_symbols.py.
ifeq ($(LIBOGC),2)
WII_NEED_OGCLIB := $(DEVKITPRO)/libogc2/wii/lib/libogc.a
WII_NEED_PYLIB  := $(MAKEFILE_DIR)../libs2/libpython3.15.a
else
WII_NEED_OGCLIB := $(DEVKITPRO)/libogc/lib/wii/libogc.a
WII_NEED_PYLIB  := $(MAKEFILE_DIR)../libs/libpython3.15.a
endif
WII_NEED_FILES := $(wildcard $(MAKEFILE_DIR)../wii-folder/python/lib/*.so $(MAKEFILE_DIR)../wii-folder/python/bin/*)
WII_NEED_SYMS  := $(shell python3 $(MAKEFILE_DIR)../Tools/wii/need_symbols.py \
    $(DEVKITPPC)/bin/powerpc-eabi-nm \
    $(DEVKITPPC)/powerpc-eabi/lib/libc.a,$(DEVKITPPC)/powerpc-eabi/lib/libm.a,$(DEVKITPPC)/powerpc-eabi/lib/libsysbase.a,$(WII_NEED_OGCLIB),$(WII_NEED_PYLIB) \
    $(WII_NEED_FILES))
LDFLAGS += $(foreach s,$(WII_NEED_SYMS),-Wl,-u,$(s))


include $(DEVKITPPC)/wii_rules

# --------------------------------------------------

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT    := $(CURDIR)/$(TARGET)
export VPATH     := $(foreach dir,$(SOURCES) $(DATA),$(CURDIR)/$(dir))
export DEPSDIR   := $(CURDIR)/$(BUILD)

CFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
sFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
SFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))
PYFILES     := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.py)))
PYOBJS      := $(addprefix pydata_,$(PYFILES:.py=.o))
PNGFILES    := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.png)))
PNGOBJS     := $(addprefix pngdata_,$(PNGFILES:.png=.o))

ifeq ($(strip $(CPPFILES)),)
  export LD := $(CC)
else
  export LD := $(CXX)
endif

export OFILES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(sFILES:.s=.o) $(SFILES:.S=.o) $(PYOBJS) $(PNGOBJS)

export INCLUDE += $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  -I$(CURDIR)/$(BUILD)

# --- Dynamisch ladbares Python-C-Extension-Modul + Symbol-Map ---------------
# spam.so wird per `import spam` ueber den Wii-dlopen-Loader geladen.
# symbols.map ist das Wii-Aequivalent zu --export-dynamic: aus dem verlinkten
# .elf per nm erzeugt, liefert es dem Loader die Adressen der CPython-API.
PPCPREFIX  := $(DEVKITPPC)/bin/powerpc-eabi
PYMOD_SO   := spam.so
SYMBOL_MAP := symbols.map
PYMOD_SRC  := pymodules/spam.c
# WICHTIG: build-wii/pyconfig.h (echte generierte Config, gleiche ABI wie
# libpython) - NICHT die Wurzel-pyconfig.h (die erzwingt Py_BUILD_CORE und
# hat widerspruechliche Makros). Kein -I.. auf die Projektwurzel.
PYMOD_INC  := -I$(MAKEFILE_DIR)../build-wii -I$(MAKEFILE_DIR)../Include

.PHONY: $(BUILD) clean sync_sd run deploy_so
.DEFAULT_GOAL := $(BUILD)

# NOTE: -lgcc MUST be last (after $<). GCC emits out-of-line _savegpr_*/_restgpr_*
# helpers (crtsavres.o) that only get linked if -lgcc follows the objects.
# Otherwise they stay undefined -> resolved into the .dol (MEM1) -> out-of-range
# R_PPC_REL24 branch -> "Unknown instruction 00000000" crash. See README.
$(PYMOD_SO): $(PYMOD_SRC)
	$(PPCPREFIX)-gcc -Os -fPIC -fno-plt -shared -nostdlib $(PYMOD_INC) $< -o $@ -lgcc
	@echo "gebaut: $@"

$(SYMBOL_MAP): $(OUTPUT).elf
	python3 $(MAKEFILE_DIR)../Tools/wii/sign_symbols.py $(PPCPREFIX)-nm $(OUTPUT).elf $@
	@echo "erzeugt (signiert): $@ ($$(wc -l <$@) Zeilen)"

# Kopiert spam.so -> python/lib/ (importierbar) + symbols.map -> python/
# (neues Layout). WII_SD_SYNC ist der SD-Root (enthaelt python/).
deploy_so: $(PYMOD_SO) $(SYMBOL_MAP)
	@if [ -n "$(WII_SD_SYNC)" ] && [ -d "$(WII_SD_SYNC)" ] && [ -w "$(WII_SD_SYNC)" ]; then \
		mkdir -p "$(WII_SD_SYNC)/python/lib"; \
		cp -f $(PYMOD_SO) "$(WII_SD_SYNC)/python/lib/$(PYMOD_SO)"; \
		cp -f $(SYMBOL_MAP) "$(WII_SD_SYNC)/python/$(SYMBOL_MAP)"; \
		echo "SD sync: $(PYMOD_SO) -> python/lib/ , $(SYMBOL_MAP) -> python/"; \
	else \
		echo "Note: WII_SD_SYNC nicht gesetzt/schreibbar - $(PYMOD_SO)/$(SYMBOL_MAP) nicht kopiert"; \
	fi

sync_sd:
	@if [ -z "$(WII_SD_SYNC)" ] || [ ! -d "$(WII_SD_SYNC)" ]; then \
		echo "Note: skipping SD sync (set WII_SD_SYNC to an existing directory)"; \
		exit 0; \
	fi
	@if [ ! -w "$(WII_SD_SYNC)" ]; then \
		echo "Note: skipping SD sync ($(WII_SD_SYNC) is not writable)"; \
		exit 0; \
	fi
	@set -e; \
	for f in $(WII_SD_SYNC_PY_GLOB); do \
		base=$$(basename $$f); \
		if ! cp -f "$$f" "$(WII_SD_SYNC)/$$base"; then \
			echo "Note: skipping SD sync for $$base (copy failed)"; \
			exit 0; \
		fi; \
		src_sz=$$(wc -c <"$$f" | tr -d ' '); \
		dst_sz=$$(wc -c <"$(WII_SD_SYNC)/$$base" | tr -d ' '); \
		echo "SD sync: $$base ($$src_sz bytes) -> $$dst_sz bytes"; \
		if [ "$$dst_sz" = "0" ]; then \
			echo "ERROR: copied empty file to $(WII_SD_SYNC)/$$base"; \
			exit 1; \
		fi; \
	done

ifdef SD_APP_PATH

run: clean
	@$(MAKE) $(BUILD) -j$(nproc) 
	
	cp $(OUTPUT).dol $(SD_APP_PATH)/boot.dol
	cp $(SYMBOL_MAP) $(SD_APP_PATH)
	sync

else

run : clean
	@$(MAKE) $(BUILD) -j$(nproc) 

	@echo "no path!"

endif

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory sync_sd
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
	@# Nach dem Link: Modul bauen, Symbol-Map aus dem .elf erzeugen, beides deployen.
	@$(MAKE) --no-print-directory deploy_so

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).dol $(PYMOD_SO) $(SYMBOL_MAP)

else

$(OUTPUT).dol: $(OUTPUT).elf

$(OUTPUT).elf: $(OFILES)
	@test -f $(CPYTHON_BUILD)/libpython3.15.a || { \
		echo "Missing $(CPYTHON_BUILD)/libpython3.15.a (build CPython for powerpc-eabi first)."; \
		exit 1; \
	}
	$(LD) -Wl,--allow-multiple-definition $(LDFLAGS) $(CRTM) $(OFILES) $(LIBS) -o $@
	@true

pydata_%.o: %.py
	@$(bin2o)
	@mv $(<F).o $@

pngdata_%.o: %.png
	@$(bin2o)
	@mv $(<F).o $@

-include $(DEPSDIR)/*.d

endif
