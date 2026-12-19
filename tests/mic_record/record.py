"""Record 5 seconds from Turnip's microphone and save it as a WAV file.

Flash tests/mic_record first, close any serial monitor, then run this with
the ESP-IDF Python (it already has pyserial).
"""

import argparse
import array
import base64
import binascii
import math
import os
import sys
import time
import wave
import zlib
from datetime import datetime
from pathlib import Path

import serial

BAUD = 460800  # keep in sync with sdkconfig.defaults
FULL_SCALE = 1 << 23
SILENCE_TIMEOUT = 8  # seconds without a valid line; the recording itself takes 5


class RecordError(Exception):
    pass


def reset_board(port):
    """Pulse EN through the USB-serial auto-reset circuit."""
    port.dtr = False
    port.rts = True
    time.sleep(0.1)
    port.reset_input_buffer()
    port.rts = False


def receive(port):
    """Follow the board's protocol; return (sample_rate, raw 24-bit bytes)."""
    rate = size = crc = None
    chunks = []
    last_seen = time.monotonic()
    pending = b""
    while True:
        # Checked on every pass: another firmware may print endless other lines.
        if time.monotonic() - last_seen > SILENCE_TIMEOUT:
            raise RecordError(
                "보드에서 응답이 없습니다. mic_record 펌웨어를 플래시했는지 확인하고, "
                "스크립트를 다시 실행한 직후 보드의 RST 버튼을 눌러 보세요.")
        pending += port.readline()
        if not pending.endswith(b"\n"):
            continue
        line, pending = pending.strip().decode("ascii", "replace"), b""

        if line.startswith("@"):
            last_seen = time.monotonic()
            tag, _, rest = line.partition(" ")
            if tag == "@WAIT":
                print(f"  {rest}...", flush=True)
            elif tag == "@REC":
                print(f"● 녹음 중! {rest}초 동안 말하세요", flush=True)
            elif tag == "@DATA":
                fields = rest.split()
                rate, size, crc = int(fields[0]), int(fields[1]), int(fields[2], 16)
                chunks = []
                print("녹음 끝. PC로 전송 중...", flush=True)
            elif tag == "@ERR":
                raise RecordError(f"보드 오류: {rest}")
            elif tag == "@END" and size is not None:
                data = b"".join(chunks)
                if len(data) != size or zlib.crc32(data) != crc:
                    raise RecordError(
                        f"전송 중 데이터가 손상됐습니다 ({len(data)}/{size} bytes). 다시 실행해 보세요.")
                return rate, data
        elif size is not None:
            last_seen = time.monotonic()
            try:
                chunks.append(base64.b64decode(line, validate=True))
            except binascii.Error:
                pass  # the size/CRC check at @END reports it


def unpack24(data):
    return [int.from_bytes(data[i:i + 3], "little", signed=True)
            for i in range(0, len(data), 3)]


def high_pass(samples, rate, cutoff=60.0):
    """Remove the mic's DC offset and low rumble."""
    a = math.exp(-2 * math.pi * cutoff / rate)
    out, prev_x, prev_y = [], samples[0], 0.0
    for x in samples:
        prev_y = x - prev_x + a * prev_y
        prev_x = x
        out.append(prev_y)
    return out


def db(value):
    return 20 * math.log10(max(value, 1) / FULL_SCALE)


def save_wav(path, rate, samples, normalize):
    peak = max(abs(s) for s in samples)
    gain = 1.0
    if normalize and peak > 0:
        # Aim for -3 dBFS, but do not blow pure noise up to full volume.
        gain = min(FULL_SCALE * 0.707 / peak, 100.0)
    pcm = array.array("h", (
        max(-32768, min(32767, round(s * gain / 256))) for s in samples))
    if sys.byteorder == "big":
        pcm.byteswap()
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(rate)
        wav.writeframes(pcm.tobytes())
    return gain


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-p", "--port", default="COM3")
    parser.add_argument("-o", "--output", type=Path, help="WAV path (default: recordings/<time>.wav)")
    parser.add_argument("--raw-level", action="store_true", help="keep the original volume")
    parser.add_argument("--no-play", action="store_true", help="do not open the file afterwards")
    args = parser.parse_args()
    path = args.output or (Path(__file__).parent / "recordings" /
                           f"{datetime.now():%Y%m%d_%H%M%S}.wav")

    port = serial.Serial()
    port.port, port.baudrate, port.timeout = args.port, BAUD, 0.5
    port.dtr = port.rts = False  # opening the port must not hold the board in reset
    try:
        port.open()
    except serial.SerialException as err:
        raise RecordError(f"{args.port}를 열 수 없습니다. 시리얼 모니터가 열려 있으면 닫아 주세요.\n{err}")
    with port:
        print("보드를 리셋합니다. 곧 녹음이 시작됩니다.", flush=True)
        reset_board(port)
        rate, data = receive(port)

    raw = unpack24(data)
    if min(raw) == max(raw):
        raise RecordError(f"모든 샘플 값이 {raw[0]}로 같습니다. 마이크 배선(SCK 4, WS 5, SD 6, L/R-GND)을 확인하세요.")

    samples = high_pass(raw, rate)
    rms = math.sqrt(sum(s * s for s in samples) / len(samples))
    peak = max(abs(s) for s in samples)
    gain = save_wav(path, rate, samples, normalize=not args.raw_level)

    print(f"저장: {path.resolve()}")
    print(f"  길이 {len(samples) / rate:.1f}초, {rate} Hz")
    print(f"  원본 음량 rms {rms:.0f} ({db(rms):.1f} dBFS), peak {peak:.0f} ({db(peak):.1f} dBFS), 증폭 x{gain:.1f}")
    if max(abs(s) for s in raw) >= FULL_SCALE - 256:
        print("  주의: 입력이 최대치에 닿았습니다. 소리가 찢어지면 마이크에서 조금 떨어져 말하세요.")
    if not args.no_play and hasattr(os, "startfile"):
        os.startfile(path.resolve())


if __name__ == "__main__":
    try:
        main()
    except RecordError as err:
        sys.exit(f"실패: {err}")
    except KeyboardInterrupt:
        sys.exit("취소했습니다.")
