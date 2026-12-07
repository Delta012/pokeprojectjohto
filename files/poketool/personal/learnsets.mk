WOTBL_NARC         := files/poketool/personal/wotbl.narc
LEARNSETS_JSON     := files/poketool/personal/learnsets.json
LEARNSETS_CSV      := files/poketool/personal/learnsets.csv
LEARNSETS_MANIFEST := files/poketool/personal/learnsets.txt

$(WOTBL_NARC): MANIFEST = $(LEARNSETS_MANIFEST)

$(WOTBL_NARC): %.narc: $(LEARNSETS_CSV) $(LEARNSETS_MANIFEST) $$(csvdep)
	$(CSV2BIN) compile $< $@ $(MANIFEST) $(CSV2BINFLAGS)

$(LEARNSETS_CSV): $(LEARNSETS_JSON) $(LEARNSETS_MANIFEST)
	python3 $(TOOLSDIR)/learnsets2csv/learnsets2csv.py $(LEARNSETS_MANIFEST) $< $@ $(WORK_DIR)/include
