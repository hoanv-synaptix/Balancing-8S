#ifndef BLC_SERVICE_H
#define BLC_SERVICE_H

#include "blc_route.h"
#include <stdint.h>

BLC_Result_t BLC_Service_Init(void);
void BLC_Service_Process(uint32_t now_ms);
BLC_Result_t BLC_Service_StartCell(uint8_t target_cell);
BLC_Result_t BLC_Service_SelectCellForMeasurement(uint8_t target_cell);
BLC_Result_t BLC_Service_ClearMeasurementRoute(void);
BLC_Result_t BLC_Service_SetMeasurementEnable(bool enable);
BLC_Result_t BLC_Service_SetManualPwm(bool enable);
bool BLC_Service_IsManualPwmActive(void);
BLC_Result_t BLC_Service_Stop(void);
void BLC_Service_ForceSafeState(void);
BLC_Result_t BLC_Service_RecoverSafeState(void);
const BLC_HandleTypeDef *BLC_Service_GetHandle(void);

#endif /* BLC_SERVICE_H */
