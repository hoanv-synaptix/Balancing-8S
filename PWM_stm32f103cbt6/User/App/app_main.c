#include "app_main.h"
#include "main.h"
#include "phase_pwm_control.h"
#include "dwin.h"

extern TIM_HandleTypeDef htim1;

void app_main_init(void) {
    // 1. Cấu hình Timer PWM Phase-Shifted
    uint32_t test_freq = 100000; // Cố định ở 100kHz
    uint8_t test_duty = 40;      // Cố định 40
    %
    phase_pwm_start(&htim1, test_freq, test_duty, 100, NULL);
    
    // 2. Khởi tạo DWIN HMI
    // (Chờ cấu hình xong UART + DMA trên CubeMX rồi sẽ thêm code binding vào đây)
}

void app_main_loop(void) {
    // Nháy LED báo hiệu hệ thống (User Code) đang chạy
    HAL_GPIO_TogglePin(LED_STATUS_GPIO_Port, LED_STATUS_Pin);
    HAL_Delay(2000);
}
