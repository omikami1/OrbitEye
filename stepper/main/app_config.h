#pragma once

#include "driver/gpio.h"

/*
 * A4988 wiring (see circuit.sch/simple.txt)
 *
 *   ESP32 GPIO26 -> STEP
 *   ESP32 GPIO27 -> DIR
 *   ESP32 GPIO25 -> EN
 */
#define PIN_STEP GPIO_NUM_26
#define PIN_DIR  GPIO_NUM_27
#define PIN_EN   GPIO_NUM_25

/* A4988 EN is active-low: high = driver disabled, motor free. */
#define STEPPER_EN_DISABLED 1
#define STEPPER_EN_ENABLED  0

/* Which level on DIR means "up" */
#define STEPPER_DIR_UP_LEVEL 1

/* Step-rate limits (steps/second) */
#define STEPPER_DEFAULT_SPS 800
#define STEPPER_MIN_SPS     100
#define STEPPER_MAX_SPS     4000

/* RMT pulse shape: 1 MHz resolution, 2 us high time (A4988 needs >= 1 us) */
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

/* Console REPL for bench testing (dev only). */
#define STEPPER_ENABLE_CONSOLE_REPL 1
