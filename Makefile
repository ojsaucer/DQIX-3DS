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
#
# `BANK=` is the same build fed by scripts/emit_target_bank.sh, which writes a
# bank to the ignored build/bank/<profile>/; `make bank` uses the default
# profile when it exists. A host without the owner's image keeps the ordinary
# `make` untouched: the bank source is only ever added when it is present.
SMOKE_BANK    ?=
BANK          ?=
BANK_DIR      ?= build/bank/wide
NDSRECOMP_DIR ?= references/ndsrecomp
SMOKE_CFLAGS  :=
EXTRA_SOURCES :=
EXTRA_INCLUDE :=
# Which variable selected the bank decides the artifact name; it is carried
# into the sub-make so both levels agree on $(TARGET).
BANK_TARGET   := $(if $(strip $(BANK)),dqix3ds-bank,)
ifneq ($(strip $(SMOKE_BANK)),)
else
  SMOKE_BANK  := $(BANK)
endif
ifneq ($(strip $(SMOKE_BANK)),)
  # The sub-make runs inside $(BUILD), so a relative bank path would be looked
  # up there. Resolve it once, in whichever make was started from the root.
  SMOKE_BANK    := $(abspath $(SMOKE_BANK))
  # The body may be one file or the emitter's shards (arm9_block_00.c ...).
  ifeq ($(wildcard $(SMOKE_BANK)/arm9_block*.c),)
    $(error $(if $(BANK_TARGET),BANK,SMOKE_BANK) does not contain an arm9_block body: $(SMOKE_BANK) (emit it with scripts/emit_target_bank.sh))
  endif
  TARGET        := $(if $(BANK_TARGET),$(BANK_TARGET),dqix3ds-smoke)
  BUILD         := $(if $(BANK_TARGET),build/ctr-bank,build/ctr-smoke)
  SOURCES       += src/m2
  EXTRA_SOURCES  = $(SMOKE_BANK)
  EXTRA_INCLUDE  = -I$(SMOKE_BANK) -I$(ROOTDIR)/$(NDSRECOMP_DIR)/recompiler/armv4t \
                   -I$(ROOTDIR)/$(NDSRECOMP_DIR)/external/arm-recomp-core/common
  SMOKE_CFLAGS  := -DDQ_SMOKE_BANK=1 -Wno-error -Wno-unused-variable -Wno-unused-label -Wno-unused-but-set-variable -Wno-unused-parameter
endif

APP_TITLE       := DQIX-3DS
APP_DESCRIPTION := Dragon Quest IX native port (prototype)
APP_AUTHOR      := DQIX-3DS contributors
# The icon devkitARM embeds in the SMDH (and so in the .3dsx and .cia).
# ROOTDIR is relative to the invocation ("." at top level, "../.." in the
# sub-make), and this is recursive on purpose: ROOTDIR is defined further down.
APP_ICON        = $(ROOTDIR)/packaging/icon/icon.png

#---------------------------------------------------------------------------------
# ARM11 MPCore, ARMv6K, VFPv2, hard-float AAPCS. Matches libctru's own build
# flags; do not add NEON or Thumb-2 (not available on ARM11).
#---------------------------------------------------------------------------------
ARCH        := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -mtp=soft

# Build identity: the git short hash of the tree the binary was linked from,
# plus "-dirty" when tracked files differ from that commit (CTR-176). The hash
# has to win, because a build stamp is only useful if it names the source: a
# stale local label claiming a build is how every report came to say
# "m2-2026-12-05.1" for weeks (CTR-172). build-id.txt is therefore consulted
# only when there is no git repository at all, i.e. an unpacked zip build, which
# then labels itself "local" rather than inventing a hash. The value must stay
# a valid manifest build id (under 24 of [A-Za-z0-9._-]) and
# scripts/build_cia.sh derives the same string for update.json, so app and
# manifest never disagree. The sub-make runs inside $(BUILD) (build/ctr), so the
# fallback file is named relative to the tree root, not to the recipe's cwd.
ifeq ($(shell git rev-parse --git-dir 2>/dev/null),)
BUILD_ID_FILE := $(if $(filter 1,$(CTR_SUBMAKE)),../../, )build-id.txt
BUILD_ID    := $(shell sed -n '1s/[[:space:]]*$$//p' $(BUILD_ID_FILE) 2>/dev/null)
ifeq ($(strip $(BUILD_ID)),)
BUILD_ID    := local
endif
else
# The stamp names the *source* tree, so the build outputs are excluded from the
# dirty test: dqix3ds.elf, the .3dsx/.cia and dist/ are rewritten by the very
# build that asks the question, and counting them would make every stamp
# "-dirty" including a byte-for-byte rebuild of a clean commit.
# "top" anchors the pathspecs at the repository root: this makefile is also
# re-entered from $(BUILD) (build/ctr), where a relative exclude would silently
# match nothing and mark every stamp dirty.
BUILD_OUTPUTS := ':(exclude,top)dqix3ds.elf' ':(exclude,top)dqix3ds.3dsx' \
                 ':(exclude,top)dqix3ds.smdh' ':(exclude,top)dist/'
GIT_DIRTY   := $(shell git status --porcelain --untracked-files=no \
                -- $(BUILD_OUTPUTS) 2>/dev/null | head -n 1 | sed 's/.*/-dirty/')
