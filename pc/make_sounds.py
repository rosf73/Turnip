"""Make what the robot says by itself, without this PC: main/sounds/*.ulaw.

Usage, from the project root, after changing a text here or the voice in tts.py:
    pc/.venv/Scripts/python pc/make_sounds.py

The files become a part of the firmware, so build and flash it afterwards. They
hold 8-bit mu-law samples (G.711) at VOICE_RATE, half the size of 16-bit ones.
"""

from pathlib import Path

import numpy as np

import server
import tts

SOUNDS_DIR = Path(__file__).resolve().parent.parent / "main" / "sounds"
# "1" is written out, or it often sounds like "이".
SOUNDS = {
    "volume_up": "볼륨을 일 올릴게.",
    "volume_down": "볼륨을 일 줄일게.",
    "volume_highest": "더 이상 크게 말할 수 없어.",
    "volume_lowest": "더 이상 줄일 수 없어.",
}


def to_ulaw(samples):
    """Return 16-bit samples as mu-law, the opposite of from_ulaw() in main/voice.c."""
    size = np.minimum(np.abs(samples.astype(np.int32)), 32635) + 132
    exponent = np.floor(np.log2(size)).astype(np.int32) - 7
    mantissa = (size >> (exponent + 3)) & 15
    return (~((samples < 0) * 128 | exponent << 4 | mantissa) & 255).astype(np.uint8)


def main():
    speaker = tts.Speaker()
    SOUNDS_DIR.mkdir(exist_ok=True)
    for name, text in SOUNDS.items():
        samples = np.frombuffer(server.for_robot(*server.make_notice(speaker, text)), "<i2")
        end = np.flatnonzero(np.abs(samples.astype(np.int32)) > 300)[-1] + server.VOICE_RATE // 20
        data = to_ulaw(samples[:end])
        (SOUNDS_DIR / f"{name}.ulaw").write_bytes(data.tobytes())
        print(f"{name}: {len(data) / server.VOICE_RATE:.1f}초, {len(data) // 1024}KB  {text}")


if __name__ == "__main__":
    main()
