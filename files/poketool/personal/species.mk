SPECIES_JSON     := files/poketool/personal/species.json
SPECIES_TEMPLATE := files/poketool/personal/species.json.txt
PERSONAL_NARC    := files/poketool/personal/personal.narc

$(PERSONAL_NARC): $(SPECIES_JSON) $(SPECIES_TEMPLATE) lib/include/nitro/fx/fx_const.h | include/global.h
	$(JSONPROC) $(SPECIES_JSON) $(SPECIES_TEMPLATE) $(@:.narc=.c)
	$(WINE) $(MWCC) $(MWCFLAGS) -c -o $(@:.narc=.o) $(@:.narc=.c)
	$(O2NARC) -n $(@:.narc=.o) $@ -p 0
	@$(RM) $(@:.narc=.o) $(@:.narc=.c)
