# Drives ha/washer_forecast.yaml through made-up washes, as Home Assistant would render it.
# Run: uv run --with jinja2,pyyaml python test/test_ha.py
import pathlib

import yaml
from jinja2.nativetypes import NativeEnvironment

here = pathlib.Path(__file__).parent
block = yaml.safe_load((here / "../ha/washer_forecast.yaml").read_text())["template"][0]
env = NativeEnvironment()
sensor = {"attr": {}, "state": 0, "now": 1_800_000_000, "w": 0}
env.globals.update(
    now=lambda: sensor["now"],
    as_timestamp=lambda v: v,
    states=lambda e: str(sensor["w"]),
    state_attr=lambda e, a: sensor["attr"].get(a),
)


def tick(w, now):
    sensor.update(w=w, now=now)
    ctx = {}
    for name, value in block["variables"].items():
        ctx[name] = env.from_string(value).render(**ctx) if isinstance(value, str) and "{" in value else value
    s = block["sensor"][0]
    sensor["state"] = env.from_string(s["state"]).render(**ctx)
    sensor["attr"] = {k: env.from_string(v).render(**ctx) for k, v in s["attributes"].items()}


# Minutes of (watt, minutes): heat, wash, rinse spin, wash, rinse spin, last spin, off.
PROGRAM = [(2000, 15), (100, 20), (400, 2), (100, 10), (400, 2), (100, 10), (500, 6), (60, 3), (1, 30)]


def wash(start, seen=None):
    t = start
    for watt, minutes in PROGRAM:
        for _ in range(minutes * 2):  # a plug that reports every 30 seconds
            tick(watt, t)
            if seen is not None:
                seen.append(((t - start) / 60, dict(sensor["attr"])))
            t += 30


first = []  # the last spin reads as "spinning" until it has lasted final_min
wash(1_800_000_000, first)
assert sensor["attr"]["runs"] == 1 and sensor["attr"]["run"] is None
assert sensor["attr"]["phase"] == "idle" and sensor["attr"]["eta_at"] is None
assert abs(sensor["state"] - 68 / 60) < 0.05, sensor["state"]
assert all(a["eta_at"] is None for m, a in first if m < 60), "no forecast without history"
phases = [a["phase"] for _, a in first]
order = [p for i, p in enumerate(phases) if i == 0 or p != phases[i - 1]]
assert order == ["heating", "washing", "spinning", "rinsing", "spinning", "rinsing", "spinning", "final_spin", "probably_done", "idle"], order

for i in range(1, 6):
    seen = []
    wash(1_800_000_000 + i * 86400, seen)
assert sensor["attr"]["runs"] == 6
start = 1_800_000_000 + 5 * 86400
for minute, a in seen:
    if 5 <= minute <= 60:
        assert abs((a["eta_at"] - start) / 60 - 68) <= 3, (minute, a)
        assert a["earliest_at"] <= a["eta_at"] <= a["latest_at"]
assert dict(seen)[30]["confidence"] == "reliable", dict(seen)[30]

# An unavailable plug leaves what was learned and the run alone.
tick("unavailable", 1_800_000_000 + 9 * 86400)
assert sensor["attr"]["runs"] == 6 and sensor["attr"]["run"] is None
print("ok")
