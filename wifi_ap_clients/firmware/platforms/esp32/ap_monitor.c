/** @file ap_monitor.c
 * @brief Owns the ESP-IDF SoftAP lifecycle and bounded serial event worker.
 * No GPIOs are configured. Network resources remain owned until reset.
 */
#include "ap_monitor.h"
#include "app_config.h"

#include <stdint.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_wifi_ap_get_sta_list.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static const char *TAG = "ap_monitor";
static QueueHandle_t event_queue;
static StaticQueue_t queue_control;
static bool startup_attempted;

typedef struct
{
    int32_t id;
    uint8_t mac[6];
    uint16_t aid;
    uint16_t reason;
} ap_event_t;

static uint8_t queue_storage[APP_CLIENT_QUEUE_LENGTH * sizeof(ap_event_t)];
static portMUX_TYPE overflow_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t dropped_events;

/** Report an SDK failure without aborting or erasing persistent data. */
static bool ap_check(esp_err_t result, const char *operation)
{
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "%s: %s", operation, esp_err_to_name(result));
        return false;
    }
    return true;
}

/** Copy callback-owned event data; never block the shared event-loop task. */
static void ap_event_handler(void *argument, esp_event_base_t base,
                             int32_t id, void *data)
{
    (void)argument;
    (void)base;
    ap_event_t message = {.id = id};
    if ((id == WIFI_EVENT_AP_STACONNECTED) && (data != NULL))
    {
        const wifi_event_ap_staconnected_t *event = data;
        memcpy(message.mac, event->mac, sizeof(message.mac));
        message.aid = event->aid;
    }
    else if ((id == WIFI_EVENT_AP_STADISCONNECTED) && (data != NULL))
    {
        const wifi_event_ap_stadisconnected_t *event = data;
        memcpy(message.mac, event->mac, sizeof(message.mac));
        message.aid = event->aid;
        message.reason = event->reason;
    }
    else if ((id != WIFI_EVENT_AP_START) && (id != WIFI_EVENT_AP_STOP))
    {
        return;
    }
    if (xQueueSend(event_queue, &message, 0) != pdTRUE)
    {
        portENTER_CRITICAL(&overflow_lock);
        if (dropped_events != UINT32_MAX)
        {
            dropped_events++;
        }
        portEXIT_CRITICAL(&overflow_lock);
    }
}

/** Query current associations instead of maintaining a potentially stale event cache. */
static void ap_print_clients(void)
{
    wifi_sta_list_t stations = {0};
    wifi_sta_mac_ip_list_t addresses = {0};
    if (!ap_check(esp_wifi_ap_get_sta_list(&stations), "Read associated clients"))
    {
        return;
    }
    const bool has_leases = ap_check(
        esp_wifi_ap_get_sta_list_with_ip(&stations, &addresses), "Read DHCP leases");
    ESP_LOGI(TAG, "Connected clients: %d", stations.num);
    for (int index = 0; index < stations.num; index++)
    {
        ESP_LOGI(TAG, "Client MAC=" MACSTR, MAC2STR(stations.sta[index].mac));
        bool found = false;
        if (has_leases)
        {
            for (int entry = 0; entry < addresses.num; entry++)
            {
                if ((memcmp(stations.sta[index].mac, addresses.sta[entry].mac,
                            sizeof(addresses.sta[entry].mac)) == 0) &&
                    (addresses.sta[entry].ip.addr != 0U))
                {
                    ESP_LOGI(TAG, "  DHCP lease=" IPSTR " (not proof of current static address)",
                             IP2STR(&addresses.sta[entry].ip));
                    found = true;
                    break;
                }
            }
        }
        if (!found)
        {
            ESP_LOGI(TAG, "  IP unknown/pending (no DHCP lease available)");
        }
    }
}

/** Single serial-output owner; fixed-period snapshots cannot be starved by events. */
static void ap_worker(void *argument)
{
    (void)argument;
    const TickType_t period_ticks = pdMS_TO_TICKS(APP_CLIENT_SUMMARY_MS);
    TickType_t previous = xTaskGetTickCount();
    for (;;)
    {
        ap_event_t event;
        const TickType_t elapsed = xTaskGetTickCount() - previous;
        const TickType_t wait = (elapsed < period_ticks) ? period_ticks - elapsed : 0;
        if (xQueueReceive(event_queue, &event, wait) == pdTRUE)
        {
            switch (event.id)
            {
                case WIFI_EVENT_AP_START:
                    ESP_LOGI(TAG, "AP ready: SSID=%s; gateway=192.168.4.1; local-only; capacity=%u",
                             APP_WIFI_SSID, (unsigned int)APP_WIFI_MAX_CLIENTS);
                    break;
                case WIFI_EVENT_AP_STOP:
                    ESP_LOGW(TAG, "AP stopped");
                    break;
                case WIFI_EVENT_AP_STACONNECTED:
                    ESP_LOGI(TAG, "Connected MAC=" MACSTR " AID=%u", MAC2STR(event.mac),
                             (unsigned int)event.aid);
                    break;
                case WIFI_EVENT_AP_STADISCONNECTED:
                    ESP_LOGI(TAG, "Disconnected MAC=" MACSTR " AID=%u reason=%u",
                             MAC2STR(event.mac), (unsigned int)event.aid,
                             (unsigned int)event.reason);
                    break;
                default:
                    ESP_LOGW(TAG, "Unexpected queued event");
                    break;
            }
        }
        /* TickType_t subtraction supports wrap; period is far below half its range.
         * Missed periods coalesce into one snapshot rather than burst catch-up. */
        if ((TickType_t)(xTaskGetTickCount() - previous) >= period_ticks)
        {
            previous = xTaskGetTickCount();
            portENTER_CRITICAL(&overflow_lock);
            const uint32_t lost = dropped_events;
            dropped_events = 0U;
            portEXIT_CRITICAL(&overflow_lock);
            if (lost != 0U)
            {
                ESP_LOGW(TAG, "Event queue overflow: %lu transitions lost; querying current clients",
                         (unsigned long)lost);
            }
            ap_print_clients();
        }
    }
}

