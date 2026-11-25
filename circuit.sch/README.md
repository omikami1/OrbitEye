# OrbitEye circuit

ESP32 DevKit V1 + BigTreeTech TMC2209 V1.3 (UART mode) driving a NEMA17
stepper that pans the phone mount.

![OrbitEye wiring schematic](stepper-tmc2209.png)

## Pin map

| ESP32 | TMC2209 | Note |
|---|---|---|
| GPIO26 | STEP | RMT pulse output (2 µs high) |
| GPIO27 | DIR | high = pan left |
| GPIO25 | EN | **active-low**: high = driver off / motor free |
| GPIO16 | **RX** pad | UART TX, 115200 8N1 (V1.3 has the 1 kΩ in series) |
| GPIO17 | **TX** pad | UART RX, direct |
| 3V3 | VIO | **never 5 V** — logic thresholds follow VIO |
| GND | GND | common with PSU + buck |
| — | MS1 → GND | UART address 0 |
| — | MS2 → GND | UART address 0 |
| — | CLK → GND | internal clock |
| — | A1 / A2 / B1 / B2 | motor coil A / coil B |
| 12 V | VS | motor supply (= VM on other labels) |

Power: `12 V → buck → 5 V → ESP32 5V`, and `ESP32 3V3 → TMC VIO`.
All grounds share one node (PSU, buck in/out, ESP32, TMC2209).

Decoupling: 100 µF + 100 nF across `VS/GND`, 470 µF + 100 nF across the
ESP32 `5V/GND`.

## Module pinout reference

![BTT TMC2209 V1.3 pinout](tmc2209-v1.3-pinout.webp)

## Files in this directory

| File | Purpose |
|---|---|
| `stepper-tmc2209.png` | **current** schematic |
| `stepper-tmc2209.excalidraw` | editable source for the current schematic |
| `simple.txt` | plain-text wiring spec used to draw the schematic |
| `tmc2209-v1.3-pinout.webp` | BTT V1.3 pinout reference |
| `stepper.png`, `stepper.excalidraw` | superseded A4988 draft — do **not** wire from these |

## Safety

- **TMC2209 VIO must be 3.3 V.** Powering VIO from 5 V makes ESP32 logic
  thresholds marginal.
- Never unplug the motor while VS is powered — coil inductance can kill the
  driver.
- Reversing VS and GND destroys the module. Fit the heatsink; TMC2209 runs hot.

Full bring-up checklist and portal troubleshooting:
[`stepper/WIRING.md`](../stepper/WIRING.md) ·
[back to the project README](../README.md)
