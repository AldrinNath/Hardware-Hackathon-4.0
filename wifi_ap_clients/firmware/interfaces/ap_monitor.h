/** @file ap_monitor.h
 * @brief Vendor-neutral startup contract for the isolated Wi-Fi access point.
 */
#ifndef AP_MONITOR_H
#define AP_MONITOR_H

#include <stdbool.h>

/**
 * @brief Starts the configured access point and asynchronous serial monitoring.
 * @return true if startup was accepted, false on configuration or SDK failure.
 * @pre Call once from application startup in task context.
 * @post On failure, no automatic retry or storage erase is performed.
 * @note May block during network initialization. Owns network resources until reset;
 * a failed startup requires reset before another attempt.
 */
bool ap_monitor_start(void);

#endif /* AP_MONITOR_H */
