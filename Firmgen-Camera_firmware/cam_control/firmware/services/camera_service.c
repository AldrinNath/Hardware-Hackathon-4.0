/** @file camera_service.c
 * @brief Rejects invalid frame leases before transport can send them as JPEG.
 */
#include "camera_service.h"
#include "camera_port.h"

camera_result_t camera_service_init(void)
{
    return camera_port_init();
}

camera_result_t camera_service_acquire(camera_size_t size, camera_frame_t *frame)
{
    if (frame == NULL)
    {
        return CAMERA_INVALID;
    }
    *frame = (camera_frame_t){0};
    if ((size < CAMERA_SIZE_VGA) || (size > CAMERA_SIZE_QXGA))
    {
        return CAMERA_INVALID;
    }
    const camera_result_t status = camera_port_acquire(size, frame);
    if (status != CAMERA_OK)
    {
        return status;
    }
    enum { JPEG_MIN_BYTES = 4, JPEG_MARKER = 0xff, JPEG_START = 0xd8, JPEG_END = 0xd9 };
    const bool valid = (frame->bytes != NULL) && (frame->length >= JPEG_MIN_BYTES) &&
        (frame->bytes[0] == JPEG_MARKER) && (frame->bytes[1] == JPEG_START) &&
        (frame->bytes[frame->length - 2U] == JPEG_MARKER) &&
        (frame->bytes[frame->length - 1U] == JPEG_END);
    if (!valid)
    {
        camera_port_release(frame);
        return CAMERA_UNAVAILABLE;
    }
    return CAMERA_OK;
}

void camera_service_release(camera_frame_t *frame)
{
    if ((frame != NULL) && (frame->lease != NULL))
    {
        camera_port_release(frame);
    }
}
