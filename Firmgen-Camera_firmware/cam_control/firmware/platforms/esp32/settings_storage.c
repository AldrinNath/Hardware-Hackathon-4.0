/** @file settings_storage.c
 * @brief Versioned single-key camera NVS records, independent of Wi-Fi keys.
 */
#include "settings_port.h"
#include "nvs.h"
#include "esp_log.h"
#include <stdint.h>

static const char *const TAG = "settings_nvs";
enum { SETTINGS_RECORD_VERSION = 1 };
typedef struct
{
    uint32_t version;
    camera_settings_t camera;
} settings_record_t;

bool settings_port_load(camera_settings_t *settings)
{
    if (settings == NULL) { return false; }
    nvs_handle_t handle;
    esp_err_t error = nvs_open("cam_settings", NVS_READONLY, &handle);
    if (error != ESP_OK)
    {
        ESP_LOGW(TAG, "Camera record open: %s; using defaults", esp_err_to_name(error));
        return false;
    }
    settings_record_t record = {0};
    size_t bytes = sizeof(record);
    error = nvs_get_blob(handle, "camera_v1", &record, &bytes);
    nvs_close(handle);
    if ((error != ESP_OK) || (bytes != sizeof(record)) ||
        (record.version != SETTINGS_RECORD_VERSION) || !settings_service_validate(&record.camera))
    {
        ESP_LOGW(TAG, "Camera record rejected: %s bytes=%u", esp_err_to_name(error), (unsigned int)bytes);
        return false;
    }
    *settings = record.camera;
    ESP_LOGI(TAG, "Camera settings restored");
    return true;
}

bool settings_port_save(const camera_settings_t *settings)
{
    if (!settings_service_validate(settings)) { return false; }
    nvs_handle_t handle;
    esp_err_t error = nvs_open("cam_settings", NVS_READWRITE, &handle);
    if (error != ESP_OK)
    {
        ESP_LOGE(TAG, "Camera save open: %s", esp_err_to_name(error));
        return false;
    }
    const settings_record_t record = {.version = SETTINGS_RECORD_VERSION, .camera = *settings};
    error = nvs_set_blob(handle, "camera_v1", &record, sizeof(record));
    if (error == ESP_OK) { error = nvs_commit(handle); }
    nvs_close(handle);
    if (error != ESP_OK) { ESP_LOGE(TAG, "Camera save failed: %s", esp_err_to_name(error)); }
    else { ESP_LOGI(TAG, "Camera settings committed"); }
    return error == ESP_OK;
}
