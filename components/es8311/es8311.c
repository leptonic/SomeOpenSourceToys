/**
 * ES8311 audio driver for ESP32-S3-RLCD-4.2
 *
 * Completely rewritten to match 07_Audio_Test (Happylab) pattern exactly:
 *   codec_init.c + codec_bsp.cpp → collapsed into one file.
 *
 * Board config S3_RLCD_4_2 (from board_cfg.txt):
 *   I2C: SDA=GPIO13, SCL=GPIO14  (shared with sensors)
 *   I2S: MCLK=GPIO16, BCLK=GPIO9, WS=GPIO45
 *        dout=GPIO8  (ESP I2S TX → ES8311 DSDIN  = speaker data)
 *        din=GPIO10  (ES8311 ASDOUT → ESP I2S RX = mic data)
 *   PA:  GPIO46, pa_gain=6, use_mclk=1
 *
 * Key lessons (from reading audio_codec_data_i2s.c + codec_init.c):
 *  - I2S channel ID must be preserved and passed correctly to audio_codec_i2s_cfg_t.port
 *    → use i2s_channel_get_info() to read the actual port number after i2s_new_channel()
 *  - Must create DUPLEX channel (TX+RX), codec_bsp sets both in_mode=TDM and out_mode=TDM
 *  - Both channels enabled before esp_codec_dev_open() — MCLK must be running for codec init
 *  - esp_codec_dev_open() internally calls i2s_channel_disable / reconfig / i2s_channel_enable
 *    This is normal, do NOT pre-enable after open
 *  - esp_codec_dev_write() takes BYTE count (not samples)
 *  - Stereo interleaved PCM: buf[i*2]=L, buf[i*2+1]=R
 *  - ES8311_CODEC_DEFAULT_ADDR = 0x30 (8-bit write addr, driver does >>1 to get 7-bit 0x18)
 */

#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/i2s_tdm.h"
#include "driver/i2c_master.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "es8311_codec.h"
#include "es8311.h"

static const char *TAG = "ES8311";

/* ── Pin definitions from board_cfg.txt (S3_RLCD_4_2) ─────────────────── */
#define I2S_MCLK    GPIO_NUM_16
#define I2S_BCLK    GPIO_NUM_9
#define I2S_WS      GPIO_NUM_45
#define I2S_DOUT    GPIO_NUM_8    /* ESP TX → ES8311 DSDIN  (speaker) */
#define I2S_DIN     GPIO_NUM_10   /* ES8311 ASDOUT → ESP RX (mic)     */
#define PA_CTRL_PIN GPIO_NUM_46   /* NS4150B amplifier enable, active-high */

#define SAMPLE_RATE  16000
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ── Internal handles ────────────────────────────────────────────────────── */
static i2s_chan_handle_t      s_tx_handle = NULL;
static i2s_chan_handle_t      s_rx_handle = NULL;
static esp_codec_dev_handle_t s_playback  = NULL;
static int                    s_volume    = 80;

/* ══════════════════════════════════════════════════════════════════════════
 * I2S init — mirrors codec_init.c _i2s_init() with out_mode=TDM, in_mode=TDM
 * ══════════════════════════════════════════════════════════════════════════ */
