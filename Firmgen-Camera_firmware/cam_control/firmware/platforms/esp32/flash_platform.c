/** @file flash_platform.c
 * @brief Sole GPIO4 LEDC writer and GPIO33 active-low status owner.
 */
#include "flash_port.h"
#include "flash_service.h"
#include "app_config.h"
#include "board.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

typedef struct { bool on; uint8_t level; } flash_command_t;
static const char *const TAG = "flash";
static QueueHandle_t commands;
static QueueHandle_t replies;
static SemaphoreHandle_t command_mutex;
static bool is_ready;
/* Only command callers access this latch while holding command_mutex. */
static bool has_command_timeout;
enum { FLASH_PWM_PERIOD_COUNTS = 1024, FLASH_PERCENT_SCALE = 100, FLASH_ROUND_HALF = 50 };

/* Only the worker calls this after initialization; timer 1/channel 1 avoid camera XCLK. */
static bool apply_duty(uint8_t percent)
{
    const uint32_t duty = (FLASH_PWM_PERIOD_COUNTS * (uint32_t)percent + FLASH_ROUND_HALF) / FLASH_PERCENT_SCALE;
    esp_err_t error = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, duty);
    if (error == ESP_OK) { error = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1); }
    if (error != ESP_OK)
    {
        ESP_LOGE(TAG, "PWM apply failed: %d", (int)error);
        const esp_err_t stopped = ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0U);
        if (stopped != ESP_OK) { ESP_LOGE(TAG, "PWM emergency stop failed: %d", (int)stopped); }
    }
    return error == ESP_OK;
}

/* Deadline checks precede each command, and remain independent of HTTP activity. */
static void flash_monitor_task(void *argument)
{
    (void)argument;
    flash_state_t state = {0};
    uint8_t applied = 0U;
    bool healthy = true;
    for (;;)
    {
        flash_command_t command;
        const BaseType_t received = xQueueReceive(commands, &command, pdMS_TO_TICKS(APP_FLASH_POLL_MS));
        const uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
        flash_service_tick(&state, now_ms);
        if (state.level_percent != applied)
        {
            healthy = apply_duty(state.level_percent) && healthy;
            applied = state.level_percent;
            ESP_LOGI(TAG, "Auto-off duty=%u%%", (unsigned int)applied);
        }
        if (received == pdTRUE)
        {
            bool success = healthy && flash_service_command(&state, command.on, command.level, now_ms);
            if (success) { success = apply_duty(state.level_percent); }
            healthy = healthy && success;
            if (success) { applied = state.level_percent; }
            else
            {
                state = (flash_state_t){0};
                if (!apply_duty(0U)) { ESP_LOGE(TAG, "Inactive fallback failed"); }
                applied = 0U;
            }
            if (xQueueSend(replies, &success, 0U) != pdTRUE)
            { ESP_LOGE(TAG, "Flash acknowledgement queue full"); }
            ESP_LOGI(TAG, "Command applied=%s duty=%u%%", success ? "yes" : "no", (unsigned int)applied);
        }
    }
}

bool flash_port_init(void)
{
    if (commands != NULL) { return is_ready; }
    const gpio_config_t status = {.pin_bit_mask = 1ULL << BOARD_STATUS_LED_GPIO, .mode = GPIO_MODE_OUTPUT};
    esp_err_t error = gpio_config(&status);
    if (error == ESP_OK) { error = gpio_set_level(BOARD_STATUS_LED_GPIO, board_led_level(false)); }
    const ledc_timer_config_t timer = {.speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT, .timer_num = LEDC_TIMER_1,
        .freq_hz = APP_FLASH_PWM_HZ, .clk_cfg = LEDC_AUTO_CLK};
    if (error == ESP_OK) { error = ledc_timer_config(&timer); }
    const ledc_channel_config_t channel = {.gpio_num = BOARD_FLASH_LED_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_1,
        .timer_sel = LEDC_TIMER_1, .intr_type = LEDC_INTR_DISABLE, .duty = 0U, .hpoint = 0};
    if (error == ESP_OK) { error = ledc_channel_config(&channel); }
    if (error != ESP_OK) { ESP_LOGE(TAG, "LED init failed: %d", (int)error); return false; }
    commands = xQueueCreate(1U, sizeof(flash_command_t));
    replies = xQueueCreate(1U, sizeof(bool));
    command_mutex = xSemaphoreCreateMutex();
    if ((commands == NULL) || (replies == NULL) || (command_mutex == NULL))
    { ESP_LOGE(TAG, "Flash resource allocation failed; heap=%lu", (unsigned long)xPortGetFreeHeapSize()); return false; }
    const BaseType_t created = xTaskCreate(flash_monitor_task, "flash_monitor", APP_FLASH_STACK_BYTES, NULL, 4U, NULL);
    if (created != pdPASS)
    { ESP_LOGE(TAG, "Flash task failed; heap=%lu", (unsigned long)xPortGetFreeHeapSize()); return false; }
    error = gpio_set_level(BOARD_STATUS_LED_GPIO, board_led_level(true));
    if (error != ESP_OK) { ESP_LOGE(TAG, "Status LED assert failed: %d", (int)error); return false; }
    is_ready = true;
    ESP_LOGI(TAG, "Flash PWM ready, inactive; status asserted active-low");
    return true;
}

bool flash_port_command(bool on, uint8_t level_percent)
{
    if (!is_ready || (level_percent > 100U)) { return false; }
    if (xSemaphoreTake(command_mutex, pdMS_TO_TICKS(APP_FLASH_COMMAND_TIMEOUT_MS)) != pdTRUE) { return false; }
    if (has_command_timeout)
    {
        if (xSemaphoreGive(command_mutex) != pdTRUE) { ESP_LOGE(TAG, "Command unlock failed"); }
        return false;
    }
    const flash_command_t command = {.on = on, .level = level_percent};
    bool success = false;
    const BaseType_t sent = xQueueSend(commands, &command, pdMS_TO_TICKS(APP_FLASH_COMMAND_TIMEOUT_MS));
    if (sent == pdTRUE)
    {
        const BaseType_t received = xQueueReceive(replies, &success, pdMS_TO_TICKS(APP_FLASH_COMMAND_TIMEOUT_MS));
        if (received != pdTRUE)
        {
            /* Latch out callers: a late acknowledgement must never satisfy a later request. */
            ESP_LOGE(TAG, "Worker acknowledgement timeout; commands disabled until reset");
            has_command_timeout = true;
            success = false;
        }
    }
    else { ESP_LOGE(TAG, "Command queue send timed out"); }
    if (xSemaphoreGive(command_mutex) != pdTRUE) { ESP_LOGE(TAG, "Command unlock failed"); return false; }
    return success;
}
