/*
 * dwin_itf.c
 *
 *  Created on: May 24, 2025
 *      Author: Alex Antony
 */

#include "dwin_itf.h"
#include "main.h"

dwin_error_t dwin_itf_uart_abort(dwin_t *dwin) {
	dwin_error_t error = HAL_UART_Abort(dwin->huart);
	return error;
}

dwin_error_t dwin_itf_uart_receive_to_idle_dma(dwin_t *dwin) {
	dwin_error_t error = HAL_UARTEx_ReceiveToIdle_DMA(dwin->huart,
			dwin->rx_ring_buffer.buf_ptr, dwin->rx_ring_buffer.size);
	return error;
}

dwin_error_t dwin_itf_uart_transmit_dma(dwin_t *dwin, uint16_t tx_len) {
#if defined(RS485_DIR_Pin) && defined(RS485_DIR_GPIO_Port)
	// Pull RS485 DE HIGH before transmission
	HAL_GPIO_WritePin(RS485_DIR_GPIO_Port, RS485_DIR_Pin, GPIO_PIN_SET);
#endif
	dwin_error_t error = HAL_UART_Transmit_DMA(dwin->huart,
			dwin->tx_frame_buffer, tx_len);
	return error;
}

#if defined(RS485_DIR_Pin) && defined(RS485_DIR_GPIO_Port)
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart) {
	// After DMA transmit is complete, pull RS485 DE LOW to listen
	if (huart->Instance == USART2) { // Assuming DWIN is on USART2
		HAL_GPIO_WritePin(RS485_DIR_GPIO_Port, RS485_DIR_Pin, GPIO_PIN_RESET);
	}
}
#endif
