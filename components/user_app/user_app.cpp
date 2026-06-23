/**
 * Clock Display Application
 *
 * Visual design (400x300 monochrome RLCD):
 *   Day mode (7:00-19:00):
 *     - Background: WHITE  (bright, reflective LCD in daylight)
 *     - Flip-digit clock: black rounded cards, white bold text, thin white fold line
 *     - Other text: BLACK
 *   Night mode (19:00-7:00):
 *     - Background: BLACK  (dark, less harsh at night)
 *     - Flip-digit clock: white rounded cards, black bold text, thin black fold line
 *     - Other text: WHITE
 *
 * Flip effect: each digit slot has two labels stacked vertically inside a
 * clipped container. When a digit changes:
 *   - Old label: y: 0 → -DIGIT_H  (flips up and out)
 *   - New label: y: -DIGIT_H → 0  (flips in from above)
 * Both move upward, simulating a real split-flap flip-clock mechanism.
 * Numbers are vertically centred inside the card.
 *
 * Layout (400×300):
 *   - Clock: horizontally centred, vertical centre at upper golden ratio
 *     (300 × 0.382 ≈ 115), so CLOCK_Y = 115 - DIGIT_H/2 = 83
 *   - Date: above clock
 *   - Divider: below clock
 *   - WiFi IP: top-right corner, small font
 *
 * Colons:
 *   - Both colons shifted 8px right from original position
 *   - MM:SS colon blinks once per second
 *   - HH:MM colon blinks once per minute
 */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <driver/gpio.h>

#include "user_app.h"
#include "i2c_equipment.h"
#include "lvgl_bsp.h"
#include "mpu6050.h"
#include "es8311.h"

#define GPIO18_PIN              18
#define GYRO_SAMPLE_MS          200     // gyroscope sampling interval
#define GPIO18_HIGH_DURATION_MS 30000   // GPIO18 stays HIGH for 30s after last trigger

LV_FONT_DECLARE(chinese_16);

static const char *TAG = "ClockApp";

// Gyro motion threshold (m/s²) — runtime configurable via Web
static float s_gyro_threshold = 2.0f;

// ─── Sensor / RTC objects ────────────────────────────────────────────────────
static I2cMasterBus *i2cbus = NULL;

// ─── I2C bus scan for debugging ────────────────────────────────────────────
static void scan_i2c_bus() {
    if (!i2cbus) return;
    
    i2c_master_bus_handle_t bus_handle = i2cbus->Get_I2cBusHandle();
    ESP_LOGI(TAG, "Scanning I2C bus (SDA=GPIO13, SCL=GPIO14)...");
    ESP_LOGI(TAG, "Expected devices:");
    ESP_LOGI(TAG, "  RTC (PCF85063): 0x51");
    ESP_LOGI(TAG, "  Temp/Humid (SHTC3): 0x70");
    ESP_LOGI(TAG, "  MPU6050: 0x68 or 0x69");
    ESP_LOGI(TAG, "Found devices:");
    
    int found_count = 0;
    for (uint8_t addr = 1; addr < 127; addr++) {
        esp_err_t ret = i2c_master_probe(bus_handle, addr, 100);
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "  -> Found device at 0x%02X (%d)", addr, addr);
            found_count++;
        }
    }
    
    if (found_count == 0) {
        ESP_LOGW(TAG, "No I2C devices found! Check wiring and power.");
    } else {
        ESP_LOGI(TAG, "Total: %d device(s) found", found_count);
    }
}

// ─── Flip-digit constants ────────────────────────────────────────────────────
#define DIGIT_W         44          // card width (px)
#define DIGIT_H         64          // card height (px)
#define FLIP_DURATION  500          // animation duration (ms) – longer = more cinematic
#define CARD_RADIUS      4          // card corner radius
#define FOLD_LINE_Y    (DIGIT_H / 2)// fold crease at vertical centre

#define GAP_DIGIT        2          // px gap between two digits in same group
#define GAP_GROUP        6          // px gap between HH/MM/SS groups
#define COLON_W         18          // width reserved for ":" character
#define COLON_SHIFT      8          // extra px to shift colons right (user request)

// Vertical offset to centre the label text within the card.
// montserrat_48 line_height = 52px; DIGIT_H = 64px.
// Top padding = (64 - 52) / 2 = 6px so text appears centred on the card.
#define LABEL_VTOP       6          // y offset of label within container

