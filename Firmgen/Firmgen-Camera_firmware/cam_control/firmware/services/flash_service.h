/** @file flash_service.h
 * @brief Portable flash duty limiting and 32-bit elapsed-time policy; no I/O ownership.
 */
#ifndef FLASH_SERVICE_H
#define FLASH_SERVICE_H
#include <stdbool.h>
#include <stdint.h>
typedef struct
{
    uint32_t started_ms;
    uint8_t level_percent;
    bool is_on;
} flash_state_t;
/** @brief Applies a requested logical state and caps its level.
 * @param[in,out] state Non-null owner-private state, initially zero.
 * @param[in] on Requested state; zero level always produces inactive output.
 * @param[in] level_percent Requested duty in [0,100].
 * @param[in] now_ms Wrapping 32-bit milliseconds.
 * @return False for invalid arguments without mutation; true otherwise.
 * @note Repeated on does not extend deadline; off then on starts a new window. No blocking.
 */
bool flash_service_command(flash_state_t *state, bool on, uint8_t level_percent, uint32_t now_ms);
/** @brief Expires a flash window using unsigned elapsed milliseconds.
 * @param[in,out] state Owner-private initialized state, NULL ignored.
 * @param[in] now_ms Wrapping 32-bit milliseconds; call at least once per counter wrap.
 * @note Non-blocking; supported timeout is less than half of the counter range.
 */
void flash_service_tick(flash_state_t *state, uint32_t now_ms);
#endif
