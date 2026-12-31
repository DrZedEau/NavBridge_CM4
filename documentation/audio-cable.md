# Audio Cable

The board's line output (U1) plays the Raspberry Pi's sound through the car's radio and speakers. In a car without a CD changer, it goes to the radio's CD changer input. The MCU answers the radio as a CD changer, so the radio plays that input in its CD mode (see [CD changer emulator](../firmware/README.md#cd-changer-emulator)).

The CD changer input is the black 6-pin plug **X18729** (its name in BMW WDS), the audio plug that goes into the CD changer. In a car prepared for a CD changer, it is tied back on the audio wiring harness in the boot, on the left. On the E46 it is near the earth post X13016, behind the audio module holder.

> [!NOTE]
> In a car with its own CD changer, X18729 is plugged into the changer, and the radio's CD mode plays it. Leave the changer connected, and wire U1 to another input of the radio, such as AUX. NavBridge App then shows its menu on the Pi's picture instead of the CD changer menu.

## Make the cable

### Parts

- **Board end:** a JST GH 3-pin housing (GHR-03V-S) and 3 crimp terminals (SSHL-002T-P0.2), or a pre-crimped JST GH 3-pin cable
- **Car end:** a 6-pin plug that fits X18729, as on a BMW CD changer, and 3 of its contacts
- A shielded two-core audio cable: the two cores for left and right, the shield for GND

### Wiring

| U1 (board) | Signal | Wire | X18729 (car) |
|---|---|---|---|
| 1 | Left audio | Red | 1 |
| 2 | GND | Black | 2 |
| 3 | Right audio | Yellow | 4 |

Pins 3, 5 and 6 of X18729 stay empty. U1's pinout is in [Audio connectors](../hardware/README.md#audio-connectors).

To find left and right on U1, hold the board with the Compute Module side up and look into the connector from the edge of the board:

| On the left (towards U2) | In the middle | On the right (towards CN3) |
|---|---|---|
| Left audio (pin 1) | GND (pin 2) | Right audio (pin 3) |

A white dot printed on the board, behind the connector, marks pin 1.

> [!IMPORTANT]
> Double-check the wires before you connect the cable. The colours and their order can differ on a pre-crimped cable, so go by the position on U1, not by the colour.

X18729 in BMW WDS, with pins 1, 3, 4 and 6 numbered: pin 2 is between pins 1 and 3, and pin 5 between pins 4 and 6.

<p align="center">
  <img src="../images/Installation/cdc-audio-x18729.webp" width="470">
</p>

## Microphone (optional)

An electret microphone goes to U2, the 2-pin JST GH connector next to U1.

| U2 (board) | Signal | Wire |
|---|---|---|
| 1 | Mic in | Black |
| 2 | GND | Red |

Looking into U2 the same way, from the edge of the board with the Compute Module side up, mic in (pin 1) is on the left and GND (pin 2) on the right, towards U1.

> [!IMPORTANT]
> Double-check these two wires as well: here the red wire is GND and the black one is the signal. Another cable or microphone can have them the other way round.

## Connect it in the car

1. Find X18729 in the boot, on the left, and untie it from the harness.
2. Plug the cable's 6-pin end into X18729, and its JST GH end into U1.
3. Select the CD changer with **MODE** on the radio, once the board is installed (see [Install in the car](nav-cable.md#install-in-the-car)). The radio then plays the Pi's sound.