// ─── Day / Night mode ────────────────────────────────────────────────────────
#define DAY_START_HOUR   7
#define DAY_END_HOUR    19

// ─── One flip-digit slot ──────────────────────────────────────────────────────
typedef struct {
    lv_obj_t *container;   // clipped, transparent wrapper
    lv_obj_t *card_bg;     // coloured card rectangle
    lv_obj_t *fold_line;   // 1-px horizontal crease at midpoint
    lv_obj_t *cur_label;   // currently visible label
    lv_obj_t *nxt_label;   // incoming label (hidden above)
    int8_t    cur_val;     // last rendered value (-1 = uninitialised)
} FlipDigit;

static FlipDigit    digits[6];          // 0,1=H  2,3=M  4,5=S
static lv_obj_t    *screen_main;
static lv_obj_t    *colon_labels[2];
static lv_obj_t    *divider_line;
static lv_obj_t    *date_label;
static lv_obj_t    *wifi_ip_label;     // top-right corner
static lv_obj_t    *text_line_labels[4]; // bottom-half 4 text lines

static bool         theme_is_day = true;

// Shared IP string (written by wifi task, read by display task)
static char         s_ip_str[20]  = "";
static bool         s_ip_dirty    = false;

// Colon blink state
static bool         s_colon_blink_on[2] = {true, true};
static int8_t      s_last_second  = -1;
static int8_t      s_last_minute  = -1;

// ─── MPU6050 sensor ─────────────────────────────────────────────────────
static Mpu6050    *s_mpu          = nullptr;
static mpu6050_data_t s_mpu_data   = {0};
static lv_obj_t    *mpu_label       = nullptr;  // top-left corner

static const char *weekdays_full[] = {
    "Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"
};

// ─── animation y-position callback ───────────────────────────────────────────
static void anim_y_cb(void *obj, int32_t v) {
    lv_obj_set_y((lv_obj_t *)obj, v);
}

// ─── Apply day/night theme ───────────────────────────────────────────────────
static void apply_theme(bool is_day) {
    lv_color_t screen_bg, card_bg, card_text, fold_col, fg_text;

    if (is_day) {
        screen_bg  = lv_color_white();
        card_bg    = lv_color_black();
        card_text  = lv_color_white();
        fold_col   = lv_color_white();
        fg_text    = lv_color_black();
    } else {
        screen_bg  = lv_color_black();
        card_bg    = lv_color_white();
        card_text  = lv_color_black();
        fold_col   = lv_color_black();
        fg_text    = lv_color_white();
    }

    lv_obj_set_style_bg_color(screen_main, screen_bg, 0);

    for (int i = 0; i < 6; i++) {
        lv_obj_set_style_bg_color(digits[i].card_bg,   card_bg,   0);
        lv_obj_set_style_bg_color(digits[i].fold_line, fold_col,  0);
        lv_obj_set_style_text_color(digits[i].cur_label, card_text, 0);
        lv_obj_set_style_text_color(digits[i].nxt_label, card_text, 0);
    }

    for (int i = 0; i < 2; i++)
        lv_obj_set_style_text_color(colon_labels[i], fg_text, 0);

    lv_obj_set_style_bg_color(divider_line, fg_text, 0);
    lv_obj_set_style_text_color(date_label, fg_text, 0);
    lv_obj_set_style_text_color(wifi_ip_label, fg_text, 0);

    if (mpu_label) {
        lv_obj_set_style_text_color(mpu_label, fg_text, 0);
    }

    for (int i = 0; i < 4; i++)
        if (text_line_labels[i])
            lv_obj_set_style_text_color(text_line_labels[i], fg_text, 0);
}

