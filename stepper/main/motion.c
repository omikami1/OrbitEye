/*
 * Step-pulse generator and motion state machine.
 *
 * Owns STEP/DIR/EN. Runs on core 1 at a priority above the network stack's
 * app tasks so pulse trains are never delayed by WiFi, and blocks in the RMT
 * driver while hardware clocks the pulses (no busy-waiting, no vTaskDelay
 * jitter). All callers talk to it through a queue; nothing else touches the
 * motor pins.
 */

#include "motion.h"

#include <inttypes.h>
#include <stdlib.h>

#include "app_config.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

static const char *TAG = "motion";

#define RMT_RESOLUTION_HZ    1000000u   /* 1 tick = 1 us */
#define RMT_MAX_SYMBOL_TICKS 0x7FFFu    /* duration field is 15 bits */
#define MOTION_TASK_CORE     1
#define MOTION_TASK_PRIO     20
#define MOTION_TASK_STACK    4096

typedef enum {
    MODE_IDLE = 0,
    MODE_JOG,
    MODE_MOVE,
} motion_mode_t;

static QueueHandle_t s_cmd_q;
static QueueHandle_t s_state_q;
static TaskHandle_t  s_task;
static rmt_channel_handle_t   s_chan;
static rmt_encoder_handle_t   s_encoder;
static rmt_symbol_word_t      s_chunk[STEPPER_CHUNK_MAX_STEPS];

static uint16_t        s_sps = STEPPER_DEFAULT_SPS;
static volatile bool   s_enabled;
static volatile uint32_t s_deadman_ms;      /* 0 = disabled */
static int64_t         s_last_cmd_us;
static motion_mode_t   s_mode;
static bool            s_dir_up = true;
static int32_t         s_pos;
static int32_t         s_remaining;         /* MODE_MOVE pulses left (signed) */

/* ------------------------------------------------------------------ state */

static void state_publish(void)
{
    motion_state_t st = {
        .pos_steps = s_pos,
        .sps = s_sps,
        .moving = (s_mode != MODE_IDLE),
        .enabled = s_enabled,
        .dir_up = s_dir_up,
    };
    xQueueOverwrite(s_state_q, &st);
}

bool motion_snapshot(motion_state_t *out)
{
    return xQueuePeek(s_state_q, out, 0) == pdTRUE;
}

void motion_set_deadman_ms(uint32_t ms)
{
    s_deadman_ms = ms;
}

/* ------------------------------------------------------------------- pins */

static void set_enable(bool on)
{
    if (s_enabled == on) {
        return;
    }
    s_enabled = on;
    gpio_set_level(PIN_EN, on ? STEPPER_EN_ENABLED : STEPPER_EN_DISABLED);
    ESP_LOGI(TAG, "driver %s", on ? "enabled" : "disabled (motor free)");
    state_publish();
}

static void set_dir(bool up)
{
    s_dir_up = up;
    gpio_set_level(PIN_DIR, up ? STEPPER_DIR_UP_LEVEL : !STEPPER_DIR_UP_LEVEL);
}

/* --------------------------------------------------------------- stepping */

static int chunk_steps_for_speed(void)
{
    int n = ((int)s_sps * STEPPER_CHUNK_TARGET_MS) / 1000;
    if (n < STEPPER_CHUNK_MIN_STEPS) n = STEPPER_CHUNK_MIN_STEPS;
    if (n > STEPPER_CHUNK_MAX_STEPS) n = STEPPER_CHUNK_MAX_STEPS;
    return n;
}

