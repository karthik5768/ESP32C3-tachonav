# ESP32-C3 Chronos Navigation Display + Tachometer

This prototype shows turn-by-turn guidance received over BLE from the Chronos
Android app. Google Maps and the phone provide location and route calculation;
the ESP32-C3 only receives and displays the current instruction. It does not
contain a GPS receiver or calculate routes on-device. It can also display RPM
measured from an inductive tachometer.

# DEMO on my bajaj discover:
<img src="/assets/svideo2.gif"> <img src="/assets/photo2.jpeg" width="400">
## Hardware

- ESP32-C3
- 1.28-inch, 240x240 round TFT using the GC9A01 controller
- Android phone with the Chronos app

The SPI pin defaults match the wiring reported for this board:

| Signal | ESP32-C3 GPIO |
| --- | ---: |
| SCLK / SCL | 7 |
| MOSI / SDA | 6 |
| CS | 10 |
| DC | 5 |
| RST | 4 |
| Backlight | 3.3V |
| VCC | 3.3V |
| GND | GND |
| RPM pulse input | GPIO 3 |

Check the pin labels and voltage requirements for your exact board. If its
wiring differs, edit the `TFT_*` pin values in `platformio.ini` before building.
The backlight is assumed to be wired to 3.3V; if it is connected to a GPIO,
add backlight control for that board.

## RPM input

GPIO 3 expects a clean 3.3V logic pulse. Do not connect an ignition-coil or
12V signal directly: use a suitable optocoupler/ignition tach adapter or
conditioned Hall sensor output. Add an external pull-down if the conditioned
signal does not provide a defined low level. The default assumes 0.5 pulses per
crankshaft revolution. Change `PULSES_PER_REV`, `RPM_MAX`, `RPM_WARN`,
`RPM_REDLINE`, and `MIN_PULSE_GAP_US` in `src/main.cpp` for the engine and
sensor. Set `RPM_SIMULATE` to `1` to test with a simulated RPM sweep.
The screen shows a `SIMULATION` indicator (or `SIM` during navigation) when
that mode is compiled in.

The display supports the existing dark theme and a high-contrast light theme for 
easy viewing in the day.
In the Chronos app, enable Raise to Wake for the day theme and disable it for
the dark theme. This uses the app's Raise to Wake setting as the display theme
switch. This makes it so that you can set the display to automatically change themes
during different times of the day.
The startup default is controlled by `kStartWithDayTheme` near the top
of `src/main.cpp`. This is used for testing purposes. Setting it tot true will boot the display with light theme.
Theme changes use a 500 ms eased circular transition.

The RPM screen is shown when navigation is inactive, with a large center
reading and a 270-degree arc. Tick marks appear every 1,000 RPM.
During navigation, the arc and a small RPM reading share the screen with the
Chronos turn icon, distance to the next turn, total destination distance,
directions, and ETA. Navigation mode follows Chronos navigation events with
700 ms hysteresis, then uses a short eased circular transition when switching
between the RPM and navigation screens. The navigation mode is subject to be updated 
heavily in the upcoming versions.

On startup, a short welcome screen draws a sweeping arc out and back before
Chronos BLE is initialized, then transitions to the live screen over 500 ms.


## Build and flash

Open the project in PlatformIO, then build/upload the `esp32-c3-devkitm-1`
environment. Open the serial monitor at 115200 baud for BLE connection status.

## Pair and use

1. Install the [Chronos app](https://chronos.ke/app?id=c3-mini) on the Android
   phone and allow its requested Bluetooth and notification access permissions.
   Notification access is needed for the app to relay Google Maps guidance.
2. Pair from Chronos: Watches > Pair New Devices > Search, then select
   `TachoNav`(will think of a better name soon). Do not pair from Android's Bluetooth settings.
3. Start turn-by-turn navigation in Google Maps. The display shows the
   transferred direction icon, distance, instruction, and ETA when available.

The screen has no touch input; it is a read-only guidance display. This
prototype currently uses only the basic GC9A01 drawing API and Chronos BLE
callbacks, keeping the UI small for the ESP32-C3.
