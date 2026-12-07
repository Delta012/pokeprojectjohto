WAZA_TBL_NARC  := files/poketool/waza/waza_tbl.narc
MOVES_JSON     := files/poketool/waza/moves.json
MOVES_CSV      := files/poketool/waza/moves.csv
MOVES_MANIFEST := files/poketool/waza/moves.txt

$(WAZA_TBL_NARC): MANIFEST = $(MOVES_MANIFEST)

$(WAZA_TBL_NARC): %.narc: $(MOVES_CSV) $(MOVES_MANIFEST) $$(csvdep)
	$(CSV2BIN) compile $< $@ $(MANIFEST) $(CSV2BINFLAGS)

$(MOVES_CSV): $(MOVES_JSON) $(MOVES_MANIFEST)
	python3 $(TOOLSDIR)/json2csv/json2csv.py $(MOVES_MANIFEST) $< $@
