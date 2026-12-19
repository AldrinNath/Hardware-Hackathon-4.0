/** @file app.c
 * @brief Starts networking first, then shared camera and separate HTTP servers.
 */
#include "app.h"
#include "app_config.h"
#include "network_service.h"
#include "camera_service.h"
#include "logger.h"
#include "flash_port.h"
#include "ota_port.h"
#include "board.h"

static const char *const TAG = "app";

void app_start(void)
{
    ESP_LOGI(TAG, "Board: %s", board_name());
    ota_port_report();
    const network_config_t configuration = {
        .ssid = APP_WIFI_SSID,
        .password = APP_WIFI_PASSWORD,
        .channel = APP_WIFI_CHANNEL
    };
    const network_status_t status = network_service_start(&configuration);
    if (status != NETWORK_OK)
    {
        ESP_LOGE(TAG, "SoftAP startup failed: status=%d", (int)status);
        return;
    }
    if (!flash_port_init())
    {
        ESP_LOGE(TAG, "Flash initialization failed; flash requests disabled");
    }
    const camera_result_t camera_status = camera_service_init();
    if (camera_status != CAMERA_OK)
    {
        ESP_LOGE(TAG, "Camera unavailable: %d; HTTP will return errors", (int)camera_status);
    }
    if (!camera_http_start())
    {
        ESP_LOGE(TAG, "Camera HTTP startup failed");
    }
}
