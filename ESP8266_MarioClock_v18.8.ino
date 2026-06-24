/*
 * ESP8266 Mario Clock v18.8
 * 严格按v17预览布局
 * 功能：马里奥可跳过或踩扁Koopa，时间盘使用dayTime/NightTime图片
 * 修复：状态栏使用5x7位图字体正确显示文字
 * 
 * 保存时间：2026-03-30 19:44
 */

#include <SPI.h>
#include "mario_assets.h"

// ========== 硬件引脚 ==========
#define TFT_SCK  14
#define TFT_MOSI 13
#define TFT_CS   15
#define TFT_DC   0
#define TFT_RST  2
#define TFT_BL   5

// ========== 屏幕尺寸 ==========
#define SCREEN_W 240
#define SCREEN_H 240

// ========== 布局常量（按v17预览）==========
#define OFFSET_Y     22    // 状态栏下方的偏移量
#define GROUND_Y     200   // 地面Y基础值
#define GROUND_Y_ADJ (GROUND_Y + OFFSET_Y)  // 实际地面Y
#define PLATFORM_Y   (140 + OFFSET_Y - 10)  // 砖块平台Y
#define TIME_Y       (80 + OFFSET_Y - 25)   // 时间盘Y
#define CLOUD_Y      (10 + OFFSET_Y)        // 云朵Y

// ========== 精灵尺寸 ==========
#define MARIO_W   SPRITE_W
#define MARIO_H   SPRITE_H
#define KOOPA_W   SPRITE_W
#define KOOPA_H   SPRITE_H
#define TILE_W    SPRITE_W
#define TILE_H    SPRITE_H

// ========== 颜色 ==========
uint16_t COLOR_SKY;
uint16_t COLOR_DIGIT;
const uint16_t COLOR_WHITE = 0xFFFF;

// 日间颜色
const uint16_t DAY_SKY    = 0x05DF;  // 天蓝
const uint16_t DAY_DIGIT  = 0xFFE0;  // 亮黄

// 夜间颜色
const uint16_t NIGHT_SKY   = 0x001F;  // 深蓝
const uint16_t NIGHT_DIGIT = 0xFFFF;  // 白色

// ========== 游戏状态 ==========
int mario_x = 60;
int mario_y;
int mario_dir = 1;
int mario_frame = 0;
bool mario_jumping = false;
int mario_vy = 0;

int koopa_x = 130;
int koopa_y;
int koopa_dir = -1;
int koopa_frame = 0;
bool koopa_alive = true;
int koopa_flat_timer = 0;
bool koopa_is_flat = false;

unsigned long last_frame = 0;
int last_minute = -1;
bool is_daytime = true;

