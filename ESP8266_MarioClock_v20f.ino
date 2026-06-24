/*
 * ESP8266 Mario Clock v20f
 * 基于 v19f 的更新版本：
 *   1. 添加 WiFi 连接和 NTP 时间同步
 *      - SSID: L_L, 密码: ainiyiwannian@
 *      - 开机同步一次，之后每6小时同步一次
 *   2. 状态栏颜色指示联网状态
 *      - 白色: WiFi已连接且NTP同步成功
 *      - 黑色: 联网异常或时间未同步
 *   3. 保留 v19f 所有特性：
 *      - 修复黑屏问题（inline SPI函数）
 *      - 夜间不显示山
 *      - 砖块上草/蘑菇
 *      - SPI 20MHz
 *      - 精确 dirty rect 擦除
 *
 * 更新时间：2026-04-04
 */

#include <SPI.h>
#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include "mario_assets_v19.h"

// WiFi 配置
const char* wifi_ssid = "L_L";
const char* wifi_pass = "ainiyiwannian@";

// NTP 客户端
WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, "pool.ntp.org", 8 * 3600, 60000);
bool ntp_ready = false;
bool ntp_synced_once = false;      // 开机后是否已同步过一次
unsigned long last_ntp_sync = 0;   // 上次同步时间戳
const unsigned long NTP_SYNC_INTERVAL = 6UL * 60UL * 60UL * 1000UL; // 6小时（毫秒）
unsigned long ntp_retry_count = 0; // NTP 重试计数器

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

// ========== 布局常量 ==========
#define OFFSET_Y     22
#define GROUND_Y     200
#define GROUND_Y_ADJ (GROUND_Y + OFFSET_Y)
#define PLATFORM_Y   (140 + OFFSET_Y - 10)
#define TIME_Y       (80 + OFFSET_Y - 25)
#define CLOUD_Y      (10 + OFFSET_Y)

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
const uint16_t DAY_SKY    = 0x05DF;
const uint16_t DAY_DIGIT  = 0xFFE0;
const uint16_t NIGHT_SKY  = 0x001F;
const uint16_t NIGHT_DIGIT = 0xFFFF;

// ========== 游戏状态 ==========
int mario_x = 60,  mario_prev_x = 60;
int mario_y,       mario_prev_y;
int mario_dir = 1;
int mario_frame = 0;
bool mario_jumping = false;
int mario_vy = 0;

int koopa_x = 130, koopa_prev_x = 130;
int koopa_y,       koopa_prev_y;
int koopa_dir = -1;
int koopa_frame = 0;
bool koopa_alive = true;
int koopa_flat_timer = 0;
bool koopa_is_flat = false;

unsigned long last_frame  = 0;
unsigned long last_anim   = 0;   // 动画帧计时独立出来
int last_minute = -1;
bool is_daytime = true;

// ========== 砖块平台位置（固定，随机种子42）==========
// 提前计算，避免每帧重算
int brick_positions[4];
int num_bricks = 0;
int question_idx = 0;

// ========== 5x7 ASCII 字体 ==========
const uint8_t FONT_5X7[38][7] PROGMEM = {
  {0x7C,0x12,0x11,0x12,0x7C,0,0},{0x7F,0x49,0x49,0x49,0x36,0,0},
  {0x3E,0x41,0x41,0x41,0x22,0,0},{0x7F,0x41,0x41,0x22,0x1C,0,0},
  {0x7F,0x49,0x49,0x49,0x41,0,0},{0x7F,0x09,0x09,0x01,0x01,0,0},
  {0x3E,0x41,0x49,0x49,0x7A,0,0},{0x7F,0x08,0x08,0x08,0x7F,0,0},
  {0x00,0x41,0x7F,0x41,0x00,0,0},{0x20,0x40,0x41,0x3F,0x01,0,0},
  {0x7F,0x08,0x14,0x22,0x41,0,0},{0x7F,0x40,0x40,0x40,0x40,0,0},
  {0x7F,0x02,0x04,0x02,0x7F,0,0},{0x7F,0x04,0x08,0x10,0x7F,0,0},
  {0x3E,0x41,0x41,0x41,0x3E,0,0},{0x7F,0x09,0x09,0x09,0x06,0,0},
  {0x3E,0x41,0x51,0x21,0x5E,0,0},{0x7F,0x09,0x19,0x29,0x46,0,0},
  {0x46,0x49,0x49,0x49,0x31,0,0},{0x01,0x01,0x7F,0x01,0x01,0,0},
  {0x3F,0x40,0x40,0x40,0x3F,0,0},{0x1F,0x20,0x40,0x20,0x1F,0,0},
  {0x7F,0x20,0x18,0x20,0x7F,0,0},{0x63,0x14,0x08,0x14,0x63,0,0},
  {0x03,0x04,0x78,0x04,0x03,0,0},{0x61,0x51,0x49,0x45,0x43,0,0},
  {0x3E,0x51,0x49,0x45,0x3E,0,0},{0x00,0x42,0x7F,0x40,0x00,0,0},
  {0x42,0x61,0x51,0x49,0x46,0,0},{0x21,0x41,0x45,0x4B,0x31,0,0},
  {0x18,0x14,0x12,0x7F,0x10,0,0},{0x27,0x45,0x45,0x45,0x39,0,0},
  {0x3C,0x4A,0x49,0x49,0x30,0,0},{0x01,0x71,0x09,0x05,0x03,0,0},
  {0x36,0x49,0x49,0x49,0x36,0,0},{0x06,0x49,0x49,0x29,0x1E,0,0},
  {0x00,0x00,0x14,0x00,0x00,0,0},{0x00,0x24,0x00,0x24,0x00,0,0}
};

