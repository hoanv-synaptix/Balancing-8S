#include "factory_test.h"
#include "main.h"
#include "logger.h"
#include <string.h>
#include <stdio.h>

extern UART_HandleTypeDef huart3;
extern SPI_HandleTypeDef hspi1;

#define print_msg(...) LOGI("FACTORY", __VA_ARGS__)

static void print_menu(void)
{
    print_msg("\r\n\r\n===== BOARD FACTORY TEST =====\r\n");
    print_msg("1. Relay (PB8)\r\n");
    print_msg("2. HC595 nOE (PB4)\r\n");
    print_msg("3. HC595 nMR (PB6)\r\n");
    print_msg("4. HC595 Latch (PA15)\r\n");
    print_msg("5. NTC MUX (PC13/14/15, PB9)\r\n");
    print_msg("6. HMI Power (PA0)\r\n");
    print_msg("7. SPI HC595 Dummy Tx\r\n");
    print_msg("8. Phase PWM (TIM1) Test\r\n");
    print_msg("x. Exit Test Mode\r\n");
    print_msg("Select: ");
}

static void delay_ms(uint32_t ms)
{
    HAL_Delay(ms);
}

static void test_relay(void)
{
    print_msg("\r\n[TEST] Relay toggling 5 times...\r\n");
    for (int i = 0; i < 5; i++) {
        HAL_GPIO_WritePin(RELAY_IO_GPIO_Port, RELAY_IO_Pin, GPIO_PIN_SET);
        print_msg("  Relay ON\r\n");
        delay_ms(500);
        HAL_GPIO_WritePin(RELAY_IO_GPIO_Port, RELAY_IO_Pin, GPIO_PIN_RESET);
        print_msg("  Relay OFF\r\n");
        delay_ms(500);
    }
}

static void test_hc595_noe(void)
{
    print_msg("\r\n[TEST] HC595 nOE toggling 5 times...\r\n");
    for (int i = 0; i < 5; i++) {
        HAL_GPIO_WritePin(HC595_nOE_GPIO_Port, HC595_nOE_Pin, GPIO_PIN_RESET);
        print_msg("  nOE LOW (Enabled)\r\n");
        delay_ms(500);
        HAL_GPIO_WritePin(HC595_nOE_GPIO_Port, HC595_nOE_Pin, GPIO_PIN_SET);
        print_msg("  nOE HIGH (Disabled)\r\n");
        delay_ms(500);
    }
}

static void test_hc595_nmr(void)
{
    print_msg("\r\n[TEST] HC595 nMR toggling 5 times...\r\n");
    for (int i = 0; i < 5; i++) {
        HAL_GPIO_WritePin(HC595_nMR_GPIO_Port, HC595_nMR_Pin, GPIO_PIN_RESET);
        print_msg("  nMR LOW (Reset)\r\n");
        delay_ms(500);
        HAL_GPIO_WritePin(HC595_nMR_GPIO_Port, HC595_nMR_Pin, GPIO_PIN_SET);
        print_msg("  nMR HIGH (Normal)\r\n");
        delay_ms(500);
    }
}

static void test_hc595_latch(void)
{
    print_msg("\r\n[TEST] HC595 Latch toggling 5 times...\r\n");
    for (int i = 0; i < 5; i++) {
        HAL_GPIO_WritePin(HC595_SP1_NSS_GPIO_Port, HC595_SP1_NSS_Pin, GPIO_PIN_SET);
        print_msg("  LATCH HIGH\r\n");
        delay_ms(500);
        HAL_GPIO_WritePin(HC595_SP1_NSS_GPIO_Port, HC595_SP1_NSS_Pin, GPIO_PIN_RESET);
        print_msg("  LATCH LOW\r\n");
        delay_ms(500);
    }
}

