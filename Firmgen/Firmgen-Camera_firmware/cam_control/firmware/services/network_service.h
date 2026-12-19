/** @file network_service.h
 * @brief Portable SoftAP configuration validation and startup policy.
 */
#ifndef NETWORK_SERVICE_H
#define NETWORK_SERVICE_H
#include <stdint.h>

typedef enum
{
    NETWORK_OK = 0,
    NETWORK_INVALID_CONFIG,
    NETWORK_PLATFORM_ERROR
} network_status_t;

typedef struct
{
    const char *ssid;
    const char *password;
    uint8_t channel;
} network_config_t;

/** @brief Validates bounded SSID/password strings and channel 1 through 13.
 * @param[in] config Borrowed configuration; strings must be NUL terminated.
 * @return NETWORK_OK for SSID 1–32 bytes and password 8–63 printable ASCII bytes;
 * NETWORK_INVALID_CONFIG for null pointers or invalid values. Does no I/O.
 */
network_status_t network_service_validate(const network_config_t *config);

/** @brief Validates configuration then starts the platform SoftAP once.
 * @param[in] config Borrowed configuration, consumed synchronously and not retained.
 * @return NETWORK_OK on accepted startup, NETWORK_INVALID_CONFIG for invalid inputs,
 * or NETWORK_PLATFORM_ERROR for SDK failure or conflicting repeated startup.
 * @pre Call from the single startup task, not an ISR. May block during SDK initialization.
 */
network_status_t network_service_start(const network_config_t *config);
#endif
