# ESP32-C3 Chronos Navigation Display + Tachometer

This prototype shows turn-by-turn guidance received over BLE from the Chronos app.
Google Maps and the phone provide location and route calculation;
The display shows turn-by-turn navigations recieved from the phone when the navigation
is active, with an arc shwoing the RPM. When the navigation is not active, the display switches
to RPM only mode. Currently, there are two RPM UIs available.
The main goal for the device is to make a portable navigation device and a tachometer without
splicing or tampering with the bike's internals. The only wire to the bike is the RPM pulse wire, which is 
wrapped around the HT lead just above the spark plug. 

# DEMO on my bajaj discover:
<table>
  <tr>
    <td><img src="assets/RPMwhite1.jpeg" width="100%"></td>
    <td><img src="assets/navdark.jpeg" width="100%"></td>
  </tr>
  <tr>
    <td><img src="assets/tank.jpeg" width="100%"></td>
    <td><img src="assets/photo1.jpeg" width="100%"></td>
  </tr>
</table>

Video Demo: https://youtube.com/shorts/mqU_11xA-3A?feature=share
            https://youtube.com/shorts/eJcyY-SfeQ0?feature=share
## Hardware

- ESP32-C3
- 1.28-inch, 240x240 round TFT using the GC9A01 controller
- Phone with the Chronos app
- 2x n14148 diodes (schottky diodes work too, just use 10k instead of 470k ohm resistor)
- 1x 10k ohm resistor
- 1x 470k ohm resistor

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


## RPM input

GPIO 3 expects a clean 3.3V logic pulse. Do not connect an ignition-coil or
12V signal directly. The schematic is provided in [circuit](circuit.jpeg). The default assumes 1 pulses per
crankshaft revolution. for a 4 stroke single cylinder without wasted spark, change `PULSES_PER_REV` in src/main to 0.5.
Also change `RPM_MAX`, `RPM_WARN`, `RPM_REDLINE`, and `MIN_PULSE_GAP_US` in `src/main.cpp` for your engine
sensor. Set `RPM_SIMULATE` to `1` to test with a simulated RPM sweep.

The display has a high-contrast dark theme and light/day theme. In the Chronos
app, Raise to Wake enabled selects the light theme and disabled selects dark.
The boot theme is controlled by `kStartWithDayTheme` near the top of
`src/main.cpp`. Theme changes use an eased 500 ms transition.

The display rotation is `kDisplayRotationDegrees = 0`. Set it to
0, 90, or 270 if your installation is mounted differently.

The 240x240 UI uses a 270-degree RPM arc and FreeSans GFX fonts. These scalable
bitmap fonts are larger than the built-in font, but Adafruit GFX does not
anti-alias them. The screen states are:

- **Disconnected:** “WAITING FOR PHONE” with the RPM still visible.
- **Connected, no navigation:** RPM is rendered by the selected RPM UI.
- **Selectable RPM UI:** the Chronos app's 24-hour setting selects the
  separate Guerrilla-inspired dial, with a moving hollow-tip needle,
  segmented warning/redline arc, and digital RPM pill. The 12-hour setting
  selects the original RPM screen. Disconnected RPM mode follows the same
  selection and shows “WAITING FOR PHONE”; navigation keeps its existing
  renderer. The display switches only when Chronos reports a changed setting.
- **Navigating:** arrival time, one-line directions text (scrolling when it
  does not fit), a large maneuver arrow, prominent next-turn distance,
  destination distance, and a phone-status dot. The top shows arrival time and
  remaining destination distance on separate lines. Explicit left/right/U-turn
  instructions take precedence over a conflicting navigation icon, and a zero
  next-turn distance is shown as “Now”.
- **Rerouting/off route:** a yellow bottom popup for five seconds, inferred
  from English Chronos instruction text such as “rerouting”, “recalculating”,
  or “off route”; the navigation screen stays visible.
- **Arrived:** a brief arrival screen, inferred from English instruction text
  such as “arrived”.

Chronos does not provide dedicated rerouting or arrived flags in the
navigation data used here, so those two states rely on the English-text
heuristics above.
The navigation screen updates text and the RPM arc in bounded regions; the maneuver
arrow is redrawn only when its icon or maneuver changes. State changes use a
short eased transition, and startup draws a non-blocking RPM sweep out and
back. The Chronos service loop continues during the animation.

UI tuning constants are grouped near the top of `src/main.cpp`: rotation and
startup theme, dark/day arc inner and outer radii, text-safe radius and margin,
arrow size, transition durations, RPM/arc colors, and street marquee timing.

The navigation mode is a work in progress.


## Build and flash

Open the project in PlatformIO, then build/upload the `esp32-c3-devkitm-1`
environment. Open the serial monitor at 115200 baud for BLE connection status.

## Pair and use

1. Install the [Chronos app](https://chronos.ke/app?id=c3-mini) on the your
   phone and allow its requested Bluetooth and notification access permissions.
   Notification access is needed for the app to relay Google Maps guidance.
2. Pair from Chronos: Watches > Pair New Devices > Search, then select
   `TachoNav`(will think of a better name soon). Do not pair from your phone's Bluetooth settings.
3. Start turn-by-turn navigation in Google Maps. The display shows the
   transferred direction icon, distance, instruction, and ETA when available.

The screen has no touch input; it is a read-only guidance display. This
prototype currently uses only the basic GC9A01 drawing API and Chronos BLE
callbacks, keeping the UI small for the ESP32-C3.

The code was written by free github copilot, so expect some inconsistencies.