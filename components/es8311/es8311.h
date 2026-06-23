#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include <esp_err.h>
#include <esp_codec_dev.h>
#include <driver/gpio.h>
#include <driver/i2c_master.h>

/* ── ES8311 pin mapping for Waveshare ESP32-S3-RLCD-4.2 ─────────────────
   Confirmed from schematic + board_cfg.txt (S3_RLCD_4_2):
   I2C: SDA=GPIO13, SCL=GPIO14  (shared with sensors)
   I2S: MCLK=GPIO16, BCLK=GPIO9, WS=GPIO45
        DOUT=GPIO8   (ESP I2S TX → ES8311 DSDIN  = speaker data)
        DIN=GPIO10   (ES8311 ASDOUT → ESP I2S RX = mic data)
   PA:  GPIO46 (NS4150B amplifier, active-high, managed by esp_codec_dev)
   ─────────────────────────────────────────────────────────────────────── */

/* ── API ────────────────────────────────────────────────────────────────── */

/**
 * Initialize ES8311 audio codec.
 * Creates I2S TDM duplex channel (TX+RX) and registers ES8311 via esp_codec_dev.
 * I2S is enabled before codec registers are written (MCLK must be running first).
 * Must be called once after the I2C bus is initialized.
 *
 * @param i2c_bus  I2C master bus handle (I2cMasterBus::Get_I2cBusHandle())
 * @return ESP_OK on success
 */
esp_err_t es8311_init(i2c_master_bus_handle_t i2c_bus);

/**
 * Set output volume.
 * @param vol  0 (mute) – 100 (max)
 */
void es8311_set_volume(int vol);

/**
 * Play a short startup test beep (two tones) to verify the full audio chain.
 * Opens codec device internally, plays tones, then closes device.
 * @return ESP_OK on success
 */
esp_err_t es8311_test_beep(void);

/**
 * Announce time via chime tones.
 * Plays: attention beep + hour chimes (12-hour) + half-hour indicator.
 * Opens codec device internally, plays, then closes.
 *
 * @param hour    0–23
 * @param minute  0–59
 */
void es8311_announce_time(int hour, int minute);

/**
 * Get the esp_codec_dev handle for the output device.
 * Call after es8311_init() succeeds.
 * @return esp_codec_dev handle, or NULL if not initialized.
 */
esp_codec_dev_handle_t es8311_get_codec_handle(void);

#ifdef __cplusplus
}
#endif
