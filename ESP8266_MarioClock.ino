// ============================================================
//  ESP8266 Mario Clock  –  ESP8266小电视 Rev1.0 (Misaka)
//
//  屏幕：GMT154-07，ST7789，240×240，SPI
//  引脚：SCK=GPIO14, MOSI=GPIO13, CS=GPIO15, DC=GPIO0, RST=GPIO2
//  背光：GPIO5 LOW=亮，HIGH=灭
//
//  功能：
//    - 显示当前时间（H:MM:SS，自 ESP 启动后累计）
//    - 马里奥像素风格 UI：天空 / 地面 / 砖块 / 管道背景
//    - 底部马里奥角色行走动画
//    - 画面顶部跑动的库巴（Goomba）
//    - 使用 NTP 对时（WiFi 配置好后自动同步）
//
//  注意：如果不想配置 WiFi，程序会直接用 millis() 内部计时
// ============================================================

#include <Arduino.h>
#include <SPI.h>
#include "mario_assets.h"   // 由 convert_assets.py 生成

// ─── 可选：WiFi + NTP ────────────────────────────────────────
// 取消注释并填入你的 WiFi 信息即可启用 NTP 对时
// #define WIFI_SSID "YourSSID"
// #define WIFI_PASS "YourPassword"
#ifdef WIFI_SSID
#include <ESP8266WiFi.h>
#include <time.h>
#endif

// ─── 引脚定义 ─────────────────────────────────────────────────
#define PIN_BL   5    // 背光 LOW=亮
#define PIN_SCK  14   // SPI SCK
#define PIN_MOSI 13   // SPI MOSI
#define PIN_CS   15   // ST7789 CS
#define PIN_DC   0    // ST7789 DC
#define PIN_RST  2    // ST7789 RST

// ─── 显示尺寸 ─────────────────────────────────────────────────
#define LCD_W    240
#define LCD_H    240

// ─── 颜色 ─────────────────────────────────────────────────────
#define COLOR_SKY    0x5CFE  // 马里奥天蓝
#define COLOR_GROUND 0x5160  // 地面深绿褐
#define COLOR_BLACK  0x0000
#define COLOR_WHITE  0xFFFF
#define COLOR_YELLOW 0xFFE0
#define COLOR_ORANGE 0xFCC0
#define COLOR_DARK   0x2104  // 时间文字阴影

// ─── 布局常量 ─────────────────────────────────────────────────
#define GROUND_Y    192   // 地面瓦片起始 Y（16px 高）
#define BRICK_Y     140   // 砖块行 Y
#define PIPE_X      195   // 管道 X
#define MARIO_Y     176   // 马里奥站立时的 Y（脚底）

// ─── ST7789 命令 ───────────────────────────────────────────────
#define CMD_SWRESET 0x01
#define CMD_SLPOUT  0x11
#define CMD_COLMOD  0x3A
#define CMD_MADCTL  0x36
#define CMD_INVON   0x21
#define CMD_NORON   0x13
#define CMD_DISPON  0x29
#define CMD_CASET   0x2A
#define CMD_RASET   0x2B
#define CMD_RAMWR   0x2C

// ═══════════════════════════════════════════════════════════════
//  ST7789 低级驱动
// ═══════════════════════════════════════════════════════════════
static void lcd_cmd(uint8_t c) {
    digitalWrite(PIN_DC, LOW);
    digitalWrite(PIN_CS, LOW);
    SPI.transfer(c);
    digitalWrite(PIN_CS, HIGH);
}
static void lcd_data8(uint8_t d) {
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    SPI.transfer(d);
    digitalWrite(PIN_CS, HIGH);
}
static void lcd_data16(uint16_t d) {
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    SPI.transfer16(d);
    digitalWrite(PIN_CS, HIGH);
}

