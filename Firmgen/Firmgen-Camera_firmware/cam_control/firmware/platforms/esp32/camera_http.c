/** @file camera_http.c
 * @brief Separate capture and MJPEG HTTP tasks using the same global camera service.
 */
#include "camera_service.h"
#include "camera_port.h"
#include "flash_port.h"
#include "ota_http.h"
#include "settings_port.h"
#include "web_ui.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *const TAG = "camera_http";
static httpd_handle_t control_server;
static httpd_handle_t stream_server;
static esp_timer_handle_t reboot_timer;
static const char *const stream_type = "multipart/x-mixed-replace;boundary=frame";
_Static_assert(APP_STREAM_FPS_CAP > 0U && APP_STREAM_FPS_CAP <= 60U, "FPS cap must be 1..60");

/* SDK error enum lacks 503; send an explicit HTTP status and plain-text failure. */
static esp_err_t camera_unavailable(httpd_req_t *request, const char *reason)
{
    esp_err_t result = httpd_resp_set_status(request, "503 Service Unavailable");
    if (result == ESP_OK)
    {
        result = httpd_resp_set_type(request, "text/plain");
    }
    if (result == ESP_OK)
    {
        result = httpd_resp_send(request, reason, HTTPD_RESP_USE_STRLEN);
    }
    return result;
}

/* Parse supported symbolic sizes without accepting truncated or unknown values. */
static bool parse_size(const char *text, camera_size_t *size)
{
    static const char *const names[] = {"VGA", "SVGA", "XGA", "SXGA", "UXGA", "QXGA"};
    for (size_t index = 0U; index < sizeof(names) / sizeof(names[0]); ++index)
    {
        if (strcmp(text, names[index]) == 0)
        {
            *size = (camera_size_t)index;
            return true;
        }
    }
    return false;
}

/* Return only validated frame bytes; release the lease even on a disconnected client. */
static esp_err_t capture_handler(httpd_req_t *request)
{
    bool use_flash = false;
    char query[APP_CAPTURE_QUERY_BYTES];
    char value[16];
    camera_settings_t active;
    camera_size_t size = CAMERA_SIZE_VGA;
    if (camera_port_settings_get(&active) == CAMERA_OK)
    { size = (camera_size_t)active.values[SETTINGS_FRAME_SIZE]; }
    const size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length >= sizeof(query))
    {
        return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Query too long");
    }
    if (query_length != 0U)
    {
        if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK)
        {
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid query");
        }
        esp_err_t result = httpd_query_key_value(query, "size", value, sizeof(value));
        if ((result != ESP_ERR_NOT_FOUND) && ((result != ESP_OK) || !parse_size(value, &size)))
        {
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid size");
        }
        result = httpd_query_key_value(query, "flash", value, sizeof(value));
        if (result != ESP_ERR_NOT_FOUND)
        {
            if ((result != ESP_OK) || ((strcmp(value, "0") != 0) && (strcmp(value, "1") != 0)))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid flash option");
            }
            if (strcmp(value, "1") == 0)
            {
                use_flash = true;
            }
        }
    }
    if (use_flash && !flash_port_command(true, APP_CAPTURE_FLASH_LEVEL_PERCENT))
    { return camera_unavailable(request, "Flash unavailable"); }
    camera_frame_t frame = {0};
    const camera_result_t status = camera_service_acquire(size, &frame);
    const bool flash_stopped = !use_flash || flash_port_command(false, 0U);
    if (!flash_stopped)
    {
        if (status == CAMERA_OK) { camera_service_release(&frame); }
        return camera_unavailable(request, "Flash shutoff failed");
    }
    if (status != CAMERA_OK)
    {
        ESP_LOGE(TAG, "Capture failed: %d", (int)status);
        return camera_unavailable(request, "Camera unavailable");
    }
    esp_err_t result = httpd_resp_set_type(request, "image/jpeg");
    if (result == ESP_OK)
    {
        result = httpd_resp_send(request, (const char *)frame.bytes, (ssize_t)frame.length);
    }
    camera_service_release(&frame);
    if (result != ESP_OK)
    {
        ESP_LOGW(TAG, "Capture send failed: %d", (int)result);
    }
    return result;
}

