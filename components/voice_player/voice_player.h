#pragma once

#include <stdint.h>
#include <esp_err.h>
#include <esp_codec_dev.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Voice clip indices — MUST match gen_voice_assets.py CLIPS order.
 */
enum {
    VOICE_LING    =  0,   /* 零 */
    VOICE_YI      =  1,   /* 一 */
    VOICE_ER      =  2,   /* 二 */
    VOICE_SAN     =  3,   /* 三 */
    VOICE_SI      =  4,   /* 四 */
    VOICE_WU      =  5,   /* 五 */
    VOICE_LIU     =  6,   /* 六 */
    VOICE_QI      =  7,   /* 七 */
    VOICE_BA      =  8,   /* 八 */
    VOICE_JIU     =  9,   /* 九 */
    VOICE_SHI     = 10,   /* 十 */
    VOICE_DIAN    = 11,   /* 点 */
    VOICE_ZHENG   = 12,   /* 整 */
    VOICE_BAN     = 13,   /* 半 */
    VOICE_FEN     = 14,   /* 分 */
    VOICE_XIANZAI = 15,   /* 现在是 */
    VOICE_SHANGWU = 16,   /* 上午 */
    VOICE_XIAWU   = 17,   /* 下午 */
    VOICE_WANSHANG= 18,   /* 晚上 */
    VOICE_COUNT   = 19,
};

/**
 * Initialize the voice player.
 * Maps the voice_data partition into memory.
 * @return ESP_OK on success.
 */
esp_err_t voice_player_init(void);

/**
 * Play a single voice clip by index.
 * Converts mono PCM to stereo interleaved and feeds to ES8311.
 * Blocks until the clip finishes playing.
 *
 * @param clip_idx  Voice clip index (VOICE_LING .. VOICE_WANSHANG)
 * @return ESP_OK on success
 */
esp_err_t voice_player_play(int clip_idx);

/**
 * Play a sequence of voice clips in order.
 *
 * @param clips      Array of clip indices
 * @param count      Number of clips in the array
 * @return ESP_OK on success
 */
esp_err_t voice_player_play_sequence(const int *clips, int count);

/**
 * Announce current time in natural Chinese voice.
 * Example outputs:
 *   "现在是 下午 三点 整"
 *   "现在是 上午 十点 十五 分"
 *   "现在是 晚上 九点 半"
 *
 * @param hour    0–23
 * @param minute  0–59
 */
void voice_player_announce_time(int hour, int minute);

/**
 * Set the ES8311 codec device handle (from es8311_init).
 * Must be called AFTER es8311_init() and BEFORE any play calls.
 *
 * @param handle  esp_codec_dev handle for output
 */
void voice_player_set_codec(esp_codec_dev_handle_t handle);

#ifdef __cplusplus
}
#endif