static void lcd_init() {
    // ① 背光亮（首要步骤，避免背光闪）
    pinMode(PIN_BL, OUTPUT);
    digitalWrite(PIN_BL, LOW);

    // ② RST 和 CS/DC 初始化（不操作 SCK/MOSI 避免 Mode 混乱）
    pinMode(PIN_RST, OUTPUT);
    pinMode(PIN_CS,  OUTPUT);
    pinMode(PIN_DC,  OUTPUT);
    digitalWrite(PIN_CS,  HIGH);
    digitalWrite(PIN_DC,  HIGH);
    digitalWrite(PIN_RST, LOW);

    // ③ SCK 拉高（ST7789 Mode3 要求空闲 HIGH）
    pinMode(PIN_SCK, OUTPUT);
    digitalWrite(PIN_SCK, HIGH);

    // ④ SPI 初始化，Mode3
    SPI.begin();
    SPI.setFrequency(27000000UL);  // 27 MHz
    SPI.setDataMode(SPI_MODE3);
    SPI.setBitOrder(MSBFIRST);

    // ⑤ 硬件复位脉冲（关键！否则全黑）
    delay(10);
    digitalWrite(PIN_RST, LOW);
    delay(20);
    digitalWrite(PIN_RST, HIGH);
    delay(150);

    // ⑥ 软件初始化序列
    lcd_cmd(CMD_SWRESET); delay(150);
    lcd_cmd(CMD_SLPOUT);  delay(120);
    lcd_cmd(CMD_COLMOD);  lcd_data8(0x55);  // 16-bit RGB565
    lcd_cmd(CMD_MADCTL);  lcd_data8(0x00);  // 正常方向
    lcd_cmd(CMD_INVON);                      // 颜色反转（ST7789需要）
    lcd_cmd(CMD_NORON);
    lcd_cmd(CMD_DISPON);  delay(50);
}

static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    lcd_cmd(CMD_CASET);
    lcd_data16(x0); lcd_data16(x1);
    lcd_cmd(CMD_RASET);
    lcd_data16(y0); lcd_data16(y1);
    lcd_cmd(CMD_RAMWR);
}

static void lcd_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color) {
    if (x >= LCD_W || y >= LCD_H) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;

    lcd_set_window(x, y, x + w - 1, y + h - 1);
    digitalWrite(PIN_DC, HIGH);
    digitalWrite(PIN_CS, LOW);
    uint32_t total = (uint32_t)w * h;
    uint16_t hi = color >> 8, lo = color & 0xFF;
    uint32_t fed = 0;
    while (fed < total) {
        SPI.transfer(hi);
        SPI.transfer(lo);
        fed++;
        if ((fed & 0x3FF) == 0) ESP.wdtFeed();  // 每1024像素喂狗
    }
    digitalWrite(PIN_CS, HIGH);
}

// ─── 绘制 16×16 精灵（支持透明色 TRANSPARENT_COLOR）─────────
static void draw_sprite(int16_t sx, int16_t sy,
                        const uint16_t* sprite, int16_t sw, int16_t sh,
                        bool flip_h = false) {
    for (int16_t py = 0; py < sh; py++) {
        for (int16_t px = 0; px < sw; px++) {
            int16_t dx = flip_h ? (sw - 1 - px) : px;
            uint16_t color = pgm_read_word(&sprite[py * sw + dx]);
            if (color == TRANSPARENT_COLOR) continue;
            int16_t screenX = sx + px;
            int16_t screenY = sy + py;
            if (screenX < 0 || screenX >= LCD_W) continue;
            if (screenY < 0 || screenY >= LCD_H) continue;
            lcd_set_window(screenX, screenY, screenX, screenY);
            lcd_data16(color);
        }
        if ((py & 0x3) == 0) ESP.wdtFeed();
    }
}

// ─── 绘制整行精灵（填充地面）──────────────────────────────────
static void draw_tile_row(int16_t y, const uint16_t* tile, uint16_t bg) {
    // 先用背景色填充这行，然后贴瓦片
    lcd_fill_rect(0, y, LCD_W, 16, bg);
    for (int16_t x = 0; x < LCD_W; x += SPRITE_W) {
        draw_sprite(x, y, tile, SPRITE_W, SPRITE_H);
    }
}

// ═══════════════════════════════════════════════════════════════
//  像素字体渲染（放大显示时间）
// ═══════════════════════════════════════════════════════════════
// 将 5×8 位图字体以 scale 倍率绘制
static void draw_digit(int16_t x, int16_t y, uint8_t digit,
                       uint16_t color, uint16_t shadow, uint8_t scale = 4) {
    if (digit > 10) return;
    for (int8_t row = 0; row < 8; row++) {
        uint8_t bits = pgm_read_byte(&DIGIT_FONT[digit][row]);
        for (int8_t col = 0; col < 5; col++) {
            if (bits & (0x10 >> col)) {
                // 阴影（右下偏移 1）
                lcd_fill_rect(x + col * scale + 1, y + row * scale + 1,
                              scale, scale, shadow);
                // 正色
                lcd_fill_rect(x + col * scale, y + row * scale,
                              scale, scale, color);
            }
        }
    }
}

