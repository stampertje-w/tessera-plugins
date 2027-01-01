# Wasmoment

![Wasmoment](store.png)

A [Tessera](https://github.com/MaxGramser/homeassistant_espscreen) plugin: washer and dryer on one tile, the cheapest
moment to wash, a reminder, and a message when the washing is done. The screen works out the moments itself.

## Set up

1. In Tessera open **Plugins**, choose **Add with a link** and paste
   `https://github.com/stampertje-w/tessera-plugins/tree/main/plugins/wasmoment`.
2. Add the plugin to your screen and build the firmware.
3. Put the **Wash moment** tile on a page and fill in its options (below). 3x3 or larger shows everything.

Nothing has to be made in Home Assistant first: a power sensor per machine is enough, plus a price integration.

## What you need

| Thing | Needed? | What it is for |
|---|---|---|
| A power sensor per machine (a smart plug with metering), or a status entity | Yes | Off, standby, running, done |
| The **Tibber** or **Nord Pool** integration | For prices | The best moments and the price graph |
| Screen allowed to perform actions (**Settings > Devices & services > ESPHome**, the screen's options; Tessera normally turns this on) | For timers | Starting and cancelling your timers |
| Two timer helpers | No | A notification on your phone |
| Four number helpers | No | Your own measured duration and energy |

### Status entity

Choose one only if you already have it (an `input_select`, `sensor`, `select` or `binary_sensor`). These states are
understood, in any case:

- running: `running`, `run`, `on`, `wash`, `washing`, `drying`, `draait`
- done: `done`, `finished`, `finish`, `complete`, `completed`, `end`, `klaar`
- off: `off`, `uit`
- anything else counts as standby

With only a power sensor, a machine runs above **Running above** (15 W) and is done after 5 minutes below it.

### Price source

- **Tibber**: add the Tibber integration and choose Tibber. Nothing else to fill in.
- **Nord Pool**: add the Nord Pool integration, choose Nord Pool and paste its config entry id (**Developer tools >
  Actions**, pick `nordpool.get_prices_for_date`, choose your entry, switch to YAML mode and copy `config_entry`). Fill
  in **Markup per kWh** (cents) and **VAT**.

Amounts are always shown in euros (€). Prices in another currency are not converted.

### Timer helpers (optional)

Under **Settings > Devices & services > Helpers > Create helper > Timer** make two timers, for example
`timer.wash_start` and `timer.wash_dryer`, with **Restore** on. Choose them as **Timer for the wash reminder** and
**Timer for the dryer reminder**. **Remind me** starts them: the first ends 10 minutes before a day wash, the second when
the dryer should start. A night wash starts no first timer, as you set it on the machine right away.

A timer only counts down; this automation sends the message:

```yaml
alias: Wash reminders
triggers:
  - trigger: event
    event_type: timer.finished
    event_data:
      entity_id: timer.wash_start
    id: wash
  - trigger: event
    event_type: timer.finished
    event_data:
      entity_id: timer.wash_dryer
    id: dryer
actions:
  - action: notify.mobile_app_your_phone
    data:
      message: >-
        {{ 'The cheapest wash starts in 10 minutes.' if trigger.id == 'wash' else 'Good moment to start the dryer.' }}
```

Change `notify.mobile_app_your_phone` to your own phone's action.

### Number helpers (optional)

Without them the tile uses the fixed values **Wash takes / uses** and **Drying takes / uses**. To use your own
measurements, make **Number** helpers (or choose existing sensors) for wash hours, wash kWh, drying hours and drying kWh,
and pick them in the four **... from entity** options. Hours are decimal (1.5 is an hour and a half). The plugin only
reads them: fill them in yourself or with your own automation.

## Phase and learned end time (optional)

With a forecasting sensor the tile shows, while washing, the phases (heating, washing, rinsing, spinning) with the
running one in blue, and when the whole wash is ready: "ready ~14:32", with the margin and how sure underneath. A
finished wash shows one green bar. A tile without room for the bar says it in words: "Spinning · ready ~14:32".

**Install** [`ha/washer_forecast.yaml`](ha/washer_forecast.yaml). All it needs is a power sensor on the washing machine.

1. Have packages on in `configuration.yaml`: `homeassistant:` with `packages: !include_dir_named packages`.
2. Copy the file to `config/packages/` and change `sensor.washing_machine_power` in it to your sensor.
3. Restart Home Assistant. In the tile's options choose **Washer forecast** at **Wash duration from**.

It learns from your own washes: no forecast for the first one, and "reliable" needs at least five alike. Its value is
your usual wash duration, which the tile also uses to plan. Programs without a long last spin (delicates, quick wash)
stay rough. The thresholds under `cfg` were set on one machine, so no accuracy is promised for yours.

**Your own sensor** works too: a state in hours, and the attributes `phase` (`heating`, `washing`, `spinning`,
`rinsing`, `final_spin`, `probably_done`, `idle`), `confidence` (`rough`, `fair`, `reliable`) and `eta_at`,
`earliest_at`, `latest_at` (seconds since 1970, or a date and time with its time zone). The Dutch words work as well.
The tile ignores an end time from before the wash began, or one more than five minutes past the latest.

## Tile options

| Option | Default | |
|---|---|---|
| Washer / Dryer: status entity, power sensor | | Leave the dryer empty if you have none |
| Price source | None | Without prices the tile shows the machines only |
| Wash takes / uses | 1.5 h / 1 kWh | |
| Drying takes / uses | 1.5 h / 1.5 kWh | |
| Wash by day from / until | 7 / 23 | Hours in which a day wash may start |
| Allow a night wash | On | Ready between 07:00 and 08:00 |
| Laundry may wait for the dryer | 3 h | |
| Message when washing is done | On | Turn off if your own automation already does this |

## Settings on the screen

In the screen's **Plugins** tab in Tessera, under Settings (no new build needed):

- **Language**: the screen's own, English, Nederlands or Deutsch. It covers the text on the tile, the full screen and the messages; the title bar and
  the option labels in the editor follow Tessera's language.
- **Look of the tile**: a box with the best moment, or a price timeline.

## Good to know

- Run on real hardware: the 10.1" Guition (JC8012P4A1). Only rendered, not tried on a device: CYD 2.8", Guition 4", Waveshare 4.3".
- An update keeps the options of your tiles and the settings on the screen.
- A reminder on the screen is lost when the screen restarts; a Home Assistant timer is not.
- Without a timer or a status that reaches the screen, a message only shows once the tile's page has been drawn.
- Nord Pool prices are bare market prices: fill in your markup and VAT.
- Nord Pool support has not been tried against a live account.

## License

Copyright (C) 2026 stampertje-w. [AGPL-3.0-or-later](LICENSE): free to use and change; whoever passes it on, sold or
not, gives the source along under the same license.
