WAZA_OSHIE_DIR       := files/fielddata/wazaoshie
WAZA_OSHIE_BIN       := $(WAZA_OSHIE_DIR)/waza_oshie.bin
TUTOR_MOVES_JSON     := $(WAZA_OSHIE_DIR)/tutor_moves.json
TUTOR_MOVES_TEMPLATE := $(WAZA_OSHIE_DIR)/tutor_moves.json.txt

$(WAZA_OSHIE_BIN): $(TUTOR_MOVES_JSON) $(TUTOR_MOVES_TEMPLATE)
	$(JSONPROC) $^ $(@:.bin=.s)
	$(WINE) $(MWAS) -DPM_ASM $(MWASFLAGS) -o $(@:.bin=.o) $(@:.bin=.s)
	$(OBJCOPY) -O binary $(@:.bin=.o) $@
	@$(RM) $(@:.bin=.o) $(@:.bin=.s)

FS_RULE_OVERRIDES += $(WAZA_OSHIE_BIN)
