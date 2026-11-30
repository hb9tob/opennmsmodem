# opennmsmodem manual

The manual of opennmsmodem in Sphinx format, published on Read the Docs (the build is configured in
`../.readthedocs.yaml`). Theme: [Breeze](https://pypi.org/project/sphinx-breeze-theme/).

## Build it locally

```sh
cd documentation
python3 -m venv .venv && . .venv/bin/activate
pip install -r requirements.txt
make html                       # output in _build/html
```

Open `_build/html/index.html` in a browser.

## Languages

The manual is written in English and translated into Spanish with Sphinx's gettext support. The Spanish text lives in
`locale/es/LC_MESSAGES/` (one `.po` file per page, same path as the page).

```sh
make html-es                    # Spanish only, output in _build/html-es
make html-all                   # both languages and the landing page, laid out as on Read the Docs
```

`make html-all` produces `_build/html-all/{en,es}/` and a small chooser page at `_build/html-all/index.html`. The language
links of the two start pages (`../es/`, `../en/`) work in that layout and on Read the Docs.

Read the Docs builds both languages from one project: `../.readthedocs.yaml` replaces the default build with `html/en`,
`html/es` and `_root/index.html` in a `post_build` job.

### Changing the text

1. Edit the English `.rst` files.
2. Run `pip install sphinx-intl` once, then `make update-es`. New and changed sentences appear in the `.po` files with an
   empty `msgstr` (changed ones are marked `fuzzy`).
3. Fill in the `msgstr` of those entries. Keep the inline markup (` ``literals`` `, `:ref:`, `:doc:`, `**bold**`) exactly as
   in the `msgid`; Sphinx warns about references that do not match.
4. Build with `make html-es` and check the warnings. An entry without a translation shows the English text, so the Spanish
   manual never has holes.

Commands, option names, file names, host protocol lines and quotations of program output stay in English in both
languages; the C API reference (`api/generated/`) is generated from the English header comments and is the same in both.

### Figures and screenshots per language

Every figure is a real image (SVG diagram or PNG screenshot), never text art, and each language has its own copy with the
text of that language. The Spanish copy sits next to the English one with `.es` before the extension
(`diagram_tx_chain.svg` / `diagram_tx_chain.es.svg`, `gui_hf_connected.png` / `gui_hf_connected.es.png`). The `.rst` files
name only the English file; Sphinx picks the `.es` one when the manual is built with `-D language=es`
(`figure_language_filename` in `conf.py`). A figure with no `.es` copy shows the English one.

* **Diagrams** are generated: `python3 tools/gen_diagrams.py` rewrites every `diagram_*.svg` and `diagram_*.es.svg`. Edit the
  texts of both languages in that script.
* **Screenshots** are taken from the real console window of `gui/`, once with the English interface and once with the
  Spanish one: `python3 tools/take_screenshots.py en|es DIR` (needs an X display such as Xvfb, tkinter, Pillow and,
  optionally, CustomTkinter) builds the window, plays a scripted modem session into it and grabs the frames.
* `python3 tools/annotate_gui.py en|es DIR` copies the frames into `_images/`, adds the numbered markers to the overview
  and cuts the settings dialog into its sections.

## Layout

| Path | Content |
|---|---|
| `index.rst` | Landing page and the navigation (one `toctree` per sidebar caption) |
| `getting-started/` | What it is, features, how it works, quick start, building |
| `gui/` | The operator console: windows, sessions, displays, settings, menus, scale and language |
| `operating/` | Running, command line, configuration, audio, PTT, modes, host interface, services |
| `protocol/` | Speed levels, frames, ARQ, compression, KISS/AX.25, registered speeds |
| `internals/` | Source tree, radio interfaces, embedding, design notes, ports |
| `testing/` | Unit tests, interoperability bench, full test plan |
| `reference/` | Security, troubleshooting, glossary, protocol specifications, legal |
| `api/` | The C API reference; `api/generated/` is created at build time and is not committed |
| `_images/` | Diagrams (SVG) and screenshots of the GUI (PNG), one copy per language (`*.es.*` for Spanish) |
| `locale/es/` | Spanish translation (gettext catalogues) |
| `_root/index.html` | Language chooser published at the root of the Read the Docs site |
| `tools/gen_diagrams.py` | Generates the SVG diagrams in English and Spanish |
| `_static/` | Logo and style sheet of the manual |
| `tools/take_screenshots.py` | Takes the GUI screenshots from the real console window (one run per language) |
| `tools/annotate_gui.py` | Copies the screenshots into `_images/`, adds the numbered markers and cuts the settings dialog into sections |
| `tools/gen_api.py` | Generates the C API pages from the Doxygen-style comments of the headers |

## Screenshots

The pictures in `_images/` are screenshots of the real console window of `gui/` (the code of `gui/opennmsmodem_gui.py`),
fed with the lines of a scripted modem session. Call signs in the pictures are placeholders. To refresh them:

```sh
Xvfb :77 -screen 0 2560x1600x24 &
for l in en es; do
    DISPLAY=:77 python3 tools/take_screenshots.py $l /tmp/shots_$l
    python3 tools/annotate_gui.py $l /tmp/shots_$l
done
python3 tools/gen_diagrams.py
```

## Writing rules

* English is the source language, one sentence per idea; commands, options and file names in double backquotes.
* Every statement about behaviour must match the sources: the program and its tests are the reference.
* Add new pages to the `toctree` of `index.rst`.
