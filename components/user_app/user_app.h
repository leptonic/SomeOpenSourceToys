#pragma once
#ifdef __cplusplus
extern "C" {
#endif

void UserApp_AppInit();
void UserApp_UiInit();
void UserApp_TaskInit();
void UserApp_SetWifiStatus(const char *ip_str);  // call from wifi task with IP or NULL
void UserApp_SetLines(const char *l1, const char *l2, const char *l3, const char *l4); // call from web_server to update 4 text lines
void UserApp_OnNtpSynced(void); // call from wifi_station after NTP sync, to write RTC

#ifdef __cplusplus
}
#endif