// 绘制 HH:MM:SS（数字高度 = 8*scale px）
static void draw_time(int8_t hh, int8_t mm, int8_t ss) {
    // 时间区域：Y=50, 总宽 ~200px，数字 scale=4 → 每字 20px，冒号 8px
    // 顺序：H1 H2 : M1 M2 : S1 S2
    const uint8_t scale = 4;
    const int16_t dy = 58;
    const int16_t w_digit = 5 * scale;   // 20px
    const int16_t gap     = 3;
    const int16_t total   = 8 * w_digit + 8 * gap;  // 8 chars * (20+3) = 184px
    int16_t cx = (LCD_W - total) / 2;

    // 先清除时间区域
    lcd_fill_rect(0, dy - 2, LCD_W, 8 * scale + 4, COLOR_SKY);

    // 冒号在 scale=4 时宽 = 5*4=20px，但视觉上居中显示即可
    // 统一用 w_digit 宽，冒号字模本身的非笔划列是透明的
    uint8_t digits[8] = {
        (uint8_t)(hh / 10), (uint8_t)(hh % 10),
        10,  // colon
        (uint8_t)(mm / 10), (uint8_t)(mm % 10),
        10,  // colon
        (uint8_t)(ss / 10), (uint8_t)(ss % 10)
    };
    for (int i = 0; i < 8; i++) {
        uint8_t d = digits[i];
        draw_digit(cx, dy, d, DIGIT_COLOR, DIGIT_SHADOW, scale);
        cx += w_digit + gap;
    }
}

