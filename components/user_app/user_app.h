#pragma once
#ifdef __cplusplus
extern "C" {
#endif

void UserApp_AppInit(void);
void UserApp_UiInit(void);
void UserApp_TaskInit(void);
void UserApp_SetWifiStatus(const char *ip_str);
void UserApp_SetLines(const char *l1, const char *l2, const char *l3, const char *l4);
void UserApp_OnNtpSynced(void);
void UserApp_Gpio18Init(void);

// Gyro motion threshold (m/s²) — runtime configurable via Web
void UserApp_SetGyroThreshold(float thr);
float UserApp_GetGyroThreshold(void);

#ifdef __cplusplus
}
#endif
