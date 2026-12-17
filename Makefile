# ee-recomp: Empire Earth.exe + DLL-Lifts + win32hle (based, macOS arm64)
#
#   tools/lift_all.sh   # Lifts -> build/<name>_gen2
#   make -j11           # Lift-Objekte + Runtime + Link -> build/ee
#   EE_AOC=1 tools/lift_all.sh && make -j11 aoc   # The Art of Conquest -> build/eeaoc (aus build/aoc/)
#
# Schneller (Produktion, wie em4-recomp „l4“): LIFTER-V3-Lift und GEN=4, Objekte in build/obj4
#   tools/lift_gen.sh 4 x87 && EE_AOC=1 tools/lift_gen.sh 4 x87   # nach lift_all.sh (braucht build/dlls)
#   make -j11 GEN=4 && make -j11 GEN=4 aoc
# Aufbau wie em4-recomp (dort Makefile): je Image build/<name>_gen2/recomp_NNNN.c -> build/obj2/<name>/,
# die Dispatch-Tabellen zusammengeführt (tools/merge_dispatch.py), Laufzeit = win32hle + src/*.c.

.DEFAULT_GOAL := all
PCR      := vendor/pcrecomp/runtime
B        ?= build
OBJ      ?= $(B)/obj$(GEN)
EXE      ?= build/ee
MEM_BASE := 0x100000000000ull
IMAGES   := ee lle sxlrt233 dx7hrdisplay dx7hrtnl dx7hrgame default tcpprotocol neoee drexmod language mss32 mssmixer mp3dec binkw32
GEN      ?= 2
LIFTDEFS ?= -DRECOMP_LOCAL_REGS

CC       := cc
PY       := .venv/bin/python
FFMPEG   := libavformat libavcodec libswscale libswresample libavutil
SDL      := $(shell pkg-config --cflags sdl2 SDL2_ttf $(FFMPEG)) -DHLE_WITH_FFMPEG
SDL_LIBS := $(shell pkg-config --libs sdl2 SDL2_ttf $(FFMPEG))
# LIFTER-V3 (pcrecomp, from em4-recomp: docs there LIFTER-V3.md), on a lift from tools/lift_gen.sh 4 x87:
# GEN=4 switches it on (OPTDEFS, OPT_GEN, objects in build/obj4); GEN=2 is the classic lift as before.
# STEP1: no g_cur_func bookkeeping, no ICALL trace ring, fp_recentre out of line; V3_L4: + register file
# as one struct, direct tail calls, flag liveness, dirty-register sync. Runtime and lift objects must be
# built with the same OPTDEFS (RECOMP_CPU_STRUCT changes the register file).
STEP1    := -DRECOMP_NO_CURFUNC -DRECOMP_NO_ICALL_TRACE -DRECOMP_FP_COLD
V3_L4    := $(STEP1) -DRECOMP_CPU_STRUCT -DRECOMP_DIRECT_TAIL -DRECOMP_FLAG_LIVENESS -DRECOMP_REGS_DIRTY
OPT_V3   := -O1 -fno-strict-aliasing -ffp-contract=off
OPTDEFS  ?= $(if $(filter 4,$(GEN)),$(V3_L4))
DEFS     := -DRECOMP_MEM_BASE=$(MEM_BASE) -DRECOMP_X87_PTR -DRECOMP_MEM_PLAIN -DGL_SILENCE_DEPRECATION $(OPTDEFS)
OPT_GEN  ?= $(if $(filter 4,$(GEN)),$(OPT_V3),-O1 -fno-strict-aliasing)
OPT_RT   := -O1 -g

