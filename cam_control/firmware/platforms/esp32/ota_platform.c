/** @file ota_platform.c
 * @brief Streams raw HTTP application images to the inactive SDK OTA slot.
 * The control server serializes uploads; no complete image is retained in RAM.
 */
#include "ota_port.h"
#include "ota_http.h"
#include "esp_system.h"
#include "app_config.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static const char *const TAG = "ota";
static bool has_selected_candidate;
static esp_timer_handle_t activation_timer;

/* Reset only after the control handler has had time to send its acceptance. */
static void activate_candidate(void *argument)
{
    (void)argument;
    esp_restart();
}

void ota_port_report(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_app_desc_t *description = esp_app_get_description();
    char digest[65];
    const int digest_bytes = esp_app_get_elf_sha256(digest, sizeof(digest));
    if ((running == NULL) || (digest_bytes == 0U))
    { ESP_LOGE(TAG, "Running image identity unavailable"); return; }
    ESP_LOGI(TAG, "Running slot=%s version=%.32s ELF_SHA256=%s", running->label,
             description->version, digest);
}

/* Always dispose the SDK upload handle on receive/write failure. */
static esp_err_t abort_upload(httpd_req_t *request, esp_ota_handle_t handle, esp_err_t cause)
{
    ESP_LOGE(TAG, "Upload rejected: %s (%d); boot selection unchanged", esp_err_to_name(cause), (int)cause);
    const esp_err_t cleanup = esp_ota_abort(handle);
    if (cleanup != ESP_OK) { ESP_LOGE(TAG, "Abort failed: %d", (int)cleanup); }
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Upload failed; prior boot selection retained");
}

esp_err_t ota_http_upload(httpd_req_t *request)
{
    if (has_selected_candidate)
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Candidate selected; reboot before another upload"); }
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    const esp_partition_t *boot = esp_ota_get_boot_partition();
    if ((running == NULL) || (target == NULL) || (boot == NULL) ||
        (target->address == running->address))
    { ESP_LOGE(TAG, "Inactive slot unavailable"); return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "No safe inactive slot"); }
    /* Reconcile a stale/fallback boot selection before erasing any alternate image. */
    if (boot->address != running->address)
    {
        const esp_err_t reconciled = esp_ota_set_boot_partition(running);
        if (reconciled != ESP_OK)
        { ESP_LOGE(TAG, "Boot reconciliation failed: %d", (int)reconciled); return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Boot reconciliation failed"); }
    }
    if ((request->content_len == 0U) || (request->content_len > target->size))
    { return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Raw application image required within slot size"); }
    esp_ota_handle_t handle = 0U;
    esp_err_t error = esp_ota_begin(target, request->content_len, &handle);
    if (error != ESP_OK)
    { ESP_LOGE(TAG, "Begin failed: %d", (int)error); return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA begin failed"); }
    ESP_LOGI(TAG, "Receiving %u bytes into %s; running %s retained", (unsigned int)request->content_len, target->label, running->label);
    uint8_t chunk[APP_OTA_CHUNK_BYTES];
    size_t received = 0U;
    const int64_t started_us = esp_timer_get_time();
    while (received < request->content_len)
    {
        if ((esp_timer_get_time() - started_us) >= APP_OTA_UPLOAD_TIMEOUT_US)
        { return abort_upload(request, handle, ESP_ERR_TIMEOUT); }
        const size_t remaining = request->content_len - received;
        const size_t wanted = remaining < sizeof(chunk) ? remaining : sizeof(chunk);
        const int count = httpd_req_recv(request, (char *)chunk, wanted);
        if (count <= 0)
        { ESP_LOGE(TAG, "Receive failed at %u: %d", (unsigned int)received, count); return abort_upload(request, handle, ESP_ERR_INVALID_SIZE); }
        error = esp_ota_write(handle, chunk, (size_t)count);
        if (error != ESP_OK) { return abort_upload(request, handle, error); }
        received += (size_t)count;
    }
    /* end consumes the handle even on failure and verifies target/chip/image integrity. */
    error = esp_ota_end(handle);
    if (error != ESP_OK)
    { ESP_LOGE(TAG, "Image validation failed: %d", (int)error); return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Image validation failed; prior image retained"); }
    esp_app_desc_t candidate;
    error = esp_ota_get_partition_description(target, &candidate);
    if (error != ESP_OK)
    { ESP_LOGE(TAG, "Candidate description failed: %d", (int)error); return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Candidate metadata invalid"); }
    error = esp_ota_set_boot_partition(target);
    if (error != ESP_OK)
    { ESP_LOGE(TAG, "Boot selection failed: %d", (int)error); return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Boot selection failed"); }
    has_selected_candidate = true;
    const esp_timer_create_args_t timer_args = {
        .callback = activate_candidate, .dispatch_method = ESP_TIMER_TASK, .name = "ota_reset"
    };
    error = esp_timer_create(&timer_args, &activation_timer);
    if (error == ESP_OK) { error = esp_timer_start_once(activation_timer, APP_REBOOT_DELAY_US); }
    if (error != ESP_OK)
    {
        ESP_LOGE(TAG, "Candidate selected but reset scheduling failed: %d; POST /reboot required", (int)error);
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Candidate selected; POST /reboot required");
    }
    ESP_LOGI(TAG, "Transfer accepted bytes=%u candidate=%s version=%.32s; startup not yet observed", (unsigned int)received, target->label, candidate.version);
    return httpd_resp_send(request, "Validated candidate selected; reboot scheduled", HTTPD_RESP_USE_STRLEN);
}
