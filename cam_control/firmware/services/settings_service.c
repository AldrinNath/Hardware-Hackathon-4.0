/** @file settings_service.c
 * @brief Allocation-free validation and strict integer JSON camera updates.
 */
#include "settings_service.h"
#include "app_config.h"
#include <string.h>
#include <stdint.h>

static const char *const names[SETTINGS_FIELD_COUNT] = {
    "framesize", "quality", "brightness", "contrast", "saturation", "white_balance",
    "exposure", "gain", "mirror", "flip", "effect", "awb", "aec", "agc"
};
static const int32_t minima[SETTINGS_FIELD_COUNT] = {0,0,-2,-2,-2,0,0,0,0,0,0,0,0,0};
static const int32_t maxima[SETTINGS_FIELD_COUNT] = {5,63,2,2,2,4,1200,30,1,1,6,1,1,1};

void settings_service_defaults(camera_settings_t *settings)
{
    if (settings != NULL)
    {
        *settings = (camera_settings_t){{0,APP_CAMERA_JPEG_QUALITY,1,0,-2,0,300,0,0,1,0,1,1,1}};
    }
}

bool settings_service_validate(const camera_settings_t *settings)
{
    if (settings == NULL) { return false; }
    for (size_t i = 0U; i < SETTINGS_FIELD_COUNT; ++i)
    {
        if ((settings->values[i] < minima[i]) || (settings->values[i] > maxima[i])) { return false; }
    }
    return true;
}

const char *settings_service_name(size_t field)
{
    return field < SETTINGS_FIELD_COUNT ? names[field] : NULL;
}

/* JSON permits only these four whitespace characters. */
static void skip_space(const char **cursor)
{
    while ((**cursor == ' ') || (**cursor == '\t') || (**cursor == '\r') || (**cursor == '\n'))
    { ++(*cursor); }
}

bool settings_service_parse(const char *json, const camera_settings_t *baseline, camera_settings_t *candidate)
{
    if ((json == NULL) || (candidate == NULL) || !settings_service_validate(baseline)) { return false; }
    size_t length = 0U;
    while ((length < APP_SETTINGS_BODY_BYTES) && (json[length] != '\0')) { ++length; }
    if (length >= APP_SETTINGS_BODY_BYTES) { return false; }
    camera_settings_t result = *baseline;
    uint32_t seen = 0U;
    const char *cursor = json;
    skip_space(&cursor);
    if (*cursor != '{') { return false; }
    ++cursor;
    skip_space(&cursor);
    if (*cursor != '}')
    {
        for (;;)
        {
            if (*cursor != '"') { return false; }
            ++cursor;
            size_t field = SETTINGS_FIELD_COUNT;
            for (size_t i = 0U; i < SETTINGS_FIELD_COUNT; ++i)
            {
                const size_t count = strlen(names[i]);
                if ((strncmp(cursor, names[i], count) == 0) && (cursor[count] == '"'))
                { field = i; cursor += count + 1U; break; }
            }
            if ((field == SETTINGS_FIELD_COUNT) || ((seen & (1UL << field)) != 0U)) { return false; }
            seen |= 1UL << field;
            skip_space(&cursor);
            if (*cursor != ':') { return false; }
            ++cursor;
            skip_space(&cursor);
            const bool negative = *cursor == '-';
            if (negative) { ++cursor; }
            if ((*cursor < '0') || (*cursor > '9')) { return false; }
            const bool leading_zero = *cursor == '0';
            int32_t value = 0;
            size_t digits = 0U;
            while ((*cursor >= '0') && (*cursor <= '9'))
            {
                if ((digits > 0U) && leading_zero) { return false; }
                if (value > (INT32_MAX - 9) / 10) { return false; }
                value = value * 10 + (*cursor - '0');
                ++cursor; ++digits;
            }
            result.values[field] = negative ? -value : value;
            skip_space(&cursor);
            if (*cursor == '}') { break; }
            if (*cursor != ',') { return false; }
            ++cursor;
            skip_space(&cursor);
        }
    }
    ++cursor;
    skip_space(&cursor);
    if ((*cursor != '\0') || !settings_service_validate(&result)) { return false; }
    *candidate = result;
    return true;
}
