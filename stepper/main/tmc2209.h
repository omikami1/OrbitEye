#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Minimal TMC2209 UART driver (single-wire PDN_UART bus, address 0).
 *
 * Only the registers this project needs are exposed. All calls are blocking
 * for at most ~20 ms and must not be used from an ISR.
 */

typedef struct {
    bool     present;
    uint8_t  version;      /* IOIN version field, 0x21 for TMC2209 */
    uint32_t ifcnt;        /* interface counter, increments per write */
    uint32_t drv_status;
    uint16_t microsteps;
    uint16_t current_ma;
    bool     stealthchop;
} tmc2209_info_t;

esp_err_t tmc2209_init(void);

bool tmc2209_present(void);
void tmc2209_get_info(tmc2209_info_t *out);

bool tmc2209_write_reg(uint8_t reg, uint32_t value);
bool tmc2209_read_reg(uint8_t reg, uint32_t *value);

bool tmc2209_set_current_ma(uint16_t ma);
bool tmc2209_set_microsteps(uint16_t microsteps);
bool tmc2209_set_stealthchop(bool on);

/* SG_RESULT (0..510): higher = less mechanical load / no stall. */
uint16_t tmc2209_stallguard(void);

void tmc2209_log_status(void);
