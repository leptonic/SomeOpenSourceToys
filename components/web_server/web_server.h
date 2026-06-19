#pragma once
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start the HTTP web server on port 80.
 * Must be called after WiFi is connected (or it will fail silently).
 * Safe to call from app_main() after WifiStation_Start().
 */
void WebServer_Start(void);

#ifdef __cplusplus
}
#endif