// ========== 5x7 ASCII字体（支持A-Z, 0-9, -, :）==========
// 每个字符5列x7行，使用1字节表示一行的位模式
const uint8_t FONT_5X7[38][7] PROGMEM = {
  // A-Z (0-25)
  {0x7C, 0x12, 0x11, 0x12, 0x7C, 0x00, 0x00},  // A
  {0x7F, 0x49, 0x49, 0x49, 0x36, 0x00, 0x00},  // B
  {0x3E, 0x41, 0x41, 0x41, 0x22, 0x00, 0x00},  // C
  {0x7F, 0x41, 0x41, 0x22, 0x1C, 0x00, 0x00},  // D
  {0x7F, 0x49, 0x49, 0x49, 0x41, 0x00, 0x00},  // E
  {0x7F, 0x09, 0x09, 0x01, 0x01, 0x00, 0x00},  // F
  {0x3E, 0x41, 0x49, 0x49, 0x7A, 0x00, 0x00},  // G
  {0x7F, 0x08, 0x08, 0x08, 0x7F, 0x00, 0x00},  // H
  {0x00, 0x41, 0x7F, 0x41, 0x00, 0x00, 0x00},  // I
  {0x20, 0x40, 0x41, 0x3F, 0x01, 0x00, 0x00},  // J
  {0x7F, 0x08, 0x14, 0x22, 0x41, 0x00, 0x00},  // K
  {0x7F, 0x40, 0x40, 0x40, 0x40, 0x00, 0x00},  // L
  {0x7F, 0x02, 0x04, 0x02, 0x7F, 0x00, 0x00},  // M
  {0x7F, 0x04, 0x08, 0x10, 0x7F, 0x00, 0x00},  // N
  {0x3E, 0x41, 0x41, 0x41, 0x3E, 0x00, 0x00},  // O
  {0x7F, 0x09, 0x09, 0x09, 0x06, 0x00, 0x00},  // P
  {0x3E, 0x41, 0x51, 0x21, 0x5E, 0x00, 0x00},  // Q
  {0x7F, 0x09, 0x19, 0x29, 0x46, 0x00, 0x00},  // R
  {0x46, 0x49, 0x49, 0x49, 0x31, 0x00, 0x00},  // S
  {0x01, 0x01, 0x7F, 0x01, 0x01, 0x00, 0x00},  // T
  {0x3F, 0x40, 0x40, 0x40, 0x3F, 0x00, 0x00},  // U
  {0x1F, 0x20, 0x40, 0x20, 0x1F, 0x00, 0x00},  // V
  {0x7F, 0x20, 0x18, 0x20, 0x7F, 0x00, 0x00},  // W
  {0x63, 0x14, 0x08, 0x14, 0x63, 0x00, 0x00},  // X
  {0x03, 0x04, 0x78, 0x04, 0x03, 0x00, 0x00},  // Y
  {0x61, 0x51, 0x49, 0x45, 0x43, 0x00, 0x00},  // Z
  // 0-9 (26-35)
  {0x3E, 0x51, 0x49, 0x45, 0x3E, 0x00, 0x00},  // 0
  {0x00, 0x42, 0x7F, 0x40, 0x00, 0x00, 0x00},  // 1
  {0x42, 0x61, 0x51, 0x49, 0x46, 0x00, 0x00},  // 2
  {0x21, 0x41, 0x45, 0x4B, 0x31, 0x00, 0x00},  // 3
  {0x18, 0x14, 0x12, 0x7F, 0x10, 0x00, 0x00},  // 4
  {0x27, 0x45, 0x45, 0x45, 0x39, 0x00, 0x00},  // 5
  {0x3C, 0x4A, 0x49, 0x49, 0x30, 0x00, 0x00},  // 6
  {0x01, 0x71, 0x09, 0x05, 0x03, 0x00, 0x00},  // 7
  {0x36, 0x49, 0x49, 0x49, 0x36, 0x00, 0x00},  // 8
  {0x06, 0x49, 0x49, 0x29, 0x1E, 0x00, 0x00},  // 9
  // - : (36-37)
  {0x00, 0x00, 0x14, 0x00, 0x00, 0x00, 0x00},  // -
  {0x00, 0x24, 0x00, 0x24, 0x00, 0x00, 0x00}   // :
};

// 获取字符索引
int get_char_index(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a';  // 转小写为大写
  if (c >= '0' && c <= '9') return 26 + (c - '0');
  if (c == '-') return 36;
  if (c == ':') return 37;
  return -1;
}

// ========== 6x7 数字字体（按v17预览，用于时间盘）==========
const uint8_t DIGITS_6X7[10][7] PROGMEM = {
  {0x3C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C},  // 0
  {0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x3C},  // 1
  {0x3C, 0x66, 0x06, 0x0C, 0x18, 0x30, 0x7E},  // 2
  {0x3C, 0x66, 0x06, 0x1C, 0x06, 0x66, 0x3C},  // 3
  {0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x0C},  // 4
  {0x7E, 0x60, 0x7C, 0x06, 0x06, 0x66, 0x3C},  // 5
  {0x1C, 0x30, 0x60, 0x7C, 0x66, 0x66, 0x3C},  // 6
  {0x7E, 0x06, 0x0C, 0x18, 0x18, 0x18, 0x18},  // 7
  {0x3C, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x3C},  // 8
  {0x3C, 0x66, 0x66, 0x3E, 0x06, 0x0C, 0x38}   // 9
};

