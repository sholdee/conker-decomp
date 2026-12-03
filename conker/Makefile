BASENAME := conker

VERSION   := us

### Split configuration

OFFSETS_LENGTH      := 2048
TEXT_SECTION_LENGTH := 1335000
DATA_SECTION_LENGTH := 92000

### Version differences

# One shared source tree (src/) for every version. -DVERSION=VERSION_<V> selects the version's code
# under #if (include/version.h orders the versions by build date). US builds in build/ from
# conker.us.yaml. Every other version builds in build/<v>/ from build/<v>/split.yaml, which
# tools/unmatched.py writes from conker.<v>.yaml and unmatched.<v>.txt: the objects on that list are
# that ROM's asm (asm/<v>/), all the others are the shared C and hasm.
VERSION_ID := $(shell echo $(VERSION) | tr a-z A-Z)
SRC_DIR    := src

ifeq ($(VERSION),us)
BUILD_DIR  = build
LD_SCRIPT  = $(BASENAME).ld
SPLIT_YAML = $(BASENAME).$(VERSION).yaml
AUTO       = auto
OUTER_ASSETS = ../assets
else
BUILD_DIR  = build/$(VERSION)
LD_SCRIPT  = $(BASENAME).$(VERSION).ld
SPLIT_YAML = $(BUILD_DIR)/split.yaml
AUTO       = auto.$(VERSION)
OUTER_ASSETS = ../assets/$(VERSION)
endif
ifeq ($(VERSION),debug)
OFFSETS_LENGTH      := 2112
TEXT_SECTION_LENGTH := 1380000
COMPRESS_DIR_ARGS   := --num-offsets 528 --total-size 1380000
endif

### Directories

ASM_DIRS  = asm \
            asm/libultra asm/libultra/audio asm/libultra/gu asm/libultra/io asm/libultra/libc asm/libultra/os \
			asm/data asm/data/init asm/data/init/data asm/data/game asm/data/libultra

BIN_DIRS  = assets

SPLIT_DIR := $(BUILD_DIR)/split

# Every directory under src/: source files may live in nested directories (src/game/<Area>/<Name>/).
SRC_DIRS := $(shell find $(SRC_DIR) -type d)

