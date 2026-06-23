"""
Generate Chinese TTS voice clips for time announcement.
Uses edge-tts (MP3) + miniaudio (decode to PCM) → binary blob with index.

Output: voice_data.bin — to be flashed at voice_data partition (0x410000, 2MB).

Clip index:
  0: 零    1: 一    2: 二    3: 三    4: 四
  5: 五    6: 六    7: 七    8: 八    9: 九
  10: 十   11: 点   12: 整   13: 半   14: 分
  15: 现在是  16: 上午  17: 下午  18: 晚上
"""

import asyncio
import io
import os
import struct
import sys

CLIPS = [
    "零", "一", "二", "三", "四",
    "五", "六", "七", "八", "九",
    "十", "点", "整", "半", "分",
    "现在是", "上午", "下午", "晚上",
]

VOICE = "zh-CN-XiaoxiaoNeural"
SAMPLE_RATE = 16000

# ─── Step 1: Generate MP3 via edge-tts ──────────────────────────────────

async def tts_to_mp3(text: str, out_path: str):
    """Generate MP3 from text using edge-tts."""
    import edge_tts
    communicate = edge_tts.Communicate(text, VOICE)
    with open(out_path, "wb") as f:
        async for chunk in communicate.stream():
            if chunk["type"] == "audio":
                f.write(chunk["data"])
    size = os.path.getsize(out_path)
    print(f"  TTS: '{text}' → {size} bytes MP3")

# ─── Step 2: Decode MP3 → 16kHz mono 16-bit PCM using miniaudio ────────

def mp3_to_pcm(mp3_path: str) -> bytes:
    """Decode MP3 to raw PCM (16kHz, mono, 16-bit). Returns PCM bytes."""
    import miniaudio

    # Read entire MP3 file into memory
    with open(mp3_path, "rb") as f:
        mp3_data = f.read()

    # Decode
    decoded = miniaudio.decode(mp3_data)

    # decoded.samples is a buffer of 16-bit interleaved samples
    # decoded.nchannels, decoded.sample_rate are the original source params

    # Convert to numpy-style array of int16 samples
    import array
    samples = array.array("h", decoded.samples.tobytes())

    nch = decoded.nchannels
    src_rate = decoded.sample_rate
    total_frames = len(samples) // nch

    # ── Mix to mono ────────────────────────────────────────────────
    mono = array.array("h", [0]) * total_frames
    for i in range(total_frames):
        s = 0
        for ch in range(nch):
            s += samples[i * nch + ch]
        mono[i] = max(-32768, min(32767, s // nch))

    # ── Resample to 16kHz (simple linear interpolation) ────────────
    if src_rate != SAMPLE_RATE:
        ratio = SAMPLE_RATE / src_rate
        out_frames = int(total_frames * ratio)
        resampled = array.array("h", [0]) * out_frames
        for i in range(out_frames):
            src_idx = i / ratio
            idx0 = int(src_idx)
            idx1 = min(idx0 + 1, total_frames - 1)
            frac = src_idx - idx0
            val = mono[idx0] * (1.0 - frac) + mono[idx1] * frac
            resampled[i] = int(max(-32768, min(32767, val)))
        mono = resampled
        total_frames = len(mono)

    # ── Trim leading/trailing silence ──────────────────────────────
    start = 0
    while start < total_frames and abs(mono[start]) < 200:
        start += 1
    end = total_frames - 1
    while end > start and abs(mono[end]) < 200:
        end -= 1
    # Add small padding
    start = max(0, start - int(SAMPLE_RATE * 0.05))
    end = min(total_frames - 1, end + int(SAMPLE_RATE * 0.05))
    mono = mono[start:end + 1]

    return mono.tobytes()

# ─── Main ───────────────────────────────────────────────────────────────

async def main():
    script_dir = os.path.dirname(os.path.abspath(__file__))
    tmp_dir = os.path.join(script_dir, "voice_tmp")
    os.makedirs(tmp_dir, exist_ok=True)

    pcm_data_list = []
    sample_counts = []

    for i, text in enumerate(CLIPS):
        mp3_path = os.path.join(tmp_dir, f"clip_{i:02d}.mp3")

        # Step 1: TTS → MP3 (skip if exists)
        if not os.path.exists(mp3_path):
            await tts_to_mp3(text, mp3_path)
        else:
            print(f"  Skip TTS (exists): '{text}'")

        # Step 2: MP3 → PCM
        pcm = mp3_to_pcm(mp3_path)
        pcm_data_list.append(pcm)
        n_samples = len(pcm) // 2  # 16-bit = 2 bytes per sample
        sample_counts.append(n_samples)
        dur_ms = n_samples * 1000 / SAMPLE_RATE
        print(f"  Clip {i:02d} '{text}': {len(pcm)} bytes, {n_samples} samples, {dur_ms:.0f}ms")

    # ── Build binary blob ──────────────────────────────────────────
    # Header: magic "VOIC" + num_clips (u32 LE)
    # Index:  per clip { offset(u32), size_bytes(u32), sample_count(u32) }
    # Data:   concatenated raw PCM

    offsets = []
    current_offset = 0
    for pcm in pcm_data_list:
        offsets.append(current_offset)
        current_offset += len(pcm)

    bin_path = os.path.join(script_dir, "voice_data.bin")
    with open(bin_path, "wb") as f:
        f.write(b"VOIC")
        f.write(struct.pack("<I", len(CLIPS)))
        for i in range(len(CLIPS)):
            f.write(struct.pack("<III", offsets[i], len(pcm_data_list[i]), sample_counts[i]))
        for pcm in pcm_data_list:
            f.write(pcm)

    total_size = os.path.getsize(bin_path)
    header_size = 4 + 4 + len(CLIPS) * 12
    data_size = total_size - header_size
    print(f"\n=== voice_data.bin ready ===")
    print(f"  Total:     {total_size} bytes ({total_size/1024:.0f} KB)")
    print(f"  Header:    {header_size} bytes")
    print(f"  PCM data:  {data_size} bytes ({data_size/1024:.0f} KB)")
    print(f"  Duration:  {data_size/(SAMPLE_RATE*2):.1f}s")
    print(f"\nFlash command:")
    print(f"  cd scripts && python -m esptool write_flash 0x410000 voice_data.bin")
    print(f"  (or use: esptool.py --chip esp32s3 write_flash 0x410000 voice_data.bin)")

if __name__ == "__main__":
    asyncio.run(main())