// ========== SPI函数 ==========
void spi_write_cmd(uint8_t cmd) {
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, LOW);
  SPI.transfer(cmd);
  digitalWrite(TFT_CS, HIGH);
}

void spi_write_data(uint8_t data) {
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, HIGH);
  SPI.transfer(data);
  digitalWrite(TFT_CS, HIGH);
}

void spi_write_data16(uint16_t data) {
  spi_write_data(data >> 8);
  spi_write_data(data & 0xFF);
}

// ========== 屏幕驱动 ==========
void st7789_init() {
  digitalWrite(TFT_RST, LOW);
  delay(20);
  digitalWrite(TFT_RST, HIGH);
  delay(150);
  
  spi_write_cmd(0x01);  // SWRESET
  delay(150);
  
  spi_write_cmd(0x11);  // SLPOUT
  delay(120);
  
  spi_write_cmd(0x3A);  // COLMOD
  spi_write_data(0x55); // 16bit
  
  spi_write_cmd(0x36);  // MADCTL
  spi_write_data(0x00);
  
  spi_write_cmd(0x21);  // INVON
  spi_write_cmd(0x13);  // NORON
  spi_write_cmd(0x29);  // DISPON
  delay(50);
}

void set_window(uint16_t x0, uint16_t y0, uint16_t w, uint16_t h) {
  spi_write_cmd(0x2A);
  spi_write_data16(x0);
  spi_write_data16(x0 + w - 1);
  spi_write_cmd(0x2B);
  spi_write_data16(y0);
  spi_write_data16(y0 + h - 1);
  spi_write_cmd(0x2C);
}

void fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
  if (x >= SCREEN_W || y >= SCREEN_H) return;
  if (x + w > SCREEN_W) w = SCREEN_W - x;
  if (y + h > SCREEN_H) h = SCREEN_H - y;
  
  set_window(x, y, w, h);
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, HIGH);
  
  uint32_t total = (uint32_t)w * h;
  uint8_t hi = color >> 8;
  uint8_t lo = color & 0xFF;
  
  for (uint32_t i = 0; i < total; i++) {
    SPI.transfer(hi);
    SPI.transfer(lo);
    if ((i & 0x3FF) == 0) ESP.wdtFeed();
  }
  digitalWrite(TFT_CS, HIGH);
}

// ========== 精灵绘制 ==========
void draw_sprite(int x, int y, const uint16_t* sprite, int w, int h, bool flip = false) {
  if (x + w <= 0 || x >= SCREEN_W || y + h <= 0 || y >= SCREEN_H) return;
  
  set_window(x, y, w, h);
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, HIGH);
  
  for (int py = 0; py < h; py++) {
    for (int px = 0; px < w; px++) {
      int idx = flip ? (py * w + (w - 1 - px)) : (py * w + px);
      uint16_t pixel = pgm_read_word(&sprite[idx]);
      if (pixel != TRANSPARENT_COLOR) {
        SPI.transfer(pixel >> 8);
        SPI.transfer(pixel & 0xFF);
      } else {
        SPI.transfer(COLOR_SKY >> 8);
        SPI.transfer(COLOR_SKY & 0xFF);
      }
    }
    if ((py & 0x7) == 0) ESP.wdtFeed();
  }
  digitalWrite(TFT_CS, HIGH);
}