const uint8_t DIGITS_6X7[10][7] PROGMEM = {
  {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C},{0x18,0x38,0x18,0x18,0x18,0x18,0x3C},
  {0x3C,0x66,0x06,0x0C,0x18,0x30,0x7E},{0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C},
  {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C},{0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C},
  {0x1C,0x30,0x60,0x7C,0x66,0x66,0x3C},{0x7E,0x06,0x0C,0x18,0x18,0x18,0x18},
  {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C},{0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38}
};

int get_char_index(char c) {
  if (c>='A'&&c<='Z') return c-'A';
  if (c>='a'&&c<='z') return c-'a';
  if (c>='0'&&c<='9') return 26+(c-'0');
  if (c=='-') return 36;
  if (c==':') return 37;
  return -1;
}

// ========== SPI 底层 ==========
inline void spi_write_cmd(uint8_t cmd) {
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, LOW);
  SPI.transfer(cmd);
  digitalWrite(TFT_CS, HIGH);
}
inline void spi_write_data(uint8_t d) {
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, HIGH);
  SPI.transfer(d);
  digitalWrite(TFT_CS, HIGH);
}
inline void spi_write_data16(uint16_t d) {
  spi_write_data(d>>8);
  spi_write_data(d&0xFF);
}

// ========== ST7789 初始化 ==========
void st7789_init() {
  digitalWrite(TFT_RST, LOW); delay(20);
  digitalWrite(TFT_RST, HIGH); delay(150);
  spi_write_cmd(0x01); delay(150);
  spi_write_cmd(0x11); delay(120);
  spi_write_cmd(0x3A); spi_write_data(0x55);
  spi_write_cmd(0x36); spi_write_data(0x00);
  spi_write_cmd(0x21);
  spi_write_cmd(0x13);
  spi_write_cmd(0x29); delay(50);
}

// ========== 窗口 + 填色 ==========
void set_window(uint16_t x0, uint16_t y0, uint16_t w, uint16_t h) {
  spi_write_cmd(0x2A);
  spi_write_data16(x0); spi_write_data16(x0+w-1);
  spi_write_cmd(0x2B);
  spi_write_data16(y0); spi_write_data16(y0+h-1);
  spi_write_cmd(0x2C);
}

void fill_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color) {
  if (x>=SCREEN_W || y>=SCREEN_H) return;
  if (x+w>SCREEN_W) w=SCREEN_W-x;
  if (y+h>SCREEN_H) h=SCREEN_H-y;
  set_window(x,y,w,h);
  uint8_t hi=color>>8, lo=color&0xFF;
  uint32_t total=(uint32_t)w*h;
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, HIGH);
  for (uint32_t i=0; i<total; i++) {
    SPI.transfer(hi); SPI.transfer(lo);
    if ((i&0x3FF)==0) ESP.wdtFeed();
  }
  digitalWrite(TFT_CS, HIGH);
}

