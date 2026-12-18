/** @file camera_platform.c
 * @brief Owns the esp32-camera driver and serializes sensor/frame leases.
 */
#include "camera_port.h"
#include "settings_port.h"
#include "app_config.h"
#include "esp_camera.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *const TAG = "camera";
static StaticSemaphore_t camera_mutex_storage;
static SemaphoreHandle_t camera_mutex;
static bool is_ready;
static bool has_attempted_init;
static framesize_t current_size;
static camera_settings_t active_settings;
static framesize_t sensor_size(camera_size_t size);

/* Apply manual values before automatic controllers; all calls hold the camera mutex. */
static bool apply_settings(sensor_t *sensor, const camera_settings_t *settings)
{
    const int32_t *v = settings->values;
    if (sensor == NULL) { return false; }
    const int results[] = {
        sensor->set_framesize(sensor, sensor_size((camera_size_t)v[SETTINGS_FRAME_SIZE])),
        sensor->set_quality(sensor, v[SETTINGS_QUALITY]),
        sensor->set_brightness(sensor, v[SETTINGS_BRIGHTNESS]),
        sensor->set_contrast(sensor, v[SETTINGS_CONTRAST]),
        sensor->set_saturation(sensor, v[SETTINGS_SATURATION]),
        sensor->set_wb_mode(sensor, v[SETTINGS_WHITE_BALANCE]),
        sensor->set_aec_value(sensor, v[SETTINGS_EXPOSURE]),
        sensor->set_agc_gain(sensor, v[SETTINGS_GAIN]),
        sensor->set_hmirror(sensor, v[SETTINGS_MIRROR]),
        sensor->set_vflip(sensor, v[SETTINGS_FLIP]),
        sensor->set_special_effect(sensor, v[SETTINGS_EFFECT]),
        sensor->set_whitebal(sensor, v[SETTINGS_AWB]),
        sensor->set_exposure_ctrl(sensor, v[SETTINGS_AEC]),
        sensor->set_gain_ctrl(sensor, v[SETTINGS_AGC])
    };
    bool success = true;
    for (size_t i = 0U; i < sizeof(results) / sizeof(results[0]); ++i)
    {
        if (results[i] != 0)
        { ESP_LOGE(TAG, "Setting %u failed: %d", (unsigned int)i, results[i]); success = false; }
    }
    return success;
}

/* Enumeration validated by service before indexing this fixed SDK mapping. */
static framesize_t sensor_size(camera_size_t size)
{
    static const framesize_t sizes[] = {FRAMESIZE_VGA, FRAMESIZE_SVGA, FRAMESIZE_XGA,
        FRAMESIZE_SXGA, FRAMESIZE_UXGA, FRAMESIZE_QXGA};
    return sizes[(size_t)size];
}

