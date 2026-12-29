#!/usr/bin/env python3
"""An update keeps what a person set only while the names stay: never rename or remove one of these, only add."""
import pathlib
import re

root = pathlib.Path(__file__).resolve().parent.parent
# Tile options, kept in the screen's layout in Tessera under these ids.
OPTIONS = """washer_status washer_power dryer_status dryer_power running_w prices nordpool_entry markup vat wash_hours
wash_kwh dry_hours dry_kwh wash_hours_from dry_hours_from wash_kwh_from dry_kwh_from day_from day_to night max_wait
timer_start timer_dry done_popup""".split()
# Settings on the screen, restored by ESPHome under the entity's name.
SETTINGS = ["Wasmoment language", "Wasmoment tile look"]

ids = set(re.findall(r"\bid: (\w+)", (root / "tessera-plugin.yaml").read_text()))
missing = [o for o in OPTIONS if o not in ids]
plugin = (root / "plugin.yaml").read_text()
missing += [n for n in SETTINGS if f'name: "{n}"' not in plugin]
assert not missing, f"an update would lose these: {missing}"
print("ok")
