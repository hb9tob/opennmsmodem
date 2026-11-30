# Minimal Sphinx Makefile for the opennmsmodem manual.
SPHINXOPTS ?=
SPHINXBUILD ?= python3 -m sphinx
SOURCEDIR = .
BUILDDIR = _build

.PHONY: help html html-es html-all gettext update-es clean linkcheck

help:
	@$(SPHINXBUILD) -M help "$(SOURCEDIR)" "$(BUILDDIR)" $(SPHINXOPTS)

html:
	$(SPHINXBUILD) -b html $(SPHINXOPTS) "$(SOURCEDIR)" "$(BUILDDIR)/html"

html-es:
	$(SPHINXBUILD) -b html -D language=es $(SPHINXOPTS) "$(SOURCEDIR)" "$(BUILDDIR)/html-es"

# Both languages side by side, laid out as on Read the Docs (html-all/en, html-all/es, landing page).
html-all:
	$(SPHINXBUILD) -b html $(SPHINXOPTS) "$(SOURCEDIR)" "$(BUILDDIR)/html-all/en"
	$(SPHINXBUILD) -b html -D language=es $(SPHINXOPTS) "$(SOURCEDIR)" "$(BUILDDIR)/html-all/es"
	cp _root/index.html "$(BUILDDIR)/html-all/index.html"

# Refresh the Spanish catalogues after the English text changed (needs sphinx-intl).
update-es:
	$(SPHINXBUILD) -b gettext $(SPHINXOPTS) "$(SOURCEDIR)" "$(BUILDDIR)/gettext"
	sphinx-intl update -p "$(BUILDDIR)/gettext" -l es

linkcheck:
	$(SPHINXBUILD) -b linkcheck $(SPHINXOPTS) "$(SOURCEDIR)" "$(BUILDDIR)/linkcheck"

clean:
	rm -rf "$(BUILDDIR)" api/generated
