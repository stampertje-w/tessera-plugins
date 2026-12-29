#!/usr/bin/env python3
"""Writes components/wasmoment/texts.h from translations/, for the Language setting. Run it after a text changed."""
import json
import pathlib

root = pathlib.Path(__file__).parent
langs = [json.loads((root / f"translations/{l}.json").read_text())["screen"] for l in ("en", "nl", "de")]
assert all(set(t) == set(langs[0]) for t in langs), "the languages do not have the same texts"
rows = "".join("    {%s},\n" % ", ".join(json.dumps(v, ensure_ascii=False) for v in [k] + [t[k] for t in langs])
               for k in langs[0])
(root / "components/wasmoment/texts.h").write_text(
    "#pragma once\n// Written by make_texts.py, do not edit: key, English, Dutch, German.\n"
    "namespace esphome::wasmoment {\nstatic const char *const TEXTS[][4] = {\n" + rows + "};\n}  // namespace esphome::wasmoment\n")
