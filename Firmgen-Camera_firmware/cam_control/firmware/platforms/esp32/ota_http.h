/** @file ota_http.h
 * @brief SDK control-server upload handler; serialized by the control task.
 */
#ifndef OTA_HTTP_H
#define OTA_HTTP_H
#include "esp_http_server.h"
/** @brief Receives and validates a raw application binary in the inactive slot.
 * @param[in,out] request Borrowed live SDK request, not retained.
 * @return ESP_OK on response transmission or SDK transport error.
 * @pre Sole control-server task; blocks on bounded receive and flash operations.
 * @note Selects boot candidate only after validation; caller schedules reboot.
 */
esp_err_t ota_http_upload(httpd_req_t *request);
#endif
