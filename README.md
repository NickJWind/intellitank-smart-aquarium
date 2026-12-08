# IntelliTank: ESP32 Smart Aquarium Controller

An ESP32-based system that automates the routine care of a freshwater aquarium. It monitors temperature, ammonia, water level and food level, runs automatic water changes and feeding, and reports to a phone app over Wi-Fi. It was built as a two-person product design project for *ELEC3117 Electrical Engineering Design* at UNSW Sydney (2024).

| Prototype (front) | Prototype (rear) |
|---|---|
| ![IntelliTank prototype, front](docs/images/system_front.png) | ![IntelliTank prototype, rear](docs/images/system_rear.png) |

## What it does

- **Automatic water changes.** A custom 3D-printed centrifugal pump empties part of the tank. A servo valve then doses dechlorinator, and a solenoid valve refills the tank to its original level. A water change can be started from the app, by high temperature (this doubles as automatic cooling) or by a high ammonia reading.
- **Multi-point temperature monitoring.** Four DS18B20 probes sit in the corners of the tank. If one reads more than 0.5 °C away from the others, the system flags a hot or cold spot, which usually points to poor water flow in that area.
- **Level sensing.** HC-SR04 ultrasonic sensors measure the tank water level, the food left in the feeder and the dechlorinator remaining.
- **Automatic feeder.** A servo-driven hopper with a rotating arm drops a measured portion of food.
- **Remote monitoring.** A Blynk mobile app shows live temperature and food level, with buttons to feed and to start a water change.
- **Battery backup.** Li-ion cells keep the system running through a power outage, as power outages can be a disaster for aquariums.

![High-level block diagram](docs/images/block_diagram.png)

## My contributions

I was responsible for the control system, firmware, PCB, temperature sensing and actuation hardware, and most of the mechanical parts. My teammate designed the battery backup and power supply, the ammonia sensor and the dechlorinator mechanism.

### Firmware (ESP32, C++ / Arduino)

[`firmware/IntelliTank/IntelliTank.ino`](firmware/IntelliTank/IntelliTank.ino)

- **Timer-driven architecture.** A `BlynkTimer` schedules each task on its own interval: food level every 1 s, ammonia every 2 s, temperature every 5 s, water-change control every 100 ms. This keeps `loop()` free for Blynk's network handling.
- **Water-change sequence.** A shared `waterChange` flag can be set by the app, the temperature check or the ammonia check. The cycle then runs:
  1. Pump the tank down by a set height (4 cm), monitoring the level with the ultrasonic sensor.
  2. Dose dechlorinator through the servo valve.
  3. Open the solenoid valve until the original level is restored.
- **Pump current limiting.** The 12 V pump is driven at about 55 % duty and 111 Hz (5 ms on, 4 ms off). This keeps its current under load to about 790 mA while it still has enough head to push water over the tank rim.
- **Sensor drivers.**
  - DS18B20 temperature probes are discovered on the one-wire bus at boot and set to 9-bit resolution (DallasTemperature library).
  - HC-SR04 echo times are converted to distance, and the food level is mapped to a 0–100 % gauge.
  - The ammonia photodiode is read through the 12-bit ADC.
- **Feeder.** The servo sweeps in 1° steps every 15 ms (ESP32Servo library). The slow sweep lets food collect behind the arm before it drops, and the sweep angle sets the portion size.
- **Blynk app.** The app is set up with virtual pins:

  | Pin | Function |
  |---|---|
  | V1 | Feed button |
  | V2 | Food level gauge |
  | V3 | Water-change button |
  | V4 | Temperature readout |
  | V0 | Status LED |

### PCB design (KiCad 8)

| Iteration 1 (90 × 102 mm) | Iteration 2 (80 × 120 mm) |
|---|---|
| ![PCB iteration 1](docs/images/pcb_iteration_1.png) | ![PCB iteration 2](docs/images/pcb_iteration_2.png) |