// ─── Flip one digit (both labels move UP, new comes from above) ──────────────
static void flip_digit(FlipDigit *d, int8_t new_val) {
    if (d->cur_val == new_val) return;

    // Write new digit to waiting label
    char buf[2] = { (char)('0' + new_val), '\0' };
    lv_label_set_text(d->nxt_label, buf);

    // Place new label above the visible area
    lv_obj_set_y(d->nxt_label, -DIGIT_H + LABEL_VTOP);

    // Old label: slide upward out of card
    lv_anim_t a_out;
    lv_anim_init(&a_out);
    lv_anim_set_var(&a_out, d->cur_label);
    lv_anim_set_exec_cb(&a_out, anim_y_cb);
    lv_anim_set_values(&a_out, LABEL_VTOP, -DIGIT_H + LABEL_VTOP);
    lv_anim_set_duration(&a_out, FLIP_DURATION);
    lv_anim_set_path_cb(&a_out, lv_anim_path_ease_in_out);
    lv_anim_start(&a_out);

    // New label: slide down into card
    lv_anim_t a_in;
    lv_anim_init(&a_in);
    lv_anim_set_var(&a_in, d->nxt_label);
    lv_anim_set_exec_cb(&a_in, anim_y_cb);
    lv_anim_set_values(&a_in, -DIGIT_H + LABEL_VTOP, LABEL_VTOP);
    lv_anim_set_duration(&a_in, FLIP_DURATION);
    lv_anim_set_path_cb(&a_in, lv_anim_path_ease_in_out);
    lv_anim_start(&a_in);

    // Swap label pointers
    lv_obj_t *tmp = d->cur_label;
    d->cur_label   = d->nxt_label;
    d->nxt_label   = tmp;
    d->cur_val     = new_val;
}