static void build_chunk(int n)
{
    uint32_t period_ns = 1000000000u / s_sps;
    uint32_t high_ns = STEPPER_STEP_HIGH_US * 1000u;
    if (high_ns >= period_ns) {
        high_ns = period_ns / 2;
    }
    uint32_t high_ticks = high_ns / 1000u;
    uint32_t low_ticks = (period_ns - high_ns) / 1000u;
    if (high_ticks == 0) high_ticks = 1;
    if (low_ticks == 0) low_ticks = 1;
    if (low_ticks > RMT_MAX_SYMBOL_TICKS) low_ticks = RMT_MAX_SYMBOL_TICKS;

    for (int i = 0; i < n; i++) {
        s_chunk[i].level0 = 1;
        s_chunk[i].duration0 = (uint16_t)high_ticks;
        s_chunk[i].level1 = 0;
        s_chunk[i].duration1 = (uint16_t)low_ticks;
    }
}

/* Blocking-transmit one chunk. Returns false on driver error/timeout. */
static bool run_chunk(int n)
{
    build_chunk(n);

    rmt_transmit_config_t tx_cfg = {
        .loop_count = 0,
        .flags.eot_level = 0,   /* leave STEP low when done */
    };
    esp_err_t err = rmt_transmit(s_chan, s_encoder, s_chunk,
                                 n * sizeof(rmt_symbol_word_t), &tx_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rmt_transmit: %s", esp_err_to_name(err));
        return false;
    }

    /* Generous timeout: nominal chunk duration + 50 ms. */
    uint32_t timeout_ms = ((uint32_t)n * 1000u) / s_sps + 50u;
    err = rmt_tx_wait_all_done(s_chan, timeout_ms);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "chunk did not complete (%s)", esp_err_to_name(err));
        return false;
    }
    return true;
}

/* ------------------------------------------------------------- state machine */

static void stop_motion(const char *reason)
{
    if (s_mode == MODE_IDLE) {
        return;
    }
    s_mode = MODE_IDLE;
    s_remaining = 0;
    ESP_LOGI(TAG, "stopped (%s) at %" PRId32 " steps", reason, s_pos);
    state_publish();
}

static void start_jog(bool up)
{
    if (s_mode == MODE_JOG && s_dir_up == up) {
        return;     /* already jogging that way: just a heartbeat refresh */
    }
    set_dir(up);            /* DIR settles long before the next chunk */
    s_mode = MODE_JOG;
    s_remaining = 0;
    set_enable(true);
    ESP_LOGI(TAG, "jog %s @ %u sps", up ? "up" : "down", s_sps);
    state_publish();
}

static void start_move(int32_t steps)
{
    if (steps == 0) {
        return;
    }
    if (steps > 1000000)  steps = 1000000;
    if (steps < -1000000) steps = -1000000;

    set_dir(steps > 0);
    s_remaining = steps;
    s_mode = MODE_MOVE;
    set_enable(true);
    ESP_LOGI(TAG, "move %" PRId32 " steps @ %u sps", steps, s_sps);
    state_publish();
}

static void apply_cmd(const motion_cmd_t *c)
{
    switch (c->type) {
    case MOTION_CMD_JOG_UP:
        start_jog(true);
        break;
    case MOTION_CMD_JOG_DOWN:
        start_jog(false);
        break;
    case MOTION_CMD_MOVE:
        start_move(c->arg);
        break;
    case MOTION_CMD_STOP:
        stop_motion("stop cmd");
        break;
    case MOTION_CMD_SET_SPEED: {
        int32_t sps = c->arg;
        if (sps < STEPPER_MIN_SPS) sps = STEPPER_MIN_SPS;
        if (sps > STEPPER_MAX_SPS) sps = STEPPER_MAX_SPS;
        if (sps != (int32_t)s_sps) {
            s_sps = (uint16_t)sps;
            ESP_LOGI(TAG, "speed = %u sps", s_sps);
            state_publish();   /* takes effect at the next chunk */
        }
        break;
    }
    case MOTION_CMD_SET_ENABLE:
        set_enable(c->arg != 0);
        break;
    case MOTION_CMD_HEARTBEAT:
    default:
        break;
    }
    s_last_cmd_us = esp_timer_get_time();
}

