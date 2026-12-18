/** @file flash_port.h
 * @brief Synchronous command submission to the sole flash PWM worker.
 */
#ifndef FLASH_PORT_H
#define FLASH_PORT_H
#include <stdbool.h>
#include <stdint.h>
/** @brief Starts inactive flash PWM and active-low status indication once.
 * @return True on complete initialization, false on hardware or resource failure.
 * @pre Single startup task; blocks on SDK initialization.
 */
bool flash_port_init(void);
/** @brief Requests flash output and waits for worker acknowledgement.
 * @param[in] on Requested illumination; false forces zero duty.
 * @param[in] level_percent Duty request [0,100], limited by configured cap.
 * @return True if applied; false on invalid level, driver failure or bounded timeout.
 * @pre Initialized; task context. Serializes HTTP and capture callers.
 */
bool flash_port_command(bool on, uint8_t level_percent);
#endif
