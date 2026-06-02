#include "gateway_app.h"

#include "esp_err.h"
#include "esp_log.h"

void app_main(void) {
  ESP_ERROR_CHECK(gateway_app_init());
}
