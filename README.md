# Raincheck

A beautiful, hand-drawn weather app for Pebble — in Fahrenheit.

![Raincheck](store/banner-720x320.png)

**Install:** [raincheck.pbw](https://github.com/supchris86/raincheck/raw/screens/raincheck.pbw) (built from the latest `main` on every push)

Every icon and chart is drawn by the watch itself: a sketchy sun with long and short rays, puffy outlined clouds,
slanted rain, snowflakes, a lightning bolt, fog and a crescent moon at night.

## Pages

**UP / DOWN** move between the pages, **SELECT** refreshes.

- **Now** — your town, a big icon for the sky, the temperature, today's high and low, how it feels, wind and
  humidity, and a pill saying when rain (or snow) is next on its way. The sky colour follows the weather and the
  time of day.
- **Rain** — "Rain at 4 PM" with its chance and amount in inches, over bars for the chance of rain in each of the
  next 12 hours. The first wet hour stands out.
- **Temperature** — the next 24 hours as a curve, with the warmest and coldest points marked and a small icon every
  6 hours.
- **This week** — 7 days, each with its icon, chance of rain, low and high, and a bar showing where the day sits in
  the week's range, coloured from cold blue to hot red.

Everything is in **°F**, **mph** and **inches**. Times follow your watch's 12- or 24-hour setting.

## Settings

Open Raincheck's settings in the Pebble phone app:

- **Units:** Fahrenheit (°F, mph, inches) or Celsius (°C, km/h, mm), handy for travelling.
- **Times:** the same as the watch, 12-hour ("Rain at 4 PM") or 24-hour ("Rain at 16:00").

Raincheck fetches a fresh forecast in the new units as soon as you save.

The forecast is kept on the watch, so Raincheck opens straight to the last one while it fetches a fresh one. It
refreshes every 30 minutes while open.

## Screenshots

Pebble Time (colour):

![Raincheck on the Pebble Time](store/screenshots/basalt.png)

Pebble Steel (black and white):

![Raincheck on the Pebble Steel](store/screenshots/aplite.png)

Pebble Time Round:

![Raincheck on the Pebble Time Round](store/screenshots/chalk.png)

Every watch's screens are in [`store/screenshots`](store/screenshots); each push also refreshes them on the
`screens` branch.

## Where the weather comes from

Your phone's location, the free [Open-Meteo](https://open-meteo.com) forecast (no account or key), and
[BigDataCloud](https://www.bigdatacloud.com)'s free reverse geocoding for the town name.

## Watches

Every Pebble: Pebble and Pebble Steel (aplite), Pebble Time and Time Steel (basalt), Pebble Time Round (chalk),
Pebble 2 (diorite), Pebble Time 2 (emery), Pebble 2 Duo (flint) and Pebble Round 2 (gabbro). Colour watches get
the full palette; black-and-white watches get a crisp white-on-black version.

## Building

```sh
pebble build                         # build/raincheck.pbw
pebble install --emulator basalt     # try it
RAINCHECK_DEMO=1 pebble build        # a made-up forecast built in, touring the pages (for screenshots)
```

Every push to `main` builds Raincheck in GitHub Actions and puts screenshots from every emulator on the `screens`
branch.

## Credits

Feature set inspired by [kWeather](https://github.com/gkerherve/kWeather) by Kherve. Raincheck's code and drawings
are its own. GPL-3.0 (see `LICENSE`).