BUILD_ID    := $(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)$(GIT_DIRTY)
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

LIBS        := -lcitro2d -lcitro3d -lctru -lm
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
# The build id is compiled in, so a change of stamp has to recompile: without
# this dependency an incremental build keeps the previous stamp in its objects.
# That happened in CTR-176 — after a clean relink the elf still carried the
# parent commit's "-dirty" id. The stamp file is rewritten only when its value
# changes, so an ordinary rebuild still just relinks.
BUILD_ID_STAMP := $(BUILDDIR)/build-id.stamp

# PICA200 vertex shader for the NSBMD model path (priority 8). picasso emits a
# DVLB binary and a header; the header is compiled in, so the shader is a build
# input rather than a checked-in blob, and the build directory is on the include
# path for it.
PICASSO     := $(DEVKITPRO)/tools/bin/picasso
SHADER_SRC  := $(ROOTDIR)/src/ctr/shaders/model.v.pica
SHADER_H    := $(BUILDDIR)/model_shbin.h
INCLUDE     += -I$(BUILDDIR)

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

# The real work happens in the sub-make, so parallelism has to reach it. Before
# this, `make -j8` started one sub-make job and the whole bank compiled on one
# core; with the body split into shards that also meant the shards were built
# one after another (CTR-265).
JOBS        ?= $(shell nproc 2>/dev/null || echo 4)

ifneq ($(CTR_SUBMAKE),1)

.PHONY: all clean bank FORCE

all: $(BUILD)
	# The sub-make puts compiler temporaries in $(BUILD)/tmp. Create it on
	# every run: its order-only prerequisite cannot order the individual
	# compiles of a parallel build, and a directory target alone is skipped
	# once an earlier failed run has left $(BUILD) behind.
	@mkdir -p $(BUILD)/tmp
	@cd $(BUILD) && $(HOST_MAKE) -j$(JOBS) --no-print-directory -f "$$(pwd)/../../Makefile" \
		CTR_SUBMAKE=1 DEVKITARM="$(DEVKITARM)" DEVKITPRO="$(DEVKITPRO)" \
		SMOKE_BANK="$(SMOKE_BANK)" BANK="$(BANK)" BANK_TARGET="$(BANK_TARGET)"

$(BUILD):
	@mkdir -p $@

# Build the bank emitted by scripts/emit_target_bank.sh. Nothing is emitted
# here: the bank needs the owner's image, so its absence is a message, not a
# build attempt.
bank:
	@if [ ! -f "$(BANK_DIR)/arm9_block.c" ]; then \
		echo "no generated bank in $(BANK_DIR)"; \
		echo "emit one from the owner's ARM9 image first:"; \
		echo "  scripts/emit_target_bank.sh --arm9 <path>/arm9.bin"; \
		exit 1; \
	fi
	@$(MAKE) --no-print-directory BANK="$(BANK_DIR)" all

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh \
		dqix3ds-bank.3dsx dqix3ds-bank.elf dqix3ds-bank.smdh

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
# The build id is a compile input, but only for the few files that print it.
# Making every object depend on the stamp meant each commit recompiled the whole
# generated bank (~30 min single-shard) for a string change; the users below
# take the stamp, the rest do not (CTR-266).
BUILD_ID_USERS := report.o main.o model_view.o spr_view.o update.o
$(OFILES_SOURCES) : $(HFILES) $(SHADER_H)
$(BUILD_ID_USERS) : $(BUILD_ID_STAMP)
$(OUTPUT).elf : $(OFILES) | $(TMPDIR)

# Declared after the output rules so `make` in the sub-make still builds the
# application rather than this directory.
$(TMPDIR):
	@mkdir -p $@

# picasso's -h header only carries the uniform offsets, so the DVLB bytes are
# wrapped into a byte-array header by the tracked tool below.
PYTHON      ?= py -3
$(SHADER_H): $(SHADER_SRC) $(ROOTDIR)/tools/emit_shbin_header.py
	@mkdir -p $(BUILDDIR)
	$(PICASSO) -o $(BUILDDIR)/model.shbin $<
	$(PYTHON) $(ROOTDIR)/tools/emit_shbin_header.py $(BUILDDIR)/model.shbin $@

# Rewritten only when the id changes, so it can be a prerequisite of every
# object without forcing a full rebuild on each invocation.
FORCE:
$(BUILD_ID_STAMP): FORCE | $(TMPDIR)
	@printf '%s\n' '$(strip $(BUILD_ID))' | cmp -s - $@ || \
	 printf '%s\n' '$(strip $(BUILD_ID))' > $@

-include $(DEPSDIR)/*.d

endif

#---------------------------------------------------------------------------------
# CTR-373: devkitPro's make strips TMP and TEMP from the recipe environment on
# this host (the compiler child saw both empty), so gcc fell back to
# C:\WINDOWS and could not create its temporary files ("Cannot create temporary
# file in C:\WINDOWS: Permission denied"). Every compile and link below runs
# with the project's own temp folder instead. $(abspath) yields a native path,
# which the Windows toolchain accepts; the folder is created at parse time.
#---------------------------------------------------------------------------------
BUILD_TMP := $(abspath $(ROOTDIR)/build/tmp)
$(shell mkdir -p "$(BUILD_TMP)")
CC := TMP=$(BUILD_TMP) TEMP=$(BUILD_TMP) $(CC)