/* Pace from each actual frame start: missed periods are dropped, never burst-caught-up. */
static esp_err_t stream_handler(httpd_req_t *request)
{
    bool has_sent_frame = false;
    for (;;)
    {
        const int64_t started_us = esp_timer_get_time();
        camera_frame_t frame = {0};
        camera_settings_t active;
        if (camera_port_settings_get(&active) != CAMERA_OK)
        { return has_sent_frame ? ESP_FAIL : camera_unavailable(request, "Settings unavailable"); }
        const camera_result_t status = camera_service_acquire(
            (camera_size_t)active.values[SETTINGS_FRAME_SIZE], &frame);
        if (status != CAMERA_OK)
        {
            ESP_LOGE(TAG, "Stream acquisition failed: %d", (int)status);
            if (!has_sent_frame)
            {
                return camera_unavailable(request, "Camera unavailable");
            }
            /* Abruptly terminate multipart response: never label failed data as JPEG. */
            return ESP_FAIL;
        }
        char header[APP_STREAM_HEADER_BYTES];
        const int length = snprintf(header, sizeof(header),
            "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n", frame.length);
        esp_err_t result = ESP_FAIL;
        if ((length > 0) && ((size_t)length < sizeof(header)))
        {
            result = has_sent_frame ? ESP_OK : httpd_resp_set_type(request, stream_type);
            if (result == ESP_OK)
            {
                result = httpd_resp_send_chunk(request, header, length);
            }
            if (result == ESP_OK)
            {
                result = httpd_resp_send_chunk(request, (const char *)frame.bytes, (ssize_t)frame.length);
            }
        }
        camera_service_release(&frame);
        if (result != ESP_OK)
        {
            ESP_LOGW(TAG, "Stream send ended: %d", (int)result);
            return result;
        }
        has_sent_frame = true;
        const int64_t remaining_us = (1000000LL + APP_STREAM_FPS_CAP - 1U) / APP_STREAM_FPS_CAP -
                                     (esp_timer_get_time() - started_us);
        if (remaining_us > 0)
        {
            const uint32_t wait_ms = (uint32_t)((remaining_us + 999LL) / 1000LL);
            const TickType_t ticks = pdMS_TO_TICKS(wait_ms) + 1U;
            vTaskDelay(ticks);
        }
    }
}

/* Serialize the applied settings without heap allocation or sensor side effects. */
static esp_err_t settings_get_handler(httpd_req_t *request)
{
    camera_settings_t settings;
    if (camera_port_settings_get(&settings) != CAMERA_OK)
    { return camera_unavailable(request, "Settings unavailable"); }
    char json[APP_SETTINGS_JSON_BYTES];
    size_t used = 0U;
    json[used++] = '{';
    for (size_t i = 0U; i < SETTINGS_FIELD_COUNT; ++i)
    {
        const int count = snprintf(json + used, sizeof(json) - used, "%s\"%s\":%ld",
            i == 0U ? "" : ",", settings_service_name(i), (long)settings.values[i]);
        if ((count < 0) || ((size_t)count >= sizeof(json) - used)) { return ESP_FAIL; }
        used += (size_t)count;
    }
    if (used + 2U > sizeof(json)) { return ESP_FAIL; }
    json[used++] = '}';
    json[used] = '\0';
    const esp_err_t error = httpd_resp_set_type(request, "application/json");
    return error == ESP_OK ? httpd_resp_send(request, json, (ssize_t)used) : error;
}

/* Receive exactly Content-Length; reject embedded NULs and incomplete bodies before parsing. */
static esp_err_t settings_control_handler(httpd_req_t *request)
{
    char body[APP_SETTINGS_BODY_BYTES];
    if ((request->content_len == 0U) || (request->content_len >= sizeof(body)))
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid body length"); }
    size_t used = 0U;
    while (used < request->content_len)
    {
        const int count = httpd_req_recv(request, body + used, request->content_len - used);
        if (count <= 0)
        {
            ESP_LOGW(TAG, "Control receive failed: %d", count);
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Incomplete body");
        }
        used += (size_t)count;
    }
    if (memchr(body, '\0', used) != NULL)
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Embedded NUL"); }
    body[used] = '\0';
    const camera_result_t status = camera_port_settings_update(body);
    if (status == CAMERA_INVALID)
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid settings JSON"); }
    if (status != CAMERA_OK) { return camera_unavailable(request, "Settings application failed"); }
    return settings_get_handler(request);
}