static void motion_task(void *arg)
{
    motion_cmd_t cmd;

    ESP_LOGI(TAG, "motion task on core %d, prio %d, default %u sps",
             xPortGetCoreID(), uxTaskPriorityGet(NULL), s_sps);

    for (;;) {
        if (s_mode == MODE_IDLE) {
            if (xQueueReceive(s_cmd_q, &cmd, portMAX_DELAY) == pdTRUE) {
                apply_cmd(&cmd);
            }
            continue;
        }

        /* Active: drain every pending command first (non-blocking). */
        while (xQueueReceive(s_cmd_q, &cmd, 0) == pdTRUE) {
            apply_cmd(&cmd);
        }
        if (s_mode == MODE_IDLE) {
            continue;
        }

        if (s_mode == MODE_JOG && s_deadman_ms != 0) {
            int64_t idle_us = esp_timer_get_time() - s_last_cmd_us;
            if (idle_us > (int64_t)s_deadman_ms * 1000) {
                stop_motion("deadman timeout");
                continue;
            }
        }

        int n = chunk_steps_for_speed();
        if (s_mode == MODE_MOVE) {
            int32_t left = s_remaining > 0 ? s_remaining : -s_remaining;
            if (left < n) {
                n = (int)left;
            }
            if (n <= 0) {
                stop_motion("move complete");
                continue;
            }
        }

        if (!s_enabled) {
            stop_motion("driver disabled");
            continue;
        }

        if (!run_chunk(n)) {
            stop_motion("rmt error");
            continue;
        }

        s_pos += s_dir_up ? n : -n;
        if (s_mode == MODE_MOVE) {
            s_remaining += s_dir_up ? -n : n;
            if (s_remaining == 0) {
                stop_motion("move complete");
                continue;
            }
        }
        state_publish();
    }
}

/* ------------------------------------------------------------------- setup */

esp_err_t motion_init(void)
{
    /* Safe pin state first: driver off, no step activity. */
    gpio_set_level(PIN_EN, STEPPER_EN_DISABLED);
    gpio_set_level(PIN_DIR, 0);
    gpio_set_level(PIN_STEP, 0);

    s_cmd_q = xQueueCreate(8, sizeof(motion_cmd_t));
    s_state_q = xQueueCreate(1, sizeof(motion_state_t));
    if (!s_cmd_q || !s_state_q) {
        return ESP_ERR_NO_MEM;
    }
    state_publish();

    rmt_tx_channel_config_t chan_cfg = {
        .gpio_num = PIN_STEP,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
    };
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&chan_cfg, &s_chan), TAG, "new tx channel");

    rmt_copy_encoder_config_t enc_cfg = {};
    ESP_RETURN_ON_ERROR(rmt_new_copy_encoder(&enc_cfg, &s_encoder), TAG, "new encoder");

    ESP_RETURN_ON_ERROR(rmt_enable(s_chan), TAG, "enable channel");

    if (xTaskCreatePinnedToCore(motion_task, "motion", MOTION_TASK_STACK, NULL,
                                MOTION_TASK_PRIO, &s_task, MOTION_TASK_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "ready: RMT %u Hz resolution, %d..%d sps, chunk ~%d ms, 1/%d microsteps",
             RMT_RESOLUTION_HZ, STEPPER_MIN_SPS, STEPPER_MAX_SPS,
             STEPPER_CHUNK_TARGET_MS, TMC_MICROSTEPS);
    return ESP_OK;
}

bool motion_post(const motion_cmd_t *cmd, TickType_t timeout)
{
    return xQueueSend(s_cmd_q, cmd, timeout) == pdTRUE;
}

bool motion_post_simple(motion_cmd_type_t type, int32_t arg, TickType_t timeout)
{
    motion_cmd_t cmd = { .type = type, .arg = arg };
    return motion_post(&cmd, timeout);
}

QueueHandle_t motion_cmd_queue(void)
{
    return s_cmd_q;
}
