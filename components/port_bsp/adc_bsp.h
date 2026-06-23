#pragma once

#include <esp_adc/adc_oneshot.h>

#ifdef __cplusplus
extern "C" {
#endif

void Adc_PortInit(void);
float Adc_GetBatteryVoltage(int *data);
uint8_t Adc_GetBatteryLevel(void);

#ifdef __cplusplus
}
#endif
