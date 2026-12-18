/** @file network_platform.c
 * @brief Owns ESP-IDF SoftAP lifecycle and default AP DHCP interface.
 */
#include "platform_if.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "app_config.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "nvs.h"

static const char *const TAG = "network";
static bool has_attempted_start;
static esp_netif_t *ap_interface;

/* Report asynchronous readiness, not merely acceptance of esp_wifi_start. */
static void network_event(void *argument, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)argument;
    (void)base;
    (void)event_data;
    if (event_id == WIFI_EVENT_AP_START)
    {
        ESP_LOGI(TAG, "AP started at %lld ms since SDK timer origin; gateway=192.168.4.1 WPA2",
                 (long long)(esp_timer_get_time() / 1000));
    }
    else if ((event_id == WIFI_EVENT_AP_STACONNECTED) ||
             (event_id == WIFI_EVENT_AP_STADISCONNECTED))
    {
        ESP_LOGI(TAG, "Client %s", event_id == WIFI_EVENT_AP_STACONNECTED ? "joined" : "left");
    }
    else if (event_id == WIFI_EVENT_AP_STOP)
    {
        ESP_LOGW(TAG, "AP stopped");
    }
    else
    {
        /* Other Wi-Fi events do not alter startup ownership. */
    }
}

/* Preserve the failing stage and SDK code without disclosing credentials. */
static bool stage_succeeded(const char *stage, esp_err_t error)
{
    if (error != ESP_OK)
    {
        ESP_LOGE(TAG, "%s failed: %s (%d); startup halted until reboot", stage,
                 esp_err_to_name(error), (int)error);
        return false;
    }
    ESP_LOGI(TAG, "%s ready", stage);
    return true;
}

network_status_t platform_network_start(const network_config_t *config)
{
    if (network_service_validate(config) != NETWORK_OK)
    {
        return NETWORK_INVALID_CONFIG;
    }
    if (has_attempted_start)
    {
        ESP_LOGE(TAG, "Repeated startup rejected");
        return NETWORK_PLATFORM_ERROR;
    }
    has_attempted_start = true;
    if (!stage_succeeded("NVS", nvs_flash_init()))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    if (!stage_succeeded("netif", esp_netif_init()))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    esp_err_t error = esp_event_loop_create_default();
    if ((error != ESP_OK) && (error != ESP_ERR_INVALID_STATE))
    {
        (void)stage_succeeded("event loop", error);
        return NETWORK_PLATFORM_ERROR;
    }
    ap_interface = esp_netif_create_default_wifi_ap();
    if (ap_interface == NULL)
    {
        ESP_LOGE(TAG, "AP interface allocation failed");
        return NETWORK_PLATFORM_ERROR;
    }
    wifi_init_config_t initialization = WIFI_INIT_CONFIG_DEFAULT();
    if (!stage_succeeded("Wi-Fi init", esp_wifi_init(&initialization)))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    if (!stage_succeeded("event handler", esp_event_handler_register(WIFI_EVENT,
                         ESP_EVENT_ANY_ID, network_event, NULL)))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    if (!stage_succeeded("RAM Wi-Fi config", esp_wifi_set_storage(WIFI_STORAGE_RAM)))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    /* Explicit 1–13 channel policy implements IF-004. Operator must observe local RF rules. */
    const wifi_country_t country = {
        .cc = "01", .schan = 1, .nchan = 13, .max_tx_power = 20,
        .policy = WIFI_COUNTRY_POLICY_MANUAL
    };
    if (!stage_succeeded("channel policy", esp_wifi_set_country(&country)))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    wifi_config_t wifi = {0};
    const size_t ssid_length = strlen(config->ssid);
    memcpy(wifi.ap.ssid, config->ssid, ssid_length);
    memcpy(wifi.ap.password, config->password, strlen(config->password));
    wifi.ap.ssid_len = (uint8_t)ssid_length;
    wifi.ap.channel = config->channel;
    wifi.ap.max_connection = APP_WIFI_MAX_CLIENTS;
    wifi.ap.authmode = WIFI_AUTH_WPA2_PSK;
    nvs_handle_t storage;
    error = nvs_open("cam_network", NVS_READWRITE, &storage);
    if (!stage_succeeded("Wi-Fi record open", error)) { return NETWORK_PLATFORM_ERROR; }
    wifi_config_t saved = {0};
    size_t saved_bytes = sizeof(saved);
    error = nvs_get_blob(storage, "ap_v1", &saved, &saved_bytes);
    char saved_ssid[33] = {0};
    char saved_password[65] = {0};
    memcpy(saved_ssid, saved.ap.ssid, sizeof(saved.ap.ssid));
    memcpy(saved_password, saved.ap.password, sizeof(saved.ap.password));
    const network_config_t restored = {saved_ssid, saved_password, saved.ap.channel};
    if ((error == ESP_OK) && (saved_bytes == sizeof(saved)) &&
        (network_service_validate(&restored) == NETWORK_OK))
    {
        wifi = saved;
        wifi.ap.authmode = WIFI_AUTH_WPA2_PSK;
        wifi.ap.max_connection = APP_WIFI_MAX_CLIENTS;
        ESP_LOGI(TAG, "Wi-Fi configuration restored from NVS");
    }
    else
    {
        ESP_LOGW(TAG, "Wi-Fi record absent/unusable: %s; storing configured defaults", esp_err_to_name(error));
        error = nvs_set_blob(storage, "ap_v1", &wifi, sizeof(wifi));
        if (error == ESP_OK) { error = nvs_commit(storage); }
    }
    nvs_close(storage);
    if (!stage_succeeded("Wi-Fi persistence", error)) { return NETWORK_PLATFORM_ERROR; }
    if (!stage_succeeded("AP mode", esp_wifi_set_mode(WIFI_MODE_AP)) ||
        !stage_succeeded("AP configuration", esp_wifi_set_config(WIFI_IF_AP, &wifi)))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    esp_netif_ip_info_t address = {0};
    address.ip.addr = ESP_IP4TOADDR(192, 168, 4, 1);
    address.gw.addr = ESP_IP4TOADDR(192, 168, 4, 1);
    address.netmask.addr = ESP_IP4TOADDR(255, 255, 255, 0);
    error = esp_netif_dhcps_stop(ap_interface);
    if ((error != ESP_OK) && (error != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED))
    {
        (void)stage_succeeded("DHCP stop", error);
        return NETWORK_PLATFORM_ERROR;
    }
    if (!stage_succeeded("AP address", esp_netif_set_ip_info(ap_interface, &address)) ||
        !stage_succeeded("DHCP start", esp_netif_dhcps_start(ap_interface)) ||
        !stage_succeeded("Wi-Fi start", esp_wifi_start()))
    {
        return NETWORK_PLATFORM_ERROR;
    }
    ESP_LOGI(TAG, "AP startup submitted: SSID=%s channel=%u clients=%u", config->ssid,
             (unsigned int)config->channel, (unsigned int)APP_WIFI_MAX_CLIENTS);
    return NETWORK_OK;
}