camera_result_t camera_port_init(void)
{
    if (has_attempted_init)
    {
        return is_ready ? CAMERA_OK : CAMERA_UNAVAILABLE;
    }
    has_attempted_init = true;
    camera_mutex = xSemaphoreCreateMutexStatic(&camera_mutex_storage);
    if (camera_mutex == NULL)
    {
        ESP_LOGE(TAG, "Mutex creation failed");
        return CAMERA_UNAVAILABLE;
    }
    const camera_config_t configuration = {
        .pin_pwdn = APP_CAMERA_PWDN_GPIO, .pin_reset = APP_CAMERA_RESET_GPIO,
        .pin_xclk = APP_CAMERA_XCLK_GPIO, .pin_sccb_sda = APP_CAMERA_SIOD_GPIO,
        .pin_sccb_scl = APP_CAMERA_SIOC_GPIO, .pin_vsync = APP_CAMERA_VSYNC_GPIO,
        .pin_href = APP_CAMERA_HREF_GPIO, .pin_pclk = APP_CAMERA_PCLK_GPIO,
        .pin_d0 = APP_CAMERA_D0_GPIO, .pin_d1 = APP_CAMERA_D1_GPIO,
        .pin_d2 = APP_CAMERA_D2_GPIO, .pin_d3 = APP_CAMERA_D3_GPIO,
        .pin_d4 = APP_CAMERA_D4_GPIO, .pin_d5 = APP_CAMERA_D5_GPIO,
        .pin_d6 = APP_CAMERA_D6_GPIO, .pin_d7 = APP_CAMERA_D7_GPIO,
        .xclk_freq_hz = APP_CAMERA_XCLK_HZ,
        .ledc_timer = LEDC_TIMER_0, .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_JPEG, .frame_size = FRAMESIZE_QXGA,
        .jpeg_quality = APP_CAMERA_JPEG_QUALITY, .fb_count = APP_CAMERA_BUFFER_COUNT,
        .fb_location = CAMERA_FB_IN_PSRAM, .grab_mode = CAMERA_GRAB_LATEST
    };
    /* Allocate at maximum resolution so later captures never outgrow driver buffers. */
    const esp_err_t error = esp_camera_init(&configuration);
    if (error != ESP_OK)
    {
        ESP_LOGE(TAG, "Driver init failed: %s (%d)", esp_err_to_name(error), (int)error);
        return CAMERA_UNAVAILABLE;
    }
    if (xSemaphoreTake(camera_mutex, pdMS_TO_TICKS(APP_CAMERA_MUTEX_TIMEOUT_MS)) != pdTRUE)
    {
        ESP_LOGE(TAG, "Startup mutex timeout");
        return CAMERA_UNAVAILABLE;
    }
    sensor_t *sensor = esp_camera_sensor_get();
    /* OV3660_PID in the installed sensor header is the driver's product identifier. */
    const bool sensor_matches = (sensor != NULL) && (sensor->id.PID == OV3660_PID);
    int set_result = -1;
    if (sensor_matches)
    {
        ESP_LOGI(TAG, "Sensor PID=0x%04x", (unsigned int)sensor->id.PID);
        settings_service_defaults(&active_settings);
        (void)settings_port_load(&active_settings);
        set_result = apply_settings(sensor, &active_settings) ? 0 : -1;
    }
    else
    {
        ESP_LOGE(TAG, "Expected OV3660; observed PID=0x%04x",
                 sensor != NULL ? (unsigned int)sensor->id.PID : 0U);
    }
    if (xSemaphoreGive(camera_mutex) != pdTRUE)
    {
        ESP_LOGE(TAG, "Startup mutex release failed");
        return CAMERA_UNAVAILABLE;
    }
    if ((!sensor_matches) || (set_result != 0))
    {
        ESP_LOGE(TAG, "Sensor validation/VGA setup failed: %d", set_result);
        return CAMERA_UNAVAILABLE;
    }
    current_size = sensor_size((camera_size_t)active_settings.values[SETTINGS_FRAME_SIZE]);
    is_ready = true;
    ESP_LOGI(TAG, "JPEG ready; two PSRAM buffers, default VGA");
    return CAMERA_OK;
}