// ========== 状态栏字体绘制（5x7，pixel_w=1, pixel_h=1）==========
void draw_char_small(int x, int y, char c, uint16_t color) {
  int idx = get_char_index(c);
  if (idx < 0) return;
  
  for (int row = 0; row < 7; row++) {
    uint8_t line = pgm_read_byte(&FONT_5X7[idx][row]);
    for (int col = 0; col < 5; col++) {
      if (line & (0x80 >> col)) {
        fill_rect(x + col, y + row, 1, 1, color);
      }
    }
  }
}

void draw_text_small(int x, int y, const char* text, uint16_t color) {
  int dx = 0;
  while (*text) {
    draw_char_small(x + dx, y, *text, color);
    dx += 6;  // 5像素宽 + 1像素间距
    text++;
  }
}

// ========== 时间盘数字绘制（6x7字体，pixel_w=3, pixel_h=5）==========
void draw_digit(int x, int y, int digit) {
  int pixel_w = 3;
  int pixel_h = 5;
  
  for (int row = 0; row < 7; row++) {
    uint8_t line = pgm_read_byte(&DIGITS_6X7[digit][row]);
    for (int col = 0; col < 6; col++) {
      if (line & (0x40 >> col)) {
        fill_rect(x + col * pixel_w, y + row * pixel_h, pixel_w, pixel_h, COLOR_DIGIT);
      }
    }
  }
}

void draw_two_digits(int x, int y, int num) {
  int d1 = num / 10;
  int d2 = num % 10;
  int digit_w = 6 * 3;  // 6列 * 3像素宽
  int spacing = 6;
  
  draw_digit(x, y, d1);
  draw_digit(x + digit_w + spacing, y, d2);
}

// ========== 状态栏绘制 ==========
void draw_status_bar() {
  // 背景（与主场景一致）
  fill_rect(0, 0, SCREEN_W, 20, COLOR_SKY);
  
  // 使用5x7位图字体绘制文字
  // MARIO 标签 (x=8)
  draw_text_small(8, 2, "MARIO", COLOR_WHITE);
  
  // WORLD 标签 (x=88)
  draw_text_small(88, 2, "WORLD", COLOR_WHITE);
  
  // TIME 标签 (x=168)
  draw_text_small(168, 2, "TIME", COLOR_WHITE);
  
  // 获取当前时间
  int secs = (millis() / 1000);
  int hours = ((secs / 3600) + 8) % 24;
  int mins = (secs / 60) % 60;
  
  // 格式化数值
  char year_buf[8];
  char date_buf[8];
  char time_buf[8];
  
  sprintf(year_buf, "2026");
  sprintf(date_buf, "%02d-%02d", 3, 30);  // 月份和日期
  sprintf(time_buf, "%02d:%02d", hours, mins);
  
  // 绘制数值（第二行，y=11）
  draw_text_small(8 + 8, 11, year_buf, COLOR_WHITE);
  draw_text_small(88 + 4, 11, date_buf, COLOR_WHITE);
  draw_text_small(168 + 4, 11, time_buf, COLOR_WHITE);
}

// ========== 场景绘制 ==========
void draw_clouds() {
  if (!is_daytime) return;
  draw_sprite(20, CLOUD_Y, CLOUD, CLOUD_W, CLOUD_H);
  draw_sprite(160, CLOUD_Y - 5, CLOUD, CLOUD_W, CLOUD_H);
}

void draw_platform() {
  // 随机砖块平台（固定种子）
  int positions[] = {20, 40, 100, 140};
  int num_bricks = 4;
  int question_idx = 1;  // 固定位置放问号砖
  
  for (int i = 0; i < num_bricks; i++) {
    if (i == question_idx) {
      draw_sprite(positions[i], PLATFORM_Y, QUESTION, TILE_W, TILE_H);
    } else {
      draw_sprite(positions[i], PLATFORM_Y, BRICK, TILE_W, TILE_H);
    }
  }
}

void draw_hills() {
  int hill_y = GROUND_Y_ADJ - HILL_H;
  draw_sprite(10, hill_y, HILL, HILL_W, HILL_H);
  draw_sprite(150, hill_y, HILL, HILL_W, HILL_H);
}