bool ap_monitor_start(void)
{
    if (startup_attempted)
    {
        ESP_LOGE(TAG, "Startup already attempted; reset required");
        return false;
    }
    startup_attempted = true;
    const size_t ssid_length = strlen(APP_WIFI_SSID);
    const size_t password_length = strlen(APP_WIFI_PASSWORD);
    if ((ssid_length == 0U) || (ssid_length > 32U) ||
        (password_length < 8U) || (password_length > 63U) ||
        (APP_WIFI_MAX_CLIENTS == 0U) || (APP_WIFI_MAX_CLIENTS > 4U))
    {
        ESP_LOGE(TAG, "Invalid SSID, password length, or client capacity in app_config.h");
        return false;
    }
    /* NVS errors are surfaced, never repaired by silently erasing user data. */
    if (!ap_check(nvs_flash_init(), "Initialize NVS") ||
        !ap_check(esp_netif_init(), "Initialize TCP/IP"))
    {
        return false;
    }
    esp_err_t result = esp_event_loop_create_default();
    if ((result != ESP_OK) && (result != ESP_ERR_INVALID_STATE))
    {
        return ap_check(result, "Create event loop");
    }
    esp_netif_t *ap_netif = esp_netif_create_default_wifi_ap();
    if (ap_netif == NULL)
    {
        ESP_LOGE(TAG, "Create default AP interface failed");
        return false;
    }
    wifi_init_config_t initialization = WIFI_INIT_CONFIG_DEFAULT();
    if (!ap_check(esp_wifi_init(&initialization), "Initialize Wi-Fi"))
    {
        esp_netif_destroy_default_wifi(ap_netif);
        return false;
    }
    wifi_config_t configuration = {0};
    memcpy(configuration.ap.ssid, APP_WIFI_SSID, ssid_length);
    memcpy(configuration.ap.password, APP_WIFI_PASSWORD, password_length);
    configuration.ap.ssid_len = (uint8_t)ssid_length;
    configuration.ap.channel = APP_WIFI_CHANNEL;
    configuration.ap.max_connection = APP_WIFI_MAX_CLIENTS;
    configuration.ap.authmode = WIFI_AUTH_WPA2_PSK;
    configuration.ap.pmf_cfg.required = false;
    if (!ap_check(esp_wifi_set_storage(WIFI_STORAGE_RAM), "Select RAM configuration") ||
        !ap_check(esp_wifi_set_mode(WIFI_MODE_AP), "Select AP mode") ||
        !ap_check(esp_wifi_set_config(WIFI_IF_AP, &configuration), "Configure AP"))
    {
        (void)ap_check(esp_wifi_deinit(), "Clean up Wi-Fi");
        esp_netif_destroy_default_wifi(ap_netif);
        return false;
    }
    event_queue = xQueueCreateStatic(APP_CLIENT_QUEUE_LENGTH, sizeof(ap_event_t),
                                     queue_storage, &queue_control);
    if (event_queue == NULL)
    {
        ESP_LOGE(TAG, "Create event queue failed");
        (void)ap_check(esp_wifi_deinit(), "Clean up Wi-Fi");
        esp_netif_destroy_default_wifi(ap_netif);
        return false;
    }
    esp_event_handler_instance_t handler;
    if (!ap_check(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                   ap_event_handler, NULL, &handler), "Register AP events"))
    {
        (void)ap_check(esp_wifi_deinit(), "Clean up Wi-Fi");
        esp_netif_destroy_default_wifi(ap_netif);
        return false;
    }
    /* IDF task stacks are bytes. One bounded SDK task allocation lives until reset. */
    TaskHandle_t worker = NULL;
    if (xTaskCreate(ap_worker, "ap_clients", APP_CLIENT_STACK_BYTES, NULL,
                    APP_CLIENT_TASK_PRIORITY, &worker) != pdPASS)
    {
        ESP_LOGE(TAG, "Create monitoring task failed");
        (void)ap_check(esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                            handler), "Remove AP events");
        (void)ap_check(esp_wifi_deinit(), "Clean up Wi-Fi");
        esp_netif_destroy_default_wifi(ap_netif);
        return false;
    }
    if (!ap_check(esp_wifi_start(), "Start AP"))
    {
        vTaskDelete(worker);
        (void)ap_check(esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                            handler), "Remove AP events");
        (void)ap_check(esp_wifi_deinit(), "Clean up Wi-Fi");
        esp_netif_destroy_default_wifi(ap_netif);
        return false;
    }
    return true;
}
