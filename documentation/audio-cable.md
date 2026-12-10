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

| U1 (board) | Signal | X18729 (car) |
|---|---|---|
| 1 | Left audio | 1 |
| 2 | GND | 2 |
| 3 | Right audio | 4 |

Pins 3, 5 and 6 of X18729 stay empty. U1's pinout is in [Audio connectors](../hardware/README.md#audio-connectors).

X18729 in BMW WDS, with pins 1, 3, 4 and 6 numbered: pin 2 is between pins 1 and 3, and pin 5 between pins 4 and 6.

<p align="center">
  <img src="../images/Installation/cdc-audio-x18729.webp" width="470">
</p>

## Connect it in the car

1. Find X18729 in the boot, on the left, and untie it from the harness.
2. Plug the cable's 6-pin end into X18729, and its JST GH end into U1.
3. Select the CD changer with **MODE** on the radio, once the board is installed (see [Install in the car](nav-cable.md#install-in-the-car)). The radio then plays the Pi's sound.
