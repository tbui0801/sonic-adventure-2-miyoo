# Runs in the sa2-miyoo-build container:  docker run --rm -v "$PWD:/w" -w /w sa2-miyoo-build make -j3
CC := arm-linux-gnueabihf-gcc
D := decomp
.DEFAULT_GOAL := all
COMMA := ,
# thousands of sources and their lists of headers: make must not look for ways to make those
MAKEFLAGS += -r
%.d: ;
%.h: ;
$(D)/%.c: ;
OUT := build/arm
SH := external/sh4zam
OPT ?= -O2
CF := -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm $(OPT) -g1 -std=gnu17 -fsigned-char -fno-strict-aliasing -fwrapv \
      -fno-delete-null-pointer-checks -fsingle-precision-constant -ffp-contract=off -fno-pic -fno-pie -w -Werror=implicit-function-declaration -Werror=return-type -Werror=implicit-int \
      -DNONMATCHING -DNDEBUG -DSHZ_TLS_MODEL=0 -MMD -MP
# the console's checks of alignment, which its compiler flags decide
NOCHECK := -D'_Static_assert(...)='
# the game brings its own; Linux's library must not find them
OWN := $(foreach f,malloc free calloc realloc rand srand,-D$f=dc_$f)
GAME := $(CF) $(OWN) -include include/miyoo.h -Iinclude
image_inc = -I$D/sdk/include -I$D/src -I$D/modules -I$D -I$(SH)/include
gen_inc = -Igen/$1/variants/$(basename $2) -Igen/$1/sdk -Igen/$1/src -Igen/$1/modules -Igen/$1

placed = $(shell grep -oE '^(src|modules)/[A-Za-z0-9_/.]+\.c' $D/config/$1/splits.txt | sort -u)
MAIN_C := $(call placed,1st_read)
# assembly turned into C (tools/translate.sh) takes its source's place
TRANS := $(patsubst build/trans/%,%,$(shell find build/trans -name '*.c' | sort))
# the SDK's parts that are not about the console's chips
SDK_C := $(addprefix sdk/ninja/,$(notdir $(wildcard $D/sdk/ninja/nj*.c))) $(addprefix sdk/ninja/,kmtex_kamui_lib.c fballoc_kamui_lib.c kmvertex_kamui_lib.c debugvq.c dummy.c) \
         $(addprefix sdk/shinobi/,syMalloc.c njpad.c) $(addprefix sdk/runtime/,rand.c srand.c _rnext.c) \
         $(addprefix sdk/sound/,$(notdir $(wildcard $D/sdk/sound/sd_*.c)))