camera_result_t camera_port_acquire(camera_size_t size, camera_frame_t *frame)
{
    if ((frame == NULL) || (size < CAMERA_SIZE_VGA) || (size > CAMERA_SIZE_QXGA))
    {
        return CAMERA_INVALID;
    }
    if (!is_ready)
    {
        ESP_LOGE(TAG, "Acquisition refused: camera unavailable");
        return CAMERA_UNAVAILABLE;
    }
    if (xSemaphoreTake(camera_mutex, pdMS_TO_TICKS(APP_CAMERA_MUTEX_TIMEOUT_MS)) != pdTRUE)
    {
        ESP_LOGW(TAG, "Frame lease mutex timeout");
        return CAMERA_BUSY;
    }
    const framesize_t requested_size = sensor_size(size);
    sensor_t *sensor = esp_camera_sensor_get();
    if ((sensor == NULL) || ((requested_size != current_size) &&
        (sensor->set_framesize(sensor, requested_size) != 0)))
    {
        ESP_LOGE(TAG, "Sensor resize failed");
        if (xSemaphoreGive(camera_mutex) != pdTRUE)
        {
            ESP_LOGE(TAG, "Resize failure unlock failed");
        }
        return CAMERA_UNAVAILABLE;
    }
    if (requested_size != current_size)
    {
        /* Flush queued pre-change frames; driver owns only two buffers. */
        current_size = requested_size;
        for (size_t index = 0U; index < APP_CAMERA_BUFFER_COUNT; ++index)
        {
            camera_fb_t *stale = esp_camera_fb_get();
            if (stale == NULL)
            {
                ESP_LOGW(TAG, "Resize flush frame unavailable");
                break;
            }
            esp_camera_fb_return(stale);
        }
    }
    camera_fb_t *buffer = esp_camera_fb_get();
    if ((buffer == NULL) || (buffer->format != PIXFORMAT_JPEG) ||
        (buffer->width != (size_t)resolution[requested_size].width) ||
        (buffer->height != (size_t)resolution[requested_size].height))
    {
        ESP_LOGE(TAG, "Frame acquisition/format/dimension failure");
        if (buffer != NULL)
        {
            esp_camera_fb_return(buffer);
        }
        if (xSemaphoreGive(camera_mutex) != pdTRUE)
        {
            ESP_LOGE(TAG, "Frame failure unlock failed");
        }
        return CAMERA_UNAVAILABLE;
    }
    frame->bytes = buffer->buf;
    frame->length = buffer->len;
    frame->lease = buffer;
    return CAMERA_OK;
}

void camera_port_release(camera_frame_t *frame)
{
    if ((frame != NULL) && (frame->lease != NULL))
    {
        esp_camera_fb_return((camera_fb_t *)frame->lease);
        *frame = (camera_frame_t){0};
        if (xSemaphoreGive(camera_mutex) != pdTRUE)
        {
            ESP_LOGE(TAG, "Frame release unlock failed");
        }
    }
}

camera_result_t camera_port_settings_get(camera_settings_t *settings)
{
    if (settings == NULL) { return CAMERA_INVALID; }
    if (!is_ready) { return CAMERA_UNAVAILABLE; }
    if (xSemaphoreTake(camera_mutex, pdMS_TO_TICKS(APP_CAMERA_MUTEX_TIMEOUT_MS)) != pdTRUE)
    { return CAMERA_BUSY; }
    *settings = active_settings;
    return xSemaphoreGive(camera_mutex) == pdTRUE ? CAMERA_OK : CAMERA_UNAVAILABLE;
}

camera_result_t camera_port_settings_update(const char *json)
{
    if (json == NULL) { return CAMERA_INVALID; }
    if (!is_ready) { return CAMERA_UNAVAILABLE; }
    if (xSemaphoreTake(camera_mutex, pdMS_TO_TICKS(APP_CAMERA_MUTEX_TIMEOUT_MS)) != pdTRUE)
    { return CAMERA_BUSY; }
    camera_settings_t candidate;
    camera_result_t result = CAMERA_INVALID;
    if (settings_service_parse(json, &active_settings, &candidate))
    {
        sensor_t *sensor = esp_camera_sensor_get();
        if (apply_settings(sensor, &candidate))
        {
            active_settings = candidate;
            current_size = sensor_size((camera_size_t)candidate.values[SETTINGS_FRAME_SIZE]);
            result = CAMERA_OK;
            ESP_LOGI(TAG, "Camera settings applied");
        }
        else
        {
            result = CAMERA_UNAVAILABLE;
            if (!apply_settings(sensor, &active_settings))
            {
                is_ready = false;
                ESP_LOGE(TAG, "Settings rollback failed; camera disabled until reset");
            }
        }
    }
    if (xSemaphoreGive(camera_mutex) != pdTRUE) { return CAMERA_UNAVAILABLE; }
    return result;
}
