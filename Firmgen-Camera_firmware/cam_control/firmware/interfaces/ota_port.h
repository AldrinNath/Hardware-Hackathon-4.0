/** @file ota_port.h
 * @brief Startup reporting for the SDK-owned OTA image identity.
 */
#ifndef OTA_PORT_H
#define OTA_PORT_H
/** @brief Logs running slot, version and ELF digest from the current image.
 * @pre Startup task context; no network initialization required.
 * @note Reads SDK metadata only; does not confirm health or modify boot selection.
 */
void ota_port_report(void);
#endif
