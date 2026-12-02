#---------------------------------------------------------------------------------
# DQIX-3DS native CTR application (devkitARM + libctru).
#
#   make            -> dqix3ds.3dsx (+ .elf with debug symbols)
#   make clean
#
# Host-side checks do not need devkitARM:  make -f Makefile.host test
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM. See TOOLCHAIN.lock and scripts/bootstrap_toolchain.sh")
endif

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
ifneq ($(CTR_SUBMAKE),1)

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(abspath $(dir))) \
                   $(foreach dir,$(DATA),$(abspath $(dir)))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
BINFILES    := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

ifeq ($(strip $(CPPFILES)),)
export LD   := $(CC)
else
export LD   := $(CXX)
endif

export OFILES_BIN   := $(addsuffix .o,$(BINFILES))
export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES       := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES       := $(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE      := $(foreach dir,$(INCLUDES),-I$(abspath $(dir))) \
                       $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                       -I$(CURDIR)/$(BUILD)

export LIBPATHS     := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS    := $(if $(NO_SMDH),,$(OUTPUT).smdh)
export _3DSXFLAGS   += $(if $(NO_SMDH),,--smdh=$(CURDIR)/$(TARGET).smdh)

.PHONY: all clean

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile CTR_SUBMAKE=1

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