// ========== 精灵绘制（优化版：CS 整块保持 LOW）==========
// 消除闪烁关键：不再"先fill天空色再画精灵"，
// 而是把透明像素直接替换成 bg_color，一次性输出整块
void draw_sprite_noblink(int x, int y, const uint16_t* sprite, int w, int h,
                         bool flip, uint16_t bg) {
  // 裁剪
  int x0=x, y0=y, x1=x+w-1, y1=y+h-1;
  if (x1<0||y1<0||x0>=SCREEN_W||y0>=SCREEN_H) return;
  int clip_x0 = max(x0, 0), clip_y0 = max(y0, 0);
  int clip_x1 = min(x1, SCREEN_W-1), clip_y1 = min(y1, SCREEN_H-1);
  int draw_w = clip_x1-clip_x0+1;
  int draw_h = clip_y1-clip_y0+1;

  set_window(clip_x0, clip_y0, draw_w, draw_h);
  digitalWrite(TFT_CS, LOW);
  digitalWrite(TFT_DC, HIGH);

  for (int py = clip_y0-y0; py < clip_y0-y0+draw_h; py++) {
    for (int px = clip_x0-x0; px < clip_x0-x0+draw_w; px++) {
      int sx = flip ? (w-1-px) : px;
      uint16_t pixel = pgm_read_word(&sprite[py*w + sx]);
      if (pixel == TRANSPARENT_COLOR) pixel = bg;
      SPI.transfer(pixel>>8);
      SPI.transfer(pixel&0xFF);
    }
    if ((py & 0x7)==0) ESP.wdtFeed();
  }
  digitalWrite(TFT_CS, HIGH);
}

// 兼容旧接口，bg 默认 COLOR_SKY
void draw_sprite(int x, int y, const uint16_t* sprite, int w, int h, bool flip=false) {
  draw_sprite_noblink(x, y, sprite, w, h, flip, COLOR_SKY);
}

// ========== 字体 ==========
void draw_char_small(int x, int y, char c, uint16_t color) {
  int idx=get_char_index(c); if(idx<0) return;
  for (int row=0;row<7;row++) {
    uint8_t line=pgm_read_byte(&FONT_5X7[idx][row]);
    for (int col=0;col<5;col++)
      if(line&(0x80>>col)) fill_rect(x+col,y+row,1,1,color);
  }
}
void draw_text_small(int x, int y, const char* t, uint16_t color) {
  int dx=0; while(*t){ draw_char_small(x+dx,y,*t,color); dx+=6; t++; }
}

void draw_digit(int x, int y, int digit) {
  int pw=3, ph=5;
  for (int row=0;row<7;row++) {
    uint8_t line=pgm_read_byte(&DIGITS_6X7[digit][row]);
    for (int col=0;col<6;col++)
      if(line&(0x40>>col)) fill_rect(x+col*pw, y+row*ph, pw, ph, COLOR_DIGIT);
  }
}
void draw_two_digits(int x, int y, int num) {
  draw_digit(x, y, num/10);
  draw_digit(x+6*3+6, y, num%10);
}

// ========== 状态栏 ==========
void draw_status_bar() {
  fill_rect(0,0,SCREEN_W,20,COLOR_SKY);
  
  // 根据 WiFi/NTP 状态选择颜色：未连接=黑色，已连接=白色
  uint16_t status_color = (WiFi.status() == WL_CONNECTED && ntp_synced_once) ? COLOR_WHITE : 0x0000;
  
  draw_text_small(8,  2, "MARIO", status_color);
  draw_text_small(88, 2, "WORLD", status_color);
  draw_text_small(168,2, "TIME",  status_color);
  int secs=(millis()/1000);
  int hours=((secs/3600)+8)%24;
  int mins=(secs/60)%60;
  char year_buf[8], date_buf[8], time_buf[8];
  sprintf(year_buf,"2026");
  sprintf(date_buf,"%02d-%02d",4,2);
  sprintf(time_buf,"%02d:%02d",hours,mins);
  draw_text_small(16, 11, year_buf, status_color);
  draw_text_small(92, 11, date_buf, status_color);
  draw_text_small(176,11, time_buf, status_color);
}

// ========== 场景元素 ==========
void draw_clouds() {
  if (!is_daytime) return;
  draw_sprite(20,  CLOUD_Y,   CLOUD, CLOUD_W, CLOUD_H);
  draw_sprite(160, CLOUD_Y-5, CLOUD, CLOUD_W, CLOUD_H);
}

