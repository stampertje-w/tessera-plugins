#!/usr/bin/env python3
"""An update keeps what a person set only while the names stay: never rename or remove one of these, only add."""
import pathlib
import re

root = pathlib.Path(__file__).resolve().parent.parent
# Since 0.4.0, where the screen became display only and its own settings moved to Home Assistant.
# What a person chose when adding the plugin.
INPUTS = "boiler_switch boiler_power boiler_energy".split()
# Settings on the screen, restored by ESPHome under the entity's name.
SETTINGS = ["language"]

ids = set(re.findall(r"\bid: (\w+)", (root / "tessera-plugin.yaml").read_text()))
missing = [o for o in INPUTS if o not in ids]
plugin = (root / "plugin.yaml").read_text()
missing += [n for n in SETTINGS if not re.search(rf'name: "Boiler {n}"', plugin)]
assert not missing, f"an update would lose these: {missing}"
print("ok")
