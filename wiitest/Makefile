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

# Includes & Libs
LDFLAGS += -T$(DEVKITPPC)/powerpc-eabi/lib/rvl.ld -Wl,--gc-sections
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
LDFLAGS    += -L$(MAKEFILE_DIR)../libs
LDFLAGS    += -L$(MAKEFILE_DIR)..+
LDFLAGS    += -L$(MAKEFILE_DIR)../gdbm/install-wii/lib
LDFLAGS    += -L$(MAKEFILE_DIR)../xz/install-wii/lib
LDFLAGS    += -L$(MAKEFILE_DIR)../uuid/install-wii/lib

CPYTHON_BUILD := $(MAKEFILE_DIR)../libs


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
    $(DEVKITPPC)/powerpc-eabi/lib/libc.a,$(DEVKITPPC)/powerpc-eabi/lib/libm.a,$(WII_NEED_OGCLIB),$(WII_NEED_PYLIB) \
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
