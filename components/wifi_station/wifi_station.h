#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start WiFi station, connect to configured AP.
 * On success, calls UserApp_SetWifiStatus(ip_string).
 * Runs its own FreeRTOS task; safe to call from app_main.
 */
void WifiStation_Start(void);

#ifdef __cplusplus
}
#endif