void draw_pipe() {
  int pipe_y = GROUND_Y_ADJ - PIPE_H;
  draw_sprite(200, pipe_y, PIPE, PIPE_W, PIPE_H);
}

void draw_ground() {
  for (int x = 0; x < SCREEN_W; x += TILE_W) {
    draw_sprite(x, GROUND_Y_ADJ, FLOOR, TILE_W, TILE_H);
  }
}

// ========== 时间盘绘制 ==========
void draw_time_display(int hours, int mins) {
  int plate_w = PLATE_W;
  int plate_h = PLATE_H;
  int total_width = plate_w * 2 + 4;
  int start_x = (SCREEN_W - total_width) / 2;
  
  // 绘制时间盘图片
  if (is_daytime) {
    draw_sprite(start_x, TIME_Y, DAYTIME_PLATE, plate_w, plate_h);
    draw_sprite(start_x + plate_w + 4, TIME_Y, DAYTIME_PLATE, plate_w, plate_h);
  } else {
    draw_sprite(start_x, TIME_Y, NIGHTTIME_PLATE, plate_w, plate_h);
    draw_sprite(start_x + plate_w + 4, TIME_Y, NIGHTTIME_PLATE, plate_w, plate_h);
  }
  
  // 计算数字位置（居中在盘内）
  int digit_w = 6 * 3;
  int digit_h = 7 * 5;
  int spacing = 6;
  int text_w = digit_w * 2 + spacing;
  
  int text_x = start_x + (plate_w - text_w) / 2;
  int text_y = TIME_Y + (plate_h - digit_h) / 2;
  
  // 绘制小时
  draw_two_digits(text_x, text_y, hours);
  
  // 绘制分钟
  text_x = start_x + plate_w + 4 + (plate_w - text_w) / 2;
  draw_two_digits(text_x, text_y, mins);
}

// ========== 角色更新 ==========
void clear_sprite(int x, int y, int w, int h) {
  fill_rect(x, y, w, h, COLOR_SKY);
}

void redraw_ground_at(int x) {
  int tx = (x / TILE_W) * TILE_W;
  draw_sprite(tx, GROUND_Y_ADJ, FLOOR, TILE_W, TILE_H);
}

void update_mario() {
  clear_sprite(mario_x, mario_y, MARIO_W, MARIO_H);
  redraw_ground_at(mario_x);
  
  // 行走
  mario_x += mario_dir * 2;
  if (mario_x <= 10 || mario_x >= 190) {
    mario_dir *= -1;
  }
  
  // 碰撞检测
  if (koopa_alive && !koopa_is_flat) {
    int dx = abs(mario_x - koopa_x);
    int dy = mario_y - koopa_y;
    
    if (dx < MARIO_W - 4 && dy > 0 && dy < KOOPA_H) {
      koopa_is_flat = true;
      koopa_flat_timer = 60;
      mario_jumping = true;
      mario_vy = -8;
    } else if (dx < MARIO_W - 4 && dy >= 0 && dy < KOOPA_H) {
      mario_jumping = true;
      mario_vy = -10;
    }
  }
  
  // 跳跃
  if (mario_jumping) {
    mario_y += mario_vy;
    mario_vy += 1;
    if (mario_y >= GROUND_Y_ADJ - MARIO_H) {
      mario_y = GROUND_Y_ADJ - MARIO_H;
      mario_jumping = false;
      mario_vy = 0;
    }
  }
  
  // 动画帧
  unsigned long now = millis();
  if (now - last_frame > 150) {
    mario_frame = (mario_frame + 1) % 2;
  }
  
  const uint16_t* sprite = MARIO_FRAMES[mario_frame + 1];
  draw_sprite(mario_x, mario_y, sprite, MARIO_W, MARIO_H, mario_dir < 0);
}

