/** @file settings_port.h
 * @brief Independent camera-record persistence; NVS lifecycle remains network-owned.
 */
#ifndef SETTINGS_PORT_H
#define SETTINGS_PORT_H
#include "settings_service.h"
/** @brief Loads a versioned, range-checked camera record.
 * @param[out] settings Non-null destination changed only on success.
 * @return True for a valid record; false for absent, corrupt or inaccessible storage.
 * @pre Network startup initialized NVS. Blocking startup/control task call.
 */
bool settings_port_load(camera_settings_t *settings);
/** @brief Commits a complete camera record independently of Wi-Fi configuration.
 * @param[in] settings Borrowed valid complete state, not retained.
 * @return True only after NVS commit; false on invalid input or storage error.
 * @pre NVS initialized; called by the sole control task. Blocks on flash operations.
 */
bool settings_port_save(const camera_settings_t *settings);
#endif
