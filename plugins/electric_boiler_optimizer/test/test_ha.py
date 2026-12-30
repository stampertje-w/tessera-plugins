"""The cost package's tally, run over two simulated days with plain jinja2 (stand-ins for Home Assistant)."""
import ast
import datetime as dt
from pathlib import Path

import jinja2
import yaml

HA = Path(__file__).resolve().parent.parent / "ha"
control = yaml.safe_load((HA / "boiler_control.yaml").read_text())
costs = yaml.safe_load((HA / "boiler_costs.yaml").read_text())
assert len(control["automation boiler_optimizer"]) == 5

env = jinja2.Environment(extensions=["jinja2.ext.do"])
env.tests["is_number"] = env.filters["is_number"] = lambda v: str(v).replace(".", "", 1).isdigit()
tally = env.from_string(costs["template"][0]["sensor"][0]["attributes"]["d"])

states = {"input_datetime.boiler_dag_vanaf": "07:00:00", "input_datetime.boiler_nacht_vanaf": "23:00:00",
          "input_number.boiler_dagtarief": "0.30", "input_number.boiler_nachttarief": "0.30"}


def run(price_of, use_at):
    d, meter = None, 100.0
    start = dt.datetime(2026, 12, 7)  # a Monday
    for step in range(2 * 288 + 1):
        now = start + dt.timedelta(minutes=5 * step, seconds=30)
        meter += use_at((now - dt.timedelta(minutes=5)))
        states["sensor.boiler_energy"] = f"{meter:.3f}"
        states["sensor.electricity_price"] = str(price_of(now))
        this = type("T", (), {"attributes": type("A", (), {"d": d})()})() if d else None
        context = dict(states=states.get, now=lambda: now, is_state=lambda e, v: states.get(e) == v)
        if this:
            context["this"] = this
        d = ast.literal_eval(tally.render(**context).strip())
    zonder = d["geen"] + (d["kwh"] * d["wp"] / d["w"] if d["w"] else 0)
    vast = d["vast"] + (d["kwh"] * d["wf"] / d["w"] if d["w"] else 0)
    return d["slim"], zonder, vast


# one price all day: 2 kWh a day, so steering saves nothing and the fixed contract differs by its tariff only
slim, zonder, vast = run(lambda t: 0.20, lambda t: 1.0 if t.hour == 3 and t.minute < 10 else 0.0)
assert abs(slim - 0.80) < 1e-6 and abs(zonder - 0.80) < 0.01 and abs(vast - 1.20) < 0.01, (slim, zonder, vast)

# cheap nights: heating at 03:00 is cheaper than the same use spread the uncontrolled way
slim, zonder, vast = run(lambda t: 0.10 if t.hour < 6 else 0.40, lambda t: 1.0 if t.hour == 3 and t.minute < 10 else 0.0)
assert slim < zonder and abs(vast - 1.20) < 0.01, (slim, zonder, vast)
print("ok")
