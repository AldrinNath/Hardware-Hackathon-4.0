/** @file app.c
 * @brief Starts the local-only access point without owning hardware resources.
 */
#include "app.h"
#include "ap_monitor.h"
#include "logger.h"

void app_start(void)
{
    if (!ap_monitor_start())
    {
        ESP_LOGE("app", "Access-point startup failed; reset after correcting the reported error");
    }
}
