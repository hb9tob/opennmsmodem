# Sphinx configuration for the opennmsmodem manual.
#
# Build locally:   pip install -r requirements.txt && make html
# Read the Docs:   see ../.readthedocs.yaml

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(HERE, "tools"))

project = "opennmsmodem"
author = "opennms_group"
copyright = "2026, opennms_group, MIT License"
release = "0.1.5"
version = "0.1"

extensions = [
    "sphinx.ext.todo",
    "sphinx.ext.githubpages",
    "sphinx_copybutton",
]

templates_path = []
exclude_patterns = [
    "_build",
    "_root",
    "tools",
    "README.md",
    "api/generated/index.rst",
    ".venv",
    "venv",
    "locale",
]
source_suffix = {".rst": "restructuredtext"}
master_doc = "index"
language = "en"
locale_dirs = ["locale/"]
figure_language_filename = "{root}.{language}{ext}"
gettext_compact = False
gettext_location = False
gettext_uuid = False
pygments_style = "default"
pygments_dark_style = "monokai"
highlight_language = "none"
numfig = True
today_fmt = "%Y-%m-%d"

html_theme = "breeze"
html_static_path = ["_static"]
html_css_files = ["custom.css"]
html_title = "opennmsmodem"
html_short_title = "opennmsmodem"
html_last_updated_fmt = "%Y-%m-%d"
html_favicon = "_static/logo.svg"
html_show_sourcelink = False

# Same Breeze configuration as the reference manual: no header tabs (the left sidebar shows the whole toctree, grouped by
# its captions), page actions on, and the logo in the top bar for both colour modes.
html_theme_options = {
    "default_mode": "auto",
    "header_tabs": False,
    "page_actions": True,
    "light_logo": "logo.svg",
    "dark_logo": "logo.svg",
}

# Languages of the switcher in the top bar: (code, native name). The trees are siblings: ``en/`` and ``es/``.
LANGUAGES = [("en", "English"), ("es", "Español")]

ogp_social_cards = {"enable": False}
copybutton_prompt_text = r"\$ |>>> "
copybutton_prompt_is_regexp = True


def _generate_api(app):
    """Regenerate the C API reference pages from the headers before reading sources."""
    import gen_api

    outdir = os.path.join(HERE, "api", "generated")
    gen_api.generate(ROOT, outdir)


def _config_inited(app, config):
    """Title of the browser tab: project name plus the language of the tree, as in the reference manual."""
    names = dict(LANGUAGES)
    config.html_title = "opennmsmodem — " + names.get(config.language, config.language)


def _inject_lang_switcher(app, pagename, templatename, context, doctree):
    """Point the language switcher at the same page of the sibling tree, at any nesting depth."""
    up = "../" * (pagename.count("/") + 1)
    langs = []
    for code, native in LANGUAGES:
        if code == app.config.language:
            langs.append((native, "#", code))
        else:
            langs.append((native, f"{up}{code}/{pagename}.html", code))
    context["languages"] = langs
    context["lang_link"] = lambda pattern: pattern


def setup(app):
    app.connect("builder-inited", lambda a: _generate_api(a))
    app.connect("config-inited", _config_inited)
    # priority above the theme's own handler so that these values replace the theme's
    app.connect("html-page-context", _inject_lang_switcher, priority=900)