// 绘制砖块平台 + 顶部装饰（白天:草 / 夜晚:蘑菇）
void draw_platform() {
  for (int i=0; i<num_bricks; i++) {
    int bx = brick_positions[i];
    // 砖块本体
    if (i == question_idx) {
      draw_sprite(bx, PLATFORM_Y, QUESTION, TILE_W, TILE_H);
    } else {
      draw_sprite(bx, PLATFORM_Y, BRICK, TILE_W, TILE_H);
    }
    // 砖块顶部装饰
    if (is_daytime) {
      // 白天：草 (20x20) 放在砖块正上方
      draw_sprite(bx, PLATFORM_Y - GRASS_H, GRASS, GRASS_W, GRASS_H);
    } else {
      // 夜晚：蘑菇 (20x20) 放在砖块正上方
      draw_sprite(bx, PLATFORM_Y - MUSHROOM_H, MUSHROOM, MUSHROOM_W, MUSHROOM_H);
    }
  }
}

// 背景山：只在白天绘制
void draw_hills() {
  if (!is_daytime) return;
  int hill_y = GROUND_Y_ADJ - HILL_H;
  draw_sprite(10,  hill_y, HILL, HILL_W, HILL_H);
  draw_sprite(150, hill_y, HILL, HILL_W, HILL_H);
}

void draw_pipe() {
  int pipe_y = GROUND_Y_ADJ - PIPE_H;
  draw_sprite(200, pipe_y, PIPE, PIPE_W, PIPE_H);
}

void draw_ground() {
  for (int x=0; x<SCREEN_W; x+=TILE_W)
    draw_sprite(x, GROUND_Y_ADJ, FLOOR, TILE_W, TILE_H);
}

// ========== 时间盘 ==========
void draw_time_display(int hours, int mins) {
  int total_width = PLATE_W*2+4;
  int start_x = (SCREEN_W-total_width)/2;
  const uint16_t* plate = is_daytime ? DAYTIME_PLATE : NIGHTTIME_PLATE;
  draw_sprite(start_x,          TIME_Y, plate, PLATE_W, PLATE_H);
  draw_sprite(start_x+PLATE_W+4, TIME_Y, plate, PLATE_W, PLATE_H);
  int text_x = start_x + (PLATE_W - (6*3*2+6))/2;
  int text_y = TIME_Y + (PLATE_H - 7*5)/2;
  draw_two_digits(text_x, text_y, hours);
  text_x = start_x+PLATE_W+4+(PLATE_W-(6*3*2+6))/2;
  draw_two_digits(text_x, text_y, mins);
}

// ========== 角色更新（消闪烁版）==========
// 原理：记录上一帧位置，擦除上一帧，画新帧，一次完成
// 关键：不额外 fill_rect 天空色，而是 draw_sprite_noblink 直接合并背景

void redraw_tile_at(int x) {
  // 只重绘一个地面 tile（覆盖角色脚印）
  int tx = (x/TILE_W)*TILE_W;
  draw_sprite(tx, GROUND_Y_ADJ, FLOOR, TILE_W, TILE_H);
  // 如果该位置刚好有砖块装饰，顺便重绘
  for (int i=0;i<num_bricks;i++) {
    if (abs(brick_positions[i]-tx)<TILE_W) {
      // 装饰物在砖块上方，不用重绘（角色不会擦除砖块上方）
    }
  }
}

