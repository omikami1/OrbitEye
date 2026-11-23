/*
 * Minimal UART REPL so the motion engine can be exercised over `idf.py monitor`
 * before the WiFi portal exists. Posts to the motion command queue only.
 */

#include "console.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_config.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "motion.h"
#include "tmc2209.h"
#include "web_server.h"
#include "wifi_ap.h"

static const char *TAG = "console";

#define CONSOLE_TASK_PRIO  3
#define CONSOLE_TASK_STACK 4096
#define CONSOLE_TASK_CORE  0

static void reply(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void reply(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\r\n");
    fflush(stdout);
}

static void print_help(void)
{
    reply("commands:");
    reply("  up             jog up (continuous)");
    reply("  down           jog down (continuous)");
    reply("  stop           stop motion");
    reply("  move <steps>   relative move, signed (e.g. move -800)");
    reply("  speed <sps>    %d..%d steps/second", STEPPER_MIN_SPS, STEPPER_MAX_SPS);
    reply("  en <0|1>       driver enable (1 = energized)");
    reply("  status         show position/speed/state");
    reply("  net            WiFi stations, WS clients, heap");
    reply("  tmc            dump TMC2209 identity and status");
    reply("  help           this text");
}

static void print_status(void)
{
    motion_state_t st;
    if (!motion_snapshot(&st)) {
        reply("no state yet");
        return;
    }
    reply("pos=%" PRId32 " steps  sps=%u  moving=%d  dir=%s  enabled=%d",
          st.pos_steps, st.sps, st.moving, st.dir_up ? "up" : "down", st.enabled);
}

static bool post(motion_cmd_type_t type, int32_t arg)
{
    if (!motion_post_simple(type, arg, 0)) {
        reply("error: command queue full");
        return false;
    }
    return true;
}

static void handle_line(char *line)
{
    /* Trim leading space and split off the first token. */
    while (*line == ' ' || *line == '\t') line++;
    char *arg = line;
    while (*arg && !isspace((unsigned char)*arg)) arg++;
    if (*arg) {
        *arg++ = '\0';
        while (*arg == ' ' || *arg == '\t') arg++;
    }

    if (line[0] == '\0') {
        return;
    }

    if (strcmp(line, "up") == 0) {
        post(MOTION_CMD_JOG_UP, 0);
    } else if (strcmp(line, "down") == 0) {
        post(MOTION_CMD_JOG_DOWN, 0);
    } else if (strcmp(line, "stop") == 0) {
        post(MOTION_CMD_STOP, 0);
    } else if (strcmp(line, "move") == 0) {
        if (*arg == '\0') {
            reply("usage: move <steps>");
        } else {
            long v = strtol(arg, NULL, 10);
            post(MOTION_CMD_MOVE, (int32_t)v);
        }
    } else if (strcmp(line, "speed") == 0) {
        if (*arg == '\0') {
            reply("usage: speed <sps>");
        } else {
            long v = strtol(arg, NULL, 10);
            post(MOTION_CMD_SET_SPEED, (int32_t)v);
        }
    } else if (strcmp(line, "en") == 0) {
        if (*arg == '\0') {
            reply("usage: en <0|1>");
        } else {
            post(MOTION_CMD_SET_ENABLE, strtol(arg, NULL, 10) != 0);
        }
    } else if (strcmp(line, "status") == 0) {
        print_status();
    } else if (strcmp(line, "net") == 0) {
        reply("stations=%d  ws clients=%d  heap=%" PRIu32 "  heap_min=%" PRIu32,
              wifi_ap_sta_count(), web_server_client_count(),
              (uint32_t)esp_get_free_heap_size(),
              (uint32_t)esp_get_minimum_free_heap_size());
    } else if (strcmp(line, "tmc") == 0) {
        tmc2209_info_t info;
        tmc2209_get_info(&info);
        reply("TMC2209 present=%d version=0x%02x usteps=1/%u current=%u mA %s",
              info.present, info.version, info.microsteps, info.current_ma,
              info.stealthchop ? "stealthchop" : "spreadcycle");
        tmc2209_log_status();
    } else if (strcmp(line, "help") == 0 || strcmp(line, "?") == 0) {
        print_help();
    } else {
        reply("unknown command '%s' (try 'help')", line);
    }
}

static void console_task(void *arg)
{
    char line[64];
    size_t len = 0;

    ESP_LOGI(TAG, "REPL on UART0 -- type 'help'");
    print_help();
    printf("stepper> ");
    fflush(stdout);

    for (;;) {
        int c = fgetc(stdin);
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(50));
            clearerr(stdin);
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            line[len] = '\0';
            len = 0;
            handle_line(line);
            printf("stepper> ");
            fflush(stdout);
            continue;
        }
        if ((c == 0x7F || c == '\b')) {
            if (len > 0) {
                len--;
            }
            continue;
        }
        if (len + 1 < sizeof(line)) {
            line[len++] = (char)c;
        }
    }
}

void console_start(void)
{
    xTaskCreatePinnedToCore(console_task, "console", CONSOLE_TASK_STACK, NULL,
                            CONSOLE_TASK_PRIO, NULL, CONSOLE_TASK_CORE);
}