// ─── 绘制星期几（小号文字，用精灵字体 scale=2）────────────────
const char* DAY_NAMES[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

// 简单 3×5 ASCII-like drawing (skip for now, just show "Day N")
// We'll encode week day as small colored bar at top

// ═══════════════════════════════════════════════════════════════
//  背景绘制
// ═══════════════════════════════════════════════════════════════
static void draw_background() {
    // 天空
    lcd_fill_rect(0, 0, LCD_W, GROUND_Y, COLOR_SKY);

    // 云朵（用 tile_cloud1 绘制两朵）
    draw_sprite(20,  20, tile_cloud1, SPRITE_W, SPRITE_H);
    draw_sprite(36,  20, tile_cloud1, SPRITE_W, SPRITE_H);
    draw_sprite(140, 30, tile_cloud1, SPRITE_W, SPRITE_H);
    draw_sprite(156, 30, tile_cloud1, SPRITE_W, SPRITE_H);

    // 山丘
    draw_sprite(60,  GROUND_Y - 16, tile_hill, SPRITE_W, SPRITE_H);
    draw_sprite(76,  GROUND_Y - 16, tile_hill, SPRITE_W, SPRITE_H);

    // 砖块行（BRICK_Y 行）
    for (int x = 0; x < LCD_W; x += SPRITE_W) {
        // 每隔一个放砖块，其余天空
        if ((x / SPRITE_W) % 3 == 1) {
            draw_sprite(x, BRICK_Y, tile_brick, SPRITE_W, SPRITE_H);
        }
    }

    // 问号砖
    draw_sprite(80,  BRICK_Y, tile_qblock, SPRITE_W, SPRITE_H);
    draw_sprite(128, BRICK_Y, tile_qblock, SPRITE_W, SPRITE_H);

    // 管道（右侧）
    draw_sprite(PIPE_X, GROUND_Y - 32, tile_pipe_top, SPRITE_W, SPRITE_H);
    draw_sprite(PIPE_X, GROUND_Y - 16, tile_pipe_bot, SPRITE_W, SPRITE_H);

    // 地面
    draw_tile_row(GROUND_Y,      tile_ground, COLOR_GROUND);
    draw_tile_row(GROUND_Y + 16, tile_ground, COLOR_GROUND);

    // 填充屏幕剩余底部（GROUND_Y+32 到 240）
    lcd_fill_rect(0, GROUND_Y + 32, LCD_W, LCD_H - GROUND_Y - 32, COLOR_GROUND);
}

// ═══════════════════════════════════════════════════════════════
//  动画状态
// ═══════════════════════════════════════════════════════════════
static int16_t  mario_x     = 10;     // 马里奥 X
static uint8_t  mario_frame = 0;      // 0=idle 1=walk1 2=walk2
static bool     mario_flip  = false;
static int16_t  goomba_x    = LCD_W;  // 库巴从右向左
static uint32_t last_anim   = 0;
static uint32_t last_tick   = 0;      // 每秒更新时间

// 时间变量
static int8_t cur_hh = 0, cur_mm = 0, cur_ss = 0;

static const uint16_t* MARIO_FRAMES[] = {mario_idle, mario_walk1, mario_walk2};

// ─── 擦除精灵（用背景色覆盖旧位置）────────────────────────────
static void erase_sprite(int16_t x, int16_t y, int16_t w, int16_t h) {
    // 根据 Y 位置判断背景色
    uint16_t bg = COLOR_SKY;
    if (y >= GROUND_Y) bg = COLOR_GROUND;
    lcd_fill_rect(x, y, w, h, bg);
}

static void update_mario_anim() {
    uint32_t now = millis();
    if (now - last_anim < 150) return;   // 150ms per frame
    last_anim = now;

    // 擦除旧位置
    erase_sprite(mario_x, MARIO_Y, SPRITE_W, SPRITE_H);

    // 移动
    mario_x += 2;
    if (mario_x > LCD_W - 20) mario_x = -SPRITE_W;

    // 前进方向
    mario_flip = false;  // 向右走

    // 切换步伐帧
    mario_frame = (mario_frame % 2) + 1;   // 交替 walk1/walk2

    // 绘制新位置
    draw_sprite(mario_x, MARIO_Y, MARIO_FRAMES[mario_frame], SPRITE_W, SPRITE_H, mario_flip);
}

static void update_goomba_anim() {
    // 擦除旧位置
    erase_sprite(goomba_x, MARIO_Y, SPRITE_W, SPRITE_H);

    // 移动（向左）
    goomba_x -= 1;
    if (goomba_x < -SPRITE_W) goomba_x = LCD_W;

    // 绘制（水平翻转，面朝左）
    draw_sprite(goomba_x, MARIO_Y, sprite_goomba, SPRITE_W, SPRITE_H, true);
}

// ═══════════════════════════════════════════════════════════════
//  WiFi + NTP（可选）
// ═══════════════════════════════════════════════════════════════
static void setup_wifi_ntp() {
#ifdef WIFI_SSID
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    uint8_t tries = 0;
    while (WiFi.status() != WL_CONNECTED && tries < 20) {
        delay(500);
        tries++;
    }
    if (WiFi.status() == WL_CONNECTED) {
        // UTC+8 = 28800 秒
        configTime(8 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    }
#endif
}

static void get_time(int8_t &hh, int8_t &mm, int8_t &ss) {
#ifdef WIFI_SSID
    time_t now = time(nullptr);
    struct tm* t = localtime(&now);
    if (t->tm_year > 100) {   // 已同步（年份合理）
        hh = t->tm_hour;
        mm = t->tm_min;
        ss = t->tm_sec;
        return;
    }
#endif
    // 无 WiFi：用 millis() 内部计时
    uint32_t secs = millis() / 1000UL;
    hh = (secs / 3600) % 24;
    mm = (secs / 60)   % 60;
    ss = secs % 60;
}

// ═══════════════════════════════════════════════════════════════
//  Arduino setup / loop
// ═══════════════════════════════════════════════════════════════
void setup() {
    lcd_init();
    setup_wifi_ntp();
    draw_background();

    // 初始时间
    get_time(cur_hh, cur_mm, cur_ss);
    draw_time(cur_hh, cur_mm, cur_ss);

    // 初始角色位置
    draw_sprite(mario_x, MARIO_Y, mario_idle, SPRITE_W, SPRITE_H);
    draw_sprite(goomba_x, MARIO_Y, sprite_goomba, SPRITE_W, SPRITE_H, true);
}

void loop() {
    uint32_t now = millis();

    // 每秒更新时间
    if (now - last_tick >= 1000) {
        last_tick = now;
        get_time(cur_hh, cur_mm, cur_ss);
        draw_time(cur_hh, cur_mm, cur_ss);
    }

    // 动画更新
    update_mario_anim();
    update_goomba_anim();

    delay(10);   // 让系统任务运行
    ESP.wdtFeed();
}
