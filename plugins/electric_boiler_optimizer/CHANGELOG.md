## 0.4.0

- The screen only shows. Planning, switching and counting moved to Home Assistant: `ha/boiler_control.yaml` and `ha/boiler_costs.yaml`.
- The card has two pages, Now and Costs; boost, smart control and the contract are set in Home Assistant.
- Now shows the tank level and shower minutes, last run and the legionella plan, when Home Assistant has them.
- Costs are counted from the day the cost package is installed.
- Nord Pool planning is gone for now: the control package uses Tibber.

## 0.3.0

- First public version.
- Plans the boiler on the cheapest quarters (Tibber or Nord Pool), with evening and night buffers, a weekly legionella
  run and a boost.
- A tile and a full screen: status, next run, today's prices with the planned quarters, the last 24 hours.
- Cost table over 7, 30 or 90 days: cost, without control, fixed contract.
- Fixed contract with its own day and night price and times.
- English, Dutch and German.
- A blueprint as safety net.