- **Two two-layer boards** were designed around the ESP32-WROOM-32E module, with JST connectors for every sensor and actuator. Gerber and drill files for both are in [`hardware/pcb/`](hardware/pcb).
- **ESP32 support circuitry.** Strapping pins are left at their datasheet defaults, and BOOT/EN push-buttons handle firmware download, with GPIO0 held low while flashing.
- **Iteration 1** had boot problems and some incorrect footprints. Iteration 2 fixed the footprints, added proper power rails and improved the routing.
- **Iteration 2** had a persistent short on the motor-driver IC that stopped the ESP32 from booting, so the final demonstration did not consistenly run reliably. The fixes planned for a third iteration are listed under [Results and lessons learned](#results-and-lessons-learned).

### Sensing and actuation circuits

Schematics are in [`hardware/schematics/`](hardware/schematics).

- **Pump and solenoid driver.**
  - The original L293 driver could not supply the current and was expensive, so it was replaced with IRL3803 logic-level N-MOSFETs as low-side switches, driven straight from the ESP32's 3.3 V GPIO (17 and 21).
  - Each load has an SF64G flyback diode and a gate pull-down resistor.
  - The pump motor (PAN14EE12AA1, 12 V, 15,000 rpm with no load) draws an inrush current of 4.9 A. The MOSFET can handle this with plenty of margin, and bulk decoupling keeps the 12 V rail from sagging.
  - The 12 V normally-closed solenoid valve draws about 470 mA steady state, after a 1 A start-up peak.
- **Temperature.** Each DS18B20 has a 4.7 kΩ pull-up on its one-wire data line and runs from 3.3 V.
- **Ultrasonic level sensors.**
  - The three HC-SR04s share one trigger line (GPIO32), with separate echo lines (GPIO33, 22, 27).
  - They run at their nominal 5 V, so each echo line is stepped down to about 3.3 V with a 22 kΩ / 44 kΩ voltage divider.
  - I also worked out the echo timing for sound crossing the air–water boundary: about 580 µs round trip in a 30 cm tank. Echoes wouldn't overlap the next trigger unless the tank were more than about 7 m deep.
- **Indicator LEDs.** A chain of WS2812B addressable LEDs on one GPIO (19), through a 330 Ω series resistor, replaces eight separate LED outputs.

### Mechanical design (3D-printed)

Renders are in [`cad/`](cad).

| Centrifugal pump housing and impeller | Automatic feeder | Main electronics module |
|---|---|---|
| ![Pump](cad/pump_housing.png) | ![Feeder](cad/feeder.png) | ![Main module](cad/main_module.png) |

- **Centrifugal pump.** The impeller design draws on published tests of 3D-printed impellers and on industrial pump practice.
- **Other printed parts.** These include the feeder hopper with its rotating arm, the main electronics enclosure, adapters joining the solenoid valve to standard aquarium tubing, a water-level sensor mount, and screw-on temperature probe mounts that fit any tank size.

### Business and development planning

- **Bill of materials and unit cost.** About AUD $51 per unit in components, plus estimates for assembly, testing, packaging and overheads.
- **Five-year financial plan.** Projected NPV of AUD $563,284 and IRR of 28.1 %.
- **Development plan.** A work breakdown, timeline and technical, project and business risk assessments covering the path to production.

## Results and lessons learned

**Worked well:**
- The pump drew less current than expected and moved water reliably.
- The temperature readings reached the app without problems.
- The water-level sensor worked without any noise filtering.
- The battery backup and the Blynk app both performed well.

**Didn't work in the demo:**
- **Custom PCB.** It wouldn't boot (see above), so the demo could not show everything at once.
- **Indicator LEDs.** They behaved erratically because the PCB had no per-LED decoupling capacitors.
- **Solenoid valve and some level sensors.** These didn't perform reliably in the final demonstration.
- **Ammonia sensor.** It was never calibrated against known concentrations.

**Next iteration:**
- **PCB:**
  - Replace the motor-driver IC with discrete MOSFETs.
  - Move to SMD parts.
  - Add a decoupling capacitor at each LED.
  - Put all temperature probes on one shared one-wire bus.
  - Lay the board out to fit the enclosure.
- **Firmware:**
  - Average all four temperature probes. The current code reads only the first one.
  - Drive the indicator LEDs (FastLED).
  - Replace the blocking `while` loops in the water-change routine with a non-blocking state machine, so Blynk stays responsive during a water change.

## Repository layout

```
firmware/IntelliTank/
  IntelliTank.ino         ESP32 firmware (Arduino framework)
  secrets.example.h       Template for Wi-Fi and Blynk credentials
hardware/
  pcb/iteration-1/        Gerber and drill files, first board
  pcb/iteration-2/        Gerber and drill files, second board
  schematics/             Driver and sensor sub-circuit schematics
cad/                      Renders of the 3D-printed parts
docs/images/              Photos, block diagram, PCB renders
```

## Author

Nicholas Wind, Quantum Engineering (BE Hons), UNSW Sydney
