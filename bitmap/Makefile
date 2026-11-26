# Name der Bibliothek (libbitmap.a)
LIBNAME := bitmap

# Verzeichnisse
SRCDIR := source
INCDIR := include
# OGC_SUF=2 (vom Haupt-Makefile) -> getrennte Ausgabe fuer libogc2: lib2/ build2/
OGC_SUF ?=
LIBDIR := lib$(OGC_SUF)
OBJDIR := build$(OGC_SUF)

# Tools
CC := $(DEVKITPPC)/bin/powerpc-eabi-gcc
AR := $(DEVKITPPC)/bin/powerpc-eabi-ar

# Compiler-Flags
LIBOGC_INC ?= $(DEVKITPRO)/libogc/include
INCLUDE += -I$(LIBOGC_INC)

CFLAGS += -g -Os -Wall -c -I$(INCDIR) -D__wii__ -DGEKKO
CFLAGS += $(INCLUDE)
CPPFLAGS += $(INCLUDE)

# Finde alle .c-Dateien im source/-Verzeichnis
SRC := $(wildcard $(SRCDIR)/*.c)

# Ersetze .c mit .o und speichere sie in build/
OBJ := $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(SRC))

# Ziel: lib/libmylib.a
$(LIBDIR)/lib$(LIBNAME).a: $(OBJ)
	@mkdir -p $(LIBDIR)
	$(AR) rcs $@ $^

# Kompiliere jede .c zu .o
$(OBJDIR)/%.o: $(SRCDIR)/%.c
	@mkdir -p $(OBJDIR)
	$(CC) $(CFLAGS) $< -o $@

# Standardziel
all: $(LIBDIR)/lib$(LIBNAME).a
	@echo "Fertig: $(LIBDIR)/lib$(LIBNAME).a"

# Aufräumen
clean:
	rm -rf $(OBJDIR) $(LIBDIR)

