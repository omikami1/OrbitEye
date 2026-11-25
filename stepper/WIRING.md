# Wiring & bring-up — OrbitEye pan mount (ESP32 + TMC2209)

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
   (A1–A2 and B1–B2). Wires that beep together are one coil; never put one
   coil on A and the other on B.
4. Double-check **VIO = 3.3 V**. On the BTT V1.3 the 1 kΩ is on the `RX` pad,
   so ESP32 TX goes straight to `RX` and ESP32 RX to `TX` — no extra resistor.
5. Match every wire to the module **silkscreen label** (EN/MS1/MS2/RX/TX/CLK/
   STEP/DIR on one edge, VS/GND/A2/A1/B1/B2/VIO/GND on the other). Reversing
   VS and GND destroys the driver.
6. Power on and confirm 12 V at VS, 5 V at the ESP32, 3.3 V at VIO.
7. `idf.py -p /dev/ttyUSB0 monitor` — expect:
   `tmc2209: TMC2209 online: version 0x21, 16 usteps (1/16), 773 mA rms, StealthChop`
   (773 mA is the nearest CS step to the 800 mA target with RSENSE = 0.11 Ω.)
8. Type `tmc` → check `DRV_STATUS`, `SG`, `IFCNT`.
9. Type `en 1`, then `move 3200` → exactly one revolution at 1/16 microstepping.
10. Tune: `TMC_CURRENT_MA` in `main/app_config.h` (start low, raise only until
    the motor is reliable).

## Safety

- **Never unplug the motor while VS is powered** — the coil inductance spikes
  and kills the driver.
- TMC2209 runs hot by design; fit the heatsink.
- With EN high (boot default) the motor free-wheels; firmware enables it only
  when a motion command arrives.
- If the driver does not answer on UART the firmware keeps running and logs a
  warning. Step pulses are still generated (the driver may work on STEP/DIR
  even when UART is miswired), so treat a `no TMC2209 response` warning as
  "fix the UART wiring", not as a motion interlock.
- Size the 12 V supply for the motor: ≥ 1 A per phase is a safe starting point
  for a typical NEMA17 at 800 mA RMS.

## Portal / WiFi

- **Socket health**: `session_close()` must call `close(fd)` itself — IDF only
  closes the socket when `close_fn` is NULL. The previous omission leaked one
  lwIP socket per HTTP/WS session; after a few tab closes `accept()` failed with
  `ENFILE (23)` until reboot. The WS PING/PONG and 12 s liveness timer are kept
  as defence in depth, but the leak was the actual root cause.
- **Idle phones**: the SoftAP no longer deauths an idle station after 300 s
  (`STEPPER_AP_INACTIVE_S`) and delivers buffered traffic on every beacon
  (DTIM = 1). The page also forces a clean reconnect if it sees no telemetry
  for 5 s, which covers half-open sockets after phone sleep.
- **Diagnostics**: serial command `net` prints associated stations, registered
  WS clients and free/heap-high-water. Watch `heap` across connect/disconnect
  cycles; it should return to the same value (a falling value means a leak).
- **Expected log on connect/disconnect**:
  `station joined ... (aid N, heap ...)` / `ws client 5 connected (1 total, heap ...)`
  then `ws client 5 gone (0 total, heap ...)` when the page closes.
- If the portal is unreachable but the AP is up, check `net`: `ws clients`
  stuck above 0 with no browser open is the signature of a stale session (now
  reaped automatically).

## Rebuild / flash

```sh
source ~/.espressif/tools/activate_idf_v6.0.2.sh   # or: idf-on
cd stepper
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```
