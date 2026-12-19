/** @file settings_service.h
 * @brief Portable camera configuration, validation and flat JSON update contract.
 */
#ifndef SETTINGS_SERVICE_H
#define SETTINGS_SERVICE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum
{
    SETTINGS_FRAME_SIZE, SETTINGS_QUALITY, SETTINGS_BRIGHTNESS, SETTINGS_CONTRAST,
    SETTINGS_SATURATION, SETTINGS_WHITE_BALANCE, SETTINGS_EXPOSURE, SETTINGS_GAIN,
    SETTINGS_MIRROR, SETTINGS_FLIP, SETTINGS_EFFECT, SETTINGS_AWB, SETTINGS_AEC,
    SETTINGS_AGC, SETTINGS_FIELD_COUNT
} settings_field_t;

typedef struct
{
    int32_t values[SETTINGS_FIELD_COUNT];
} camera_settings_t;

/** @brief Fills boot defaults (VGA, flip=1, brightness=1, saturation=-2).
 * @param[out] settings Writable destination; NULL is ignored. No I/O or blocking.
 */
void settings_service_defaults(camera_settings_t *settings);
/** @brief Validates all fields against supported SDK ranges.
 * @param[in] settings Borrowed complete state; NULL is invalid.
 * @return True only for a complete valid state. No I/O.
 */
bool settings_service_validate(const camera_settings_t *settings);
/** @brief Returns stable JSON field name for an index.
 * @param[in] field Index in [0, SETTINGS_FIELD_COUNT).
 * @return Static borrowed name, or NULL for invalid index. No I/O.
 */
const char *settings_service_name(size_t field);
/** @brief Applies a strict flat JSON object of integer settings to a candidate copy.
 * @param[in] json Borrowed NUL-terminated text, at most APP_SETTINGS_BODY_BYTES-1 bytes.
 * @param[in] baseline Complete current state, borrowed and never modified.
 * @param[out] candidate Updated only after the entire object and all ranges validate.
 * @return True on success; false for malformed, unknown, duplicate or invalid fields.
 * @note No allocation or hardware writes; accepts whitespace but no nested values.
 */
bool settings_service_parse(const char *json, const camera_settings_t *baseline,
                            camera_settings_t *candidate);
#endif