ifeq ($(VERSION),us)
# hand-written asm (hasm) sources, but not another version's own (src/<path>_<v>.s: conker.<v>.yaml links it)
S_FILES   = $(foreach dir,$(ASM_DIRS),$(wildcard $(dir)/*.s)) \
            $(filter-out $(foreach v,eu debug ects,%_$(v).s),$(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.s)))
C_FILES   = $(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.c))
H_FILES   = $(foreach dir,$(SRC_DIRS),$(wildcard $(dir)/*.h))
BIN_FILES = $(foreach dir,$(BIN_DIRS),$(wildcard $(dir)/*.bin))

O_FILES := $(foreach file,$(S_FILES),$(BUILD_DIR)/$(file:.s=.s.o)) \
           $(foreach file,$(C_FILES),$(BUILD_DIR)/$(file:.c=.c.o)) \
           $(foreach file,$(BIN_FILES),$(BUILD_DIR)/$(file:.bin=.bin.o))
else
# The objects that the linker script names: the shared C and hasm that this version uses, and its asm.
O_FILES := $(sort $(shell grep -o '$(BUILD_DIR)/[^ ()]*\.o' $(LD_SCRIPT) 2>/dev/null))
endif

TARGET = $(BUILD_DIR)/$(BASENAME).$(VERSION)

# IDO 5.3 (static recomp); the toolchain image installs it here
IDO    ?= /opt/ido/5.3
CC     := $(IDO)/cc

CROSS   = mips-linux-gnu-
AS      = $(CROSS)as
CPP     = cpp
LD      = $(CROSS)ld
OBJDUMP = $(CROSS)objdump
OBJCOPY = $(CROSS)objcopy
PYTHON  = python3

RZIP    := $(PYTHON) ../tools/rarezip.py
RZIPDIR := $(PYTHON) ../tools/compress_dir.py
SPLIT := split -b 4096 -d --additional-suffix=.bin --suffix-length=4

OPT_FLAGS := -O2 -g3
MIPSBIT := -mips2 -o32

ASM_PROCESSOR_DIR := ../tools/asm-processor
RODATA_EXTERN = $(PYTHON) ../tools/rodata_extern.py $(BASENAME).$(VERSION).bin $(SPLIT_YAML)

# Target version differences

ifeq ($(VERSION),ects)
TARGET_GAME_BIN = $(TARGET).game.bin
TARGET_ROOT_GAME_BIN = $(OUTER_ASSETS)/game.$(VERSION).bin
else
TARGET_GAME_BIN = $(TARGET).game.rzip.bin
TARGET_ROOT_GAME_BIN = $(OUTER_ASSETS)/game.$(VERSION).rzip.bin
endif

# Files requiring pre/post-processing
GREP := grep -rl
GLOBAL_ASM_C_FILES := $(shell $(GREP) GLOBAL_ASM $(SRC_DIR) </dev/null)
GLOBAL_ASM_O_FILES := $(foreach file,$(GLOBAL_ASM_C_FILES),$(BUILD_DIR)/$(file:.c=.c.o))
ifneq ($(VERSION),us)
GLOBAL_ASM_O_FILES := $(filter $(O_FILES),$(GLOBAL_ASM_O_FILES))   # only the shared C that this version links
# The C copies of the objects with listed functions (unmatched.<v>.txt OBJECT:FUNCTION lines): `unmatched.py gen`
# writes them after splat, build/<v>/gen/src/<obj>.c with those functions swapped for the ROM's asm, and
# build/<v>/gen.mk, which names their objects (build/<v>/src/<obj>.c.o, so the per-file flags below apply).
GEN_O_FILES :=
-include $(BUILD_DIR)/gen.mk
.DEFAULT_GOAL := default
GLOBAL_ASM_O_FILES := $(filter-out $(GEN_O_FILES),$(GLOBAL_ASM_O_FILES))
endif

INCLUDE_CFLAGS := -I . -I include -I include/2.0L -I include/2.0L/PR -I include/libc -I src/libultra/os -I src/libultra/audio -I src/libultra/io -I src

ASFLAGS = -EB -mtune=vr4300 -march=vr4300 -mabi=32 -no-pad-sections -I include

CFLAGS := -G 0 -Xfullwarn -Xcpluscomm -signed -nostdinc -non_shared -Wab,-r4300_mul
CFLAGS += -D_LANGUAGE_C -D_FINALROM -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -DVERSION=VERSION_$(VERSION_ID)
# ignore compiler warnings about anonymous structs
CFLAGS += -woff 649,838
CFLAGS += $(INCLUDE_CFLAGS)

# game_us_rzip_SIZE: the ROM size of the compressed game segment (undefined_syms derives the ROM positions after it)
LDFLAGS = --defsym game_us_rzip_SIZE=$(TEXT_SECTION_LENGTH)+$(DATA_SECTION_LENGTH) -T $(BUILD_DIR)/$(LD_SCRIPT) -Map $(TARGET).map -T undefined_syms.$(VERSION).txt -T assetsyms.$(VERSION).txt -T undefined_funcs.$(VERSION).txt -T undefined_syms_$(AUTO).txt -T undefined_funcs_$(AUTO).txt --no-check-sections

### Overrides

$(BUILD_DIR)/$(SRC_DIR)/libultra/audio/%.o: OPT_FLAGS := -g

# Rare's audio code outside libultra/audio is -g like the library
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SeqCtrl/seqctrl.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SeqChannel/seqchannel.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SeqFxMix/seqfxmix.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SeqFxParam/seqfxparam.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SeqPause/seqpause.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SynLowPassCount/synlowpasscount.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SynLowPassGain/synlowpassgain.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/SynLowPassCutoff/synlowpasscutoff.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/AdpcmLoad/adpcmload.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/VoiceLowPass/voicelowpass.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/init/Audio/OutputMode/outputmode.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/game/Audio/Mp3Player/mp3player.c.o: OPT_FLAGS := -g
# Debug only: the debug ROM's code after libultra/audio/n_resample (audio_stepVoiceMarkers) is -g output like it
$(BUILD_DIR)/$(SRC_DIR)/game/Audio/VoiceMarkers/voicemarkers.c.o: OPT_FLAGS := -g


$(BUILD_DIR)/$(SRC_DIR)/libultra/io/ai.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/aigetstat.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/aisetfreq.c.o: OPT_FLAGS := -O1

$(BUILD_DIR)/$(SRC_DIR)/libultra/os/getthreadpri.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/os/initialize.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/crc.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/crc2.c.o: OPT_FLAGS := -O1
# The game was built with a raised optimizer size limit: functions over IDO's default -Olimit
# (uopt ~1000 blocks, as1 500) come out unoptimized otherwise (func_1504CB98, func_150265CC,
# func_1502460C, func_15065A5C). The whole bin is unchanged with it (2026-11-16).
$(BUILD_DIR)/$(SRC_DIR)/game_%.c.o: OLIMIT := -Olimit 3000
# Files in Rare's layout (src/game/<Area>/<Name>/<name>.c) are not named game_*: they need the same limit.
$(BUILD_DIR)/$(SRC_DIR)/game/%.c.o: OLIMIT := -Olimit 3000

$(BUILD_DIR)/$(SRC_DIR)/init/Heap/ExpansionPak/expansionpak.c.o: OPT_FLAGS := -O2

# Per-file flags (proven by the sha1 gate). libultra shipped without debug info, and the game
# links its own private libultra copy at 0x151Dxxxx-0x151Fxxxx built at plain -O1/-O2.
# Rare's compressed-audio bitstream decoder: both of its TUs are unoptimised -g output.
$(BUILD_DIR)/$(SRC_DIR)/game/Audio/Mp3Decoder/mp3decoder.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/game/Audio/Mp3Frame/mp3frame.c.o: OPT_FLAGS := -g
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/pfsisplug2.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/pfschecker2.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/gu/guNormalize.c.o: OPT_FLAGS := -O2
$(BUILD_DIR)/$(SRC_DIR)/game/Os/PiReadIo/pireadio.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/game/Os/ContInit/continit.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/game/Os/ViSetSpecial/visetspecial.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/game/Libc/Sprintf/sprintf.c.o: OPT_FLAGS := -O2
$(BUILD_DIR)/$(SRC_DIR)/game/Os/MtxCatF/mtxcatf.c.o: OPT_FLAGS := -O3

# $(BUILD_DIR)/$(SRC_DIR)/init_B1B0.o: OPT_FLAGS := -O2

# $(BUILD_DIR)/$(SRC_DIR)/game_14FF90.o: OPT_FLAGS := -O3

# libultra 2.0G from the ultralib decompilation (lib/ultralib/include is its header tree), built
# with ultralib's own flags for that version: os/ and io/ at -O1, libc/ and gu/ at -O3.
ULTRA_CFLAGS := -G 0 -nostdinc -non_shared -Xcpluscomm -fullwarn -woff 516,649,838,712 -Wab,-r4300_mul \
                -D_MIPS_SZLONG=32 -D_FINALROM -DNDEBUG -DBUILD_VERSION=VERSION_G -DBUILD_VERSION_STRING=\"2.0G\" \
                -DVERSION=VERSION_$(VERSION_ID) \
                -I lib/ultralib/include -I lib/ultralib/include/compiler/ido -I lib/ultralib/include/PR \
                -I lib/ultralib/src/gu -I lib/ultralib/src/libc
ULTRALIB_SRCS :=
include ultralib.mk
$(foreach s,$(ULTRALIB_SRCS),$(eval $(BUILD_DIR)/$(SRC_DIR)/libultra/$(s).c.o: CFLAGS := $(ULTRA_CFLAGS)))
$(foreach s,$(filter os/% io/%,$(ULTRALIB_SRCS)),$(eval $(BUILD_DIR)/$(SRC_DIR)/libultra/$(s).c.o: OPT_FLAGS := -O1))
$(foreach s,$(filter libc/% gu/%,$(ULTRALIB_SRCS)),$(eval $(BUILD_DIR)/$(SRC_DIR)/libultra/$(s).c.o: OPT_FLAGS := -O3))
# The game links its own copy of some libultra files (stems ending in 2) whose calls - even to
# functions of the same file - bind to the init copy: their own definitions are weak, and the
# game names of their entry points are address aliases in undefined_syms.
$(foreach s,$(filter %2,$(ULTRALIB_SRCS)),$(eval $(BUILD_DIR)/$(SRC_DIR)/libultra/$(s).c.o: RODATA_EXTERN_FLAGS := --weak-text))
# Game copies that game code calls by its own names (and that call each other): definitions
# renamed onto the game names, sources untouched.
$(BUILD_DIR)/$(SRC_DIR)/libultra/gu/mtxutil.c.o: CFLAGS += -DguMtxF2L=guMtxF2L2 -DguMtxIdentF=func_151EFE00 -DguMtxIdent=func_151EFE88
$(BUILD_DIR)/$(SRC_DIR)/libultra/gu/ortho.c.o: CFLAGS += -DguMtxF2L=guMtxF2L2 -DguMtxIdentF=func_151EFE00 -DguOrthoF=func_151EF800 -DguOrtho=func_151EF954
# io/vimgr.c was rebuilt with the game's own flags
$(BUILD_DIR)/$(SRC_DIR)/libultra/io/vimgr.c.o: OPT_FLAGS := -O2 -g3
# libc/ll.c is the SDK's 64-bit helper file: -O1 -mips3 -32
$(BUILD_DIR)/$(SRC_DIR)/libultra/libc/ll.c.o: OPT_FLAGS := -O1
$(BUILD_DIR)/$(SRC_DIR)/libultra/libc/ll.c.o: MIPSBIT := -mips3 -32

### Non-matching
ifeq ($(NON_MATCHING),1)
VERIFY :=
else
VERIFY := verify
endif

### Targets

default: all

all: dirs $(TARGET).bin $(VERIFY)

dirs:
	$(foreach dir,$(SRC_DIRS) $(ASM_DIRS) $(BIN_DIRS) ,$(shell mkdir -p build/$(dir)))
	$(foreach dir,$(sort $(dir $(O_FILES))),$(shell mkdir -p $(dir)))

clean:
	rm -rf build

really-clean: clean
	rm -rf asm
	rm -rf bin
	rm -rf assets
	rm -rf $(BASENAME).*.ok
	rm -f *auto.txt *auto.*.txt $(BASENAME).*.ld
	rm -rf conker.us.bin conker.eu.bin conker.ects.bin conker.debug.bin

extract: $(BUILD_DIR)/splat

# sanity check base bin
check: $(BASENAME).$(VERSION).ok

# check built bin
verify: $(TARGET).ok

# replace original binaries
replace: $(VERIFY) $(TARGET).header.bin $(TARGET).boot.bin $(TARGET).init.bin $(TARGET_GAME_BIN) $(TARGET).debugger.bin
	cp $(TARGET).header.bin $(OUTER_ASSETS)/header.$(VERSION).bin
	cp $(TARGET).boot.bin $(OUTER_ASSETS)/boot.$(VERSION).bin
	cp $(TARGET).init.bin $(OUTER_ASSETS)/init.$(VERSION).bin
	cp $(TARGET).debugger.bin $(OUTER_ASSETS)/debugger.$(VERSION).bin
	cp $(TARGET_GAME_BIN) $(TARGET_ROOT_GAME_BIN)


### Recipes

$(BUILD_DIR)/$(LD_SCRIPT): $(LD_SCRIPT)
	$(CPP) -P -DBUILD_DIR=$(BUILD_DIR) -o $@ $<

# filter_auto_syms --linked: drop splat's absolute auto entry for every global a linked section defines
$(TARGET).elf: $(O_FILES) $(BUILD_DIR)/$(LD_SCRIPT) $(GLOBAL_ASM_O_FILES) undefined_syms.$(VERSION).txt assetsyms.$(VERSION).txt undefined_funcs.$(VERSION).txt
ifneq ($(VERSION),us)
	@$(PYTHON) ../tools/unmatched.py fresh $(VERSION)
endif
	@$(PYTHON) ../tools/filter_auto_syms.py . --linked --version $(VERSION) >/dev/null
	$(LD) $(LDFLAGS) -o $@

ifndef PERMUTER
$(GLOBAL_ASM_O_FILES): $(BUILD_DIR)/%.c.o: %.c include/structs.h
	@cpp -MM -MP -MT $@ -MF $@.d -nostdinc $(filter -I% -D% -U%,$(subst -I ,-I,$(CFLAGS))) -D_LANGUAGE_C -D__sgi $< 2>/dev/null || rm -f $@.d
	$(PYTHON) $(ASM_PROCESSOR_DIR)/asm_processor.py $(OPT_FLAGS) $< > $(BUILD_DIR)/$<
	$(CC) -c -32 $(CFLAGS) $(OPT_FLAGS) $(OLIMIT) $(LOOP_UNROLL) $(MIPSBIT) -o $@ $(BUILD_DIR)/$<
	$(PYTHON) $(ASM_PROCESSOR_DIR)/asm_processor.py $(OPT_FLAGS) $< --post-process $@ \
		--assembler "$(AS) $(ASFLAGS)" --asm-prelude $(ASM_PROCESSOR_DIR)/prelude.inc
	$(RODATA_EXTERN) $@ $(RODATA_EXTERN_FLAGS)
endif

ifneq ($(VERSION),us)
# a C copy: asm-processor puts the asm of its listed functions in; -I its source directory for local includes
$(GEN_O_FILES): $(BUILD_DIR)/%.c.o: include/structs.h
	@mkdir -p $(dir $@)
	@cpp -MM -MP -MT $@ -MF $@.d -nostdinc -I$(dir $*) $(filter -I% -D% -U%,$(subst -I ,-I,$(CFLAGS))) -D_LANGUAGE_C -D__sgi $(BUILD_DIR)/gen/$*.c 2>/dev/null || rm -f $@.d
	$(PYTHON) $(ASM_PROCESSOR_DIR)/asm_processor.py $(OPT_FLAGS) $(BUILD_DIR)/gen/$*.c > $(BUILD_DIR)/$*.c
	$(CC) -c -32 $(CFLAGS) -I $(dir $*) $(OPT_FLAGS) $(OLIMIT) $(MIPSBIT) -o $@ $(BUILD_DIR)/$*.c
	$(PYTHON) $(ASM_PROCESSOR_DIR)/asm_processor.py $(OPT_FLAGS) $(BUILD_DIR)/gen/$*.c --post-process $@ \
		--assembler "$(AS) $(ASFLAGS)" --asm-prelude $(ASM_PROCESSOR_DIR)/prelude.inc
	$(RODATA_EXTERN) $@ $(RODATA_EXTERN_FLAGS)
endif

$(BUILD_DIR)/%.c.o: %.c
	@cpp -MM -MP -MT $@ -MF $@.d -nostdinc $(filter -I% -D% -U%,$(subst -I ,-I,$(CFLAGS))) -D_LANGUAGE_C -D__sgi $< 2>/dev/null || rm -f $@.d
	$(CC) -c -32 $(CFLAGS) $(OPT_FLAGS) $(OLIMIT) $(MIPSBIT) -o $@ $<
	$(RODATA_EXTERN) $@ $(RODATA_EXTERN_FLAGS)

$(BUILD_DIR)/%.s.o: %.s
	$(AS) $(ASFLAGS) -o $@ $<

$(BUILD_DIR)/%.bin.o: %.bin
	$(LD) -r -b binary -o $@ $<

$(TARGET).bin: $(TARGET).elf
	$(OBJCOPY) $(OBJCOPYFLAGS) -O binary $< $@

# extract
ifneq ($(VERSION),us)
$(SPLIT_YAML): $(BASENAME).$(VERSION).yaml unmatched.$(VERSION).txt
	$(PYTHON) ../tools/unmatched.py split $(VERSION)
endif

$(BUILD_DIR)/splat: check $(SPLIT_YAML)
ifneq ($(VERSION),us)
	rm -rf asm/$(VERSION)/matchings   # splat never deletes a file: a renamed function would leave its old one
endif
	$(PYTHON) ../tools/n64splat/split.py $(SPLIT_YAML)
ifneq ($(VERSION),us)
	$(PYTHON) ../tools/unmatched.py gen $(VERSION)
endif
	$(PYTHON) ../tools/filter_auto_syms.py . --version $(VERSION)
ifneq ($(VERSION),us)
	$(PYTHON) ../tools/unmatched.py stamp $(VERSION)
endif

%.ok: %.bin
	@echo "$$(cat $(BASENAME).$(VERSION).sha1)  $<" | sha1sum --check
	@touch $@

conker.$(VERSION).bin:
	make extract -C .. VERSION=$(VERSION)

# dump sections
$(TARGET).header.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .header $< $@

$(TARGET).boot.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .boot $< $@

$(TARGET).init.bin: $(TARGET).init.code.bin $(TARGET).init.data.bin
	cat $^ > $@

$(TARGET).init.code.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .init $< $@

$(TARGET).init.data.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .init_data $< $@

#ects only
$(TARGET).game.bin: $(TARGET).game.code.bin $(TARGET).game.data.bin
	cat $^ > $@

$(TARGET).game.code.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .game $< $@

$(TARGET).game.data.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .game_data $< $@

# debug links the base spawn tables that follow the debugger in ROM as a segment of their own (conker.debug.yaml)
DEBUGGER_PARTS := $(TARGET).debugger.code.bin $(TARGET).debugger.data.bin
ifeq ($(VERSION),debug)
DEBUGGER_PARTS += $(TARGET).basespawns.bin
endif
$(TARGET).debugger.bin: $(DEBUGGER_PARTS)
	cat $^ > $@

$(TARGET).basespawns.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .basespawns $< $@

$(TARGET).debugger.code.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .debugger $< $@

$(TARGET).debugger.data.bin: $(TARGET).elf
	$(OBJCOPY) -O binary --only-section .debugger_data $< $@

# split code section
$(SPLIT_DIR)/0000.bin: $(TARGET).game.code.bin
	mkdir -p $(SPLIT_DIR)
	$(SPLIT) $< $(SPLIT_DIR)/

# create offsets file
$(SPLIT_DIR)/offsets.bin: $(SPLIT_DIR)/0000.bin
	$(RZIPDIR) $(SPLIT_DIR) $(SPLIT_DIR) --offsets-file $@ $(COMPRESS_DIR_ARGS)

# concatenate compressed code blocks
$(TARGET).game.code.rzip.bin: $(TARGET).game.code.bin $(SPLIT_DIR)/offsets.bin
	cat $(SPLIT_DIR)/*.gz > $@

# compressed data section
$(TARGET).game.data.rzip.bin: $(TARGET).game.data.bin
	$(RZIP) $< $@

# create padding
# The game segment has a fixed size (offsets + code = TEXT_SECTION_LENGTH, data = DATA_SECTION_LENGTH),
# so everything after it keeps its ROM address. pad_to.py fails if a part outgrows its reservation.
$(TARGET).game.code.padding.bin: $(SPLIT_DIR)/offsets.bin $(TARGET).game.code.rzip.bin
	$(PYTHON) ../tools/pad_to.py $(OUTER_ASSETS)/game/code_padding.bin $$(($(TEXT_SECTION_LENGTH)-$$(wc -c <$(SPLIT_DIR)/offsets.bin)-$$(wc -c <$(TARGET).game.code.rzip.bin))) $@

$(TARGET).game.data.padding.bin: $(TARGET).game.data.rzip.bin
	$(PYTHON) ../tools/pad_to.py /dev/null $$(($(DATA_SECTION_LENGTH)-$$(wc -c <$<))) $@

$(TARGET).game.rzip.bin: $(SPLIT_DIR)/offsets.bin $(TARGET).game.code.rzip.bin $(TARGET).game.code.padding.bin $(TARGET).game.data.rzip.bin $(TARGET).game.data.padding.bin
	cat $^ > $@


# settings
.PHONY: all clean default
SHELL = /bin/bash -e -o pipefail

# Header dependencies (generated by the compile rules above with GNU cpp -MM). Without them a header
# change left stale objects that still passed the sha gate.
-include $(addsuffix .d,$(filter %.c.o,$(O_FILES)))

# Dependencies on the split: what a C object takes from the yaml and the list (C file or C copy, its own
# entries) is in its stamp, $(BUILD_DIR)/stamps/<object>.stamp, which `unmatched.py stamps` writes again only
# when that changes, and it then deletes the object. It also deletes the objects whose rodata_extern facts
# changed and, for another version, the objects that the link no longer names. make runs it before it builds
# anything whenever these inputs are newer than stamps.mk (and reads the makefiles again), so that an
# incremental build after a change to the yaml, the list or symbol_addrs equals a clean build.
ifeq ($(filter clean really-clean extract check,$(MAKECMDGOALS)),)
# split.stamp (another version): every extract writes it, and splat's function files that rodata_extern reads
# (asm/<v>/matchings/) may have changed with it, also after a change to reloc_addrs.<v>.txt
STAMP_INPUTS := $(SPLIT_YAML) symbol_addrs.$(VERSION).txt $(wildcard $(LD_SCRIPT) $(BUILD_DIR)/gen.mk $(BUILD_DIR)/split.stamp) \
                ../tools/unmatched.py ../tools/rodata_extern.py
include $(BUILD_DIR)/stamps.mk
$(BUILD_DIR)/stamps.mk: $(STAMP_INPUTS)
	@mkdir -p $(BUILD_DIR)
	$(PYTHON) ../tools/unmatched.py stamps $(VERSION)
# a stamp that is gone (deleted by hand): its object is made again
$(BUILD_DIR)/stamps/%.stamp: ;
endif
