# Navigation Cable and Installation in the Car

The NavBridge CM4 sits between the car's harness and the BMW navigation module:

- **CN4** (2 × 9 pin header, 2.54 mm): takes the car's X1313 plug, the blue 18-pin plug that normally goes into the navigation module. A 3D printed housing around the header holds the plug in place (STL files in [3D/](../3D/README.md)).
- **CN3** (Molex Micro-Fit 3.0, 12 pins): a DIY cable goes from here to the navigation module's X1313 socket.

## Make the cable

### Parts

- **Board end:** a Molex Micro-Fit 3.0 receptacle housing, 2 × 6 pins (43025-1200), and 12 female crimp terminals (43030 series, for your wire size)
- **Navigation module end:** an 18-pin plug for the X1313 socket. The OEM blue plug is no longer available, but a white or black 18-pin TE Connectivity 1379100-2 (with its connector: TE 1379102-1) fits once you cut off the extra plastic, so that it sits next to the other plugs on the module. You also need its 12 contacts (TE 144969-1).
- 12 wires: at least 0.5 mm² (20 AWG) for +BATT and the grounds
- A crimp tool for both terminal types, and harness tape

<p align="center">
  <img src="../images/Installation/nav-cable-parts.jpg" width="800">
</p>

### Wiring

Wire each signal on CN3 to the same signal on the X1313 plug. The grounds are all the same: the five GND wires can go to any of the GND pins.

#### CN3 – Board end (Micro-Fit)

The pin numbers are moulded on the Micro-Fit housing: pins 1 to 6 are on one row, 7 to 12 on the other.

| Pin | Signal | Wire | Pin | Signal | Wire |
|---|---|---|---|---|---|
| 1 | GND | Black or brown | 7 | +BATT | Yellow |
| 2 | GND | Black or brown | 8 | I-Bus (navigation side) | White |
| 3 | GND | Black or brown | 9 | Red in | Red |
| 4 | GND | Black or brown | 10 | Green in | Green |
| 5 | GND | Black or brown | 11 | Blue in | Blue |
| 6 | Nav audio − | Brown or black | 12 | Nav audio + | Brown or black |

#### X1313 – Navigation module end (18-pin plug)

BMW numbers the X1313 pins 1 to 9 on one row and 10 to 18 on the other.

| Pin | Signal | Wire | Pin | Signal | Wire |
|---|---|---|---|---|---|
| 1 | +BATT | Yellow | 10 | GND | Black or brown |
| 2 | – | – | 11 | – | – |
| 3 | I-Bus | White | 12 | GND | Black or brown |
| 4 | – | – | 13 | – | – |
| 5 | Green out | Green | 14 | GND | Black or brown |
| 6 | Blue out | Blue | 15 | GND | Black or brown |
| 7 | Red out | Red | 16 | GND | Black or brown |
| 8 | – | – | 17 | – | – |
| 9 | Nav audio + | Brown or black | 18 | Nav audio − | Brown or black |

This is the same pinout as the car's plug on CN4, but the board's header numbers the pins in zigzag: X1313 pins 1 to 9 are CN4 pins 1, 3, 5 … 17, and X1313 pins 10 to 18 are CN4 pins 2, 4, 6 … 18 (see [CN4 – Car harness](../hardware/README.md#cn4--car-harness)).

> [!WARNING]
> A cable made for the [CM5 NavBridge](https://github.com/DrZedEau/CM5_NavBridge) has the navigation audio the other way round on the Micro-Fit (pin 6 +, pin 12 −). Swap those two terminals in the Micro-Fit housing before using it on this board. The car side (CN4) is the same on both boards.

> [!NOTE]
> In the photos, the Nav audio + wire (X1313 pin 9) is thin and yellow. Do not confuse it with the thick yellow +BATT wire (X1313 pin 1), which carries the car's 12 V.

Take your time stripping and crimping:

<p align="center">
  <img src="../images/Installation/nav-cable-crimping-1.jpg" width="800">
</p>

<p align="center">
  <img src="../images/Installation/nav-cable-crimping-2.jpg" width="800">
</p>

Then wrap it with harness tape:

<p align="center">
  <img src="../images/Installation/nav-cable-done.jpg" width="800">
</p>

## Install in the car

Before going to the car, set up the board on the bench (see the [documentation](README.md)). A blank MCU never turns the Raspberry Pi on in the car.

Requirements:

- The 3 A fuse fitted in FH1 (Littelfuse 0451003.MRL)
- The car battery disconnected

Steps:

1. Unplug the blue X1313 plug from the navigation module:

   <p align="center">
     <img src="../images/Installation/car-nav-unplug.jpg" width="800">
   </p>

2. Plug the DIY cable's 18-pin plug into the navigation module, and its Micro-Fit end into CN3:

   <p align="center">
     <img src="../images/Installation/car-nav-plug.jpg" width="800">
   </p>

3. Plug the car's blue X1313 plug into CN4, through the 3D printed housing.
4. Connect the line output (U1) to the CD changer input X18729 with the [audio cable](audio-cable.md), and optionally a microphone to U2 (see [Audio connectors](../hardware/README.md#audio-connectors)).
5. Find a spot for the board, and reconnect the battery.

The MCU starts from the car supply and turns the Raspberry Pi on when the ignition comes on.
