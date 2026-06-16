#pragma once
#ifdef __cplusplus
extern "C" {
#endif

void UserApp_AppInit();
void UserApp_UiInit();
void UserApp_TaskInit();
void UserApp_SetWifiStatus(const char *ip_str);  // call from wifi task with IP or NULL

#ifdef __cplusplus
}
#endif
