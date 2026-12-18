/** @file flash_service.c
 * @brief Flash cap and auto-off policy, exclusively owned by the PWM worker.
 */
#include "flash_service.h"
#include "app_config.h"
#include <stddef.h>
_Static_assert(APP_FLASH_DUTY_CAP_PERCENT > 0U && APP_FLASH_DUTY_CAP_PERCENT < 100U, "PWM cap must be 1..99");
_Static_assert(APP_FLASH_TIMEOUT_MS > 0U && APP_FLASH_TIMEOUT_MS < 0x80000000UL, "Bounded timeout required");
bool flash_service_command(flash_state_t *state, bool on, uint8_t level_percent, uint32_t now_ms)
{
    if ((state == NULL) || (level_percent > 100U)) { return false; }
    flash_service_tick(state, now_ms);
    if (on && (level_percent != 0U))
    {
        if (!state->is_on) { state->started_ms = now_ms; }
        state->is_on = true;
        state->level_percent = level_percent > APP_FLASH_DUTY_CAP_PERCENT ?
            APP_FLASH_DUTY_CAP_PERCENT : level_percent;
    }
    else { state->is_on = false; state->level_percent = 0U; }
    return true;
}
void flash_service_tick(flash_state_t *state, uint32_t now_ms)
{
    if ((state != NULL) && state->is_on && ((uint32_t)(now_ms - state->started_ms) >= APP_FLASH_TIMEOUT_MS))
    { state->is_on = false; state->level_percent = 0U; }
}