/* Saving snapshots only committed state; network keys are never touched. */
static esp_err_t settings_save_handler(httpd_req_t *request)
{
    camera_settings_t settings;
    if ((camera_port_settings_get(&settings) != CAMERA_OK) || !settings_port_save(&settings))
    { return camera_unavailable(request, "Settings save failed"); }
    return settings_get_handler(request);
}

/* Serve only embedded assets so an isolated SoftAP needs no Internet access. */
static esp_err_t ui_handler(httpd_req_t *request)
{
    const esp_err_t error = httpd_resp_set_type(request, "text/html; charset=utf-8");
    return error == ESP_OK ? httpd_resp_send(request, web_ui, sizeof(web_ui) - 1U) : error;
}

/* Collect measured system values; camera absence is explicit, never fabricated settings. */
static esp_err_t status_handler(httpd_req_t *request)
{
    wifi_sta_list_t clients = {0};
    const esp_err_t wifi_error = esp_wifi_ap_get_sta_list(&clients);
    if (wifi_error != ESP_OK)
    {
        ESP_LOGE(TAG, "Client count failed: %d", (int)wifi_error);
        return camera_unavailable(request, "Client status unavailable");
    }
    camera_settings_t settings;
    const bool ready = camera_port_settings_get(&settings) == CAMERA_OK;
    char json[APP_SETTINGS_JSON_BYTES];
    int count = snprintf(json, sizeof(json),
        "{\"uptime_ms\":%lld,\"free_memory\":%lu,\"connected_clients\":%u,\"camera_ready\":%s,\"settings\":",
        (long long)(esp_timer_get_time() / 1000), (unsigned long)esp_get_free_heap_size(),
        (unsigned int)clients.num, ready ? "true" : "false");
    if ((count < 0) || ((size_t)count >= sizeof(json))) { return ESP_FAIL; }
    size_t used = (size_t)count;
    if (ready)
    {
        json[used++] = '{';
        for (size_t i = 0U; i < SETTINGS_FIELD_COUNT; ++i)
        {
            count = snprintf(json + used, sizeof(json) - used, "%s\"%s\":%ld",
                i == 0U ? "" : ",", settings_service_name(i), (long)settings.values[i]);
            if ((count < 0) || ((size_t)count >= sizeof(json) - used)) { return ESP_FAIL; }
            used += (size_t)count;
        }
        if (used + 3U > sizeof(json)) { return ESP_FAIL; }
        json[used++] = '}';
    }
    else
    {
        if (used + 6U > sizeof(json)) { return ESP_FAIL; }
        memcpy(json + used, "null", 4U); used += 4U;
    }
    json[used++] = '}';
    json[used] = 0;
    const esp_err_t error = httpd_resp_set_type(request, "application/json");
    return error == ESP_OK ? httpd_resp_send(request, json, (ssize_t)used) : error;
}

/* The timer task resets only after the HTTP task has had time to transmit its response. */
static void reboot_callback(void *argument)
{
    (void)argument;
    ESP_LOGI(TAG, "HTTP requested restart");
    esp_restart();
}

/* Repeated requests do not extend an already scheduled reboot. */
static esp_err_t reboot_handler(httpd_req_t *request)
{
    if (!esp_timer_is_active(reboot_timer))
    {
        const esp_err_t error = esp_timer_start_once(reboot_timer, APP_REBOOT_DELAY_US);
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "Reboot scheduling failed: %d", (int)error);
            return camera_unavailable(request, "Restart unavailable");
        }
    }
    return httpd_resp_send(request, "Restart scheduled", HTTPD_RESP_USE_STRLEN);
}

