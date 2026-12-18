/** @file app.h
 * @brief Application startup contract called by the generated ESP-IDF entry shim.
 */
#ifndef APP_H
#define APP_H

/**
 * @brief Starts SoftAP first, then camera and HTTP servers; logs startup failures.
 * @pre ESP-IDF scheduler and console have started.
 * @note Called once from app_main in task context; returns after logging.
 */
void app_start(void);

#endif /* APP_H */
