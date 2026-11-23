#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef enum {
    MOTION_CMD_JOG_UP = 0,   /* run continuously "up" until STOP / deadman */
    MOTION_CMD_JOG_DOWN,     /* run continuously "down" */
    MOTION_CMD_MOVE,         /* move |arg| steps, direction = sign of arg */
    MOTION_CMD_STOP,
    MOTION_CMD_SET_SPEED,    /* arg = steps/second */
    MOTION_CMD_SET_ENABLE,   /* arg = 0/1 (A4988 EN is active-low) */
    MOTION_CMD_HEARTBEAT,    /* refresh deadman only */
} motion_cmd_type_t;

typedef struct {
    motion_cmd_type_t type;
    int32_t arg;
} motion_cmd_t;

typedef struct {
    int32_t pos_steps;  /* microsteps (1 STEP pulse = 1 microstep), relative to boot */
    uint16_t sps;
    bool moving;
    bool enabled;
    bool dir_up;
} motion_state_t;

/* Create the RMT channel, queues and motion task (core 1). */
esp_err_t motion_init(void);

/* Queue a command from any task. Returns false if the queue is full. */
bool motion_post(const motion_cmd_t *cmd, TickType_t timeout);
bool motion_post_simple(motion_cmd_type_t type, int32_t arg, TickType_t timeout);

/* Copy the newest state snapshot. Cheap, never blocks. */
bool motion_snapshot(motion_state_t *out);

/* Set the deadman window in ms (0 disables). Applied while jogging. */
void motion_set_deadman_ms(uint32_t ms);

QueueHandle_t motion_cmd_queue(void);