void update_mario() {
  unsigned long now = millis();

  // 先擦除上一帧位置（填天空色）
  // 用 fill_rect 擦除比 draw_sprite 快（不需要透明判断）
  fill_rect(mario_prev_x, mario_prev_y, MARIO_W, MARIO_H, COLOR_SKY);
  // 重绘该区域内的地面 tile
  {
    int tx_start = (mario_prev_x/TILE_W)*TILE_W;
    int tx_end   = ((mario_prev_x+MARIO_W-1)/TILE_W)*TILE_W;
    for (int tx=tx_start; tx<=tx_end; tx+=TILE_W)
      draw_sprite(tx, GROUND_Y_ADJ, FLOOR, TILE_W, TILE_H);
    // 重绘背景山（如果上一帧在山的范围内）
    if (is_daytime) {
      int hill_y = GROUND_Y_ADJ - HILL_H;
      if (mario_prev_x < 10+HILL_W && mario_prev_x+MARIO_W > 10)
        draw_sprite(10, hill_y, HILL, HILL_W, HILL_H);
      if (mario_prev_x < 150+HILL_W && mario_prev_x+MARIO_W > 150)
        draw_sprite(150, hill_y, HILL, HILL_W, HILL_H);
    }
  }

  // 行走
  mario_x += mario_dir * 2;
  if (mario_x<=10 || mario_x>=190) mario_dir*=-1;

  // 碰撞
  if (koopa_alive && !koopa_is_flat) {
    int dx=abs(mario_x-koopa_x), dy=mario_y-koopa_y;
    if (dx<MARIO_W-4 && dy>0 && dy<KOOPA_H) {
      koopa_is_flat=true; koopa_flat_timer=60;
      mario_jumping=true; mario_vy=-8;
    } else if (dx<MARIO_W-4 && dy>=0 && dy<KOOPA_H) {
      mario_jumping=true; mario_vy=-10;
    }
  }

  // 跳跃物理
  if (mario_jumping) {
    mario_y+=mario_vy; mario_vy++;
    if (mario_y>=GROUND_Y_ADJ-MARIO_H) {
      mario_y=GROUND_Y_ADJ-MARIO_H;
      mario_jumping=false; mario_vy=0;
    }
  }

  // 动画帧（独立计时，120ms 切换）
  if (now-last_anim>120) {
    mario_frame=(mario_frame+1)%2;
  }

  // 绘制新帧
  const uint16_t* sprite = MARIO_FRAMES[mario_frame+1];
  draw_sprite(mario_x, mario_y, sprite, MARIO_W, MARIO_H, mario_dir<0);

  mario_prev_x=mario_x; mario_prev_y=mario_y;
}

void update_koopa() {
  unsigned long now = millis();

  if (!koopa_alive) {
    koopa_x=130; koopa_dir=-1; koopa_alive=true; koopa_is_flat=false;
    koopa_prev_x=130;
    return;
  }

  // 擦除上一帧
  fill_rect(koopa_prev_x, koopa_prev_y, KOOPA_W, KOOPA_H, COLOR_SKY);
  {
    int tx_start=(koopa_prev_x/TILE_W)*TILE_W;
    int tx_end  =((koopa_prev_x+KOOPA_W-1)/TILE_W)*TILE_W;
    for (int tx=tx_start; tx<=tx_end; tx+=TILE_W)
      draw_sprite(tx, GROUND_Y_ADJ, FLOOR, TILE_W, TILE_H);
    if (is_daytime) {
      int hill_y=GROUND_Y_ADJ-HILL_H;
      if (koopa_prev_x<10+HILL_W && koopa_prev_x+KOOPA_W>10)
        draw_sprite(10, hill_y, HILL, HILL_W, HILL_H);
      if (koopa_prev_x<150+HILL_W && koopa_prev_x+KOOPA_W>150)
        draw_sprite(150, hill_y, HILL, HILL_W, HILL_H);
    }
  }

  if (koopa_is_flat) {
    koopa_flat_timer--;
    if (koopa_flat_timer<=0) { koopa_alive=false; koopa_is_flat=false; return; }
    draw_sprite(koopa_x, koopa_y+KOOPA_H-TILE_H, KOOPA_SHELL, KOOPA_W, TILE_H);
    koopa_prev_x=koopa_x; koopa_prev_y=koopa_y;
    return;
  }

  // 行走
  koopa_x+=koopa_dir*1;
  if (koopa_x<=10||koopa_x>=180) koopa_dir*=-1;

  // 动画帧（120ms）
  if (now-last_anim>120) koopa_frame=(koopa_frame+1)%2;

  const uint16_t* sprite=KOOPA_FRAMES[koopa_frame];
  draw_sprite(koopa_x, koopa_y, sprite, KOOPA_W, KOOPA_H, koopa_dir>0);

  koopa_prev_x=koopa_x; koopa_prev_y=koopa_y;
}

// ========== 时间更新 ==========
void update_colors() {
  COLOR_SKY   = is_daytime ? DAY_SKY   : NIGHT_SKY;
  COLOR_DIGIT = is_daytime ? DAY_DIGIT : NIGHT_DIGIT;
}