void update_koopa() {
  if (!koopa_alive) {
    koopa_x = 130;
    koopa_dir = -1;
    koopa_alive = true;
    koopa_is_flat = false;
    return;
  }
  
  clear_sprite(koopa_x, koopa_y, KOOPA_W, KOOPA_H);
  redraw_ground_at(koopa_x);
  
  if (koopa_is_flat) {
    koopa_flat_timer--;
    if (koopa_flat_timer <= 0) {
      koopa_alive = false;
      koopa_is_flat = false;
      return;
    }
    // 绘制扁壳
    draw_sprite(koopa_x, koopa_y + KOOPA_H - TILE_H, KOOPA_SHELL, KOOPA_W, TILE_H);
    return;
  }
  
  // 行走
  koopa_x += koopa_dir * 1;
  if (koopa_x <= 10 || koopa_x >= 180) {
    koopa_dir *= -1;
  }
  
  // 动画帧
  unsigned long now = millis();
  if (now - last_frame > 200) {
    koopa_frame = (koopa_frame + 1) % 2;
  }
  
  const uint16_t* sprite = KOOPA_FRAMES[koopa_frame];
  draw_sprite(koopa_x, koopa_y, sprite, KOOPA_W, KOOPA_H, koopa_dir > 0);
}

// ========== 时间更新 ==========
void update_time() {
  int secs = (millis() / 1000);
  int hours = ((secs / 3600) + 8) % 24;
  int mins = (secs / 60) % 60;
  int current_min = mins;
  
  // 日夜模式
  bool new_daytime = (hours >= 7 && hours < 19);
  if (new_daytime != is_daytime) {
    is_daytime = new_daytime;
    update_colors();
    redraw_scene(hours, mins);
  }
  
  // 每分钟更新
  if (current_min != last_minute) {
    last_minute = current_min;
    draw_status_bar();  // 更新状态栏时间
    draw_time_display(hours, mins);
  }
}

void update_colors() {
  if (is_daytime) {
    COLOR_SKY = DAY_SKY;
    COLOR_DIGIT = DAY_DIGIT;
  } else {
    COLOR_SKY = NIGHT_SKY;
    COLOR_DIGIT = NIGHT_DIGIT;
  }
}

void redraw_scene(int hours, int mins) {
  fill_rect(0, 0, SCREEN_W, SCREEN_H, COLOR_SKY);
  draw_status_bar();
  draw_clouds();
  draw_platform();
  draw_hills();
  draw_pipe();
  draw_ground();
  draw_time_display(hours, mins);
}

// ========== 初始化 ==========
void setup() {
  // 背光
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, LOW);
  
  // 引脚
  pinMode(TFT_RST, OUTPUT);
  pinMode(TFT_CS, OUTPUT);
  pinMode(TFT_DC, OUTPUT);
  digitalWrite(TFT_RST, HIGH);
  digitalWrite(TFT_CS, HIGH);
  digitalWrite(TFT_DC, HIGH);
  
  // SCK 初始化为 HIGH
  pinMode(TFT_SCK, OUTPUT);
  digitalWrite(TFT_SCK, HIGH);
  
  // SPI
  SPI.begin();
  SPI.setDataMode(SPI_MODE3);
  SPI.setFrequency(4000000);
  
  // 初始化屏幕
  st7789_init();
  
  // 初始化颜色
  update_colors();
  
  // 初始化角色位置
  mario_y = GROUND_Y_ADJ - MARIO_H;
  koopa_y = GROUND_Y_ADJ - KOOPA_H;
  
  // 绘制初始场景
  int secs = (millis() / 1000);
  int hours = ((secs / 3600) + 8) % 24;
  int mins = (secs / 60) % 60;
  redraw_scene(hours, mins);
  
  delay(10);
}

// ========== 主循环 ==========
void loop() {
  unsigned long now = millis();
  
  update_time();
  
  if (now - last_frame >= 50) {
    last_frame = now;
    update_mario();
    update_koopa();
  }
  
  delay(10);
}
