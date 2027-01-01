# Install the NavBridge App

[NavBridge App](https://github.com/DrZedEau/NavBridge_App) is the Android Auto and CarPlay head unit made for this board. It reads the car's I-Bus through the MCU and plays its audio through the board's PCM2912A codec.

Do this after [Set up the Pi and flash the MCU](setup.md): follow the app's [installation guide](https://github.com/DrZedEau/NavBridge_App/blob/dev/docs/installation-lite.md). It has two ways to install the app: the latest release, which is recommended, or a build from source, for development. It also covers updates.

The app's default configuration already matches the board: the I-Bus port (`[ibus] device`) and the audio devices (`[audio]`) need no change.

To connect a phone and use the app's menu, see [Using NavBridge in the car](https://github.com/DrZedEau/NavBridge_App/blob/dev/docs/usage.md).

Next: [Install in the car](nav-cable.md#install-in-the-car).
