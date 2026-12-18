/** @file network_service.c
 * @brief Validates SoftAP inputs before any hardware side effect.
 */
#include "network_service.h"
#include <stddef.h>
#include "platform_if.h"

enum { NETWORK_SSID_MAX = 32, NETWORK_PASSWORD_MIN = 8, NETWORK_PASSWORD_MAX = 63,
       NETWORK_CHANNEL_MIN = 1, NETWORK_CHANNEL_MAX = 13,
       NETWORK_ASCII_MIN = 32, NETWORK_ASCII_MAX = 126 };

/* Scan only the protocol maximum plus its terminator. */
static size_t bounded_length(const char *text, size_t maximum)
{
    size_t length = 0U;
    while ((length <= maximum) && (text[length] != '\0'))
    {
        ++length;
    }
    return length;
}

network_status_t network_service_validate(const network_config_t *config)
{
    if ((config == NULL) || (config->ssid == NULL) || (config->password == NULL))
    {
        return NETWORK_INVALID_CONFIG;
    }
    const size_t ssid_length = bounded_length(config->ssid, NETWORK_SSID_MAX);
    const size_t password_length = bounded_length(config->password, NETWORK_PASSWORD_MAX);
    if ((ssid_length == 0U) || (ssid_length > NETWORK_SSID_MAX) ||
        (password_length < NETWORK_PASSWORD_MIN) || (password_length > NETWORK_PASSWORD_MAX) ||
        (config->channel < NETWORK_CHANNEL_MIN) || (config->channel > NETWORK_CHANNEL_MAX))
    {
        return NETWORK_INVALID_CONFIG;
    }
    for (size_t index = 0U; index < password_length; ++index)
    {
        const unsigned char character = (unsigned char)config->password[index];
        if ((character < NETWORK_ASCII_MIN) || (character > NETWORK_ASCII_MAX))
        {
            return NETWORK_INVALID_CONFIG;
        }
    }
    return NETWORK_OK;
}

network_status_t network_service_start(const network_config_t *config)
{
    const network_status_t status = network_service_validate(config);
    if (status != NETWORK_OK)
    {
        return status;
    }
    return platform_network_start(config);
}
