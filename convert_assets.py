#!/usr/bin/env python3
"""
ESP8266 Mario Clock - Asset Converter
Converts PNG sprite sheets to RGB565 C header files for Arduino PROGMEM

Usage: python convert_assets.py
Output: mario_assets.h in the same directory
"""

import os
import sys
import struct
from PIL import Image

MARIO_DIR = r"C:\Users\yibo9\Documents\mario"
OUTPUT_H  = r"C:\Users\yibo9\Documents\Arduino\ESP8266_MarioClock\mario_assets.h"

# ─────────────────────────────────────────────────────────────────
# Helper: RGBA → RGB565 with transparency threshold
# ─────────────────────────────────────────────────────────────────
TRANSPARENT_COLOR = 0x07E0  # bright green as "transparent" sentinel

def rgba_to_rgb565(r, g, b, a, threshold=128):
    """Convert an RGBA pixel to RGB565. Fully transparent → TRANSPARENT_COLOR."""
    if a < threshold:
        return TRANSPARENT_COLOR
    r5 = (r >> 3) & 0x1F
    g6 = (g >> 2) & 0x3F
    b5 = (b >> 3) & 0x1F
    return (r5 << 11) | (g6 << 5) | b5

def image_to_rgb565_array(img: Image.Image, target_w: int, target_h: int) -> list:
    """Resize image and convert to flat RGB565 list."""
    img = img.convert("RGBA").resize((target_w, target_h), Image.NEAREST)
    pixels = []
    for y in range(target_h):
        for x in range(target_w):
            r, g, b, a = img.getpixel((x, y))
            pixels.append(rgba_to_rgb565(r, g, b, a))
    return pixels

def write_progmem_array(f, name: str, pixels: list, w: int, h: int):
    """Write a PROGMEM uint16_t array to file."""
    f.write(f"// {name} ({w}x{h} pixels)\n")
    f.write(f"const uint16_t {name}[{w*h}] PROGMEM = {{\n  ")
    for i, px in enumerate(pixels):
        f.write(f"0x{px:04X}")
        if i < len(pixels) - 1:
            f.write(",")
        if (i + 1) % 16 == 0:
            f.write("\n  ")
    f.write("\n};\n\n")

# ─────────────────────────────────────────────────────────────────
# Sprite selection
#   - Mario walk: red_1, red_3, red_4  (idle + 2 walk frames)
#   - Mario jump: red_5
#   - Ground tile: extract from map.png tile[0,0]
#   - Brick tile:  extract from map.png tile[1,0]
#   - Pipe top:    extract from map.png tile[2,0]
#   - Coin:        prop_3.png  (coin sprite)
#   - Goomba:      monster_1.png (40x40 crop from 80x80)
# ─────────────────────────────────────────────────────────────────
SPRITE_SIZE = 16   # target sprite size on 240x240 display (pixels)

def load_tile_from_map(map_img: Image.Image, col: int, row: int, tile_px=40) -> Image.Image:
    """Extract a tile from the 800x800 map tileset (20×20 grid of 40px tiles)."""
    x0 = col * tile_px
    y0 = row * tile_px
    return map_img.crop((x0, y0, x0 + tile_px, y0 + tile_px))

