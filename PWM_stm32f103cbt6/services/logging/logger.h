#ifndef LOGGER_H
#define LOGGER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    LOGGER_DEBUG,
    LOGGER_INFO,
    LOGGER_WARNING,
    LOGGER_ERROR,
    LOGGER_CRITICAL
} logger_level_t;

bool logger_init(void);
bool logger_write(const char *message);
bool logger_log(logger_level_t level, const char *tag, const char *format, ...);

#ifndef DISABLE_LOGS
#define LOGD(tag, ...) logger_log(LOGGER_DEBUG, tag, __VA_ARGS__)
#define LOGI(tag, ...) logger_log(LOGGER_INFO, tag, __VA_ARGS__)
#define LOGW(tag, ...) logger_log(LOGGER_WARNING, tag, __VA_ARGS__)
#define LOGE(tag, ...) logger_log(LOGGER_ERROR, tag, __VA_ARGS__)
#define LOGC(tag, ...) logger_log(LOGGER_CRITICAL, tag, __VA_ARGS__)
#else
#define LOGD(tag, ...) do {} while(0)
#define LOGI(tag, ...) do {} while(0)
#define LOGW(tag, ...) logger_log(LOGGER_WARNING, tag, __VA_ARGS__)
#define LOGE(tag, ...) logger_log(LOGGER_ERROR, tag, __VA_ARGS__)
#define LOGC(tag, ...) logger_log(LOGGER_CRITICAL, tag, __VA_ARGS__)
#endif

#endif
