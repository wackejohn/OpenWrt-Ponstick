# SPDX-License-Identifier: GPL-2.0-only
# the soft platform's forwarders on a command line (soft_main.c): a plan in, frames through it, or its flows in words
SOFT_SRC := plat/soft/soft_main.c plat/soft/soft.c plat/soft/soft_flow.c plat/soft/soft_frame.c plat/plan/plan_room.c plat/plan/plan_fold.c lib/json/json.c lib/str/str.c
$(BH)/plan_soft: $(SOFT_SRC)
	@mkdir -p $(BH)
	$(HOSTCC) -std=gnu11 -O1 -g $(WARN) $(if $(SAN),-fsanitize=address$(COMMA)undefined) -Ilib -o $@ $(SOFT_SRC)