def generate_header():
    out_dir = os.path.dirname(OUTPUT_H)
    os.makedirs(out_dir, exist_ok=True)

    char_dir = os.path.join(MARIO_DIR, "人物", "player_1")
    prop_dir = os.path.join(MARIO_DIR, "道具")
    mon_dir  = os.path.join(MARIO_DIR, "怪物")
    map_file = os.path.join(MARIO_DIR, "地图", "map.png")

    # Load map tileset
    map_img = Image.open(map_file).convert("RGBA")

    print(f"Map size: {map_img.size}")

    # Sample map tiles (we'll try row 0 first to see what's there)
    # Based on typical Mario tilesets:
    # tile (0,0) = ground/platform  tile (1,0) = brick  tile (2,0) = ?-block  tile (3,0) = pipe
    
    with open(OUTPUT_H, "w", encoding="utf-8") as f:
        f.write("""#pragma once
// ============================================================
//  mario_assets.h  –  Auto-generated Mario Clock sprite data
//  All sprites are RGB565, stored in PROGMEM.
//  Transparent pixels = 0x07E0 (bright green sentinel)
// ============================================================
#include <Arduino.h>
#include <pgmspace.h>

#define SPRITE_W 16
#define SPRITE_H 16
#define TRANSPARENT_COLOR 0x07E0  // bright green = transparent

""")

        # ── Mario animation frames (idle, walk1, walk2, jump) ──
        # red_1 = standing/idle
        # red_3 = walk frame 1
        # red_4 = walk frame 2
        # red_5 = jump
        mario_frames = [
            ("mario_idle",  "red_1.png"),
            ("mario_walk1", "red_3.png"),
            ("mario_walk2", "red_4.png"),
            ("mario_jump",  "red_5.png"),
        ]
        for var_name, fname in mario_frames:
            path = os.path.join(char_dir, fname)
            if not os.path.exists(path):
                print(f"  SKIP (not found): {path}")
                continue
            img = Image.open(path)
            pixels = image_to_rgb565_array(img, SPRITE_SIZE, SPRITE_SIZE)
            write_progmem_array(f, var_name, pixels, SPRITE_SIZE, SPRITE_SIZE)
            print(f"  Wrote {var_name} from {fname}")

        # ── Map tiles (16x16 each) ──
        tile_defs = [
            ("tile_ground",   0, 0),
            ("tile_brick",    1, 0),
            ("tile_qblock",   2, 0),
            ("tile_pipe_top", 3, 0),
            ("tile_pipe_bot", 3, 1),
            ("tile_cloud1",   5, 0),
            ("tile_hill",     6, 0),
        ]
        for var_name, col, row in tile_defs:
            tile = load_tile_from_map(map_img, col, row)
            pixels = image_to_rgb565_array(tile, SPRITE_SIZE, SPRITE_SIZE)
            write_progmem_array(f, var_name, pixels, SPRITE_SIZE, SPRITE_SIZE)
            print(f"  Wrote {var_name} from map[{col},{row}]")

        # ── Coin ──
        coin_path = os.path.join(prop_dir, "prop_3.png")
        if os.path.exists(coin_path):
            img = Image.open(coin_path)
            pixels = image_to_rgb565_array(img, SPRITE_SIZE, SPRITE_SIZE)
            write_progmem_array(f, "sprite_coin", pixels, SPRITE_SIZE, SPRITE_SIZE)
            print(f"  Wrote sprite_coin")

        # ── Goomba (crop top half of 80x80 = frame 1) ──
        goomba_path = os.path.join(mon_dir, "monster_1.png")
        if os.path.exists(goomba_path):
            img = Image.open(goomba_path).convert("RGBA")
            # 80x80 → use full image, shrink to 16x16
            pixels = image_to_rgb565_array(img, SPRITE_SIZE, SPRITE_SIZE)
            write_progmem_array(f, "sprite_goomba", pixels, SPRITE_SIZE, SPRITE_SIZE)
            print(f"  Wrote sprite_goomba")

        # ── Sky background color constant ──
        f.write("// Sky background color (RGB565)\n")
        f.write("#define SKY_COLOR    0x5CFE  // Mario sky blue\n")
        f.write("#define GROUND_COLOR 0xC400  // brownish ground\n\n")

        # ── Number digit font (8x8, custom pixel font looking like NES) ──
        # We'll define a simple 6x8 bitmap font for the clock digits
        f.write("""
// ============================================================
//  6x8 Pixel digit font (0-9 and colon ':')
//  Each digit = 6 columns x 8 rows, packed as 6 bytes (1 bit/pixel, MSB first)
// ============================================================
const uint8_t DIGIT_FONT[11][8] PROGMEM = {
    // 0
    {0b01110, 0b10001, 0b10011, 0b10101, 0b11001, 0b10001, 0b01110, 0b00000},
    // 1
    {0b00100, 0b01100, 0b00100, 0b00100, 0b00100, 0b00100, 0b01110, 0b00000},
    // 2
    {0b01110, 0b10001, 0b00001, 0b00110, 0b01000, 0b10000, 0b11111, 0b00000},
    // 3
    {0b11110, 0b00001, 0b00001, 0b01110, 0b00001, 0b00001, 0b11110, 0b00000},
    // 4
    {0b00010, 0b00110, 0b01010, 0b10010, 0b11111, 0b00010, 0b00010, 0b00000},
    // 5
    {0b11111, 0b10000, 0b10000, 0b11110, 0b00001, 0b00001, 0b11110, 0b00000},
    // 6
    {0b01110, 0b10000, 0b10000, 0b11110, 0b10001, 0b10001, 0b01110, 0b00000},
    // 7
    {0b11111, 0b00001, 0b00010, 0b00100, 0b01000, 0b01000, 0b01000, 0b00000},
    // 8
    {0b01110, 0b10001, 0b10001, 0b01110, 0b10001, 0b10001, 0b01110, 0b00000},
    // 9
    {0b01110, 0b10001, 0b10001, 0b01111, 0b00001, 0b00001, 0b01110, 0b00000},
    // : (colon) index 10
    {0b00000, 0b00100, 0b00100, 0b00000, 0b00100, 0b00100, 0b00000, 0b00000},
};

// Digit font color: bright yellow (Mario coin color)
#define DIGIT_COLOR    0xFFE0  // yellow
#define DIGIT_SHADOW   0xC800  // dark orange shadow

""")

        print(f"\nDone! Header written to:\n  {OUTPUT_H}")

if __name__ == "__main__":
    generate_header()