static void test_ntc_mux(void)
{
    print_msg("\r\n[TEST] NTC MUX Cycling through 8 channels...\r\n");
    
    // Enable MUX
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_RESET);
    print_msg("  MUX Enabled (nEN LOW)\r\n");
    
    for (uint8_t ch = 0; ch < 8; ch++) {
        char buf[32];
        snprintf(buf, sizeof(buf), "  Channel %d\r\n", ch);
        print_msg(buf);
        
        HAL_GPIO_WritePin(ANSW_A_IO_GPIO_Port, ANSW_A_IO_Pin, (ch & 0x01) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        HAL_GPIO_WritePin(ANSW_B_IO_GPIO_Port, ANSW_B_IO_Pin, (ch & 0x02) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        HAL_GPIO_WritePin(ANSW_C_IO_GPIO_Port, ANSW_C_IO_Pin, (ch & 0x04) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        
        delay_ms(1000);
    }
    
    HAL_GPIO_WritePin(ANSW_nEN_GPIO_Port, ANSW_nEN_Pin, GPIO_PIN_SET);
    print_msg("  MUX Disabled (nEN HIGH)\r\n");
}

static void test_hmi_power(void)
{
    print_msg("\r\n[TEST] HMI Power toggling 3 times...\r\n");
    for (int i = 0; i < 3; i++) {
        HAL_GPIO_WritePin(HMI_PWR_GPIO_Port, HMI_PWR_Pin, GPIO_PIN_SET);
        print_msg("  HMI Power ON (12V)\r\n");
        delay_ms(2000);
        HAL_GPIO_WritePin(HMI_PWR_GPIO_Port, HMI_PWR_Pin, GPIO_PIN_RESET);
        print_msg("  HMI Power OFF (0V)\r\n");
        delay_ms(2000);
    }
}

static void test_spi_hc595(void)
{
    print_msg("\r\n[TEST] SPI HC595 Dummy Transfer...\r\n");
    uint8_t tx_data[2] = {0xAA, 0x55}; // Alternating bits
    
    HAL_GPIO_WritePin(HC595_nOE_GPIO_Port, HC595_nOE_Pin, GPIO_PIN_SET); // Disable OE
    HAL_GPIO_WritePin(HC595_SP1_NSS_GPIO_Port, HC595_SP1_NSS_Pin, GPIO_PIN_RESET); // Latch LOW
    
    HAL_SPI_Transmit(&hspi1, tx_data, 2, 100);
    
    HAL_GPIO_WritePin(HC595_SP1_NSS_GPIO_Port, HC595_SP1_NSS_Pin, GPIO_PIN_SET); // Latch HIGH (Output)
    HAL_GPIO_WritePin(HC595_SP1_NSS_GPIO_Port, HC595_SP1_NSS_Pin, GPIO_PIN_RESET);
    
    HAL_GPIO_WritePin(HC595_nOE_GPIO_Port, HC595_nOE_Pin, GPIO_PIN_RESET); // Enable OE
    print_msg("  Sent 0xAA 0x55 over SPI1. Check LEDs/Outputs if connected.\r\n");
}

#include "phase_pwm.h"
static void test_pwm(void)
{
    print_msg("\r\n[TEST] Starting Phase PWM (TIM1, 100kHz, 45% duty, 100ns deadtime)...\r\n");
    
    if (phase_pwm_init() != PWM_OK) {
        print_msg("  [ERROR] Failed to initialize PWM!\r\n");
        return;
    }
    pwm_status_t st = phase_pwm_configure(100000, 45, 100);
    if (st != PWM_OK) {
        print_msg("  [ERROR] Failed to start PWM!\r\n");
        return;
    }

    if (phase_pwm_start() != PWM_OK) {
        print_msg("  [ERROR] Failed to enable PWM!\r\n");
        return;
    }
    
    print_msg("  PWM is running for 10 seconds. Probe MCU pins PA8 (PWMA_TIM1) and PA11 (PWMB_TIM1)...\r\n");
    
    for(int i=10; i>0; i--) {
        char buf[32];
        snprintf(buf, sizeof(buf), "  Wait %d s\r\n", i);
        print_msg(buf);
        delay_ms(1000);
    }
    
    phase_pwm_stop();
    print_msg("  PWM Stopped.\r\n");
}

void factory_test_start(void)
{
    print_msg("\r\n\r\n=================================\r\n");
    print_msg("Press 'T' to enter Factory Test Mode...\r\n");
    
    uint32_t start = HAL_GetTick();
    uint32_t last_print = start;
    uint8_t rx_char = 0;
    uint8_t enter_test = 0;
    int seconds_left = 5; // Increased to 5 seconds
    
    while ((HAL_GetTick() - start) < 5000) {
        if (HAL_GetTick() - last_print >= 1000) {
            last_print = HAL_GetTick();
            seconds_left--;
            char buf[32];
            snprintf(buf, sizeof(buf), "Wait %d s\r\n", seconds_left);
            print_msg(buf);
        }
        
        if (HAL_UART_Receive(&huart3, &rx_char, 1, 10) == HAL_OK) {
            if (rx_char == 'T' || rx_char == 't') {
                enter_test = 1;
                break;
            }
        }
    }
    
    if (!enter_test) {
        print_msg("Continuing normal boot...\r\n");
        return;
    }
    
    print_msg("Entering Factory Test Mode!\r\n");
    
    while (1) {
        print_menu();
        
        rx_char = 0;
        while (HAL_UART_Receive(&huart3, &rx_char, 1, HAL_MAX_DELAY) != HAL_OK) {
            // Wait for input
        }
        
        switch (rx_char) {
            case '1':
                test_relay();
                break;
            case '2':
                test_hc595_noe();
                break;
            case '3':
                test_hc595_nmr();
                break;
            case '4':
                test_hc595_latch();
                break;
            case '5':
                test_ntc_mux();
                break;
            case '6':
                test_hmi_power();
                break;
            case '7':
                test_spi_hc595();
                break;
            case '8':
                test_pwm();
                break;
            case 'x':
            case 'X':
                print_msg("\r\nExiting Factory Test Mode. Rebooting...\r\n");
                delay_ms(500);
                NVIC_SystemReset();
                break;
            default:
                print_msg("\r\nInvalid choice!\r\n");
                break;
        }
    }
}
