/** @file camera_service.h
 * @brief Shared borrowed JPEG frame contract; one outstanding lease globally.
 */
#ifndef CAMERA_SERVICE_H
#define CAMERA_SERVICE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef enum { CAMERA_OK, CAMERA_INVALID, CAMERA_UNAVAILABLE, CAMERA_BUSY } camera_result_t;
typedef enum { CAMERA_SIZE_VGA, CAMERA_SIZE_SVGA, CAMERA_SIZE_XGA, CAMERA_SIZE_SXGA, CAMERA_SIZE_UXGA, CAMERA_SIZE_QXGA } camera_size_t;
typedef struct
{
    const uint8_t *bytes;
    size_t length;
    void *lease;
} camera_frame_t;
/** @brief Initializes the shared sensor once; blocking startup-task call.
 * @return CAMERA_OK on success or CAMERA_UNAVAILABLE on hardware/SDK failure.
 */
camera_result_t camera_service_init(void);
/** @brief Obtains a JPEG lease, serialized with sensor changes.
 * @param[in] size Requested size VGA through QXGA.
 * @param[out] frame Non-null destination; cleared on failure. Bytes remain borrowed until release.
 * @return CAMERA_OK for a valid JPEG envelope, CAMERA_INVALID for arguments,
 * CAMERA_BUSY for mutex timeout, CAMERA_UNAVAILABLE for sensor/frame failure.
 * @pre Task context only. Caller must release on the same task, including send failure.
 * @note Blocks on bounded mutex and SDK frame waits; holds mutex until release.
 */
camera_result_t camera_service_acquire(camera_size_t size, camera_frame_t *frame);
/** @brief Returns an outstanding lease and unlocks sensor access.
 * @param[in,out] frame Non-null lease returned by acquire on this task; cleared after release.
 * @pre Exactly one release per successful acquire; task context only.
 */
void camera_service_release(camera_frame_t *frame);
/** @brief Starts the port-80 capture and port-81 streaming servers once.
 * @return True if both servers and routes start, false on SDK error.
 * @pre Network startup submitted; task context. May block during server initialization.
 */
bool camera_http_start(void);
#endif