/* Accept the UI's bounded integer JSON object; reject trailing data before any I/O. */
static esp_err_t flash_handler(httpd_req_t *request)
{
    char body[APP_FLASH_BODY_BYTES];
    if ((request->content_len == 0U) || (request->content_len >= sizeof(body)))
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid flash body length"); }
    size_t used = 0U;
    while (used < request->content_len)
    {
        const int count = httpd_req_recv(request, body + used, request->content_len - used);
        if (count <= 0)
        {
            ESP_LOGW(TAG, "Flash receive failed: %d", count);
            return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Incomplete flash body");
        }
        used += (size_t)count;
    }
    if (memchr(body, '\0', used) != NULL)
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Embedded NUL"); }
    body[used] = '\0';
    unsigned int on = 0U;
    unsigned int level = 0U;
    int consumed = 0;
    int fields = sscanf(body, " { \"on\" : %1u , \"level\" : %3u } %n", &on, &level, &consumed);
    if ((fields != 2) || (consumed == 0))
    {
        consumed = 0;
        fields = sscanf(body, " { \"level\" : %3u , \"on\" : %1u } %n", &level, &on, &consumed);
    }
    if ((fields != 2) || (consumed <= 0) || ((size_t)consumed != used) ||
        (on > 1U) || (level > 100U))
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Expected on:0..1 and level:0..100"); }
    if (!flash_port_command(on != 0U, (uint8_t)level))
    { return camera_unavailable(request, "Flash command failed"); }
    return httpd_resp_send(request, "Flash applied; cap and auto-off active", HTTPD_RESP_USE_STRLEN);
}

bool camera_http_start(void)
{
    if ((control_server != NULL) || (stream_server != NULL))
    {
        ESP_LOGE(TAG, "Repeated HTTP startup rejected");
        return false;
    }
    const esp_timer_create_args_t timer_args = {
        .callback = reboot_callback, .dispatch_method = ESP_TIMER_TASK, .name = "http_reboot"
    };
    const esp_err_t timer_error = esp_timer_create(&timer_args, &reboot_timer);
    if (timer_error != ESP_OK)
    { ESP_LOGE(TAG, "Reboot timer creation failed: %d", (int)timer_error); return false; }
    httpd_config_t configuration = HTTPD_DEFAULT_CONFIG();
    configuration.server_port = APP_CONTROL_PORT;
    configuration.stack_size = APP_CONTROL_STACK_BYTES;
    configuration.task_priority = 5;
    configuration.send_wait_timeout = APP_HTTP_IO_TIMEOUT_S;
    configuration.recv_wait_timeout = APP_HTTP_IO_TIMEOUT_S;
    configuration.max_uri_handlers = 16;
    esp_err_t result = httpd_start(&control_server, &configuration);
    if (result == ESP_OK)
    {
        const httpd_uri_t route = {.uri = "/capture", .method = HTTP_GET, .handler = capture_handler};
        result = httpd_register_uri_handler(control_server, &route);
    }
    if (result == ESP_OK)
    {
        const httpd_uri_t routes[] = {
            {.uri = "/", .method = HTTP_GET, .handler = ui_handler},
            {.uri = "/status", .method = HTTP_GET, .handler = status_handler},
            {.uri = "/reboot", .method = HTTP_POST, .handler = reboot_handler},
            {.uri = "/flash", .method = HTTP_POST, .handler = flash_handler},
            {.uri = "/ota", .method = HTTP_POST, .handler = ota_http_upload},
            {.uri = "/settings", .method = HTTP_GET, .handler = settings_get_handler},
            {.uri = "/control", .method = HTTP_POST, .handler = settings_control_handler},
            {.uri = "/settings/save", .method = HTTP_POST, .handler = settings_save_handler}
        };
        for (size_t i = 0U; (i < sizeof(routes) / sizeof(routes[0])) && (result == ESP_OK); ++i)
        { result = httpd_register_uri_handler(control_server, &routes[i]); }
    }
    if (result == ESP_OK)
    {
        configuration.server_port = APP_STREAM_PORT;
        configuration.ctrl_port += 1U;
        configuration.stack_size = APP_STREAM_STACK_BYTES;
        result = httpd_start(&stream_server, &configuration);
    }
    if (result == ESP_OK)
    {
        const httpd_uri_t route = {.uri = "/stream", .method = HTTP_GET, .handler = stream_handler};
        result = httpd_register_uri_handler(stream_server, &route);
    }
    if (result != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP server/route startup failed: %d", (int)result);
        return false;
    }
    ESP_LOGI(TAG, "Capture :80/capture; MJPEG :81/stream cap=%u fps", (unsigned int)APP_STREAM_FPS_CAP);
    return true;
}
