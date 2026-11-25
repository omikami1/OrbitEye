#pragma once

#include "driver/gpio.h"
#include "driver/uart.h"

/*
 * TMC2209 wiring (see circuit.sch/simple.txt and tmc2209-v1.3-pinout.webp)
 *
 *   ESP32 GPIO26 -> STEP
 *   ESP32 GPIO27 -> DIR
 *   ESP32 GPIO25 -> EN      (active-low)
 *   ESP32 GPIO16 -> module RX     (BTT V1.3 already has 1 k in series on RX)
 *   ESP32 GPIO17 <- module TX     (direct)
 *
 * MS1/MS2 tied to GND  -> UART address 0
 * CLK tied to GND      -> internal clock
 *
 * DIAG is not wired in v1; stall monitoring is done over UART (SG_RESULT).
 *
 * IMPORTANT: TMC2209 VIO must be 3.3 V. Its logic thresholds are referenced
 * to VIO, so powering VIO from 5 V makes 3.3 V ESP32 signals marginal.
 */
#define PIN_STEP GPIO_NUM_26
#define PIN_DIR  GPIO_NUM_27
#define PIN_EN   GPIO_NUM_25

#define PIN_TMC_TX GPIO_NUM_16
#define PIN_TMC_RX GPIO_NUM_17

#define TMC_UART_PORT UART_NUM_1
#define TMC_UART_BAUD 115200
#define TMC_UART_ADDR 0

/* Module sense resistor (BTT/FYSETC TMC2209 stepsticks use 0.11 ohm). */
#define TMC_RSENSE_OHM 0.11f

/* Motor current (RMS mA) and hold-current percentage. */
#define TMC_CURRENT_MA   800
#define TMC_IHOLD_PERCENT 50

/* Microsteps per full step (UART-controlled; 1/16 = 3200 per rev on a 1.8deg motor). */
#define TMC_MICROSTEPS 16

/* 1 = StealthChop (quiet), 0 = SpreadCycle (more torque at speed). */
#define TMC_STEALTHCHOP 1

/* A4988-compatible EN levels kept for clarity; TMC2209 uses the same polarity. */
#define STEPPER_EN_DISABLED 1
#define STEPPER_EN_ENABLED  0

/* Which level on DIR means "up" */
#define STEPPER_DIR_UP_LEVEL 1

/* Step-rate limits (microsteps/second) */
#define STEPPER_DEFAULT_SPS 800
#define STEPPER_MIN_SPS     100
#define STEPPER_MAX_SPS     4000

/* RMT pulse shape: 1 MHz resolution, 2 us high time (TMC2209 needs >= 100 ns). */
#define STEPPER_STEP_HIGH_US 2

/*
 * Chunking: pulses are sent in hardware bursts sized for ~20 ms of motion.
 * This bounds STOP latency and speed-change latency while keeping the
 * position counter exact (a chunk is always completed, never aborted).
 */
#define STEPPER_CHUNK_TARGET_MS 20
#define STEPPER_CHUNK_MIN_STEPS 4
#define STEPPER_CHUNK_MAX_STEPS 40

/*
 * Deadman: while jogging, if no command/heartbeat arrives within this window,
 * the motion task stops. 0 = disabled (bench/console mode).
 */
#define STEPPER_DEADMAN_MS 2000

/* SoftAP portal */
#define STEPPER_AP_SSID_PREFIX "OrbitEye-"
#define STEPPER_AP_PASSWORD    "orbiteye123"  /* >= 8 chars = WPA2, "" = open */
#define STEPPER_AP_CHANNEL     6
#define STEPPER_AP_MAX_CONN    4
/*
 * AP inactivity deauth. The WiFi default is 300 s, which kicks a phone that is
 * merely idle (and then the page looks "broken" until it re-associates).
 * 0 is rejected by the driver for AP mode, so use a long window instead; dead
 * stations are reaped by the WS heartbeat on the application side.
 */
#define STEPPER_AP_INACTIVE_S  3600

/* Console REPL for bench testing (dev only). */
#define STEPPER_ENABLE_CONSOLE_REPL 1
