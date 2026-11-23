# Wiring & bring-up — ESP32 + TMC2209

Module pinout: [`circuit.sch/tmc2209-v1.3-pinout.webp`](../circuit.sch/tmc2209-v1.3-pinout.webp)

Current schematic: [`circuit.sch/stepper-tmc2209.png`](../circuit.sch/stepper-tmc2209.png)
(spec in [`circuit.sch/simple.txt`](../circuit.sch/simple.txt)).

## Pin map

| ESP32 | TMC2209 | Note |
|---|---|---|
| GPIO26 | STEP | RMT pulse output (2 µs high) |
| GPIO27 | DIR | high = "up" |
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

Power: 12 V → buck → 5 V → ESP32 `5V`. ESP32 `3V3` → TMC `VIO`.

## Bring-up checklist

1. **Power off.** Set the buck output to 5.0 V *before* the ESP32 is connected.
2. Wire the common ground first (PSU, buck, ESP32, TMC2209).
3. Verify with a multimeter that the motor's two coils read ~1–3 Ω each
   (OA1–OA2 and OB1–OB2); never connect a coil pair across the two coils.
4. Double-check **VIO = 3.3 V**. On the BTT V1.3 the 1 kΩ is on the `RX` pad,
   so ESP32 TX goes straight to `RX` and ESP32 RX to `TX` — no extra resistor.
5. Seat the TMC2209 with the correct orientation (EN/STEP side vs VM side —
   reversing a stepstick destroys it).
6. Power on and confirm 12 V at VM, 5 V at the ESP32, 3.3 V at VIO.
7. `idf.py -p /dev/ttyUSB0 monitor` — expect:
   `tmc2209: TMC2209 online: version 0x21, 16 usteps (1/16), 800 mA rms, StealthChop`
8. Type `tmc` → check `DRV_STATUS`, `SG`, `IFCNT`.
9. Type `en 1`, then `move 3200` → exactly one revolution at 1/16 microstepping.
10. Tune: `TMC_CURRENT_MA` in `main/app_config.h` (start low, raise only until
    the motor is reliable).

## Safety

- **Never unplug the motor while VM is powered** — the coil inductance spikes
  and kills the driver.
- TMC2209 runs hot by design; fit the heatsink.
- With EN high (boot default) the motor free-wheel; firmware enables it only
  when a motion command arrives.
- If the driver does not answer on UART the firmware keeps running and logs a
  warning; motion commands are refused rather than stepping blindly.

## Rebuild / flash

```sh
source ~/.espressif/tools/activate_idf_v6.0.2.sh   # or: idf-on
cd stepper
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```
