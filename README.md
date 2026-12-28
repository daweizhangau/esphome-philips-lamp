# ESPHome for the Philips / Xiaomi desk lamp 2

Local control of the 飞利浦智睿台灯二代 desk lamp (model 9290012681, `philips.light.sread1`) in Home Assistant, without
Xiaomi's cloud. ESPHome replaces the software on the lamp's own Wi-Fi module (MHCW03P, an ESP8285 with 2 MB of flash), so
no parts are swapped. The lamp's own controller keeps driving the LEDs and touch keys.

> **Use at your own risk.** You have to open the lamp and solder, which can damage it and may void your warranty.
> Unplug the power adapter before you open it or touch the wiring, and connect the LEDs only with the power off.
> Flashing erases the original software: back it up first, or there is no way back. After flashing, the lamp no longer
> works with the Mi Home app.
>
> **Not affiliated with Philips, Signify or Xiaomi.** This is an independent, unofficial project, tested on one lamp.

## What you get

- Main and ambient light with brightness
- Eye-care mode and its three scenes, smart night light, eye fatigue reminder, off timer
- Changes made on the touch keys show up in Home Assistant

The ambient light can't run without the main light. That is how the lamp works, see [PROTOCOL.md](PROTOCOL.md).

## Files

- `lamp.yaml`: the config to build. `common.yaml`: pins, Wi-Fi and entities.
- `components/philips_sread`: the ESPHome component.
- `PROTOCOL.md`: the serial protocol between the Wi-Fi module and the lamp, with sources.
- `tests`: runs the component against a simulated lamp.

## First flash

You need ESPHome 2026.12.2 or newer, a USB-to-serial adapter **set to 3.3 V**, and a push button.

1. Copy `secrets.yaml.example` to `secrets.yaml` and fill it in. Git ignores it.
2. With the lamp unplugged, connect the adapter: TX to TP17, RX to TP16, GND to TP18. Leave its power pin unconnected.
   Solder the button across the empty R12 pads.
3. Hold the button while plugging the lamp in, and let go after 2 seconds. The module now waits for esptool. Do this
   again whenever esptool can't connect.
4. Back up the original software, twice, and check that both files are the same. Keep them private: they can contain
   your Wi-Fi password.

       esptool --chip esp8266 --port PORT --baud 115200 --before no-reset --after no-reset-stub --stub-version 1 \
         read-flash 0 0x200000 backup.bin

5. Build and flash:

       esphome compile lamp.yaml
       esptool --chip esp8266 --port PORT --baud 115200 --before no-reset --after no-reset-stub --stub-version 1 \
         write-flash --erase-all --flash-size 2MB 0x0 .esphome/build/philips-lamp/.pioenvs/philips-lamp/firmware.factory.bin

6. Unplug the lamp and plug it in again without the button. Home Assistant should discover it.

`--stub-version 1` is there because esptool's newer helper program stalled on this module. To go back, write your backup
to `0x0` in the same way.

Later updates go over Wi-Fi: `esphome run lamp.yaml --device philips-lamp.local`

## Tests

    esphome compile tests/host-test.yaml
    python tests/simtest.py

## Support

If this helped you, you can [buy me a coffee](https://buymeacoffee.com/dawei).

## Licence

MIT, see [LICENSE](LICENSE). Provided as is, without warranty.

The licence covers the files in this repository. Firmware you build from them also contains ESPHome, whose C++ code is
under the [GPLv3](https://github.com/esphome/esphome/blob/dev/LICENSE). Building it for yourself is fine; if you give the
built firmware to others, the GPLv3 applies to it.

Philips, Xiaomi, Mi Home and ESPHome are trademarks of their owners, used here only to say what this project works with.
