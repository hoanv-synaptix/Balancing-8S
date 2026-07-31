#include "logger.h"
#include "usart.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define LOGGER_BUFFER_SIZE 192U

static bool logger_initialized;

static const char *logger_level_prefix(logger_level_t level)
{
    switch (level) {
    case LOGGER_DEBUG:    return "[D] ";
    case LOGGER_INFO:     return "[I] ";
    case LOGGER_WARNING:  return "[W] ";
    case LOGGER_ERROR:    return "[E] ";
    case LOGGER_CRITICAL: return "[C] ";
    default:              return "[?] ";
    }
}

bool logger_init(void)
{
    logger_initialized = true;
    return true;
}

bool logger_write(const char *message)
{
    if (!logger_initialized || message == NULL) {
        return false;
    }

    const size_t length = strlen(message);
    if (length > UINT16_MAX) {
        return false;
    }

    return usart3_tx((const uint8_t *)message, (uint16_t)length) == length;
}

bool logger_log(logger_level_t level, const char *tag, const char *format, ...)
{
    if (!logger_initialized || tag == NULL || format == NULL) {
        return false;
    }

    char buffer[LOGGER_BUFFER_SIZE];
    const char *prefix = logger_level_prefix(level);
    int offset = snprintf(buffer, sizeof(buffer), "%s[%s] ", prefix, tag);
    if (offset < 0 || (size_t)offset >= sizeof(buffer)) {
        return false;
    }

    va_list args;
    va_start(args, format);
    const int length = vsnprintf(&buffer[offset], sizeof(buffer) - (size_t)offset,
                                 format, args);
    va_end(args);

    if (length < 0 || (size_t)length >= sizeof(buffer) - (size_t)offset) {
        return false;
    }

    return logger_write(buffer);
}