RT_SRC   := $(filter-out %_selftest.c,$(wildcard $(PCR)/win32hle/*.c)) $(wildcard src/*.c)
RTOBJ    ?= $(OBJ)/rt
RT_OBJ   := $(patsubst %.c,$(RTOBJ)/%.o,$(notdir $(RT_SRC)))
DISPATCH := $(B)/dispatch_all$(GEN).c

vpath %.c $(PCR)/win32hle src

# GothicKit/dmusic (vendor/dmusic, README): DirectMusic's segments, styles and DLS for src/dmusic.c
DM       := vendor/dmusic
DM_SRC   := $(wildcard $(DM)/src/*.c $(DM)/src/io/*.c) $(DM)/src/util/Tsf.c $(DM)/src/thread/Thread.Posix.c \
            $(DM)/vendor/TinySoundFont/tsf.c
DM_OBJ   := $(patsubst $(DM)/%.c,$(OBJ)/dmusic/%.o,$(DM_SRC))
DM_INC   := -DDM_STATIC=1 -I$(DM)/include -I$(DM)/src -I$(DM)/vendor/TinySoundFont
DM_HDR   := $(wildcard $(DM)/include/*.h $(DM)/src/*.h $(DM)/src/util/*.h $(DM)/vendor/TinySoundFont/*.h)
$(OBJ)/dmusic/%.o: $(DM)/%.c $(DM_HDR)
	@mkdir -p $(@D)
	$(CC) -c -O2 -std=c11 -w -DDM_BUILD=1 $(DM_INC) $< -o $@
$(RTOBJ)/dmusic.o: RT_EXTRA := $(DM_INC)
$(RTOBJ)/dmusic.o: src/dm_reverb.h $(DM_HDR)

all: $(EXE)

# TRACE_IMAGES="mss32 mssmixer": these lifts with -DRECOMP_TRACE (objects in <name>_t, src/ee_trace.c: EE_FIRSTHIT, EE_ARGTRACE)
TRACE_IMAGES ?=
define lift
$(1)_DIR := $(OBJ)/$(1)$(if $(filter $(1),$(TRACE_IMAGES)),_t)
$(1)_OBJ := $$(patsubst $(B)/$(1)_gen$(GEN)/%.c,$$($(1)_DIR)/%.o,$$(sort $$(wildcard $(B)/$(1)_gen$(GEN)/recomp_[0-9]*.c)))
$$($(1)_DIR)/%.o: $(B)/$(1)_gen$(GEN)/%.c $(B)/$(1)_gen$(GEN)/recomp_funcs.h $(PCR)/recomp32/recomp_types.h
	@mkdir -p $$(@D)
	$(CC) -c $(OPT_GEN) -w -Wno-implicit-function-declaration $(DEFS) $(LIFTDEFS) $(if $(filter $(1),$(TRACE_IMAGES)),-DRECOMP_TRACE) -I$(PCR)/recomp32 -include $(B)/$(1)_gen$(GEN)/recomp_funcs.h $$< -o $$@
GEN_OBJ += $$($(1)_OBJ)
endef
$(foreach i,$(IMAGES),$(eval $(call lift,$(i))))

$(DISPATCH): $(foreach i,$(IMAGES),$(B)/$(i)_gen$(GEN)/recomp_dispatch.c) tools/merge_dispatch.py Makefile
	$(PY) tools/merge_dispatch.py $@ $(foreach i,$(IMAGES),$(B)/$(i)_gen$(GEN))

# targets of calls the lifter decoded from data (tools/missing_targets.py)
MISSING  := $(B)/missing_targets$(GEN).c
$(MISSING): $(foreach i,$(IMAGES),$(B)/$(i)_gen$(GEN)/recomp_funcs.h) tools/missing_targets.py Makefile
	$(PY) tools/missing_targets.py $@ $(foreach i,$(IMAGES),$(B)/$(i)_gen$(GEN))

$(OBJ)/missing_targets.o: $(MISSING)
	@mkdir -p $(@D)
	$(CC) -c -O1 -w $< -o $@

$(OBJ)/dispatch_all.o: $(DISPATCH)
	@mkdir -p $(@D)
	$(CC) -c -O1 -w $(DEFS) -I$(PCR)/recomp32 $< -o $@

$(RTOBJ)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) -c $(OPT_RT) -Wall -Wno-unused-function -Wno-unused-but-set-variable $(DEFS) $(GAMEDEF) \
	  -I$(PCR)/recomp32 -I$(PCR)/win32hle $(SDL) $(RT_EXTRA) $< -o $@

# em4-recomp's loading-screen hooks in win32hle (weak, unused here): let them stay undefined
WEAK     := $(foreach s,bar picture snap_due swap write,-Wl,-U,_em4_progress_$(s))

# Hand-written replacements for lifted functions of the exe (src/fix/ee.c, AoC: src/fix/aoc.c),
# compiled like generated code (tools/apply_overrides.py renames the lifted definitions sub_X_lifted;
# run on every make, it only touches the files whose overrides changed)
FIXES    ?= src/fix/ee.c
OVR_STAMP := $(shell OVR_B='$(B)' OVR_GEN='$(GEN)' $(PY) tools/apply_overrides.py $(FIXES) >/dev/null && echo ok)
FIX_OBJ  := $(patsubst src/fix/%.c,$(OBJ)/fix/%.o,$(FIXES))
# LIFTER-V3 treats the overridden functions specially (flag liveness, RECOMP_OPAQUE): a new override
# needs the exe lifted again (tools/lift_gen.sh 4 x87 ee, AoC with EE_AOC=1)
ifeq ($(GEN),4)
# (only the exe's: DLL overrides such as Low-Level Engine's 0x1026F274 only pass through, see src/fix/ee.c)
V3_OPQ_NOW  := $(sort $(shell sed -n 's/^void sub_\(00[0-9A-F]\{6\}\)(void) {.*/\1/p' $(FIXES)))
V3_OPQ_LIFT := $(sort $(shell cat $(B)/v3_opaque.txt 2>/dev/null))
ifneq ($(V3_OPQ_NOW),$(V3_OPQ_LIFT))
$(warning Overrides in $(FIXES) seit dem gen4-Lift geändert ($(V3_OPQ_LIFT) -> $(V3_OPQ_NOW)): tools/lift_gen.sh 4 x87 ee)
endif
endif
$(OBJ)/fix/%.o: src/fix/%.c $(B)/ee_gen$(GEN)/recomp_funcs.h $(PCR)/recomp32/recomp_types.h
	@mkdir -p $(@D)
	$(CC) -c $(OPT_RT) -w $(DEFS) -I$(PCR)/recomp32 -include $(B)/ee_gen$(GEN)/recomp_funcs.h $< -o $@

$(EXE): $(GEN_OBJ) $(OBJ)/dispatch_all.o $(OBJ)/missing_targets.o $(FIX_OBJ) $(RT_OBJ) $(DM_OBJ)
	$(CC) $^ $(WEAK) $(SDL_LIBS) -framework OpenGL -lpthread -lm -o $@

# The Art of Conquest: its own lifts (build/aoc, shared DLLs linked), runtime built with EE_AOC
aoc:
	$(MAKE) B=build/aoc EXE=build/eeaoc GAMEDEF=-DEE_AOC FIXES=src/fix/aoc.c

# offline: a DirectMusic segment rendered as src/dmusic.c plays it (tools/dmrender.c)
build/dmrender: tools/dmrender.c src/dm_reverb.h $(DM_HDR) $(DM_OBJ)
	$(CC) -O1 -std=c11 -w $(DM_INC) tools/dmrender.c $(DM_OBJ) -lm -o $@

# Windows' DirectMusic as the reference (mingw-w64, run on a Windows PC): notes, audio and MusicToMIDI
# of a segment, to compare with build/dmrender (tools/dmref.c, tools/dmmidi.c)
build/dmref.exe: tools/dmref.c
	i686-w64-mingw32-gcc -O1 -Wall -o $@ $< -lole32 -luuid -ldxguid -static
build/dmmidi.exe: tools/dmmidi.c
	i686-w64-mingw32-gcc -O1 -Wall -o $@ $< -lole32 -luuid -ldxguid -static
build/eeinput.exe: tools/eeinput.c
	i686-w64-mingw32-gcc -O1 -Wall -o $@ $< -lgdi32 -luser32 -static

# für einen anderen Mac: build/release/Empire-Earth-Mac.zip (beide Spiele, Daten, Bibliotheken)
portable: all aoc
	tools/make_portable.sh

clean-rt:
	rm -rf $(RTOBJ) $(EXE)

.PHONY: all aoc portable clean-rt

# Installer ("bring your own game"): build/release/Empire-Earth-Nativ-Installer.pkg (tools/make_installer.sh).
# kit-rt: nur die Laufzeit-Objekte (win32hle, src/, dmusic) fürs Build-Kit, mit OBJ=<ordner> und
# GAMEDEF wie beim Spiel; tools/make_kit.sh ruft es mit den Bibliotheken aus DEPS auf.
kit-rt: $(RT_OBJ) $(DM_OBJ)
installer:
	tools/make_installer.sh
.PHONY: kit-rt installer