ENGINE_C := $(addprefix engine/dc/,texture_copy.c direct_points.c line.c turn.c prs_checked.c pvm.c unfused.c)
MINE := $(filter-out port/chao_panel.c,$(wildcard port/*.c port/os/*.c))

obj = $(patsubst %.c,$(OUT)/$1/%.o,$2)
MAIN_O := $(call obj,main,$(MAIN_C))
SDK_O := $(call obj,sdk,$(SDK_C) $(ENGINE_C) $(filter %.src.c,$(TRANS)))
SHZ_O := $(patsubst $(SH)/source/%.c,$(OUT)/shz/%.o,$(wildcard $(SH)/source/sw/*.c) $(SH)/source/shz_version.c)
MINE_O := $(patsubst port/%.c,$(OUT)/port/%.o,$(MINE)) $(OUT)/port/calls.o

# the programs that take turns beside the main one, as the disc has them
all:
LIBGCC := $(shell $(CC) -print-libgcc-file-name)
AREAS := chaostgneut chaostghero chaostgdark chaostgentrance chaostglobby chaostgrace chaostgkinder
PROGRAMS ?= $(filter-out shared,$(notdir $(wildcard $D/modules/*)))
all: build/sa2 $(PROGRAMS:%=build/programs/%.elf)
# $1 image, $2 object folder: from the translation where there is one, else the decompilation
define compile
$(OUT)/$2/%.o: build/trans/%.c include/sh4c.h include/machine.h include/zam.h include/ninja.h include/nj_km.h
	@mkdir -p $$(@D); $(CC) $$(GAME) -DDREAMCAST $(NOCHECK) -iquote $D/$$(dir $$*) $$(call gen_inc,$1,$$*.c) $(image_inc) -c $$< -o $$@
$(OUT)/$2/%.o: $D/%.c include/machine.h include/zam.h include/ninja.h include/nj_km.h
	@mkdir -p $$(@D); $(CC) $$(GAME) $$(if $$(filter sdk/ninja/% engine/%,$$*),-DDREAMCAST $(NOCHECK)) $$(call gen_inc,$1,$$*.c) $(image_inc) $$(if $$(filter $$<,$(SWAP:%=$D/%)),-iquote $$(dir $$<) -c build/probe/$(SWAP),-c $$<) -o $$@
endef
$(eval $(call compile,1st_read,main))
$(eval $(call compile,1st_read,sdk))
# its matrices must lie on 32 bytes; the check in the source knows the console's compiler only
$(OUT)/main/src/main.o: GAME += -D'__alignof__(x)=32'
# the loader checks that a program's functions lie where the disc's file went; here they lie in the program's own place
$(OUT)/main/src/system/loader.o: $D/src/system/loader.c Makefile include/machine.h
	@mkdir -p build/patched $(@D); sed 's|^    uintptr_t base = (uintptr_t)slot;|&\n    if (callback >= 0x20000000U \&\& callback < 0x30000000U) return TRUE;|' $< > build/patched/loader.c; grep -q 0x30000000U build/patched/loader.c
	$(CC) $(GAME) -iquote $D/src/system $(call gen_inc,1st_read,src/system/loader.c) $(image_inc) -c build/patched/loader.c -o $@
# a camera's motion makes it take a count for an address: the console reads its ROM there, and nothing comes of it
$(OUT)/main/src/system/relocate.o: $D/src/system/relocate.c Makefile
	@mkdir -p build/patched $(@D); sed 's/if (key != NULL) {/if ((Uint32)key >= MEMORY_FIRST) {/' $< > build/patched/relocate.c; grep -q '(Uint32)key >= MEMORY_FIRST' build/patched/relocate.c
	$(CC) $(GAME) -iquote $D/src/system $(call gen_inc,1st_read,src/system/relocate.c) $(image_inc) -c build/patched/relocate.c -o $@
# the rings of a cleared stage are banked: port_bank_rings
$(OUT)/main/src/save/save.o: $D/src/save/save.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^    if (game_state.rings\[0\] > stage->records\[game_state.mission\]\[0\].rings) {/    { extern void port_bank_rings(int rings); port_bank_rings(game_state.rings[0]); }\n&/' $< > build/patched/save.c; test $$(grep -c port_bank_rings build/patched/save.c) = 1
	$(CC) $(GAME) -iquote $D/src/save $(call gen_inc,1st_read,src/save/save.c) $(image_inc) -c build/patched/save.c -o $@
# the dead zone is taken off a stick at rest in one direction, too, which leans "straight" by 6 degrees. A real stick is hardly ever at 0; a cross always is
$(OUT)/main/src/system/pad.o: $D/src/system/pad.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^            if (\([xy]\) >= 0.0F) {/            if (\1 == 0.0F) {\n            } else if (\1 > 0.0F) {/' $< > build/patched/pad.c; test $$(grep -c 'if (. == 0.0F) {' build/patched/pad.c) = 2
	$(CC) $(GAME) -iquote $D/src/system $(call gen_inc,1st_read,src/system/pad.c) $(image_inc) -c build/patched/pad.c -o $@

# steps by the clock: port_steps
$(OUT)/main/src/stage/stage.o: $D/src/stage/stage.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^    if (frame_step_count >= FRAME_STEPS + 1) {/    { extern int port_steps(void); frame_step_count = port_steps(); }\n&/' $< > build/patched/stage.c; test $$(grep -c port_steps build/patched/stage.c) = 1
	$(CC) $(GAME) -iquote $D/src/stage $(call gen_inc,1st_read,src/stage/stage.c) $(image_inc) -c build/patched/stage.c -o $@
# the intro's logo in its colors: the fade of a picture over it (screen_sprite.c) is left in the constant material, which adds to the silver
# shine's 5 to 10% and hides the letters until the flash. The disc's game does the same; at 320x240 it is only noise
$(OUT)/event/modules/event/scene.o: $D/modules/event/scene.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^    set_lighting();/&\n    if (event_number == 350) constant_material_set(0.0F, 0.0F, 0.0F, 0.0F);/' $< > build/patched/scene.c; test $$(grep -c 'event_number == 350' build/patched/scene.c) = 1
	$(CC) $(GAME) -iquote $D/modules/event $(call gen_inc,event,modules/event/scene.c) $(image_inc) -c build/patched/scene.c -o $@
# a film that cannot be shown (port/movie.c, and the card has none) is over: otherwise the story goes back to the title
$(OUT)/event/modules/event/fullscreen.o: $D/modules/event/fullscreen.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^        return FALSE;/        return TRUE;/; s/^    return played;/    return TRUE;/' $< > build/patched/fullscreen.c; test $$(grep -c 'return TRUE;' build/patched/fullscreen.c) = 2
	$(CC) $(GAME) -iquote $D/modules/event $(call gen_inc,event,modules/event/fullscreen.c) $(image_inc) -c build/patched/fullscreen.c -o $@
# the credits go on for a moment after their pictures are given back; the console draws rubbish out of the picture then, here there is nothing to draw
$(OUT)/event/modules/shared/staff_roll.o: $D/modules/shared/staff_roll.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^static void staff_roll_draw(struct task \*task)/static Bool released;\n&/; s/^    for (line = 0; line < staff_line_count; line++) {/    if (released) return;\n&/; s/^    staff_glyphs_measure();/    released = FALSE;\n&/; s/^    njReleaseTexture(&staff_roll_texlist);/    released = TRUE;\n&/' $< > build/patched/staff_roll.c; test $$(grep -c released build/patched/staff_roll.c) = 4
	$(CC) $(GAME) -iquote $D/modules/shared $(call gen_inc,event,modules/shared/staff_roll.c) $(image_inc) -c build/patched/staff_roll.c -o $@
# a Chao in a jewel is drawn with the 10 shine textures bound, and the palette of a hero shape was then set in the 38th to 52nd of them: whatever memory is there.
# The console shrugs that off; here it crashed (Hero Run). Those textures have no palette
$(OUT)/chao/modules/chao/palette.o: $D/modules/chao/palette.c Makefile
	@mkdir -p build/patched $(@D); sed '/^void chao_bind_palette/,/^}/s/^    switch (parameters->type) {/    { extern NJS_TEXLIST *_nj_current_texlist, chao_body_texlist; if (_nj_current_texlist != \&chao_body_texlist) return; }\n&/' $< > build/patched/palette.c; test $$(grep -c '!= &chao_body_texlist' build/patched/palette.c) = 1
	$(CC) $(GAME) -iquote $D/modules/chao $(call gen_inc,chao,modules/chao/palette.c) $(image_inc) -c build/patched/palette.c -o $@
# the Chao panel of the later versions (port/chao_panel.c): its calls in the garden's sources. $1 file, $2 sed script, $3 how many lines name it then
define panel_patch
$(OUT)/chao/modules/chao/$1.o: $D/modules/chao/$1.c Makefile
	@mkdir -p build/patched $$(@D); sed $2 $$< > build/patched/$1.c; test $$$$(grep -c chao_panel build/patched/$1.c) = $3
	$$(CC) $$(GAME) -include port/chao_panel.h -iquote $D/modules/chao $$(call gen_inc,chao,modules/chao/$1.c) $$(image_inc) -c build/patched/$1.c -o $$@
endef
$(eval $(call panel_patch,garden,'s/^    garden_player_control_start();/&\n    chao_panel_start();/; s/^    load_garden_textures();/&\n    chao_panel_textures();/',2))
$(eval $(call panel_patch,animal_training,'s/^        chao_create_training_spiral(chao);/&\n        chao_panel_show(chao);/; s/^                chao_add_skill(chao$(COMMA) CHAO_SWIM$(COMMA) reward->swim);/                chao_panel_feed(chao$(COMMA) kind);\n&/',2))
$(eval $(call panel_patch,fruit,'/^static void feed_chao/$(COMMA)/^}/s/^    if (chao) {/    chao_panel_bite(chao);\n&/; s/^                        chao_add_skill(chao$(COMMA) CHAO_SWIM$(COMMA) CHAO_FRUIT_SKILL);/                        chao_panel_chao_fruit(chao);\n&/',2))
$(eval $(call panel_patch,cocoon,'s/^    parameters->type = form;/    chao_panel_evolve(parameters$(COMMA) form);\n&/',1))
$(eval $(call panel_patch,egg,'s/^    if (previous->reborn_egg) {/    chao_panel_hatch(\&CHAO_WORK(chao)->profile.parameters$(COMMA) previous);\n&/',1))
$(eval $(call panel_patch,mating,'s/^                        chao_create_egg(&egg_gene/                        chao_panel_breed(partner$(COMMA) chao$(COMMA) chao_create_egg(\&egg_gene/; s/^                                        slot);/                                        slot));/',1))
# the options (port/chao_options.inc): faster skills, no old age
$(eval $(call panel_patch,life,'s/^        value = previous = parameters->stats\[skill\];/        points = chao_panel_growth(points);\n&/; s/^            profile->parameters.adult_age++;/            if (!chao_panel_ageless()) profile->parameters.adult_age++;/; s/^            if (profile->parameters.type < CHAO_CHAOS) {/            if (profile->parameters.type < CHAO_CHAOS \&\& !chao_panel_ageless()) {/',3))
# a new Chao's colors, which would go to another's place
$(eval $(call panel_patch,actor,'s/^    mover->floor_calls = base->tick;/&\n    chao_panel_colors();/',2))
# the panel has the held Chao's name; the later versions show no balloon
$(eval $(call panel_patch,held,'s/^            garden_create_name_label(chao);/            chao_panel_show(chao);/',1))
$(OUT)/chao/chao_panel.o: port/chao_panel.c port/chao_options.inc port/chao_market.inc port/chao_karate.inc port/chao_file.h port/chao_panel.h port/chao_panel_art.inc
	@mkdir -p $(@D); $(CC) $(GAME) -include port/chao_panel.h -Iport $(image_inc) -c $< -o $@
# its wait for the beam: os_wait_blank
$(OUT)/sdk/sdk/ninja/njSystem.o: $D/sdk/ninja/njSystem.c Makefile
	@mkdir -p build/patched $(@D); sed 's/^    while (!(SPG_STATUS & SPG_STATUS_LINE)) {/    { extern void os_wait_blank(void); os_wait_blank(); }\n    while (0) {/; s/^    while (SPG_STATUS & SPG_STATUS_LINE) {/    while (0) {/' $< > build/patched/njSystem.c; grep -q os_wait_blank build/patched/njSystem.c
	$(CC) $(GAME) -DDREAMCAST $(NOCHECK) -iquote $D/sdk/ninja $(call gen_inc,1st_read,sdk/ninja/njSystem.c) $(image_inc) -c build/patched/njSystem.c -o $@
# its main() is not the program's
$(OUT)/main/src/main.o: GAME += -Dmain=sa2_main -Dgame_set_frame_wait=sa2_set_frame_wait -DREGION=REGION_US
$(OUT)/shz/%.o: $(SH)/source/%.c
	@mkdir -p $(@D); $(CC) $(CF) -I$(SH)/include -c $< -o $@
# a texture already let go, as the crabs' is on the last step of a Chao race: the Dreamcast has something to read at address 0
$(OUT)/sdk/sdk/ninja/njkm.o: $D/sdk/ninja/njkm.c Makefile
	@mkdir -p build/patched $(@D); sed 's/\.texaddr;/&\n    static NJS_TEXMEMLIST no_texture = { 0xfffffff0 };\n    if (!tex) tex = \&no_texture;/' $< > build/patched/njkm.c; test $$(grep -c 'if (!tex) tex = &no_texture' build/patched/njkm.c) = 3
	$(CC) $(GAME) -DDREAMCAST $(NOCHECK) -iquote $D/sdk/ninja $(call gen_inc,1st_read,sdk/ninja/njkm.c) $(image_inc) -c build/patched/njkm.c -o $@
# Linux's headers and the game's do not mix
$(OUT)/port/os/aica.o: port/os/arm7.h
# Linux's side keeps its data in sections of its own, which a saved state (port/os/state.c) leaves out; the sound chip is the game's side
HOST := linux adx audio pvr state
$(OUT)/port/os/%.o: port/os/%.c port/os/os.h port/os/sound.h Makefile
	@mkdir -p $(@D); $(CC) $(filter-out -w -fsingle-precision-constant,$(CF)) -Wall -Wextra -fno-common -c $< -o $@
	$(if $(filter $*,$(HOST)),arm-linux-gnueabihf-objcopy --rename-section .data=.hostdata --rename-section .bss=.hostbss$(COMMA)alloc $@)
$(OUT)/port/main.o: port/settings.inc
$(OUT)/port/%.o: port/%.c port/os/os.h
	@mkdir -p $(@D); $(CC) $(GAME) -Iport $(image_inc) -c $< -o $@
# for a test: make SWAP=FILE -W $D/FILE builds build/probe/FILE in the place of $D/FILE; make -W $D/FILE goes back
$(OUT)/libsdk.a: $(SDK_O)
	@rm -f $@; arm-linux-gnueabihf-ar rcs $@ $^
objects: $(MAIN_O) $(MINE_O) $(SHZ_O) $(OUT)/libsdk.a
LINK = $(CC) -no-pie -mcpu=cortex-a7 -Wl,--allow-multiple-definition -Wl,-Ttext-segment=0x10000 -Wl,--defsym=end=0x8c010000 -Wl,--defsym=_BSG_END=0x8c000000 \
  -Wl,--defsym=state_data='ADDR(.data)' -Wl,--defsym=state_data_end='ADDR(.data)+SIZEOF(.data)' -Wl,--defsym=state_bss='ADDR(.bss)' -Wl,--defsym=state_bss_end='ADDR(.bss)+SIZEOF(.bss)' -o $@ $(MAIN_O) $(MINE_O) $(SHZ_O) $(OUT)/libsdk.a -lm -lpthread -ldl
build/sa2: $(MAIN_O) $(MINE_O) $(SHZ_O) $(OUT)/libsdk.a
	$(LINK)
# Each program is linked at a fixed address against the main one, and a Chao area against CHAO too. No SDK source is compiled in: what the
# main program does not have comes from libsdk.a.
define program
$(call compile,$1,$1)
$1_O := $$(patsubst %.src.c,%.src.o,$$(patsubst %.c,$(OUT)/$1/%.o,$$(filter-out sdk/%,$$(call placed,$1)) $(if $(filter chao,$1),modules/chao/pose_matrix.src.c))) $(if $(filter chao,$1),$(OUT)/chao/chao_panel.o)
build/programs/$1.elf: $$($1_O) port/program.ld build/sa2 build/calls.ld port/disc_data.txt tools/disc_data.py $(if $(filter $1,$(AREAS)),build/programs/chao.elf) $(if $(filter chao%,$1),build/chao_banks.ld)
	@mkdir -p build/programs; echo '$$($1_O)' > $(OUT)/$1.in; python3 tools/disc_data.py $1 > $(OUT)/$1.ld
	arm-linux-gnueabihf-ld -static -T port/program.ld --defsym=program_base=$(if $(filter $1,$(AREAS)),0x28000000,0x20000000) --defsym=end=$$$$(python3 tools/disc_data.py --end $1) --defsym=_BSG_END=0x8c000000 \
	  $(if $(filter chaostgkinder,$1),--defsym=kinder_sg_bss_area=0x8c9c0400 --defsym=kinder_sg_bss_end=0x8c9c0400) --allow-multiple-definition --no-warn-rwx-segments $(MORE) --just-symbols=build/sa2 $(if $(filter $1,$(AREAS)),--just-symbols=build/programs/chao.elf) $(if $(filter chao%,$1),build/chao_banks.ld) build/calls.ld $(OUT)/$1.ld \
	  -o $$@ @$(OUT)/$1.in $(OUT)/libsdk.a $(LIBGCC)
endef
$(foreach i,$(PROGRAMS),$(eval $(call program,$i)))
# the C library's functions the programs call, by way of build/sa2 (port/calls.S)
build/calls.ld: port/calls.S
	sed -n 's/^CALL(\(.*\))/\1 = call_\1;/p' $< > $@
$(OUT)/port/calls.o: port/calls.S
	$(CC) -mcpu=cortex-a7 -c $< -o $@
# the models and motions that two files of the disc hold at fixed addresses
build/chao_banks.ld: $D/config/chao/symbols.txt $D/config/chaostgrace/symbols.txt
	python3 -c "import sys; sys.path.insert(0, '$D/tools'); from pathlib import Path; import chao_banks as b; [print('%s = %#x;' % (o.name, o.address)) for bank in b.objects(Path('$D/config')).values() for o in bank]" > $@
undefined: objects
	-@$(subst $@,/tmp/x,$(LINK)) 2>&1 | grep -oE "undefined reference to .*" | sort | uniq -c | sort -rn
-include $(shell find $(OUT) -name '*.d' 2>/dev/null)
