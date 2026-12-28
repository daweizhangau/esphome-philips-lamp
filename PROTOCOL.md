# Serial protocol of the Philips / Xiaomi desk lamp 2

Model 9290012681, `philips.light.sread1`, controller version 0026. This describes the link between the lamp's
Wi-Fi module (MHCW03P) and the lamp's own controller (the "MCU"), which drives the LEDs and touch keys.

Every fact lists its source:

- **[X1]** Xiaomi, [Wi-Fi module guide](https://github.com/MiEcosystem/miio_open/blob/master/wifi/README.md) (Chinese)
- **[X2]** Xiaomi, [serial command reference, PDF](https://github.com/MiEcosystem/miio_open/blob/master/md_images/new/MIIO%E6%A8%A1%E7%BB%84%E4%B8%B2%E5%8F%A3%E6%8C%87%E4%BB%A4%E8%AF%A6%E6%83%85.pdf) (Chinese)
- **[P]** python-miio, [philips_eyecare.py](https://github.com/rytilahti/python-miio/blob/master/miio/integrations/philips/light/philips_eyecare.py)
- **[B]** Traces on the lamp's circuit board
- **[L]** Live messages and tests on one lamp, 28 and 29 December 2026

## Link

| | | Source |
|---|---|---|
| Settings | 115200 baud, 8N1, plain text | X1, X2, L |
| Module TX to MCU | GPIO15, module pin 3, through R1 | B, L |
| Module RX from MCU | GPIO13, module pin 4, through R2 | B, L |
| Line ending | `\r` in both directions, at most 512 characters | X2; `\r` towards the MCU also L |

## How a conversation works

The MCU leads. It keeps sending `get_down`, and the module may only pass on a command as the answer to that [X1, X2].

```
MCU     get_down
module  down set_bright 30
MCU     result "ok"
module  ok
MCU     get_down
module  down none
```

- Strings are in double quotes. Arguments of a `down` command are separated by commas, those of `props` by spaces [X2].
- The MCU has 1 second to answer with `result` or `error` [X2]. While an answer is owed, `get_down` gets `error` [X2].
- A refused value gives `error "param error" -5001` [L]. An unknown method gets no answer at all [L].

### Sent by the MCU

| Message | Meaning | Answer | Source |
|---|---|---|---|
| `get_down` | Any command for me? | `down ...` or `down none` | X1, X2, L |
| `result <values>` | Command done | `ok` | X2, L |
| `error "<text>" <code>` | Command failed | `ok` | X2, L |
| `props <name> <value> ...` | A property changed | `ok` | X2, L |
| `model <name>` | The lamp's model | `ok` | X2, L |
| `mcu_version <4 digits>` | Controller version | `ok` | X2, L |
| `net` | Network state? Sent about every 5.5 s [L] | `offline`, `local`, `cloud`, `updating`, `uap` or `unprov` | X2, L |

The reference lists more, such as `event`, `time`, `mac`, `reboot`, `restore` and `factory` [X2]. They have not been seen
from this lamp.

### Notices to the MCU

These also go out as `down ...`, but get no `result` [X2].

| Notice | Effect | Source |
|---|---|---|
| `MIIO_model_req` | MCU sends `model philips.light.sread1` | X2, L |
| `MIIO_mcu_version_req` | MCU sends `mcu_version 0026` | X2, L |
| `MIIO_net_change <state>` | Tells the MCU the network state | X2 |
| `update_fw` | Starts a controller update over Xmodem. **Never send it** without an image to follow | X1, X2 |

## Lamp commands

Method names and meanings come from [P]. "Tested" means the lamp accepted the command and its status changed to match [L].

| Command | Values | On the lamp |
|---|---|---|
| `set_power` | `"on"`, `"off"` | Tested. Also sends `props power ...` |
| `set_bright` | 1 to 100 | Tested. 0 and 101 are refused |
| `enable_amb` | `"on"`, `"off"` | Tested. `"on"` also turns the main light on |
| `set_amb_bright` | 1 to 100 | Tested. 0 is refused |
| `set_eyecare` | `"on"`, `"off"` | Tested. Also sends `props eyecare ...` |
| `set_user_scene` | 1 to 3 | Tested. 4 and 5 are refused, although [P] gives 1 to 4 |
| `delay_off` | 0 to 60 minutes, 0 cancels | Tested. 61, 120, 240, 360, 1440 and 65535 are refused, and a running timer keeps going. Sending it again restarts the timer |
| `enable_bl` | `"on"`, `"off"` | Smart night light. Both are accepted |
| `set_notifyuser` | `"on"`, `"off"` | Eye fatigue reminder. Both are accepted |

## Reading the state

```
module  down get_prop "power","bright","notifystatus","ambstatus","ambvalue","eyecare","scene_num","bls","dvalue"
MCU     result "on",30,"off","on",41,"off",1,"on",0
```

Property names are from [P], the format from [L].

| Property | Meaning |
|---|---|
| `power`, `bright` | Main light, brightness in % |
| `ambstatus`, `ambvalue` | Ambient light setting, brightness in % |
| `eyecare`, `scene_num` | Eye-care mode, its scene |
| `bls`, `notifystatus` | Smart night light, eye fatigue reminder |
| `dvalue` | Minutes until the lamp turns off, 0 if no timer is set. Counts down once a minute [L] |

Names must be separated by commas: with spaces, only the last value comes back [L]. An unknown name gives an empty
`result` [L].

## Behaviour worth knowing

- The ambient light can't run alone. `enable_amb "on"` turns the main light on, even if `ambstatus` was already on [L].
- `set_power "off"` turns both lights off, but `ambstatus` stays `"on"`. The ambient light is lit only if `power` and
  `ambstatus` are both on [L].
- Only `delay_off` itself restarts a running off timer. Changing either light's brightness, the ambient light, eye-care
  mode, the scene, `enable_bl` or `set_notifyuser`, or sending `set_power "on"`, leaves it running [L].
- `set_power "off"` cancels the off timer. When the timer runs out, the lamp sends `props power "off"`. Restarting the
  Wi-Fi module does not affect it. `delay_off` is also accepted while the lamp is off [L].
- `enable_amb` changes were not announced with `props`, so the state has to be polled [L].
- In eye-care mode the lamp sets `bright` by itself [L]. With the mode off, changing the scene did not change the
  brightness [L].
- Scenes 1, 2 and 3 are Children's study, Adult reading and Phone / computer. The names and their order come from
  reviews of Xiaomi's app ([Sina](https://zhongce.sina.com.cn/article/view/14642/),
  [China Gadgets Reviews](https://chinagadgetsreviews.com/unboxing-xiaomi-philips-eyecare-smart-lamp-2.html)), and
  the lamp's owner confirmed them.

## Not confirmed

- How often this lamp sends `get_down`. Xiaomi recommends every 200 ms [X1].
- What it sends when each touch key is pressed.
- Whether other controller versions, or `philips.light.sread2`, behave the same.
