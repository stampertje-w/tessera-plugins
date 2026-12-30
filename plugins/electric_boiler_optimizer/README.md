# Electric boiler optimizer

![Electric boiler optimizer](store.png)

For an electric hot water boiler on a smart plug. **Home Assistant does all the work**: it heats on the cheapest
quarters of a Tibber contract, keeps the weekly legionella run and counts the costs. The
[Tessera](https://github.com/MaxGramser/homeassistant_espscreen) screen **only shows** it: status, next run, and per
day what the boiler cost, against no control and against a fixed contract of your own.

**Version 0.4.0, beta.** Read [Safety](#safety) first.

## What you need

| Thing | Needed? | What it is for |
|---|---|---|
| Home Assistant with the **recorder** on (it is by default) | Yes | The automations and the history |
| A **smart plug or relay with power and energy metering**, rated for your boiler's watts (often 2000 W, continuous) | Yes | Switching, seeing when it heats, counting kWh |
| The **Tibber** integration | For the control | Prices to plan on |
| A sensor with the current price per kWh | For the costs | What each kWh cost |
| A screen with [Tessera](https://github.com/MaxGramser/homeassistant_espscreen) | For the screen | Shows it all |

There are two files for Home Assistant, in [`ha/`](ha):

- [`boiler_control.yaml`](ha/boiler_control.yaml): the helpers and automations that run the boiler. Its texts on the
  screen (next run, legionella plan) are in Dutch.
- [`boiler_costs.yaml`](ha/boiler_costs.yaml): the cost comparison. It switches nothing.

**Already have your own boiler automation?** Install only the cost file. Two controls on one plug fight each other.

## Set up, from nothing

1. **The plug.** Add it to Home Assistant and put the boiler on it. Under **Settings > Devices & services > Entities**
   rename its entities to `switch.boiler`, `sensor.boiler_power` (W) and `sensor.boiler_energy` (kWh, a counter that
   only goes up).
2. **Prices.** Add **Tibber** under **Settings > Devices & services > Add integration**.
3. **Packages.** Add this to `configuration.yaml` (once), and make the folder `/config/packages`:

   ```yaml
   homeassistant:
     packages: !include_dir_named packages
   ```

4. **The two files.** Download them from [`ha/`](ha) into `/config/packages/`. In `boiler_costs.yaml` change the
   price sensor on the line marked `<-` (and the kWh counter, if you did not rename it).
5. **Restart** Home Assistant.
6. **Set the values** under **Settings > Devices & services > Helpers**, names starting with *Boiler*:
   total hours `3`, evening buffer `1`, night extra `1`, legionella block `3`; day tariff, night tariff (EUR per kWh,
   taxes included) and from what time each runs.
7. **The screen.** In Tessera open **Plugins**, choose **Add with a link** and paste
   `https://github.com/stampertje-w/tessera-plugins/tree/main/plugins/electric_boiler_optimizer`. Add it to your screen,
   fill in the switch, power sensor and energy sensor, build the firmware and put the **Boiler** tile on a page.
8. **Safety net (recommended).** Import the blueprint below.

Boost and holiday are the toggles **Boiler boost** and **Boiler vakantie** (with **Boiler vakantie terug** for the
return date): put them on any dashboard.

## Safety net blueprint

If something goes wrong while the plug is off (a disabled or broken automation), the boiler stays off. This
automation turns the plug back on after it has been off too long.

[![Import the blueprint](https://my.home-assistant.io/badges/blueprint_import.svg)](https://my.home-assistant.io/redirect/blueprint_import/?blueprint_url=https%3A%2F%2Fgithub.com%2Fstampertje-w%2Ftessera-plugins%2Fblob%2Fmain%2Fplugins%2Felectric_boiler_optimizer%2Fblueprints%2Fboiler_safety_net.yaml)

Or in **Settings > Automations & scenes > Blueprints > Import blueprint**, paste
`https://github.com/stampertje-w/tessera-plugins/blob/main/plugins/electric_boiler_optimizer/blueprints/boiler_safety_net.yaml`.
Then make an automation from it and choose your boiler switch.

## How it plans

- A heating day runs from 06:00 to 06:00.
- The **total hours** are the cheapest quarters. Of it, the **evening buffer** is taken between 06:00 and 18:00, the rest
  between 14:00 and 06:00. The **night extra** comes on top, between 03:00 and 06:00.
- **Legionella:** once in 7 days the tank is heated until the thermostat stops it and held on 20 minutes. From day 3 a
  block is planned, unless the weather forecast (`weather.forecast_home`, optional) makes a later day likely cheaper.
- **Boost** heats until the tank is full, at most 4 hours. Without prices the plug stays on.
- "Full" is seen from the power: below 100 W while the plug is on.

## How the costs are counted

Home Assistant counts from the day the cost file is installed; there is no history from before.

| Column | |
|---|---|
| Cost | Each 5 minutes' kWh times the price of then |
| No control | The day's kWh spread as an unsteered boiler on its thermostat would (an **assumed** pattern: morning and evening; change it in `boiler_costs.yaml`), at the dynamic prices |
| Fixed | That same spread on your fixed day and night price |
| vs fixed | Cost minus Fixed; below zero is cheaper |

On the screen, tap a row for kWh, the average price, and the difference split into *contract* and *control*. Standing
charges and network costs are left out. Today can lag an hour.

## Safety

- Keep the boiler's own thermostat at **60 °C or higher**. The plugin only controls the power; it cannot measure the
  water temperature. It does not replace your thermostat, pressure relief valve or the maker's instructions.
- Check that the plug or relay is rated for the boiler's continuous load. Many plugs are not.

## Good to know

- Not tried as a whole yet: the packages have not been loaded in a fresh Home Assistant, and the screen has only been
  rendered on Tessera's plugin bench, not on a real screen. Watch it for the first days.
- A restart of Home Assistant keeps the tally; a new install first heats until the tank is full.
- The screen shows the tank level and shower minutes if `sensor.boiler_vulgraad` and `sensor.boiler_douchminuten_over`
  exist; the files here do not make them.
- Not in this version: Nord Pool planning.

## License

Copyright (C) 2026 stampertje-w. [AGPL-3.0-or-later](LICENSE): free to use and change; whoever passes it on, sold or
not, gives the source along under the same license.