// ─── Create one flip-digit slot ──────────────────────────────────────────────
static void create_flip_digit(FlipDigit *d, lv_obj_t *parent,
                               int32_t x, int32_t y,
                               lv_color_t card_color, lv_color_t text_color,
                               lv_color_t fold_color) {
    // Transparent clipping container
    d->container = lv_obj_create(parent);
    lv_obj_set_size(d->container, DIGIT_W, DIGIT_H);
    lv_obj_set_pos(d->container, x, y);
    lv_obj_set_style_pad_all(d->container, 0, 0);
    lv_obj_set_style_border_width(d->container, 0, 0);
    lv_obj_set_style_radius(d->container, 0, 0);
    lv_obj_set_style_bg_opa(d->container, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(d->container, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_clear_flag(d->container, LV_OBJ_FLAG_SCROLLABLE);

    // Coloured card background
    d->card_bg = lv_obj_create(d->container);
    lv_obj_set_size(d->card_bg, DIGIT_W, DIGIT_H);
    lv_obj_set_pos(d->card_bg, 0, 0);
    lv_obj_set_style_bg_color(d->card_bg, card_color, 0);
    lv_obj_set_style_bg_opa(d->card_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(d->card_bg, 0, 0);
    lv_obj_set_style_radius(d->card_bg, CARD_RADIUS, 0);
    lv_obj_set_style_pad_all(d->card_bg, 0, 0);
    lv_obj_clear_flag(d->card_bg, LV_OBJ_FLAG_SCROLLABLE);

    // Fold crease line at vertical midpoint
    d->fold_line = lv_obj_create(d->container);
    lv_obj_set_size(d->fold_line, DIGIT_W - 2, 1);
    lv_obj_set_pos(d->fold_line, 1, FOLD_LINE_Y);
    lv_obj_set_style_bg_color(d->fold_line, fold_color, 0);
    lv_obj_set_style_bg_opa(d->fold_line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(d->fold_line, 0, 0);
    lv_obj_set_style_radius(d->fold_line, 0, 0);
    lv_obj_set_style_pad_all(d->fold_line, 0, 0);
    lv_obj_clear_flag(d->fold_line, LV_OBJ_FLAG_SCROLLABLE);

    // Helper lambda to create a digit label, vertically centred via LABEL_VTOP
    auto make_label = [&](lv_obj_t **lbl, int32_t init_y) {
        *lbl = lv_label_create(d->container);
        lv_label_set_text(*lbl, "0");
        lv_obj_set_style_text_font(*lbl, &lv_font_montserrat_48, 0);
        lv_obj_set_style_text_color(*lbl, text_color, 0);
        lv_obj_set_width(*lbl, DIGIT_W);
        lv_obj_set_style_text_align(*lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(*lbl, 0, init_y);
    };

    make_label(&d->cur_label, LABEL_VTOP);           // visible, nudged down
    make_label(&d->nxt_label, -DIGIT_H + LABEL_VTOP); // above card, ready to flip in
    d->cur_val = -1;
}

// ─── Static colon label ──────────────────────────────────────────────────────
static lv_obj_t *create_colon(lv_obj_t *parent, int32_t x, int32_t y,
                               lv_color_t color) {
    lv_obj_t *c = lv_label_create(parent);
    lv_label_set_text(c, ":");
    lv_obj_set_style_text_font(c, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(c, color, 0);
    lv_obj_set_pos(c, x, y);
    return c;
}

// ─── UI init ─────────────────────────────────────────────────────────────────
void UserApp_UiInit() {
    screen_main = lv_screen_active();
    lv_obj_set_style_bg_color(screen_main, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(screen_main, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen_main, 0, 0);
    lv_obj_clear_flag(screen_main, LV_OBJ_FLAG_SCROLLABLE);

    // ── Clock positioning ─────────────────────────────────────────────────
    //   Horizontal: centred at x=200
    //   Vertical:   card centre at golden-ratio upper point (300×0.382≈115)
    //     CLOCK_Y = 115 - DIGIT_H/2 = 115 - 32 = 83
    //
    //   Clock block width:
    //     GROUP_W = 2×DIGIT_W + GAP_DIGIT + COLON_W + GAP_DIGIT = 110
    //     CLOCK_W = 3×GROUP_W + 2×GAP_GROUP = 342
    //     start_x = 200 - 342/2 = 29
    const int32_t GROUP_W  = 2*DIGIT_W + GAP_DIGIT + COLON_W + GAP_DIGIT; // 110
    const int32_t CLOCK_W  = 3*GROUP_W + 2*GAP_GROUP;                     // 342
    const int32_t start_x  = 200 - CLOCK_W / 2;                           // 29
    const int32_t GOLDEN_Y = (int32_t)(300.0 * 0.382);                    // 115
    const int32_t CLOCK_Y  = GOLDEN_Y - DIGIT_H / 2;                      // 83

    lv_color_t card_init  = lv_color_black();
    lv_color_t text_init  = lv_color_white();
    lv_color_t fold_init  = lv_color_white();
    lv_color_t fg_init    = lv_color_black();

    // x position of each digit within the full clock block
    auto digit_x = [&](int i) -> int32_t {
        int g = i / 2;  // group 0,1,2
        int p = i % 2;  // position within group
        return start_x + g*(GROUP_W + GAP_GROUP) + p*(DIGIT_W + GAP_DIGIT);
    };
    auto colon_x = [&](int g) -> int32_t {
        return start_x + g*(GROUP_W + GAP_GROUP) + 2*DIGIT_W + GAP_DIGIT + COLON_SHIFT;
    };

    // HH MM SS digit slots
    for (int i = 0; i < 6; i++)
        create_flip_digit(&digits[i], screen_main, digit_x(i), CLOCK_Y,
                          card_init, text_init, fold_init);

    // Colons between HH:MM and MM:SS (shifted right by COLON_SHIFT px)
    // Colon y: vertically centred within DIGIT_H
    // montserrat_48 ":" is taller than digits, offset +4 looks balanced
    colon_labels[0] = create_colon(screen_main, colon_x(0), CLOCK_Y + 4, fg_init);
    colon_labels[1] = create_colon(screen_main, colon_x(1), CLOCK_Y + 4, fg_init);

    // ── Date label (above clock) ──────────────────────────────────────────
    date_label = lv_label_create(screen_main);
    lv_label_set_text(date_label, "2024/01/01  Sunday");
    lv_obj_set_style_text_font(date_label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(date_label, fg_init, 0);
    lv_obj_align(date_label, LV_ALIGN_TOP_MID, 0, CLOCK_Y - 28);

    // ── Divider line (below clock) ────────────────────────────────────────
    divider_line = lv_obj_create(screen_main);
    lv_obj_set_size(divider_line, 360, 1);
    lv_obj_set_style_bg_color(divider_line, fg_init, 0);
    lv_obj_set_style_bg_opa(divider_line, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(divider_line, 0, 0);
    lv_obj_set_style_radius(divider_line, 0, 0);
    lv_obj_set_style_pad_all(divider_line, 0, 0);
    lv_obj_clear_flag(divider_line, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(divider_line, LV_ALIGN_TOP_MID, 0, CLOCK_Y + DIGIT_H + 14);

    // ── WiFi IP label (top-right, small) ─────────────────────────────────
    wifi_ip_label = lv_label_create(screen_main);
    lv_label_set_text(wifi_ip_label, "WiFi...");
    lv_obj_set_style_text_font(wifi_ip_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(wifi_ip_label, fg_init, 0);
    lv_obj_align(wifi_ip_label, LV_ALIGN_TOP_RIGHT, -6, 4);

    // ── MPU6050 data label (top-left, small) ────────────────────────────────
    mpu_label = lv_label_create(screen_main);
    lv_label_set_text(mpu_label, "MPU\n--");
    lv_obj_set_style_text_font(mpu_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(mpu_label, fg_init, 0);
    lv_obj_set_style_text_align(mpu_label, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_pos(mpu_label, 4, 4);

    // Apply initial theme
    apply_theme(true);

    // ── Bottom-half text lines (4 lines, centered) ────────────────────────
    //   Screen 400×300. Clock ends ~y=147, divider at ~y=161.
    //   Bottom area: y=170..299 (130px). 4 lines × 32px = 128px.
    //   Start at y=175 so last line ends at ~y=175+3*32+20=291 (9px margin).
    static const char *default_lines[4] = {
        "白日何短短 百年苦易满",
        "苍穹浩茫茫 万劫太极长",
        "麻姑垂两鬓 一半已成霜",
        "天公见玉女 大笑亿千场"
    };
    const int32_t LINE_Y[4] = {175, 207, 239, 271};
    for (int i = 0; i < 4; i++) {
        text_line_labels[i] = lv_label_create(screen_main);
        lv_label_set_text(text_line_labels[i], default_lines[i]);
        lv_obj_set_style_text_font(text_line_labels[i], &chinese_16, 0);
        lv_obj_set_style_text_color(text_line_labels[i], fg_init, 0);
        lv_obj_set_style_text_align(text_line_labels[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(text_line_labels[i], 380);
        lv_obj_align(text_line_labels[i], LV_ALIGN_TOP_MID, 0, LINE_Y[i]);
    }
}

// ─── WiFi status update (called from wifi event task) ────────────────────────
void UserApp_SetWifiStatus(const char *ip_str) {
    if (ip_str) {
        strncpy(s_ip_str, ip_str, sizeof(s_ip_str) - 1);
        s_ip_str[sizeof(s_ip_str) - 1] = '\0';
    } else {
        strcpy(s_ip_str, "No WiFi");
    }
    s_ip_dirty = true;
}

// ─── NTP sync callback (called from wifi_station after NTP sync) ───────────
void UserApp_OnNtpSynced(void) {
    time_t now = 0;
    struct tm timeinfo = {0};
    time(&now);
    localtime_r(&now, &timeinfo);

    int year   = timeinfo.tm_year + 1900;
    int month  = timeinfo.tm_mon  + 1;
    int day    = timeinfo.tm_mday;
    int hour   = timeinfo.tm_hour;
    int minute = timeinfo.tm_min;
    int second = timeinfo.tm_sec;

    ESP_LOGI(TAG, "NTP synced → writing RTC: %04d/%02d/%02d %02d:%02d:%02d",
             year, month, day, hour, minute, second);

    if (Lvgl_lock(500)) {
        Rtc_SetTime(year, month, day, hour, minute, second);
        Lvgl_unlock();
    }
}

// ─── Display update (called every second) ────────────────────────────────────
static void update_display() {
    rtcTimeStruct_t rtcData;
    Rtc_GetTime(&rtcData);

    bool new_is_day = (rtcData.hour >= DAY_START_HOUR &&
                       rtcData.hour <  DAY_END_HOUR);

    if (Lvgl_lock(100)) {
        // Theme switch
        if (new_is_day != theme_is_day) {
            theme_is_day = new_is_day;
            apply_theme(theme_is_day);
        }

        // Flip digits
        flip_digit(&digits[0], (int8_t)(rtcData.hour   / 10));
        flip_digit(&digits[1], (int8_t)(rtcData.hour   % 10));
        flip_digit(&digits[2], (int8_t)(rtcData.minute / 10));
        flip_digit(&digits[3], (int8_t)(rtcData.minute % 10));
        flip_digit(&digits[4], (int8_t)(rtcData.second / 10));
        flip_digit(&digits[5], (int8_t)(rtcData.second % 10));

        // ── Colon blink logic ──────────────────────────────────────────
        // MM:SS colon (index 1): blink once per second
        if (rtcData.second != s_last_second) {
            s_last_second = (int8_t)rtcData.second;
            s_colon_blink_on[1] = !s_colon_blink_on[1];
            if (s_colon_blink_on[1]) {
                lv_obj_clear_flag(colon_labels[1], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(colon_labels[1], LV_OBJ_FLAG_HIDDEN);
            }
        }

        // HH:MM colon (index 0): blink once per minute
        if (rtcData.minute != s_last_minute) {
            s_last_minute = (int8_t)rtcData.minute;
            s_colon_blink_on[0] = !s_colon_blink_on[0];
            if (s_colon_blink_on[0]) {
                lv_obj_clear_flag(colon_labels[0], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(colon_labels[0], LV_OBJ_FLAG_HIDDEN);
            }
        }

        // Date (update on minute change)
        static int8_t last_min = -1;
        if (rtcData.minute != last_min) {
            last_min = (int8_t)rtcData.minute;
            uint8_t dow = rtcData.week % 7;
            lv_label_set_text_fmt(date_label, "%d/%02d/%02d  %s",
                                  rtcData.year, rtcData.month, rtcData.day,
                                  weekdays_full[dow]);
        }

        // WiFi IP (update when dirty)
        if (s_ip_dirty) {
            s_ip_dirty = false;
            lv_label_set_text(wifi_ip_label, s_ip_str);
            lv_obj_align(wifi_ip_label, LV_ALIGN_TOP_RIGHT, -6, 4);
        }

        // MPU6050 data (read and display)
        if (s_mpu && mpu_label) {
            int mpu_ret = s_mpu->read_data(&s_mpu_data);
            if (mpu_ret == 0) {
                // Display MPU6050 data - use integer arithmetic to avoid %f
                // which is not supported by lv_snprintf (and may not work in snprintf either)
                static char mpu_buf[80];

                // accel_x: convert to string with 1 decimal place
                int ax_i = (int)s_mpu_data.accel_x;
                int ax_d = (int)(fabsf(s_mpu_data.accel_x - ax_i) * 10.0f + 0.5f);
                if (ax_d >= 10) { ax_d = 0; ax_i = (s_mpu_data.accel_x > 0) ? ax_i+1 : ax_i-1; }
                if (ax_i == 0 && s_mpu_data.accel_x < 0) ax_i = -0;  // handle -0

                // accel_y
                int ay_i = (int)s_mpu_data.accel_y;
                int ay_d = (int)(fabsf(s_mpu_data.accel_y - ay_i) * 10.0f + 0.5f);
                if (ay_d >= 10) { ay_d = 0; ay_i = (s_mpu_data.accel_y > 0) ? ay_i+1 : ay_i-1; }

                // gyro_z: 2 decimal places
                int gz_i = (int)s_mpu_data.gyro_z;
                int gz_d = (int)(fabsf(s_mpu_data.gyro_z - gz_i) * 100.0f + 0.5f);
                if (gz_d >= 100) { gz_d = 0; gz_i = (s_mpu_data.gyro_z > 0) ? gz_i+1 : gz_i-1; }

                // Format: handle sign manually since we can't use %+d reliably
                char sign_ax = (s_mpu_data.accel_x >= 0) ? '+' : '-';
                char sign_ay = (s_mpu_data.accel_y >= 0) ? '+' : '-';
                char sign_gz = (s_mpu_data.gyro_z >= 0) ? '+' : '-';

                // Use lv_snprintf with %d (integers only, always supported)
                lv_snprintf(mpu_buf, sizeof(mpu_buf),
                    "aX:%c%d.%d\n aY:%c%d.%d\n gZ:%c%d.%02d",
                    sign_ax, abs(ax_i), ax_d,
                    sign_ay, abs(ay_i), ay_d,
                    sign_gz, abs(gz_i), gz_d);

                lv_label_set_text(mpu_label, mpu_buf);
            } else {
                // Read failed, display error
                lv_label_set_text_fmt(mpu_label, "MPU\nErr:%d", mpu_ret);
                ESP_LOGW(TAG, "MPU6050 read_data failed: %d", mpu_ret);
            }
        } else if (mpu_label) {
            // s_mpu is null (init failed)
            lv_label_set_text(mpu_label, "MPU\n--");
        }

        Lvgl_unlock();
    }
}

// ─── Set RTC from compile time ───────────────────────────────────────────────
static void set_rtc_to_compile_time() {
    const char *date_str = __DATE__;
    const char *time_str = __TIME__;

    static const char *months[] = {
        "Jan","Feb","Mar","Apr","May","Jun",
        "Jul","Aug","Sep","Oct","Nov","Dec"
    };
    int month = 1;
    for (int i = 0; i < 12; i++) {
        if (strncmp(date_str, months[i], 3) == 0) { month = i + 1; break; }
    }
    int day    = atoi(date_str + 4);
    int year   = atoi(date_str + 7);
    int hour   = atoi(time_str);
    int minute = atoi(time_str + 3);
    int second = atoi(time_str + 6);

    ESP_LOGI(TAG, "Setting RTC: %d/%02d/%02d %02d:%02d:%02d",
             year, month, day, hour, minute, second);
    Rtc_SetTime(year, month, day, hour, minute, second);
}

// ─── Display update task ─────────────────────────────────────────────────────
static void ClockTask(void *arg) {
    ESP_LOGI(TAG, "Display task started (1s refresh with colon blink)");
    while (1) {
        update_display();
        vTaskDelay(pdMS_TO_TICKS(1000));  // update every 1 second
    }
}

// ─── Motion-triggered GPIO18 control ─────────────────────────────────────────
// GPIO18 starts LOW. When accel X or Y changes by more than MOTION_THRESHOLD
// between two consecutive readings, GPIO18 goes HIGH for 30s. Each new trigger
// extends the HIGH period. If no more triggers occur, GPIO18 returns to LOW.
//
// NOTE: We monitor ACCELERATION (accel_x/accel_y), not gyroscope (gyro_x/gyro_y),
// because that's what's displayed on screen (aX/aY). This ensures the user sees
// consistent behavior: when the displayed aX value jumps by >3, GPIO18 triggers.
static void MotionMonitorTask(void *arg) {
    ESP_LOGI(TAG, "Motion monitor task started (threshold=%.1f m/s², HIGH=%ds, sample=%dms)",
             s_gyro_threshold, GPIO18_HIGH_DURATION_MS / 1000, GYRO_SAMPLE_MS);

    mpu6050_data_t data;
    float prev_ax = 0.0f, prev_ay = 0.0f;
    bool has_prev = false;
    bool gpio_high = false;
    int64_t high_until_us = 0;   // esp_timer_get_time() target for auto-OFF

    while (1) {
        // ── Read sensor & detect motion ────────────────────────────
        if (s_mpu && s_mpu->read_data(&data) == 0) {
            if (has_prev) {
                float dx = fabsf(data.accel_x - prev_ax);
                float dy = fabsf(data.accel_y - prev_ay);

                if (dx > s_gyro_threshold || dy > s_gyro_threshold) {
                    int64_t now_us = esp_timer_get_time();
                    high_until_us = now_us + (int64_t)GPIO18_HIGH_DURATION_MS * 1000;

                    if (!gpio_high) {
                        gpio_high = true;
                        gpio_set_level((gpio_num_t)GPIO18_PIN, 1);
                        ESP_LOGI(TAG, "Motion detected: dAx=%.2f dAy=%.2f -> GPIO18 HIGH (30s)", dx, dy);

                        // ── Voice time announcement ─────────────────────
                        time_t now = time(NULL);
                        struct tm timeinfo;
                        localtime_r(&now, &timeinfo);
                        int ann_hour   = timeinfo.tm_hour;
                        int ann_minute = timeinfo.tm_min;
                        ESP_LOGI(TAG, "Announcing time: %02d:%02d", ann_hour, ann_minute);
                        es8311_announce_time(ann_hour, ann_minute);
                    } else {
                        ESP_LOGI(TAG, "Motion retrigger: dAx=%.2f dAy=%.2f -> HIGH extended", dx, dy);
                    }
                }
            }
            prev_ax = data.accel_x;
            prev_ay = data.accel_y;
            has_prev = true;
        }

        // ── Auto OFF after 30s ──────────────────────────────────────
        if (gpio_high && esp_timer_get_time() >= high_until_us) {
            gpio_high = false;
            gpio_set_level((gpio_num_t)GPIO18_PIN, 0);
            ESP_LOGI(TAG, "GPIO18 -> LOW (30s elapsed, no more motion)");
        }

        vTaskDelay(pdMS_TO_TICKS(GYRO_SAMPLE_MS));
    }
}

void UserApp_Gpio18Init(void) {
    gpio_config_t io_conf = {};
    io_conf.pin_bit_mask  = (1ULL << GPIO18_PIN);
    io_conf.mode          = GPIO_MODE_OUTPUT;
    io_conf.pull_up_en    = GPIO_PULLUP_DISABLE;
    io_conf.pull_down_en  = GPIO_PULLDOWN_DISABLE;
    io_conf.intr_type     = GPIO_INTR_DISABLE;
    gpio_config(&io_conf);
    gpio_set_level((gpio_num_t)GPIO18_PIN, 0);
    ESP_LOGI(TAG, "GPIO18 configured as output (initial LOW)");
}

// ─── App init ────────────────────────────────────────────────────────────────
void UserApp_AppInit() {
    ESP_LOGI(TAG, "Initializing I2C (SCL=14, SDA=13)...");
    i2cbus = new I2cMasterBus(14, 13, 0);

    // Scan I2C bus to see all connected devices
    scan_i2c_bus();

    ESP_LOGI(TAG, "Initializing RTC (PCF85063 @ 0x51)...");
    Rtc_Setup(i2cbus, 0x51);
    set_rtc_to_compile_time();

    ESP_LOGI(TAG, "Initializing MPU6050...");
    
    // Probe for MPU6050 at both possible addresses (0x68 and 0x69)
    uint8_t mpu_addr = 0;
    if (Mpu6050::probe(*i2cbus, 0x68)) {
        mpu_addr = 0x68;
        ESP_LOGI(TAG, "MPU6050 found at address 0x68");
    } else if (Mpu6050::probe(*i2cbus, 0x69)) {
        mpu_addr = 0x69;
        ESP_LOGI(TAG, "MPU6050 found at address 0x69 (AD0 pin is high)");
    } else {
        ESP_LOGW(TAG, "MPU6050 not found at addresses 0x68 or 0x69");
        ESP_LOGW(TAG, "Please check:");
        ESP_LOGW(TAG, "  1. Wiring (SDA, SCL, VCC, GND)");
        ESP_LOGW(TAG, "  2. Power supply (MPU6050 needs 3.3V)");
        ESP_LOGW(TAG, "  3. I2C pull-up resistors");
        ESP_LOGW(TAG, "  4. Correct I2C pins (currently using SDA=GPIO14, SCL=GPIO13)");
    }
    
    if (mpu_addr != 0) {
        s_mpu = new Mpu6050(*i2cbus, mpu_addr);
        if (s_mpu) {
            int ret = s_mpu->init();
            if (ret != 0) {
                ESP_LOGW(TAG, "MPU6050 init failed (%d), continuing without sensor", ret);
                delete s_mpu;
                s_mpu = nullptr;
            } else {
                uint8_t who_am_i = 0;
                s_mpu->who_am_i(&who_am_i);
                ESP_LOGI(TAG, "MPU6050 WHO_AM_I=0x%02X - init successful!", who_am_i);
            }
        }
    }

    ESP_LOGI(TAG, "App init complete");
    UserApp_Gpio18Init();

    // Initialize ES8311 audio codec (I2S TDM duplex + I2C, share bus with sensors)
    ESP_LOGI(TAG, "Initializing ES8311 audio codec...");
    esp_err_t audio_ret = es8311_init(i2cbus->Get_I2cBusHandle());
    if (audio_ret == ESP_OK) {
        ESP_LOGI(TAG, "ES8311 init OK, playing startup test beep...");
        es8311_test_beep();
        ESP_LOGI(TAG, "ES8311 audio ready");
    } else {
        ESP_LOGW(TAG, "ES8311 init failed (%s), voice announcement disabled",
                   esp_err_to_name(audio_ret));
    }
}

// ─── Gyro threshold (Web-configurable) ──────────────────────────────
void UserApp_SetGyroThreshold(float thr) {
    if (thr < 0.1f) thr = 0.1f;
    if (thr > 20.0f) thr = 20.0f;
    s_gyro_threshold = thr;
    ESP_LOGI(TAG, "Gyro threshold set to %.1f m/s²", thr);
}

float UserApp_GetGyroThreshold(void) {
    return s_gyro_threshold;
}

// ─── Task init ───────────────────────────────────────────────────────────────
void UserApp_TaskInit() {
    xTaskCreatePinnedToCore(ClockTask, "ClockApp", 6 * 1024, NULL, 3, NULL, 1);
    xTaskCreate(MotionMonitorTask, "MotionMon", 3072, NULL, 2, NULL);
}

// ─── Set bottom-half text lines (call from any task) ──────────────────────────
void UserApp_SetLines(const char *l1, const char *l2,
                      const char *l3, const char *l4) {
    const char *lines[4] = {l1, l2, l3, l4};
    if (Lvgl_lock(100)) {
        for (int i = 0; i < 4; i++) {
            if (lines[i] && text_line_labels[i]) {
                lv_label_set_text(text_line_labels[i], lines[i]);
            }
        }
        Lvgl_unlock();
    }
}
