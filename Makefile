#---------------------------------------------------------------------------------
# DQIX-3DS native CTR application (devkitARM + libctru).
#
#   make            -> dqix3ds.3dsx (+ .elf with debug symbols)
#   make clean
#
# Host-side checks do not need devkitARM:  make -f Makefile.host test
#---------------------------------------------------------------------------------
.SUFFIXES:

# The toolchain paths normally come from devkitPro's own shell. A plain
# Git Bash window has no DEVKITARM (and may still have an old DEVKITPRO), so
# fall back to the usual install location and fail with the same message if
# neither exists. On hosts without C:/devkitPro nothing changes.
ifeq ($(wildcard $(DEVKITPRO)/devkitARM/3ds_rules),)
ifneq ($(wildcard C:/devkitPro/devkitARM/3ds_rules),)
DEVKITPRO := C:/devkitPro
endif
endif
ifeq ($(wildcard $(DEVKITARM)/3ds_rules),)
ifneq ($(strip $(DEVKITPRO)),)
ifneq ($(wildcard $(DEVKITPRO)/devkitARM/3ds_rules),)
DEVKITARM := $(DEVKITPRO)/devkitARM
endif
endif
endif
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM (or DEVKITPRO). See TOOLCHAIN.lock and scripts/bootstrap_toolchain.sh")
endif

export DEVKITPRO
export DEVKITARM

include $(DEVKITARM)/3ds_rules

TARGET      := dqix3ds
BUILD       := build/ctr
SOURCES     := src/core src/ctr
DATA        :=
INCLUDES    := include

# Optional M2 target smoke build: link one generated ndsrecomp bank so a
# generated function runs on ARM11 and its digest reaches the report.
#   make SMOKE_BANK=/tmp/ctr016-exact.XXXX/gen
# Generated code and the reference headers stay outside the repository.
SMOKE_BANK    ?=
NDSRECOMP_DIR ?= references/ndsrecomp
SMOKE_CFLAGS  :=
EXTRA_SOURCES :=
EXTRA_INCLUDE :=
ifneq ($(strip $(SMOKE_BANK)),)
  ifeq ($(wildcard $(SMOKE_BANK)/arm9_block.c),)
    $(error SMOKE_BANK does not contain arm9_block.c: $(SMOKE_BANK))
  endif
  TARGET        := dqix3ds-smoke
  BUILD         := build/ctr-smoke
  SOURCES       += src/m2
  EXTRA_SOURCES  = $(SMOKE_BANK)
  EXTRA_INCLUDE  = -I$(SMOKE_BANK) -I$(ROOTDIR)/$(NDSRECOMP_DIR)/recompiler/armv4t \
                   -I$(ROOTDIR)/$(NDSRECOMP_DIR)/external/arm-recomp-core/common
  SMOKE_CFLAGS  := -DDQ_SMOKE_BANK=1 -Wno-error -Wno-unused-variable -Wno-unused-label -Wno-unused-but-set-variable -Wno-unused-parameter
endif

APP_TITLE       := DQIX-3DS
APP_DESCRIPTION := Dragon Quest IX native port (prototype)
APP_AUTHOR      := DQIX-3DS contributors

#---------------------------------------------------------------------------------
# ARM11 MPCore, ARMv6K, VFPv2, hard-float AAPCS. Matches libctru's own build
# flags; do not add NEON or Thumb-2 (not available on ARM11).
#---------------------------------------------------------------------------------
ARCH        := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -mtp=soft

# Build identity: a tracked build-id.txt wins over the git hash, so a test
# package can look newer than the installed one without a commit. It must stay
# a valid manifest build id (under 24 of [A-Za-z0-9._-]); the same file is read
# by scripts/build_cia.sh for update.json, so app and manifest never disagree.
# The sub-make runs inside $(BUILD) (build/ctr), so the file is named
# relative to the tree root it is invoked from, not to the recipe's cwd.
BUILD_ID_FILE := $(if $(filter 1,$(CTR_SUBMAKE)),../../, )build-id.txt
BUILD_ID    := $(shell sed -n '1s/[[:space:]]*$$//p' $(BUILD_ID_FILE) 2>/dev/null)
ifeq ($(strip $(BUILD_ID)),)
# Local (zip) builds have no .git; label them "local" instead of a fake hash.
ifeq ($(shell git rev-parse --git-dir 2>/dev/null),)
BUILD_ID    := local
else
GIT_DIRTY   := $(shell git diff --quiet 2>/dev/null && git diff --cached --quiet 2>/dev/null || echo -dirty)
BUILD_ID    := $(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)$(GIT_DIRTY)
endif
endif

