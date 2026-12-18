/** @file camera_port.h
 * @brief Platform-owned camera synchronization and buffer leasing.
 */
#ifndef CAMERA_PORT_H
#define CAMERA_PORT_H
#include "camera_service.h"
#include "settings_service.h"
/** @brief Initializes sensor, mutex and two PSRAM JPEG buffers once.
 * @return CAMERA_OK or CAMERA_UNAVAILABLE. Blocking startup-task call.
 */
camera_result_t camera_port_init(void);
/** @brief Locks sensor access and borrows one frame.
 * @param[in] size Valid size enumeration.
 * @param[out] frame Non-null writable destination, retained by caller until release.
 * @return CAMERA_OK, CAMERA_BUSY on lock timeout or CAMERA_UNAVAILABLE on SDK failure.
 * @pre Initialized camera; release successful lease from same task.
 */
camera_result_t camera_port_acquire(camera_size_t size, camera_frame_t *frame);
/** @brief Returns SDK buffer and releases sensor mutex.
 * @param[in,out] frame Valid lease from calling task; cleared on return.
 * @pre One outstanding lease; must be called exactly once per successful acquire.
 */
void camera_port_release(camera_frame_t *frame);
/** @brief Reads the last successfully applied complete sensor configuration.
 * @param[out] settings Non-null destination; unchanged on failure.
 * @return CAMERA_OK, CAMERA_INVALID, CAMERA_BUSY or CAMERA_UNAVAILABLE.
 * @pre Initialized camera; task context. Bounded mutex wait.
 */
camera_result_t camera_port_settings_get(camera_settings_t *settings);
/** @brief Validates and applies a JSON update under the frame-lease mutex.
 * @param[in] json Borrowed NUL-terminated bounded JSON, not retained.
 * @return CAMERA_INVALID without writes on parse failure; CAMERA_UNAVAILABLE on sensor failure.
 * @pre Initialized camera; task context. Failed hardware rollback disables acquisition.
 */
camera_result_t camera_port_settings_update(const char *json);

#endif
