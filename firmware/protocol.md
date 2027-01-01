# NavBridge USB protocol

How the board's MCU and [NavBridge App](https://github.com/DrZedEau/NavBridge_App) talk over USB. Both sides follow this file: a change here is a change to both.

**Protocol 1**, from this firmware on. Earlier firmware speaks protocol 0, a raw line per I-Bus frame, see [From protocol 0](#from-protocol-0).

## Overview

The MCU is a USB CDC serial port on the Pi, `/dev/serial/by-id/usb-NavBridge_NavBridge_CM4_MCU-if00`. It reads both I-Buses and tells the app, by name, what happens in the car: the ignition, the speed, a button. The app never sees an I-Bus frame. It sends commands: switch the picture, set the car's clock, ask the PDC.

The messages are text lines, so a terminal (`picocom`) is enough to test them.

## Lines

- ASCII (0x20 to 0x7E), one message per line, ended by LF. The MCU also ends a line at CR, so CR LF and a terminal's Enter work too, and it ignores empty lines.
- The MCU takes lines of up to 160 bytes. The app takes lines of up to 1024 bytes (`OK STATUS` is about 700).
- Words are separated by one space. Command words are upper case, as written here; the MCU takes them in lower case too.
- After its first words, everything the MCU sends is `key=value` fields:
  - keys are lower case (`a-z`, `0-9`, `_`), and come in any order;
  - values have no spaces, except a field marked *text*: it is always last, and its value runs to the end of the line (`value=+3 dB`).

| Value | Form |
|---|---|
| Number | Decimal integer, with `-` when negative |
| Flag | `on` or `off` |
| Choice | One word from the list given |
| Unknown | `-`: not heard from the car yet, or not shown by it (dashes on the cluster) |
| Date and time | `2026-11-26T19:46`, local time, no seconds |

## Message kinds

| First word | From | Meaning |
|---|---|---|
| A command (`HELLO`, `PDC`, ...) | App | Do or tell something |
| `OK` | MCU | Reply: done |
| `ERR` | MCU | Reply: not done |
| `EVT` | MCU | An event, any time after `HELLO` |
| `DBG` | MCU | Debug output, only after `IBUS MONITOR ON`; the app ignores it |

`VERSION` and `DFU` reply in their protocol 0 form, see [Fixed commands](#fixed-commands).

### Replies

- Every line the app sends, except an empty one, gets exactly one reply, in the order sent.
- `OK <command> [fields]` or `ERR <command> <code> [fields] [text=...]`, where `<command>` is the command's first word: `OK PDC state=on`, `ERR TIME syntax`.
- A command's reply comes before the events it causes.

| Error code | Meaning |
|---|---|
| `unknown` | Unknown command: `ERR FOO unknown` |
| `syntax` | The arguments are not in the form given |
| `range` | A value out of range, or an unknown key |
| `busy` | Not done now, try again: a queue is full |
| `order` | Too early: `MENU ON` needs `HELLO` first, `MENU VALUE` needs `MENU ON` |
| `version` | `HELLO` with a protocol the MCU does not speak; `proto=` gives the one it does |

A line that is too long or has a byte outside 0x20 to 0x7E gets `ERR LINE syntax`.

## Session

1. The app opens the port (DTR): a new session starts, and the MCU sends nothing on its own.
2. The app sends `HELLO 1`. The MCU replies `OK HELLO proto=1 fw=<version> board=cm4 caps=<list>`, then sends each [state topic](#state-topics) once, with its current value.
3. From then on, the MCU sends an event at each change.

- A second `HELLO` starts the session again. Closing the port ends it.
- Commands work before `HELLO` too, except `MENU ON` (`ERR MENU order`); only the `EVT` lines wait for it.
- **Session settings** (`PDC`, `MENU`, `IBUS MONITOR`) are off when a session starts and when the port closes: the app sends them after each `HELLO`.
- **Board settings** (`RGB`, `CSYNC FILTER`) stay until the MCU restarts. The picture also goes back to the navigation module when the CM powers off.
- **Old firmware.** A protocol 0 firmware answers `HELLO 1` with `ERROR unknown command`. The app can then offer to update the MCU: `DFU` works on every firmware.

### Capabilities

`caps=` lists, comma-separated, the optional parts the firmware has. The app uses a command or an event only if its capability is listed, and ignores names it does not know. Everything not in this table is in every protocol 1 firmware.

| Capability | Commands | Events |
|---|---|---|
| `pdc` | `PDC` | `PDC` |
| `clock` | `TIME` | `CLOCK` |
| `menu` | `MENU` | `MENU_OPEN`, `MENU_GET`, `MENU_SET` |
| `changer` | | `CHANGER`, `CHANGER_CMD` |
| `monitor` | `IBUS MONITOR`, `IBUS SEND` | `DBG` lines |

## Delivery rules

1. **Ignore what you do not know:** an unknown event, field or capability is skipped, and an unknown choice reads as unknown (`-`). Either side can then add something without breaking the other.
2. **A state event carries its whole topic**, every field, so each line stands alone.
3. **Every change of state has its event**, whatever caused it: the car, a button or a command. The app takes the state from the events, not from the replies.
4. **State events are never lost.** When USB has no room, the MCU marks the topic and sends its latest value once there is. Values in between can be skipped; the last one always arrives.
5. **Action events are queued**, in order. If the queue is full, the event is dropped and counted (`evtdrop` in `STATUS`). The menu's events are not queued: the MCU sends `MENU_OPEN` and `MENU_GET` again until USB has room, and shows "USB busy" on the car's screen for a `MENU_SET` it could not send. They are never counted.
6. **Replies are never lost.** The MCU reads the next command only once the previous reply is queued.
7. Events are sent only on change. `STATE` sends every state topic again.

## Commands

| Command | Reply | Notes |
|---|---|---|
| `HELLO <proto>` | `OK HELLO proto= fw= board= caps=`, then every state topic | `ERR HELLO version proto=1` |
| `STATE` | `OK STATE`, then every state topic | |
| `PING` | `OK PING up=<ms since start>` | |
| `RGB` | `OK RGB source=rpi\|nav` | |
| `RGB RPI`, `RGB NAV` | `OK RGB source=rpi\|nav` | Board setting |
| `PDC ON`, `PDC OFF` | `OK PDC state=off\|on\|asking` | Session setting. Asks the PDC while in reverse, see `EVT PDC` |
| `TIME YYYY-MM-DD HH:MM:SS` | `OK TIME at=<date and time> wait=<s>` | Sets the car's clock at the next minute, then `EVT CLOCK`. A new `TIME` replaces one waiting. `syntax`, or `range` outside 2000 to 2099 |
| `MENU ON`, `MENU OFF` | `OK MENU state=on\|off` | Session setting: the app supplies the [CD changer menu](#cd-changer-menu). `order` for `MENU ON` before `HELLO` |
| `MENU VALUE <KEY> <value>` | `OK MENU` | The value is text, 1 to 14 characters, `-` for unavailable. `range` for an unknown key, or a value that is not one of the key's fixed choices (below). `order` while `MENU` is off |
| `STATUS` | `OK STATUS <fields>` | For people: the fields can change in any version |
| `DIAG` | `OK DIAG <fields>` | Same |
| `CSYNC FILTER <0..15>` | `OK CSYNC filter=<n>` | Board setting |
| `IBUS MONITOR ON`, `IBUS MONITOR OFF` | `OK IBUS monitor=on\|off` | Session setting: [debug lines](#debug-lines) |
| `IBUS SEND <1\|2> <hex>` | `OK IBUS bus=<1\|2> lin=on\|off` | A frame, checksum included, on the car (1) or navigation (2) I-Bus. `syntax` for bad hex, length or checksum, `busy` if the queue is full |

### Fixed commands

These keep their protocol 0 form in every version, so that any app can identify and update any firmware:

| Command | Reply |
|---|---|
| `VERSION` | `VERSION NavBridge-CM4 <git describe>` |
| `DFU` | `DFU OK`, then the MCU restarts into its bootloader (USB `0483:5741`), see [Bootloader and updates](README.md#bootloader-and-updates) |

## State topics

Sent after `HELLO` and `STATE`, and at each change.

| Event | Fields | From |
|---|---|---|
| `EVT IGN` | `state=off\|acc\|on\|start` | IKE `80 .. 11 kk`: start (bit 2), on (KL-15, bit 1), acc (KL-R, bit 0), else off |
| `EVT SPEED` | `kmh=`, `rpm=` | IKE `80 .. 18 ss rr`: `ss` × 2 km/h, `rr` × 100 rpm |
| `EVT TEMP` | `outside=`, `coolant=` (°C) | IKE `80 .. 19 oo cc`, signed |
| `EVT OBC` | `range=` (km), `consumption=` (0.1 L/100 km) | IKE `80 .. 24 06 ..` and `80 .. 24 04 ..`, as text. `-` for dashes, miles or mpg |
| `EVT SENSORS` | `handbrake=`, `reverse=` (flags) | IKE `80 .. 13 xx yy`: handbrake is bit 0 of `xx`, reverse the high half of `yy` at 1 |
| `EVT LIGHTS` | `parking=`, `low=`, `high=` (flags) | LCM `D0 .. 5B ll`: bits 0, 1 and 2 |
| `EVT PDC` | `state=off\|on\|asking`, `fl=`, `flc=`, `frc=`, `fr=`, `rl=`, `rlc=`, `rrc=`, `rr=` (cm) | The asking (`PDC ON`), and the PDC's answer `60 .. A0 ..`. Front and rear, left, centre left, centre right, right. Distances are `-` unless asking |
| `EVT RGB` | `source=rpi\|nav` | The video switch: a button, the menu or `RGB` |
| `EVT CHANGER` | `state=off\|wait\|on\|real`, `play=` (flag) | The CD changer emulator, see [README.md](README.md#cd-changer-emulator). `play` is on while the radio plays it |

## Action events

Sent once, when they happen. `STATE` does not repeat them.

| Event | Fields | When |
|---|---|---|
| `EVT BTN` | `name=`, `phase=press\|hold\|release`, `steps=` | An app button, only while the Pi's picture is shown. `hold` repeats while the button is held. `steps` is the knob's detents, 1 for a button |
| `EVT CLOCK` | `result=sent\|busy`, `at=` | After `TIME`: the frames are queued, or the I-Bus queue was full (send `TIME` again) |
| `EVT CHANGER_CMD` | `cmd=play\|pause\|stop\|next\|previous\|seek_back\|seek_forward` | The radio's request to the emulated changer, `68 05 18 38 cc aa`, for media controls: `cc aa` = `03`, `02`, `01`, `0A 00`, `0A 01`, `04 00`, `04 01` |
| `EVT MENU_OPEN` | | AA - CarPlay selected on the CD changer menu's NavBridge page: the picture is the Pi's, bring the projection forward |
| `EVT MENU_GET` | `section=` | Send this section's values with `MENU VALUE`. On entry, then every 2 s while it is shown |
| `EVT MENU_SET` | `key=`, `value=` (text) | Apply this choice, then report the result with `MENU VALUE`. `Next`: the key's next choice in the app's own list |

### Buttons

The names are those of the app's `[ibus.buttons]`. The buttons that switch the picture (telephone, AM, FM, MODE, radio BM, INFO, TONE, SELECT) are the board's, and are never sent.

| `name` | Button | Press frame |
|---|---|---|
| `preset_1` to `preset_6` | Presets 1 to 6 | `F0 .. 48 11`, `01`, `12`, `02`, `13`, `03` |
| `next`, `previous` | > and < | `F0 .. 48 00`, `F0 .. 48 10` |
| `menu` | MENU | `F0 .. 48 34` |
| `clock` | CLOCK | `F0 .. 48 07` |
| `tape_direction` | Tape direction | `F0 .. 48 14` |
| `knob_press` | Knob press | `F0 .. 48 05` |
| `knob_left`, `knob_right` | Knob turns, `press` only | `F0 .. 49 tt`: bit 7 clockwise, low half the detents |
| `wheel_next`, `wheel_previous` | Steering wheel search up, down | `50 .. 3B 01`, `50 .. 3B 08` |
| `wheel_send_end` | Steering wheel send/end | `50 .. 3B 80` |
| `wheel_rt` | Steering wheel R/T | `50 .. 3B 40` |

Hold and release: `0x40` and `0x80` on the board monitor's code, `0x10` and `0x20` on the steering wheel's.

### CD changer menu

Sections and keys keep the spelling below, upper case. The menu's behaviour is in [README.md](README.md#cd-changer-menu).

| Section | Keys and values |
|---|---|
| `SETTINGS` | `REVERSE`, `BODY_TYPE` and `GNSS_RATE` = the app's choices, any text; `MENU_SET` sends `Next`. `AUTO_SWITCH` = `Off`, `On`. `GNSS_RATE` shows at most 4 characters (`10Hz`) |
| `AUDIO` | `SPEAKERS`, `MIC` = integer percent, 0–100 (`80%`). `CALLS` = integer gain, 0 to +10 dB (`+3 dB`). The +/− controls send the absolute target with `EVT MENU_SET`. Reply with the actual level in `MENU VALUE` to update the bottom-right readout. |
| `VIDEO` | `UI_SIZE` (`Small`, `Normal`), `CODEC` and `THEME` (`Amber`) = the app's choices, any text; `MENU_SET` sends `Next`. `FORMAT` = `16:9`, `4:3`. `THEME` shows at most 8 characters |
| `GNSS` | `FIX` (`3D`), `SATS` (used/visible), `LAT`, `LON` (signed decimal degrees) |
| `SYSTEM` | `MODEL` (`CM4`), `CPU` (percent), `TEMP` (`52 C`), `RAM` (used/total, `2.0/7.9 GB`) |
| `PHONES` | `PAIRING` = seconds left while pairing (at most 3 digits), `-` otherwise; `MENU_SET` sends `On` or `Off`. `PHONE1` to `PHONE4` = paired phone names, `-` for none; `MENU_SET` sends `Disconnect` or `Forget` (unpair) |
| `WIRELESS` | `WIRELESS` = `Off`, `On`. `PASSWORD` = the wireless password, at most 14 characters, shown on the car's screen only after a press |

## Debug lines

After `IBUS MONITOR ON`, every frame from either bus, in protocol 0's form:

```text
DBG IBUS1 RX <ms since start> <frame in hex>     car I-Bus (LIN1)
DBG IBUS2 RX <ms since start> <frame in hex>     navigation I-Bus (LIN2)
```

They are for a terminal. They are dropped whole when USB is full, and the app must not depend on them.

## Example

`>` from the app, `<` from the MCU.

```text
> HELLO 1
< OK HELLO proto=1 fw=v0.5 board=cm4 caps=pdc,clock,menu,changer,monitor
< EVT IGN state=on
< EVT SPEED kmh=0 rpm=800
< EVT TEMP outside=7 coolant=85
< EVT OBC range=420 consumption=-
< EVT SENSORS handbrake=on reverse=off
< EVT LIGHTS parking=on low=on high=off
< EVT PDC state=off fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-
< EVT RGB source=nav
< EVT CHANGER state=on play=on
> RGB RPI
< OK RGB source=rpi
< EVT RGB source=rpi
> PDC ON
< OK PDC state=on
< EVT PDC state=on fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-
> TIME 2026-11-26 19:45:30
< OK TIME at=2026-11-26T19:46 wait=30
< EVT BTN name=knob_right phase=press steps=2
< EVT SENSORS handbrake=off reverse=on
< EVT PDC state=asking fl=- flc=- frc=- fr=- rl=- rlc=- rrc=- rr=-
< EVT PDC state=asking fl=255 flc=255 frc=255 fr=255 rl=62 rlc=48 rrc=51 rr=90
< EVT CLOCK result=sent at=2026-11-26T19:46
> MENU ON
< OK MENU state=on
< EVT MENU_GET section=AUDIO
> MENU VALUE CALLS +3 dB
< OK MENU
> PDC MAYBE
< ERR PDC syntax
```

## From protocol 0

The app's commands keep their form; `HELLO`, `STATE`, `PING` and `IBUS MONITOR` are new. What the MCU sends changes:

| Protocol 0 | Protocol 1 |
|---|---|
| `IBUS1 RX ...`, `IBUS2 RX ...` for every frame | The `EVT` topics. Raw frames only as `DBG` lines, after `IBUS MONITOR ON` |
| `RGB RPI`, `RGB NAV`, both as a reply and as an event | `OK RGB source=` and `EVT RGB source=` |
| `TIME ... in 30 s`, `TIME SENT ...`, `ERROR TIME queue full` | `OK TIME at= wait=`, then `EVT CLOCK result=sent\|busy` |
| `PDC ON`, `PDC OFF` | `OK PDC state=` |
| `MENU ON`, `MENU OFF`, `MENU OK`, `ERROR MENU VALUE` | `OK MENU state=`, `OK MENU`, `ERR MENU range` |
| `MENU OPEN NAVBRIDGE`, `MENU GET <s>`, `MENU SET <k> <v>` | `EVT MENU_OPEN`, `EVT MENU_GET section=`, `EVT MENU_SET key= value=` |
| `STATUS ...`, `DIAG ...`, `CSYNC FILTER <n>`, `IBUS SEND queued` | `OK STATUS ...`, `OK DIAG ...`, `OK CSYNC filter=`, `OK IBUS bus= lin=` |
| `ERROR <text>` | `ERR <command> <code>` |

## Changes and tests

- Adding a command, event, field, choice or capability keeps `proto`. Removing one, or changing a meaning or a unit, raises it.
- Firmware: `make test-events` feeds I-Bus frames to the event code ([src/events.c](src/events.c), [src/vehicle.c](src/vehicle.c)) and compares what it sends with this file's lines, the example included. The commands are in [src/host.c](src/host.c).
- App: its parser tests read the same lines.
