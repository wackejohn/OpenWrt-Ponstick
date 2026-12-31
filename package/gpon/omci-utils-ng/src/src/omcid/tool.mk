# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

OMCID_DIR      := src/omcid
OMCID_INC      := -I$(OMCID_DIR) -I.
# the chip's side of the daemon: the driver's requests, its tables' rows and every file that writes them (plat/falcon/falcon.h), at the top of the tree
OMCID_PLAT     := plat/prx300
OMCID_PLAN_SRC := $(addprefix plat/plan/,plan_feed.c plan_build.c plan_room.c plan_hand.c plan_loop.c plan_walk.c plan_fold.c plan_groups.c plan_handlers.c)
OMCID_SYS_SRC  := $(sort $(wildcard $(OMCID_DIR)/omcid_sys_*.c $(OMCID_PLAT)/*.c))
OMCID_INC      += -Iplat
OMCID_SYS_SRC  += src/common/omng_yield.c
OMCID_SYS_SRC  += src/common/omng_env.c
OMCID_HOOK_SRC := $(OMCID_DIR)/omcid_hook.c
OMCID_SYS_SRC  += $(OMCID_HOOK_SRC)
OMCID_DET_SRC  := src/omcid/pol/pol_det.c src/omci_ngd/ngd_pure.c
OMCID_SYS_SRC  += $(OMCID_DET_SRC)
OMCID_INC      += -Isrc/omci_ngd -Isrc/common
OMCID_INC      += -DGK_NO_TEXTS
OMCID_MAIN_SRC := $(OMCID_DIR)/omcid_main.c
OMCID_SVC_SRC  := $(OMCID_DIR)/omcid_svc.c $(OMCID_DIR)/omcid_place.c $(OMCID_DIR)/omcid_overlay.c src/common/omng_intent.c
OMCID_PURE_SRC := $(sort $(filter-out $(OMCID_SYS_SRC) $(OMCID_MAIN_SRC) $(OMCID_SVC_SRC),$(wildcard $(OMCID_DIR)/omcid_*.c $(OMCID_PLAT)/omcid_*.c)))
OMCID_PURE_SRC += $(OMCID_SVC_SRC)
OMCID_PURE_SRC += $(OMCID_PLAN_SRC)
OMCID_PURE_SRC += src/common/omng_status.c
OMCID_PURE_SRC += src/common/omng_soe.c
OMCID_PURE_SRC += src/uboot_inspect/ui_hash.c
OMCID_PURE_SRC += src/config_onu/co_pure.c
OMCID_PURE_SRC += src/common/gpon_keys.c src/common/gpon_keys_table.c src/sfp_i2c/sfp_img.c
OMCID_PURE_SRC += src/common/omng_prof_rows.c
OMCID_PURE_SRC += src/common/omng_draft.c
OMCID_PURE_SRC += src/common/omng_line.c
OMCID_PURE_SRC += src/config_onu/co_inflate.c
OMCID_PURE_SRC += src/common/omng_oltimg.c
OMCID_GLUE_DIR  := $(OMCID_DIR)/sysglue
OMCID_GLUE_SRC  := $(OMCID_GLUE_DIR)/uci_glue.c $(OMCID_GLUE_DIR)/ubus_glue.c
TARGET_STAGING  ?= $(firstword $(patsubst %/usr/include/libubus.h,%,$(wildcard $(STAGING_DIR)/usr/include/libubus.h \
                     $(abspath $(TOOLCHAIN)/../target-mips_24kc_musl)/usr/include/libubus.h \
                     $(STAGING_DIR)/target-mips_24kc_musl/usr/include/libubus.h)))
OMCID_GLUE_CHK  = @test -n "$(TARGET_STAGING)" || { echo "omcid: no target staging dir with usr/include/libubus.h (STAGING_DIR=$(STAGING_DIR) TOOLCHAIN=$(TOOLCHAIN)): set TARGET_STAGING" >&2; exit 2; }
OMCID_GLUE_FL   := -isystem $(TARGET_STAGING)/usr/include
OMCID_GLUE_LIBS := -L$(TARGET_STAGING)/usr/lib -Wl,-rpath-link,$(TARGET_STAGING)/usr/lib -luci -lubus -lubox
# a dynamic program: LDSTATIC without -static (-static-libgcc keeps the 64-bit division helpers in the binary: no
# libgcc_s.so.1 of ours, the libraries NEED their own)
LDDYN           := $(filter-out -static,$(LDSTATIC))

OMCID_SRC   := $(OMCID_MAIN_SRC) $(OMCID_SYS_SRC) $(OMCID_PURE_SRC) $(OMCID_GLUE_SRC)
OMCID_OBJS  := $(patsubst %.c,$(BM)/omcidobj/%.o,$(OMCID_SRC))
OMCID_CC     = $(CC) $(STATICFL) $(2) $(OMCID_INC) $(OMCID_GLUE_FL) -c $(1) -o $@
$(BM)/omcidobj/%.o: %.c
	$(OMCID_GLUE_CHK)
	@mkdir -p $(dir $@)
	$(call OMCID_CC,$<)
$(BL)/omcidobj/%.o: %.c
	$(OMCID_GLUE_CHK)
	@mkdir -p $(dir $@)
	$(call OMCID_CC,$<,$(LTO_FL))
$(BM)/omcid: $(patsubst $(BM)/%,$(REL)/%,$(OMCID_OBJS)) $(REL)/libng.a
	$(OMCID_GLUE_CHK)
	$(CC) $(STATICFL) $(LDDYN) $(LTO_LD) -o $@ $(patsubst $(BM)/%,$(REL)/%,$(OMCID_OBJS)) $(REL)/libng.a $(OMCID_GLUE_LIBS)

$(BM)/omcid.stripped: $(BM)/omcid
	$(STRIP) -o $@ $<
