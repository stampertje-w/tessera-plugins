#!/usr/bin/env python3
"""Writes components/electric_boiler_optimizer/texts.h from translations/, for the Language setting. Run it after a text
changed."""
import json
import pathlib
import re

root = pathlib.Path(__file__).parent
component = root / "components/electric_boiler_optimizer"
langs = [json.loads((root / f"translations/{l}.json").read_text())["screen"] for l in ("en", "nl", "de")]
assert all(set(t) == set(langs[0]) for t in langs), "the languages do not have the same texts"

# Every key the code names has a text.
code = (component / "ui.cpp").read_text()
used = set(re.findall(r'\btr\("(\w+)"\)', code))
used |= set(re.findall(r'"((?:tab|col|sum|help|set|week|history)_\w+)"', code))
assert not used - set(langs[0]), f"no text for: {sorted(used - set(langs[0]))}"


def c(text):
    return json.dumps(text, ensure_ascii=False)


rows = "".join("    {%s},\n" % ", ".join(c(v) for v in [k] + [t[k] for t in langs]) for k in langs[0])
(component / "texts.h").write_text(
    "#pragma once\n// Written by make_texts.py, do not edit: key, English, Dutch, German.\n"
    "namespace esphome::electric_boiler_optimizer {\nstatic const char *const TEXTS[][4] = {\n" + rows +
    "};\n}  // namespace esphome::electric_boiler_optimizer\n")
print("texts.h written,", len(langs[0]), "texts")
