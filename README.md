# TV off

A TV-B-Gone for the M5Stack CoreS3 that tries the TVs it can see first. It listens over Bluetooth and Wi-Fi for smart TVs nearby, sends their power codes, then goes on through the rest of TV-B-Gone's list, so the likely TVs turn off in seconds and any other TV in range still turns off.

![The screen during a run](docs/screen.png)

## Hardware

- M5Stack CoreS3.
- M5Stack IR Unit on Port A. Its LED is on GPIO 2 and its receiver on GPIO 1.

Point the IR Unit at the TV. Like any remote, it needs a clear line to the TV.

## Using it

The screen lists the TVs found nearby, with how each was found and its signal strength. A TV not heard for a minute drops off.

Press **Go** and it sends:

1. the power codes for each make found, loudest TV first;
2. all the codes in one of TV-B-Gone's lists: the European list (138 codes) by default, or the North American list (137 codes) if built for it. See [Build](#build).

The bar shows how far through it is. **Stop** ends the run at any point. The whole run takes under a minute.

If the IR Unit isn't plugged in, **Go** greys out and the screen says "Plug the IR Unit into Port A". It checks once a second, except during a run, because the receiver picks up the unit's own LED.

## How it finds TVs

- **Bluetooth names.** Many smart TVs advertise a name such as "[LG] webOS TV" or "Samsung Q60 TV". A name counts when it has the word TV (or a TV platform name such as webOS, BRAVIA or VIDAA) and a make the app has codes for.
- **LG's Bluetooth company ID.** LG TVs often advertise with no name but with LG's company ID. LG uses that ID on other products too, so these rows show "LG" rather than "LG TV".
- **Wi-Fi Direct.** TVs that support screen mirroring broadcast a network such as "DIRECT-xx-[LG] webOS TV", which a plain Wi-Fi scan sees without joining anything.

A TV with neither Bluetooth nor Wi-Fi isn't found, but the full list still covers it.

## The codes

All the codes sent are TV-B-Gone's. `firmware/src/codes.h` holds its full list. `firmware/src/tv_codes.h` names 27 makes' codes: TV-B-Gone's list doesn't say which make each code is for, so `tools/label_codes.py` decodes each one and matches it against the power buttons in [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB)'s remote files for each make.

To rebuild both files from their sources, pinned to the commits they were built from:

```bash
sh tools/build_codes.sh
```

Codes are sent with [IRremote](https://github.com/Arduino-IRremote/Arduino-IRremote). 16 of TV-B-Gone's codes use no carrier, which IRremote can't send, so those switch the LED on and off directly, as TV-B-Gone does.

## Checking it

Over USB serial:

- `shot` sends the screen (`python3 tools/screenshot.py /dev/cu.usbmodem101 out.png`);
- `tap X Y` touches it;
- `heard` lists the TVs found;
- `ir` says whether the IR Unit is plugged in;
- `check` sends each named code and `checklist` each code in the full list, printing what the IR Unit's own receiver decoded.

## Build

```bash
cd firmware
pio run -t upload
```

TV-B-Gone's European list, the default, is for Europe, the Middle East, Australia, New Zealand and parts of Africa and South America. For North America, Asia and the rest of the world, uncomment `-DTV_REGION_NA` in `firmware/platformio.ini` to use its North American list instead.

## Credits

- Power codes: [TV-B-Gone](https://www.tvbgone.com) by Mitch Altman and Limor Fried, from the [Arduino port](https://github.com/shirriff/Arduino-TV-B-Gone) by Ken Shirriff, with updates by Mitch Altman and Gabriel Staples.
- Make names: [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) (CC0).
- Libraries: [M5Unified](https://github.com/m5stack/M5Unified), [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino), [IRremote](https://github.com/Arduino-IRremote/Arduino-IRremote).

## Licence

The code is MIT. `firmware/src/codes.h` and `firmware/src/tv_codes.h` are derived from TV-B-Gone's codes and are under [Creative Commons Attribution-ShareAlike 2.5](https://creativecommons.org/licenses/by-sa/2.5/), as the originals are. See [LICENSE](LICENSE).
