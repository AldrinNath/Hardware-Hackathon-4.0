/** @file board.h
 * @brief Declarative AI-Thinker ESP32-CAM identity and schematic polarities.
 * Raw wiring values belong to app_config.h; this module performs no I/O.
 */
#ifndef BOARD_H
#define BOARD_H

#include <stdbool.h>
#include <stdint.h>
#include "app_config.h"

#define BOARD_NAME "AI-Thinker ESP32S-CAM"
#define BOARD_LED_ACTIVE_LEVEL (0U)
#define BOARD_FLASH_ACTIVE_LEVEL (1U)
#define BOARD_UART_PORT APP_UART_PORT
#define BOARD_UART_TX_GPIO APP_UART_TX_GPIO
#define BOARD_UART_RX_GPIO APP_UART_RX_GPIO
#define BOARD_FLASH_LED_GPIO APP_FLASH_LED_GPIO
#define BOARD_STATUS_LED_GPIO APP_LED_GPIO

/**
 * @brief Returns the static board-layout identifier without accessing hardware.
 * @return Borrowed immutable string valid for the lifetime of the firmware.
 * @note Non-blocking; requires no initialization.
 */
const char *board_name(void);

/**
 * @brief Converts a logical status indication to the schematic's active-low level.
 * @param[in] on True requests illumination; false requests darkness.
 * @return GPIO level 0 for on or 1 for off; does not drive the pin.
 * @note Non-blocking and independent of hardware initialization.
 */
static inline uint32_t board_led_level(bool on)
{
    return on ? BOARD_LED_ACTIVE_LEVEL : 1U;
}

#endif /* BOARD_H */