#---------------------------------------------------------------------------------
# BUILD is "build/ctr", so the upstream template's "did the sub-make run?" test
# (BUILD vs notdir(CURDIR)) never becomes true. Use an explicit CTR_SUBMAKE
# flag and keep every path relative to the invocation instead:
#
#   top level  ROOTDIR="."  BUILDDIR="$(BUILD)"   (the project root)
#   sub-make   ROOTDIR=".." BUILDDIR="."          (it runs inside $(BUILD))
#
# Nothing is derived from $(CURDIR): devkitPro's Windows make reports a
# different spelling of the directory than the shell that runs the tools, and
# devkitARM's tools can only open the shell's form.
#---------------------------------------------------------------------------------
ifeq ($(CTR_SUBMAKE),1)
# $(BUILD) is two levels deep (build/ctr), so the root is two levels up.
ROOTDIR     := ../..
BUILDDIR    := .
else
ROOTDIR     := .
BUILDDIR    := $(BUILD)
endif

LIBS        := -lctru -lm
LIBDIRS     := $(CTRULIB)

OUTPUT      := $(ROOTDIR)/$(TARGET)
DEPSDIR     := $(BUILDDIR)
VPATH       := $(foreach dir,$(SOURCES),$(ROOTDIR)/$(dir)) $(EXTRA_SOURCES)
INCLUDE     := $(foreach dir,$(INCLUDES),-I$(ROOTDIR)/$(dir)) \
               $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(BUILDDIR) \
               $(EXTRA_INCLUDE)
LIBPATHS    := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

CFLAGS      := -g -O2 -Wall -Wextra -Werror -std=gnu11 \
               -mword-relocations -ffunction-sections -fdata-sections \
               $(ARCH)
CFLAGS      += $(INCLUDE) -D__3DS__ -DDQIX3DS_BUILD_ID=\"$(strip $(BUILD_ID))\"
CFLAGS      += $(SMOKE_CFLAGS)

ASFLAGS     := -g $(ARCH)
# devkitARM's 3dsx.specs aliases __sync_synchronize to its ARMv7-tagged
# libgcc member. Keep our ARMv6K CP15 barrier instead; the explicit undefined
# keeps it alive against --gc-sections when nothing calls the barrier directly.
LDFLAGS     = -specs=3dsx.specs -g $(ARCH) \
              -Wl,--undefined=__sync_synchronize_dmb \
              -Wl,-Map,$(notdir $*.map)

CFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(ROOTDIR)/$(dir)/*.c))) \
               $(foreach dir,$(EXTRA_SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(ROOTDIR)/$(dir)/*.cpp))) \
               $(foreach dir,$(EXTRA_SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(ROOTDIR)/$(dir)/*.s))) \
               $(foreach dir,$(EXTRA_SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES    := $(foreach dir,$(DATA),$(notdir $(wildcard $(ROOTDIR)/$(dir)/*.*)))

ifeq ($(strip $(CPPFILES)),)
LD          := $(CC)
else
LD          := $(CXX)
endif

OFILES_BIN     := $(addsuffix .o,$(BINFILES))
OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
HFILES         := $(addsuffix .h,$(subst .,_,$(BINFILES)))

_3DSXDEPS   := $(if $(NO_SMDH),,$(OUTPUT).smdh)
_3DSXFLAGS  += $(if $(NO_SMDH),,--smdh=$(OUTPUT).smdh)

# devkitPro's Windows install ships its own msys2 make; use that binary for
# the sub-make so it can see DEVKITPRO. Elsewhere, plain make works.
HOST_MAKE   := $(if $(wildcard $(DEVKITPRO)/msys2/usr/bin/make.exe),$(DEVKITPRO)/msys2/usr/bin/make.exe,make)

ifneq ($(CTR_SUBMAKE),1)

.PHONY: all clean

all: $(BUILD)
	# The sub-make puts compiler temporaries in $(BUILD)/tmp. Create it on
	# every run: its order-only prerequisite cannot order the individual
	# compiles of a parallel build, and a directory target alone is skipped
	# once an earlier failed run has left $(BUILD) behind.
	@mkdir -p $(BUILD)/tmp
	@cd $(BUILD) && $(HOST_MAKE) --no-print-directory -f "$$(pwd)/../../Makefile" \
		CTR_SUBMAKE=1 DEVKITARM="$(DEVKITARM)" DEVKITPRO="$(DEVKITPRO)" \
		SMOKE_BANK="$(SMOKE_BANK)"

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh

else

# Some hosts hand the tools a read-only TMP (Windows: C:/WINDOWS), and
# devkitARM's native Windows tools cannot create a temporary under an MSYS
# path such as /home/owner/... . One mechanism: the directory is set in front
# of the compiler and linker themselves, because a variable merely exported by
# the makefile did not reach the tools in this nested make.
TMPDIR      := tmp
TOOLENV     := TMPDIR="$(TMPDIR)" TEMP="$(TMPDIR)" TMP="$(TMPDIR)"
CC          := $(TOOLENV) $(CC)
LD          := $(TOOLENV) $(LD)

$(OUTPUT).3dsx : $(OUTPUT).elf $(_3DSXDEPS)
$(OFILES_SOURCES) : $(HFILES)
$(OUTPUT).elf : $(OFILES) | $(TMPDIR)

# Declared after the output rules so `make` in the sub-make still builds the
# application rather than this directory.
$(TMPDIR):
	@mkdir -p $@

-include $(DEPSDIR)/*.d

endif
