/** @file app.h
 * @brief Application startup orchestration; owns no peripherals.
 */
#ifndef APP_H
#define APP_H

/**
 * @brief Starts access-point monitoring and reports startup errors.
 * @pre Called once by app_main in task context.
 * @note Network initialization can block; monitoring runs asynchronously.
 */
void app_start(void);

#endif /* APP_H */