void redraw_scene(int hours, int mins) {
  fill_rect(0,0,SCREEN_W,SCREEN_H,COLOR_SKY);
  draw_status_bar();
  draw_clouds();    // 云朵（白天）
  draw_hills();     // 背景山（白天）
  draw_platform();  // 砖块 + 草/蘑菇
  draw_pipe();
  draw_ground();
  draw_time_display(hours, mins);
  // 重置角色prev位置防止擦除到旧位置
  mario_prev_x=mario_x; mario_prev_y=mario_y;
  koopa_prev_x=koopa_x; koopa_prev_y=koopa_y;
}

void update_time() {
  int hours, mins;
  unsigned long now = millis();
  
  // 检查是否需要同步 NTP（开机后第一次，或每6小时）
  if (WiFi.status() == WL_CONNECTED) {
    bool need_sync = false;
    
    if (!ntp_synced_once) {
      // 开机后首次同步 - 前30秒内持续尝试
      if (ntp_retry_count < 60) {  // 最多尝试60次（约30秒）
        need_sync = true;
        ntp_retry_count++;
      }
    } else if (now - last_ntp_sync >= NTP_SYNC_INTERVAL) {
      // 距离上次同步已超过6小时
      need_sync = true;
    }
    
    if (need_sync) {
      // 多次调用 update 以确保获取时间
      for (int i = 0; i < 3; i++) {
        timeClient.update();
        if (timeClient.isTimeSet()) break;
        delay(10);
      }
      if (timeClient.isTimeSet()) {
        ntp_synced_once = true;
        last_ntp_sync = now;
        ntp_ready = true;
      }
    }
  }
  
  // 获取时间（优先使用 NTP 时间）
  if (ntp_synced_once && timeClient.isTimeSet()) {
    hours = timeClient.getHours();
    mins = timeClient.getMinutes();
  } else {
    // NTP 未同步，使用本地时间
    int secs = (millis()/1000);
    hours = ((secs/3600)+8)%24;
    mins = (secs/60)%60;
  }

  bool new_daytime=(hours>=7&&hours<19);
  if (new_daytime!=is_daytime) {
    is_daytime=new_daytime;
    update_colors();
    redraw_scene(hours,mins);
  }

  if (mins!=last_minute) {
    last_minute=mins;
    draw_status_bar();
    draw_time_display(hours,mins);
  }
}

// ========== 初始化砖块平台位置（固定种子）==========
void init_brick_positions() {
  // 使用固定序列（等效 random seed=42）
  // 直接硬编码4块砖位置，与 v17 预览一致
  brick_positions[0] = 20;
  brick_positions[1] = 40;
  brick_positions[2] = 100;
  brick_positions[3] = 140;
  num_bricks  = 4;
  question_idx = 1;  // positions[1]=40 处放问号砖
}

// ========== Setup ==========
void setup() {
  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, LOW);
  pinMode(TFT_RST,OUTPUT); pinMode(TFT_CS,OUTPUT); pinMode(TFT_DC,OUTPUT);
  digitalWrite(TFT_RST,HIGH); digitalWrite(TFT_CS,HIGH); digitalWrite(TFT_DC,HIGH);
  pinMode(TFT_SCK,OUTPUT); digitalWrite(TFT_SCK,HIGH);

  SPI.begin();
  SPI.setDataMode(SPI_MODE3);
  // 提高 SPI 速度至 20MHz（原 4MHz），大幅降低每帧传输时间，消闪烁
  SPI.setFrequency(20000000);

  st7789_init();
  update_colors();
  init_brick_positions();

  mario_y = GROUND_Y_ADJ - MARIO_H;
  koopa_y = GROUND_Y_ADJ - KOOPA_H;
  mario_prev_x = mario_x; mario_prev_y = mario_y;
  koopa_prev_x = koopa_x; koopa_prev_y = koopa_y;

  int secs=(millis()/1000);
  int hours=((secs/3600)+8)%24;
  int mins=(secs/60)%60;
  redraw_scene(hours,mins);
  delay(10);
  
  // 启动 WiFi（非阻塞，后台连接）
  WiFi.begin(wifi_ssid, wifi_pass);
  
  // 初始化 NTP
  timeClient.begin();
}

// ========== 主循环 ==========
void loop() {
  unsigned long now = millis();

  update_time();

  // 帧间隔 30ms（~33fps），比原来 50ms 快，动画更流畅
  if (now - last_frame >= 30) {
    last_frame = now;
    update_mario();
    update_koopa();
    // 动画帧计时
    if (now - last_anim > 120) last_anim = now;
  }
}
