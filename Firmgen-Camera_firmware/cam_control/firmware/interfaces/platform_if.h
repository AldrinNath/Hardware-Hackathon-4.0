/** @file platform_if.h
 * @brief Platform contract for startup-task-owned networking.
 */
#ifndef PLATFORM_IF_H
#define PLATFORM_IF_H
#include "network_service.h"
/** @brief Initializes NVS, network interface, event loop and WPA2 SoftAP.
 * @param[in] config Validated borrowed configuration, not retained after return.
 * @return NETWORK_OK on startup submission; NETWORK_PLATFORM_ERROR on failure or reentry.
 * @pre Single task calls once after network_service_validate succeeds.
 * @note Blocking SDK initialization; failure is latched until reboot to prevent double init.
 * NVS initialization failure is reported without erasing existing persisted settings.
 */
network_status_t platform_network_start(const network_config_t *config);
#endif
