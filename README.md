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
- Eye-care mode and its three scenes, smart night light, eye fatigue reminder
- Off timer up to 6 hours (`max_value` and `step` in `common.yaml`). The lamp's own timer stops at 60 minutes, so for
  longer ones the Wi-Fi module keeps restarting it. If the module loses its place, for example in a restart, the lamp turns
  off early, within an hour
- Changes made on the touch keys show up in Home Assistant

The ambient light can't run without the main light. That is how the lamp works, see [PROTOCOL.md](PROTOCOL.md).

## Files

- `lamp.yaml`: the config to build. `common.yaml`: pins, Wi-Fi and entities.
- `components/philips_sread`: the ESPHome component.
- `PROTOCOL.md`: the serial protocol between the Wi-Fi module and the lamp, with sources.
- `docs/wiring.png`: where to connect the adapter and the button.
- `tests`: runs the component against a simulated lamp.

## First flash

You need a USB-to-serial adapter **set to 3.3 V**, a push button, and ESPHome 2026.12.2 or newer. To install ESPHome and
esptool in their own environment:

    python3 -m venv venv
    source venv/bin/activate
    pip install "esphome>=2026.12.2"

1. Copy `secrets.yaml.example` to `secrets.yaml` and fill it in. The Wi-Fi must be 2.4 GHz. Git ignores this file.
   If you already have one of these lamps running, first do [More than one lamp](#more-than-one-lamp).
2. Build: `esphome compile lamp.yaml`
3. With the lamp unplugged, connect the adapter: TX to TP17, RX to TP16, GND to TP18. Leave its power pin unconnected,
   because the lamp's own power adapter powers the board. Solder the button across the empty R12 pads.

   ![The lamp's board, with TP16, TP17, TP18 and R12 marked](docs/wiring.png)

4. Plug in USB and find the adapter's port, on a Mac with `ls /dev/cu.usb*`. Use it as `PORT` below.
5. Hold the button while plugging the lamp in, and let go after 2 seconds. The module checks the button only as it powers
   up, and then waits for esptool. If esptool can't connect, unplug the lamp for 5 seconds and do this again.
6. Back up the original software. Without a backup there is no way back. Keep it private: it can contain your Wi-Fi
   password. Read it twice and check that both files are the same:

       esptool --chip esp8266 --port PORT --baud 115200 --before no-reset --after no-reset-stub --stub-version 1 read-flash 0 0x200000 backup1.bin
       esptool --chip esp8266 --port PORT --baud 115200 --before no-reset --after no-reset-stub --stub-version 1 read-flash 0 0x200000 backup2.bin
       cmp backup1.bin backup2.bin && echo same

7. Erase the original software, write the new one, and check it:

       FW=.esphome/build/philips-lamp/.pioenvs/philips-lamp/firmware.factory.bin
       esptool --chip esp8266 --port PORT --baud 115200 --before no-reset --after no-reset-stub --stub-version 1 write-flash --erase-all --flash-size 2MB 0x0 $FW
       esptool --chip esp8266 --port PORT --baud 115200 --before no-reset --after no-reset-stub --stub-version 1 verify-flash --flash-size 2MB 0x0 $FW

8. Unplug the lamp, then USB. Remove the adapter's wires, reconnect the LEDs if you disconnected them, and put the lamp
   back together. **Don't switch the lights on, from Home Assistant or the touch keys, while the LEDs are disconnected.**
9. Plug the lamp in without pressing the button. Home Assistant should discover it within a minute or so. If it asks for
   an encryption key, that is `api_key` from `secrets.yaml`.

`--stub-version 1` is there because esptool's newer helper program stalled on this module, and faster speeds lost data.
To go back, write your backup to `0x0` in the same way.

Later updates go over Wi-Fi: `esphome run lamp.yaml --device philips-lamp.local`

## More than one lamp

Give each lamp its own name, or they clash on the network and an update can go to the wrong one. Copy `lamp.yaml` to
`lamp-2.yaml` and add this at the top:

    substitutions:
      name: philips-lamp-2
      friendly_name: Philips Lamp 2

Then use `lamp-2.yaml` and `philips-lamp-2` in place of `lamp.yaml` and `philips-lamp` in every command and path above.
Both lamps can share `secrets.yaml`.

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
