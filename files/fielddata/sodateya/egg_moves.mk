EGG_MOVES_NARC     := files/fielddata/sodateya/kowaza_list.narc
EGG_MOVES_JSON     := files/fielddata/sodateya/egg_moves.json
EGG_MOVES_TEMPLATE := files/fielddata/sodateya/egg_moves.json.txt

$(EGG_MOVES_NARC): $(EGG_MOVES_JSON) $(EGG_MOVES_TEMPLATE)
	$(JSONPROC) $^ $(@:.narc=.c)
	$(WINE) $(MWCC) $(MWCFLAGS) -c -o $(@:.narc=.o) $(@:.narc=.c)
	$(O2NARC) $(@:.narc=.o) $@ -n -p 0x00
	@$(RM) $(@:.narc=.o) $(@:.narc=.c)

$(EGG_MOVES_JSON): | $(WORK_DIR)/include/global.h
