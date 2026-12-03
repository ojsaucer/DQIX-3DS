#---------------------------------------------------------------------------------
# DQIX-3DS native CTR application (devkitARM + libctru).
#
#   make            -> dqix3ds.3dsx (+ .elf with debug symbols)
#   make clean
#
# Host-side checks do not need devkitARM:  make -f Makefile.host test
#---------------------------------------------------------------------------------
.SUFFIXES:

# Only the top-level invocation checks the toolchain; the sub-make receives both
# paths explicitly on its command line (devkitPro's native make does not forward
# environment variables through every shell on Windows).
ifeq ($(CTR_SUBMAKE),)
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM. See TOOLCHAIN.lock and scripts/bootstrap_toolchain.sh")
endif
endif

export DEVKITPRO
export DEVKITARM

TOPDIR ?= $(CURDIR)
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
ifneq ($(strip $(SMOKE_BANK)),)
  ifeq ($(wildcard $(SMOKE_BANK)/arm9_block.c),)
    $(error SMOKE_BANK does not contain arm9_block.c: $(SMOKE_BANK))
  endif
  TARGET       := dqix3ds-smoke
  BUILD        := build/ctr-smoke
  SOURCES      += src/m2 $(SMOKE_BANK)
  INCLUDES     += $(SMOKE_BANK) $(NDSRECOMP_DIR)/recompiler/armv4t \
                  $(NDSRECOMP_DIR)/external/arm-recomp-core/common
  SMOKE_CFLAGS := -DDQ_SMOKE_BANK=1 -Wno-error -Wno-unused-variable -Wno-unused-label -Wno-unused-but-set-variable -Wno-unused-parameter
endif

APP_TITLE       := DQIX-3DS
APP_DESCRIPTION := Dragon Quest IX native port (prototype)
APP_AUTHOR      := DQIX-3DS contributors

#---------------------------------------------------------------------------------
# ARM11 MPCore, ARMv6K, VFPv2, hard-float AAPCS. Matches libctru's own build
# flags; do not add NEON or Thumb-2 (not available on ARM11).
#---------------------------------------------------------------------------------
ARCH        := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mfpu=vfp -mtp=soft

# Local (zip) builds have no .git; label them "local" instead of a fake hash.
ifeq ($(shell git rev-parse --git-dir 2>/dev/null),)
GIT_HASH    := local
else
GIT_DIRTY   := $(shell git diff --quiet 2>/dev/null && git diff --cached --quiet 2>/dev/null || echo -dirty)
GIT_HASH    := $(shell git rev-parse --short HEAD 2>/dev/null || echo unknown)$(GIT_DIRTY)
endif

CFLAGS      := -g -O2 -Wall -Wextra -Werror -std=gnu11 \
               -mword-relocations -ffunction-sections -fdata-sections \
               $(ARCH)
CFLAGS      += $(INCLUDE) -D__3DS__ -DDQIX3DS_BUILD_ID=\"$(GIT_HASH)\"
CFLAGS      += $(SMOKE_CFLAGS)

ASFLAGS     := -g $(ARCH)
# devkitARM's 3dsx.specs aliases __sync_synchronize to its ARMv7-tagged
# libgcc member. Keep our ARMv6K CP15 barrier instead; the explicit undefined
# keeps it alive against --gc-sections when nothing calls the barrier directly.
LDFLAGS     = -specs=3dsx.specs -g $(ARCH) \
              -Wl,--undefined=__sync_synchronize_dmb \
              -Wl,-Map,$(notdir $*.map)

LIBS        := -lctru -lm
LIBDIRS     := $(CTRULIB)

#---------------------------------------------------------------------------------
# BUILD is "build/ctr", so the upstream template's "did the sub-make run?"
# test (BUILD vs notdir(CURDIR)) never becomes true. Use an explicit flag.
# BUILD is "build/ctr", so the upstream template's "did the sub-make run?"
# test (BUILD vs notdir(CURDIR)) never becomes true. Use an explicit flag,
# and re-derive every path from TOPDIR in both invocations: devkitPro's
# Windows make does not carry exported variables through every shell here.
TOPDIR      ?= $(patsubst %/$(BUILD),%,$(CURDIR))

OUTPUT      := $(TOPDIR)/$(TARGET)
VPATH       := $(foreach dir,$(SOURCES),$(abspath $(TOPDIR)/$(dir)))                $(foreach dir,$(DATA),$(abspath $(TOPDIR)/$(dir)))
DEPSDIR     := $(CURDIR)

CFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.c)))
CPPFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.cpp)))
SFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.s)))
BINFILES    := $(foreach dir,$(DATA),$(notdir $(wildcard $(TOPDIR)/$(dir)/*.*)))

ifeq ($(strip $(CPPFILES)),)
LD          := $(CC)
else
LD          := $(CXX)
endif

OFILES_BIN     := $(addsuffix .o,$(BINFILES))
OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
HFILES         := $(addsuffix .h,$(subst .,_,$(BINFILES)))

INCLUDE     := $(foreach dir,$(INCLUDES),-I$(abspath $(TOPDIR)/$(dir)))                $(foreach dir,$(LIBDIRS),-I$(dir)/include)                -I$(CURDIR)

LIBPATHS    := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
_3DSXDEPS   := $(if $(NO_SMDH),,$(OUTPUT).smdh)
_3DSXFLAGS  += $(if $(NO_SMDH),,--smdh=$(OUTPUT).smdh)

# devkitPro's Windows install ships its own msys2 make; use that binary for
# the sub-make so it can see DEVKITPRO. Elsewhere, plain make works.
HOST_MAKE   := $(if $(wildcard $(DEVKITPRO)/msys2/usr/bin/make.exe),$(DEVKITPRO)/msys2/usr/bin/make.exe,make)

# Some hosts hand the tools a read-only TMP (Windows: C:\WINDOWS); point the
# compiler's temporaries at the build tree instead.
TMPDIR      := $(TOPDIR)/build/tmp
TEMP        := $(TMPDIR)
TMP         := $(TMPDIR)
export TMPDIR TEMP TMP

ifneq ($(CTR_SUBMAKE),1)

.PHONY: all clean

all: $(BUILD)
	@TMP="$(TOPDIR)/build/tmp" TEMP="$(TOPDIR)/build/tmp" TMPDIR="$(TOPDIR)/build/tmp" 		$(HOST_MAKE) --no-print-directory -C $(BUILD) -f "$(TOPDIR)/Makefile" 		CTR_SUBMAKE=1 DEVKITARM="$(DEVKITARM)" DEVKITPRO="$(DEVKITPRO)"

$(BUILD)/tmp:
	@mkdir -p $@

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh

else

$(OUTPUT).3dsx : $(OUTPUT).elf $(_3DSXDEPS)
$(OFILES_SOURCES) : $(HFILES)
$(OUTPUT).elf : $(OFILES)

-include $(DEPSDIR)/*.d

endif
