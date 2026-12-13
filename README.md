# GrainGuard AI

Low-cost, offline wheat-storage monitor built on an ESP32. It watches 6 temperature zones and the humidity in the grain, estimates wheat moisture, shows a risk level on a phone dashboard, and runs an aeration fan only when outside air helps.

**Status: Prototype v1, lab demonstrator.** Not certified equipment. Not for use inside real silos.

Team: Team Archons | Rohit Kumar, Suraj Kumar, Chandan Kumar | Government Engineering College, Vaishali

![Prototype setup](docs/photos_v1/setup.jpeg)
![Phone dashboard](docs/photos_v1/dashboard.jpeg)

## What it does

- Reads 6 DS18B20 temperature probes (6 zones in the wheat bed)
- Reads two humidity and temperature sensors: one in the grain, one for outside air
- Estimates wheat moisture from humidity and temperature (lookup table)
- Shows "safe days left" at the current moisture and temperature
- Gives a risk level per zone: Normal, Watch or High, with a plain-language action message
- Runs a 12 V blower through a MOSFET only if outside air is at least 3 °C cooler and will not wet the grain
- Checks fan current through a shunt resistor to flag "fan failed" (needs retuning, see Limitations)
- Works fully offline: the ESP32 hosts its own Wi-Fi hotspot and dashboard
- Logs CSV over USB to a laptop

## Hardware

| Part | Notes |
|---|---|
| ESP32 DevKit V1 | Controller |
| DS18B20 waterproof probes | 6 used, one 1-Wire bus, 4.7 kΩ pull-up to 3.3 V |
| 2 humidity + temperature sensors (AHT type, I2C address 0x38) | Each on its own I2C bus |
| 12 V blower (50 mm class) | Switched by an IRLZ44N logic-level MOSFET |
| 1N4007 or 1N5819 diode | Flyback diode across the blower |
| 1 Ω shunt resistor | Fan current check |
| Active buzzer, green and red LEDs | Alerts |
| Clear bin, mesh floor, wheat | About ₹2,600 total (estimate) |

### Pins

| Function | GPIO |
|---|---|
| DS18B20 data | 4 |
| Fan MOSFET gate (via 100 Ω, 10 kΩ pulldown) | 25 |
| Buzzer | 26 |
| Green LED / Red LED | 27 / 14 |
| Shunt voltage (fan current) | 34 |
| In-grain sensor I2C (SDA / SCL) | 21 / 22 |
| Outside-air sensor I2C (SDA / SCL) | 32 / 33 |

Join all grounds. The fan is off at boot.

## How to run

1. Install the Arduino IDE and the ESP32 board package.
2. Install the libraries **OneWire** and **DallasTemperature**. Wire, WiFi and WebServer come with the ESP32 package.
3. Open `firmware/GrainGuard_Wheat_v1/GrainGuard_Wheat_v1.ino`.
4. Select the board "ESP32 Dev Module" and your COM port, then Verify and Upload.
5. Open the Serial Monitor at 115200 baud. Check the line that says how many probes were found (expected 6).
6. On a phone, join the Wi-Fi network **GrainGuard** and open `http://192.168.4.1`.

**Change the Wi-Fi password in the code before sharing or deploying.**

## Logging and labels

The Serial Monitor prints one CSV line every 10 s:

```
ms,T1,T2,T3,T4,T5,T6,binT,binRH,ambT,ambRH,grainMC,ambMC,astDays,risk,mcRisk,tempRisk,warmRisk,fan,fanReason,shunt_mV,label
```

Type `0`, `1` or `2` in the Serial Monitor to tag the true state (0 normal, 1 watch, 2 high). This builds a labelled dataset for later training. A sample log is in `data/grain_guard_wheat.csv`.

## Wheat rules used in the firmware

| Signal | Watch | High |
|---|---|---|
| Estimated grain moisture | above 13.5% | 15% or more |
| Grain temperature (median of zones) | 20 °C or more | 27 °C or more |
| A zone vs the median | +2 °C, or +0.5 °C per 10 min | +4 °C, or +1.5 °C per 10 min |

All thresholds are constants at the top of the sketch and can be tuned.

## First results

A 6.4-minute log: zone temperatures stayed within 15.5-16.3 °C, and the in-grain moisture estimate was 16.5-18.5%, which the firmware flags as High. The wheat has **not** been checked with a moisture meter, so this is an uncalibrated estimate.

## Limitations

- The moisture estimate comes from one in-grain sensor. ±2% RH is about ±0.5% moisture. It has not been checked against a moisture meter or an oven-dry test.
- The fan current check is not validated. The shunt reads about 142 mV with the fan off, so the "fan failed" limit needs to be raised and tested with the fan running.
- DS18B20 probes are often clones. Per-probe calibration (ice bath) is still to be done.
- Early warning versus a plain threshold alarm has not been tested yet.
- The "safe days" table was built from shelled-corn data and applied to cereals. Use it as a guide.
- Thresholds are literature guides plus our own tuning, not a certified standard.
- This is a lab demonstrator. Grain dust in real silos is an explosion hazard and needs certified equipment.

## Next tests

1. Moisture meter or oven-dry check
2. Run the fan and set the current limit
3. Ice-bath calibration of each probe
4. 24 h baseline, count false alarms
5. Warm-bag hot-spot runs (5), labelled in the log

## Roadmap: Prototype v2 (planned)

- 3 SHT31 humidity sensors
- SCD40 CO₂ sensor in the headspace
- Second ESP32 node for column B over ESP-NOW
- 75 mm blower and INA219 current sensor
- OLED display
- Camera to look for visible mould, insects or colour change (idea stage, not designed or tested)

## Sources

- PAMI, Equilibrium Moisture Content Charts for Grain Storage Management (wheat moisture table)
- NDSU Extension, Approximate Allowable Storage Time for Cereal Grains
- ICAR-CIPHET (2012-13) and ICRIER, post-harvest loss figures

## Documents

- [Presentation slides](docs/GrainGuard_AI_Slides-Prototype_v1_and_v2_Plan.pdf)

## License

MIT (see LICENSE)