static esp_err_t prv_i2s_init(uint8_t *out_port)
{
    /* Duplex channel, auto port (matches codec_init.c: chan_cfg.id = I2S_NUM_AUTO) */
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;   /* from codec_init.c line 152 */

    esp_err_t ret = i2s_new_channel(&chan_cfg, &s_tx_handle, &s_rx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "i2s_new_channel failed: %s", esp_err_to_name(ret));
        return ret;
    }
    ESP_LOGI(TAG, "I2S channel tx=%p rx=%p", s_tx_handle, s_rx_handle);

    /* Find actual port number for audio_codec_i2s_cfg_t.port */
    i2s_chan_info_t info = {};
    i2s_channel_get_info(s_tx_handle, &info);
    *out_port = (uint8_t)info.id;
    ESP_LOGI(TAG, "I2S port = %d", *out_port);

    /* TDM config — mirrors codec_init.c lines 177-190 exactly */
    i2s_tdm_slot_mask_t slot_mask =
        I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3;

    i2s_tdm_config_t tdm_cfg = {
        .clk_cfg  = I2S_TDM_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(32, I2S_SLOT_MODE_STEREO, slot_mask),
        .gpio_cfg = {
            .mclk = I2S_MCLK,
            .bclk = I2S_BCLK,
            .ws   = I2S_WS,
            .dout = I2S_DOUT,
            .din  = I2S_DIN,
        },
    };
    tdm_cfg.slot_cfg.total_slot = 4;

    /* Init TX in TDM mode (out_mode = CODEC_I2S_MODE_TDM) */
    ret = i2s_channel_init_tdm_mode(s_tx_handle, &tdm_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "TX TDM init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Init RX in TDM mode (in_mode = CODEC_I2S_MODE_TDM) */
    ret = i2s_channel_init_tdm_mode(s_rx_handle, &tdm_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "RX TDM init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* Enable both channels so MCLK is running before codec I2C register config
     * (matches codec_init.c lines 254-259) */
    ESP_ERROR_CHECK(i2s_channel_enable(s_tx_handle));
    ESP_ERROR_CHECK(i2s_channel_enable(s_rx_handle));
    ESP_LOGI(TAG, "I2S TDM duplex OK (%d Hz, 32-bit TDM, MCLK=GPIO%d DOUT=GPIO%d DIN=GPIO%d)",
             SAMPLE_RATE, I2S_MCLK, I2S_DOUT, I2S_DIN);
    return ESP_OK;
}

/* ══════════════════════════════════════════════════════════════════════════
 * Public: es8311_init
 * Mirrors:
 *   CodecPort::CodecPort(i2cbus, "S3_RLCD_4_2") in codec_bsp.cpp
 *   + init_codec() in codec_init.c
 * ══════════════════════════════════════════════════════════════════════════ */
esp_err_t es8311_init(i2c_master_bus_handle_t i2c_bus)
{
    ESP_LOGI(TAG, "ES8311 init start");

    /* 1. Start I2S (MCLK must be running before codec I2C writes) */
    uint8_t i2s_port = 0;
    esp_err_t ret = prv_i2s_init(&i2s_port);
    if (ret != ESP_OK) {
        return ret;
    }

    /* 2. GPIO interface — manages PA pin, do NOT manually touch PA */
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();

    /* 3. I2S data interface — pass BOTH tx and rx handles + actual port */
    audio_codec_i2s_cfg_t i2s_cfg = {
        .port      = i2s_port,
        .tx_handle = s_tx_handle,
        .rx_handle = s_rx_handle,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    if (data_if == NULL) {
        ESP_LOGE(TAG, "audio_codec_new_i2s_data failed");
        return ESP_FAIL;
    }

    /* 4. I2C control interface
     *    addr = ES8311_CODEC_DEFAULT_ADDR = 0x30 (8-bit write addr = 0x18<<1)
     *    driver internally does addr>>1 = 0x18 for i2c_master_bus_add_device
     *    bus_handle = existing shared I2C bus (I2C_NUM_0, GPIO13/14) */
    audio_codec_i2c_cfg_t i2c_cfg = {
        .port       = I2C_NUM_0,
        .addr       = ES8311_CODEC_DEFAULT_ADDR,  /* 0x30 */
        .bus_handle = i2c_bus,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    if (ctrl_if == NULL) {
        ESP_LOGE(TAG, "audio_codec_new_i2c_ctrl failed");
        return ESP_FAIL;
    }

    /* 5. ES8311 codec — DAC only (matches board_cfg.txt: only ES8311 for output)
     *    codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC  (out only, no in)
     *    pa_pin = 46, use_mclk = true, pa_gain = 6.0 (from board_cfg.txt) */
    es8311_codec_cfg_t es8311_cfg = {
        .codec_mode      = ESP_CODEC_DEV_WORK_MODE_DAC,
        .ctrl_if         = ctrl_if,
        .gpio_if         = gpio_if,
        .pa_pin          = PA_CTRL_PIN,
        .use_mclk        = true,
        .hw_gain.pa_gain = 6.0f,
    };
    const audio_codec_if_t *codec_if = es8311_codec_new(&es8311_cfg);
    if (codec_if == NULL) {
        ESP_LOGE(TAG, "es8311_codec_new failed");
        return ESP_FAIL;
    }

    /* 6. Create playback device */
    esp_codec_dev_cfg_t dev_cfg = {
        .codec_if = codec_if,
        .data_if  = data_if,
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
    };
    s_playback = esp_codec_dev_new(&dev_cfg);
    if (s_playback == NULL) {
        ESP_LOGE(TAG, "esp_codec_dev_new failed");
        return ESP_FAIL;
    }

    /* 7. Default volume (matches 07_Audio_Test: CodecPort_SetSpeakerVol(100)) */
    esp_codec_dev_set_out_vol(s_playback, s_volume);
    ESP_LOGI(TAG, "ES8311 init OK, ready to play");
    return ESP_OK;
}

/* ── Volume control ─────────────────────────────────────────────────────── */
void es8311_set_volume(int vol)
{
    if (vol < 0)   vol = 0;
    if (vol > 100) vol = 100;
    s_volume = vol;
    if (s_playback) {
        esp_codec_dev_set_out_vol(s_playback, s_volume);
    }
}

esp_codec_dev_handle_t es8311_get_codec_handle(void)
{
    return s_playback;
}

/* ══════════════════════════════════════════════════════════════════════════
 * Internal PCM helpers
 *
 * 07_Audio_Test plays raw PCM directly from flash via CodecPort_PlayWrite().
 * We synthesize sine waves instead. Format must match what we pass to
 * esp_codec_dev_open(): sample_rate=16000, channel=2, bits_per_sample=16.
 *
 * Stereo interleaved layout: [L0, R0, L1, R1, ...]
 *   buf[i*2]   = Left  channel
 *   buf[i*2+1] = Right channel
 *
 * esp_codec_dev_write() takes BYTE count, not sample count.
 * ══════════════════════════════════════════════════════════════════════════ */

/* Static buffer — avoids malloc/free and DMA-use-after-free issue.
 * Max tone: 200ms * 16000Hz * 2ch * 2bytes = 12800 bytes, pad to 16384. */
#define PCM_BUF_BYTES 16384
static int16_t s_pcm_buf[PCM_BUF_BYTES / sizeof(int16_t)];

/* Open codec device for playback — mirrors CodecPort_SetInfo("es8311",1,16000,2,16) */
static esp_err_t prv_open(void)
{
    if (s_playback == NULL) return ESP_FAIL;
    esp_codec_dev_sample_info_t fs = {
        .sample_rate     = SAMPLE_RATE,
        .channel         = 2,
        .bits_per_sample = 16,
    };
    esp_err_t ret = esp_codec_dev_open(s_playback, &fs);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_codec_dev_open failed: %s", esp_err_to_name(ret));
        return ret;
    }
    esp_codec_dev_set_out_vol(s_playback, s_volume);
    return ESP_OK;
}

/* Generate stereo interleaved sine wave into buf (n_samples stereo pairs) */
static void prv_sine(int16_t *buf, int n_samples, float freq, float amp)
{
    for (int i = 0; i < n_samples; i++) {
        float t = (float)i / (float)SAMPLE_RATE;
        int16_t s = (int16_t)(sinf(2.0f * (float)M_PI * freq * t) * amp * 32767.0f);
        buf[i * 2]     = s;  /* L */
        buf[i * 2 + 1] = s;  /* R */
    }
}

/* Play a pure sine tone using static buffer.
 * After esp_codec_dev_write(), wait long enough for DMA to consume the data
 * before we write the next tone. Delay = tone_duration + 20ms margin. */
static void prv_tone(float freq, int ms, float amp)
{
    if (s_playback == NULL) return;
    int n_samples = (SAMPLE_RATE * ms) / 1000;
    int bytes = n_samples * 2 * (int)sizeof(int16_t);
    if (bytes > PCM_BUF_BYTES) {
        ESP_LOGE(TAG, "Tone too long: %d bytes > %d", bytes, PCM_BUF_BYTES);
        return;
    }
    prv_sine(s_pcm_buf, n_samples, freq, amp);
    esp_codec_dev_write(s_playback, s_pcm_buf, bytes);
    /* Wait for DMA to consume the data before we write next tone or close */
    vTaskDelay(pdMS_TO_TICKS(ms + 20));
}

/* ══════════════════════════════════════════════════════════════════════════
 * es8311_test_beep — plays two tones to verify the full audio chain at boot
 * ══════════════════════════════════════════════════════════════════════════ */
esp_err_t es8311_test_beep(void)
{
    ESP_LOGI(TAG, "Test beep start");
    esp_err_t ret = prv_open();
    if (ret != ESP_OK) return ret;

    prv_tone(1000.0f, 120, 0.6f);
    vTaskDelay(pdMS_TO_TICKS(40));
    prv_tone(1500.0f, 120, 0.6f);

    esp_codec_dev_close(s_playback);
    ESP_LOGI(TAG, "Test beep done");
    return ESP_OK;
}

/* ══════════════════════════════════════════════════════════════════════════
 * es8311_announce_time — chime tones for hour + half-hour indicator
 *
 * prv_tone() now internally waits for DMA to finish, so inter-tone delays
 * are pure gaps (30-150ms) between tones for natural pacing.
 * ══════════════════════════════════════════════════════════════════════════ */
void es8311_announce_time(int hour, int minute)
{
    ESP_LOGI(TAG, "Announce time %02d:%02d", hour, minute);
    esp_err_t ret = prv_open();
    if (ret != ESP_OK) return;

    /* Attention: rising two-tone */
    prv_tone(800.0f,  80, 0.5f);
    vTaskDelay(pdMS_TO_TICKS(40));
    prv_tone(1200.0f, 80, 0.5f);
    vTaskDelay(pdMS_TO_TICKS(150));

    /* Hour chimes (12-hour format) */
    int h = hour % 12;
    if (h == 0) h = 12;
    for (int i = 0; i < h; i++) {
        prv_tone(1100.0f, 100, 0.45f);
        if (i < h - 1) vTaskDelay(pdMS_TO_TICKS(120));
    }

    /* Half-hour indicator */
    if (minute >= 30) {
        vTaskDelay(pdMS_TO_TICKS(200));
        prv_tone(660.0f, 120, 0.35f);
    }

    esp_codec_dev_close(s_playback);
    ESP_LOGI(TAG, "Announce done");
}
