# Wasmoment

![Wasmoment](store.png)

A [Tessera](https://github.com/MaxGramser/homeassistant_espscreen) plugin: washer and dryer on one tile, the cheapest
moment to wash, a reminder, and a message when the washing is done. The screen works out the moments itself.

## Set up

1. In Tessera open **Plugins**, choose **Add with a link** and paste
   `https://github.com/stampertje-w/tessera-plugins/tree/main/plugins/wasmoment`.
2. Add the plugin to your screen and build the firmware.
3. Put the **Wash moment** tile on a page and choose your entities.

Each machine needs a status entity or a power sensor. Prices come from the Tibber or Nord Pool integration; without one
the tile shows the machines only. Timers are optional: choose them if Home Assistant should also start a `timer` when you
ask to be reminded, for a phone notification of your own.

## Good to know

- A reminder on the screen is lost when the screen restarts; a Home Assistant timer is not.
- Without a timer or a status that reaches the screen, a message only shows once the tile's page has been drawn.
- Nord Pool prices are bare market prices: fill in your markup and VAT.
- Nord Pool support has not been tried against a live account.

## License

Copyright (C) 2026 stampertje-w. [AGPL-3.0-or-later](LICENSE): free to use and change; whoever passes it on, sold or
not, gives the source along under the same license.
