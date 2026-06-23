/**
 * voice_player.c — Play Chinese TTS voice clips from flash partition.
 *
 * Binary format (voice_data partition, offset 0x410000, 2MB):
 *   Header: "VOIC" (4B magic) + num_clips (u32 LE)
 *   Index:  per clip { offset(u32), size_bytes(u32), sample_count(u32) }
 *   Data:   concatenated raw 16kHz mono 16-bit PCM
 *
 * Playback pipeline:
 *   flash mmap → mono PCM → stereo interleave → esp_codec_dev_write()
 */

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_codec_dev.h"

#include "voice_player.h"

static const char *TAG = "VOICE";

/* ═══════════════════════════════════════════════════════════════════════
 * Flash data layout structures (packed, little-endian)
 * ═══════════════════════════════════════════════════════════════════════ */

typedef struct __attribute__((packed)) {
    uint32_t offset;        /* byte offset from start of data section */
    uint32_t size_bytes;    /* raw PCM size in bytes */
    uint32_t sample_count;  /* number of mono 16-bit samples */
} voice_index_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t  magic[4];      /* "VOIC" */
    uint32_t num_clips;
    /* followed by num_clips x voice_index_entry_t */
    /* followed by raw PCM data */
} voice_header_t;

/* ═══════════════════════════════════════════════════════════════════════
 * Internal state
 * ═══════════════════════════════════════════════════════════════════════ */

static const voice_header_t       *s_header       = NULL;
static const uint8_t              *s_pcm_base     = NULL;
static int                         s_num_clips    = 0;
static esp_codec_dev_handle_t      s_codec_handle = NULL;
static esp_partition_mmap_handle_t s_mmap_handle  = 0;
static const int                   SAMPLE_RATE     = 16000;

/* Playback buffer: 100ms at 16kHz stereo = 3200 samples = 6400 bytes */
#define PLAY_BUF_SAMPLES  3200
#define PLAY_BUF_BYTES    (PLAY_BUF_SAMPLES * 2 * (int)sizeof(int16_t))
static int16_t s_play_buf[PLAY_BUF_SAMPLES * 2];

/* ═══════════════════════════════════════════════════════════════════════
 * Init: map voice_data partition into memory
 * ═══════════════════════════════════════════════════════════════════════ */

esp_err_t voice_player_init(void)
{
    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "voice_data");
    if (part == NULL) {
        ESP_LOGE(TAG, "voice_data partition not found!");
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "voice_data partition: offset=0x%lx size=%lu",
             (unsigned long)part->address, (unsigned long)part->size);

    const void *data = NULL;
    esp_err_t ret = esp_partition_mmap(part, 0, part->size,
                                       ESP_PARTITION_MMAP_DATA,
                                       &data, &s_mmap_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_partition_mmap failed: %s", esp_err_to_name(ret));
        return ret;
    }

    int data_size = (int)part->size;
    if (data_size < (int)sizeof(voice_header_t)) {
        ESP_LOGE(TAG, "voice_data too small: %d bytes", data_size);
        return ESP_ERR_INVALID_SIZE;
    }

    s_header = (const voice_header_t *)data;

    /* Verify magic */
    if (s_header->magic[0] != 'V' || s_header->magic[1] != 'O' ||
        s_header->magic[2] != 'I' || s_header->magic[3] != 'C') {
        ESP_LOGE(TAG, "Bad magic: %c%c%c%c",
                 s_header->magic[0], s_header->magic[1],
                 s_header->magic[2], s_header->magic[3]);
        return ESP_ERR_INVALID_VERSION;
    }

    s_num_clips = (int)s_header->num_clips;
    if (s_num_clips < VOICE_COUNT) {
        ESP_LOGE(TAG, "Too few clips: %d < %d", s_num_clips, VOICE_COUNT);
        return ESP_ERR_INVALID_SIZE;
    }

    /* PCM data starts after header + index */
    s_pcm_base = (const uint8_t *)data
               + sizeof(voice_header_t)
               + s_num_clips * sizeof(voice_index_entry_t);

    ESP_LOGI(TAG, "Voice player ready: %d clips, pcm_base=%p, total=%d bytes",
             s_num_clips, (void *)s_pcm_base, data_size);
    return ESP_OK;
}

/* ═══════════════════════════════════════════════════════════════════════
 * Helpers: get clip info, play a raw PCM buffer
 * ═══════════════════════════════════════════════════════════════════════ */

static const voice_index_entry_t *prv_get_entry(int idx)
{
    if (idx < 0 || idx >= s_num_clips) return NULL;
    return (const voice_index_entry_t *)((const uint8_t *)s_header
           + sizeof(voice_header_t)
           + idx * sizeof(voice_index_entry_t));
}

/**
 * Play a chunk of mono PCM through ES8311 as stereo interleaved.
 * Expects s_codec_handle already opened.
 */
static esp_err_t prv_play_pcm(const int16_t *mono_pcm, int mono_samples)
{
    int offset = 0;
    while (offset < mono_samples) {
        int chunk = mono_samples - offset;
        if (chunk > PLAY_BUF_SAMPLES) chunk = PLAY_BUF_SAMPLES;

        /* Mono to stereo interleave */
        for (int i = 0; i < chunk; i++) {
            int16_t s = mono_pcm[offset + i];
            s_play_buf[i * 2]     = s;
            s_play_buf[i * 2 + 1] = s;
        }

        int bytes = chunk * 2 * (int)sizeof(int16_t);
        esp_err_t ret = esp_codec_dev_write(s_codec_handle, s_play_buf, bytes);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "write failed: %s", esp_err_to_name(ret));
            return ret;
        }
        offset += chunk;
    }
    return ESP_OK;
}

