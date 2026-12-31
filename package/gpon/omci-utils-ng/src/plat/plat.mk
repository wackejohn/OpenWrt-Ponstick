# SPDX-License-Identifier: GPL-2.0-only
# omcid ON A PLATFORM THAT TAKES THE FINISHED PLAN (PORTING.md). A platform is a directory plat/<name>/ with its C files, nothing else has to
# know of it:
#     make omcid PLAT=<name>        -> build/plat/<name>/omcid
# PLAT_CC is the compiler of the module it is for (this machine's when it is not said). What a platform needs besides stands in its own
# plat/<name>/plat.mk:  PLAT_FL, flags of the compiler · PLAT_LIBS, libraries · PLAT_LD, how to link (static when it is not said).
# V=1 shows the commands, SAN=1 builds with the address and undefined-behaviour sanitizers.
# The first platform, plat/falcon, is not built here: omcid drives that chip entity by entity (src/omcid/tool.mk).
PLAT    ?= soft
PLAT_CC ?= $(HOSTCC)
SAN     ?=
V       ?=
PLAT_OWN := $(filter-out %_main.c %_test.c plat/falcon/% plat/plan/%,$(sort $(wildcard plat/$(PLAT)/*.c)))
ifneq ($(PLAT_ONLY),)
$(if $(PLAT_OWN),,$(error PLAT=$(PLAT): there is no platform plat/$(PLAT)/ with a C file in it))
endif
-include plat/$(PLAT)/plat.mk
PLAT_LD ?= $(if $(SAN),,-static)

PB       := $(B)/plat
PLAN_SRC := $(addprefix plat/plan/,plan_feed.c plan_build.c plan_room.c plan_hand.c plan_loop.c plan_walk.c plan_fold.c plan_groups.c plan_handlers.c)
# the daemon's own sources, but for a chip's and for OpenWrt's (libuci, libubus)
CORE_SRC := $(filter-out $(OMCID_PLAT)/% $(OMCID_GLUE_SRC) plat/plan/%,$(OMCID_SRC)) $(OMCID_GLUE_DIR)/plain_glue.c $(PLAN_SRC) \
            $(PURE_SRC) $(filter-out lib/gpon/gpon.c lib/gpon/pon_hal.c lib/gpon/backend_%.c,$(SYS_SRC))
# (a warning of a compiler nobody here has tried stops nothing. The two that are off are GCC's mistakes about omcid_mib.c)
PLAT_FLAGS = -std=gnu11 -O2 -g $(filter-out -Werror,$(WARN)) -Wno-array-bounds -Wno-stringop-overflow -DNG_SYS -DSFP_IMG_NO_DEFAULTS -D_GNU_SOURCE= -ffunction-sections -fdata-sections \
             $(if $(SAN),-fsanitize=address$(COMMA)undefined) -Ilib $(OMCID_INC) -Iplat $(PLAT_FL)
# (the test kit's wire is in every link; without --wrap, below, the linker leaves it out again)
OMCID_ALL = $(CORE_SRC) $(PLAT_OWN) plat/kit/wire.c
# one object for each source, the core's shared by all platforms. $(PB)/flags holds what they were compiled with; every object depends on
# it, so that another compiler or other flags make all of them anew
$(shell mkdir -p $(PB); [ "$$(cat $(PB)/flags 2>/dev/null)" = "$(strip $(PLAT_CC) $(PLAT_FL) $(SAN))" ] || echo "$(strip $(PLAT_CC) $(PLAT_FL) $(SAN))" > $(PB)/flags)
plat_o   = $(patsubst %.c,$(PB)/obj/%.o,$(1))
QUIET    = $(if $(V),,@echo "  $(1)";)
$(PB)/obj/%.o: %.c $(PB)/flags plat/plat.mk
	@mkdir -p $(dir $@)
	$(call QUIET,CC   $<)$(DEPCC) $(PLAT_CC) $(PLAT_FLAGS) -c $< -o $@
$(PB)/$(PLAT)/omcid: $(call plat_o,$(OMCID_ALL))
	@mkdir -p $(dir $@)
	$(call QUIET,LINK $@)$(PLAT_CC) $(PLAT_FLAGS) $(PLAT_LD) -Wl,--gc-sections -o $@ $(call plat_o,$(OMCID_ALL)) $(PLAT_LIBS)
-include $(patsubst %,%.d,$(call plat_o,$(OMCID_ALL)))

.PHONY: omcid
omcid: $(PB)/$(PLAT)/omcid

# THE TEST KIT (plat/kit): omcid_wire is omcid with the kit's wire in the place of the OMCI channel, kit plays the made-up line to it:
#     make kit PLAT=<name>          builds both and runs them on this machine; STAY=1: omcid goes on until Enter is pressed;
#                                   OWN=1: the messages go through the platform's own OMCI channel, kit_fibre() in plat/kit/wire.h;
#                                   LINE=FILE: a line of your own, kit.c has the words of such a file
#     make kit-build PLAT=<name>    builds them alone: for the module, copy omcid_wire, kit, plat/kit/line.txt and plat/kit/plan.json there
LINE     ?= plat/kit/line.txt
WIRED    := plat_fds plat_event plat_omci_send plat_frame_want plat_frame_pass plat_group_set plat_group_del plat_plan_apply
KIT_SRC  := plat/kit/kit.c plat/plan/plan_room.c $(PURE_SRC) $(filter-out lib/gpon/gpon.c,$(SYS_SRC))
$(PB)/$(PLAT)/omcid_wire: $(call plat_o,$(OMCID_ALL))
	@mkdir -p $(dir $@)
	$(call QUIET,LINK $@)$(PLAT_CC) $(PLAT_FLAGS) $(PLAT_LD) -Wl,--gc-sections $(patsubst %,-Wl$(COMMA)--wrap=%,$(WIRED)) -o $@ \
		$(call plat_o,$(OMCID_ALL)) $(PLAT_LIBS)
$(PB)/$(PLAT)/kit: $(call plat_o,$(KIT_SRC))
	@mkdir -p $(dir $@)
	$(call QUIET,LINK $@)$(PLAT_CC) $(PLAT_FLAGS) $(PLAT_LD) -Wl,--gc-sections -o $@ $(call plat_o,$(KIT_SRC))
-include $(patsubst %,%.d,$(call plat_o,plat/kit/kit.c))
.PHONY: kit kit-build
kit-build: $(PB)/$(PLAT)/omcid_wire $(PB)/$(PLAT)/kit
kit: kit-build $(if $(OWN),$(PB)/$(PLAT)/omcid)
	@$(PB)/$(PLAT)/kit $(if $(STAY),--stay) $(if $(OWN),--own) --dir $(PB)/$(PLAT) $(PB)/$(PLAT)/$(if $(OWN),omcid,omcid_wire) $(LINE)