/* ═══════════════════════════════════════════════════════════════════════
 * Public: play single clip and sequences
 * ═══════════════════════════════════════════════════════════════════════ */

esp_err_t voice_player_play(int clip_idx)
{
    if (s_header == NULL || s_codec_handle == NULL) return ESP_FAIL;

    const voice_index_entry_t *entry = prv_get_entry(clip_idx);
    if (entry == NULL) {
        ESP_LOGE(TAG, "Invalid clip index: %d", clip_idx);
        return ESP_ERR_INVALID_ARG;
    }

    const int16_t *mono = (const int16_t *)(s_pcm_base + entry->offset);
    esp_err_t ret = prv_play_pcm(mono, (int)entry->sample_count);
    if (ret != ESP_OK) return ret;

    /* Wait for DMA to finish */
    int dur_ms = (int)(entry->sample_count * 1000 / SAMPLE_RATE) + 5;
    vTaskDelay(pdMS_TO_TICKS(dur_ms));
    return ESP_OK;
}

esp_err_t voice_player_play_sequence(const int *clips, int count)
{
    for (int i = 0; i < count; i++) {
        esp_err_t ret = voice_player_play(clips[i]);
        if (ret != ESP_OK) return ret;
        /* Short gap between words */
        if (i < count - 1) vTaskDelay(pdMS_TO_TICKS(5));
    }
    return ESP_OK;
}

/* ═══════════════════════════════════════════════════════════════════════
 * Build the announcement sequence and play it
 *
 * Hour mapping:
 *   0-5  → 晚上,  6-11 → 上午,  12-17 → 下午,  18-23 → 晚上
 *
 * 12-hour format for hour number:
 *   1→一, 2→二, ..., 10→十, 11→十一, 12→十二
 *
 * Minute construction:
 *   0  → 整
 *   30 → 半
 *   1-9   → 零一..零九 分
 *   10    → 十分
 *   11-19 → 十一..十九 分
 *   20-59 → (二..五)十[一..九] 分
 * ═══════════════════════════════════════════════════════════════════════ */

static void prv_build_sequence(int hour, int minute, int *out, int *count)
{
    int idx = 0;

    /* Hour + 点 */
    int h12 = hour % 12;
    if (h12 == 0) h12 = 12;

    if (h12 <= 10) {
        out[idx++] = VOICE_YI + (h12 - 1);  /* 一～十 at indices 1-10 */
    } else if (h12 == 11) {
        out[idx++] = VOICE_SHI;
        out[idx++] = VOICE_YI;
    } else { /* 12 */
        out[idx++] = VOICE_SHI;
        out[idx++] = VOICE_ER;
    }
    out[idx++] = VOICE_DIAN;

    /* Minutes */
    if (minute == 0) {
        out[idx++] = VOICE_ZHENG;
    } else if (minute == 30) {
        out[idx++] = VOICE_BAN;
    } else {
        int m = minute;
        if (m < 10) {
            out[idx++] = VOICE_LING;
            out[idx++] = VOICE_YI + (m - 1);
        } else if (m == 10) {
            out[idx++] = VOICE_SHI;
        } else if (m < 20) {
            out[idx++] = VOICE_SHI;
            out[idx++] = VOICE_YI + (m - 11);
        } else {
            int tens = m / 10;
            int ones = m % 10;
            out[idx++] = VOICE_ER + (tens - 2);  /* 二～五 */
            out[idx++] = VOICE_SHI;
            if (ones > 0)
                out[idx++] = VOICE_YI + (ones - 1);
        }
        out[idx++] = VOICE_FEN;
    }

    *count = idx;
}

/* ═══════════════════════════════════════════════════════════════════════
 * Public: announce time
 * Opens codec, plays sequence, closes.
 * ═══════════════════════════════════════════════════════════════════════ */

void voice_player_announce_time(int hour, int minute)
{
    if (s_header == NULL || s_codec_handle == NULL) {
        ESP_LOGE(TAG, "Not initialized (header=%p codec=%p)",
                 (void *)s_header, (void *)s_codec_handle);
        return;
    }

    esp_codec_dev_sample_info_t fs = {
        .sample_rate     = SAMPLE_RATE,
        .channel         = 2,
        .bits_per_sample = 16,
    };
    ESP_ERROR_CHECK(esp_codec_dev_open(s_codec_handle, &fs));

    int clips[32];
    int count = 0;
    prv_build_sequence(hour, minute, clips, &count);

    ESP_LOGI(TAG, "Announce %02d:%02d → %d clips", hour, minute, count);
    voice_player_play_sequence(clips, count);

    esp_codec_dev_close(s_codec_handle);
    ESP_LOGI(TAG, "Announce done");
}

/* ═══════════════════════════════════════════════════════════════════════
 * Set codec handle — call after es8311_init()
 * ═══════════════════════════════════════════════════════════════════════ */

void voice_player_set_codec(esp_codec_dev_handle_t handle)
{
    s_codec_handle = handle;
    ESP_LOGI(TAG, "Codec handle set: %p", (void *)handle);
}
