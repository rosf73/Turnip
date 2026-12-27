"""Turnip's voice: turns Korean text into sound (Supertonic 3).

Here and in chat.py it comes from the PC speakers, in server.py from the robot.

Usage, from the project root:
    pc/.venv/Scripts/python pc/tts.py "안녕. 난 턴입이야."
    pc/.venv/Scripts/python pc/tts.py -v F3 "안녕. 난 턴입이야."

The first run downloads the model (about 400 MB) into pc/models. Everything
runs on the CPU of this PC, so the text never leaves it.
"""

import argparse
import ctypes
import io
import os
import queue
import re
import sys
import threading
import time
import wave
from pathlib import Path

MODELS_DIR = Path(__file__).resolve().parent / "models"
MODEL_DIR = MODELS_DIR / "supertonic-3"

# Keep every download inside the project; must be set before the import below.
os.environ.setdefault("HF_HOME", str(MODELS_DIR / ".huggingface"))

import numpy as np  # noqa: E402
from supertonic import TTS  # noqa: E402

REPO = "supertone-oss-archive/supertonic-3"
REVISION = "aafc6e32416a594460b32413efc49d7fe4ce6d46"
VOICES = [f"{kind}{number}" for kind in "FM" for number in range(1, 6)]
DEFAULT_VOICE = "M1"

SPEED = 1.18  # 1.0 is the model's own pace
PITCH = 1.12  # 1.0 is the original voice; higher sounds like a smaller robot, at the same pace
GAIN = 2.0    # the model speaks quietly

SENTENCE_END = re.compile(r"(?<=[.!?…])\s+|\n+")
SHORT = 8  # letters; shorter sentences are spoken together with the next one

# The model stumbles over Latin letters, decimals and numbers with units, so
# they are written out in Hangul first. The rest is left to the model.
UNITS = {
    "TB": "테라바이트", "GB": "기가바이트", "MB": "메가바이트", "KB": "킬로바이트",
    "GHz": "기가헤르츠", "MHz": "메가헤르츠", "kHz": "킬로헤르츠", "Hz": "헤르츠",
    "km": "킬로미터", "cm": "센티미터", "mm": "밀리미터", "m": "미터",
    "kg": "킬로그램", "g": "그램", "mAh": "밀리암페어시", "mA": "밀리암페어",
    "V": "볼트", "A": "암페어", "W": "와트", "ms": "밀리초", "%": "퍼센트", "℃": "도",
}
WORDS = {"wi-fi": "와이파이", "wifi": "와이파이", "ok": "오케이", "gemma": "젬마",
         "whisper": "위스퍼", "ram": "램", "led": "엘이디"}
LETTERS = dict(zip("ABCDEFGHIJKLMNOPQRSTUVWXYZ", (
    "에이 비 씨 디 이 에프 지 에이치 아이 제이 케이 엘 엠 "
    "엔 오 피 큐 알 에스 티 유 브이 더블유 엑스 와이 지").split()))
NUMBER = re.compile(r"(?<![\d.])(\d[\d,]*)(?:\.(\d+))?(?!\.?\d)(?:\s?("
                    + "|".join(sorted(UNITS, key=len, reverse=True)) + r")(?![A-Za-z]))?")
DIGITS = "영일이삼사오육칠팔구"
WORD = re.compile(r"[A-Za-z]+(?:-[A-Za-z]+)*")


def read_number(number):
    """240 -> 이백사십"""
    if number == 0:
        return DIGITS[0]
    if number >= 10**12:
        return "".join(DIGITS[int(digit)] for digit in str(number))
    result = ""
    for size, name in ((10**8, "억"), (10**4, "만"), (1, "")):
        part, number = divmod(number, size)
        if not part:
            continue
        group = ""
        for power, place in ((1000, "천"), (100, "백"), (10, "십"), (1, "")):
            digit, part = divmod(part, power)
            if digit:
                group += ("" if digit == 1 and place else DIGITS[digit]) + place
        result += ("" if group == "일" and name == "만" else group) + name
    return result


def to_hangul(text):
    """Write measurements, abbreviations and known English words as they sound."""
    def number(match):
        whole, decimals, unit = match.groups()
        if not decimals and not unit:
            return match.group()  # "3개", "1997년": the model knows how to read these
        spoken = read_number(int(whole.replace(",", "")))
        if decimals:
            spoken += " 점 " + "".join(DIGITS[int(digit)] for digit in decimals)
        return spoken + (" " + UNITS[unit] if unit else "")

    def word(match):
        found = match.group()
        if found.lower() in WORDS:
            return WORDS[found.lower()]
        if found.isupper() and len(found) <= 5:  # abbreviation: letter by letter
            return "".join(LETTERS.get(letter, " ") for letter in found)
        return found
    return WORD.sub(word, NUMBER.sub(number, text))


# winsound can only play sound from memory until its end, so ask Windows itself.
play_sound = ctypes.WinDLL("winmm").PlaySoundW
play_sound.argtypes = (ctypes.c_char_p, ctypes.c_void_p, ctypes.c_uint32)
IN_BACKGROUND = 0x0001 | 0x0004  # SND_ASYNC | SND_MEMORY; ends the sound before it
PLAY_DELAY = 0.12  # seconds that the end of a sound comes later than its length


def to_wav(samples, rate):
    """Return the sound as a whole WAV file."""
    data = io.BytesIO()
    with wave.open(data, "wb") as file:
        file.setnchannels(1)
        file.setsampwidth(2)
        file.setframerate(rate)
        file.writeframes(samples.tobytes())
    return data.getvalue()


def load_model():
    if not (MODEL_DIR / "onnx" / "vocoder.onnx").exists():
        from huggingface_hub import snapshot_download
        print(f"모델을 내려받습니다: {MODEL_DIR}", flush=True)
        snapshot_download(REPO, revision=REVISION, local_dir=MODEL_DIR,
                          allow_patterns=["onnx/*", "voice_styles/*", "LICENSE"])
    return TTS(model_dir=MODEL_DIR, auto_download=False)


class PcSpeakers:
    """Where Turnip's voice comes out: the speakers of this PC."""

    def __init__(self):
        self._playing = None  # Windows reads the sound from here while it plays
        self._length = 0

    def play(self, samples, rate):
        """Start playing this in place of anything else."""
        sound = to_wav(samples, rate)
        if not play_sound(sound, None, IN_BACKGROUND):
            print("\n      (소리를 내지 못했습니다)", flush=True)
        self._playing = sound  # only now is the one before it free
        self._length = len(samples) / rate

    def stop(self):
        play_sound(None, None, 0)

    def wait(self, cut):
        """Return when the sound just started is over or the event cut is set."""
        cut.wait(self._length + PLAY_DELAY)


class Speaker:
    """Speaks while the text is still being written, one sentence at a time.

    One thread turns sentences into sound and another plays them, so the next
    sentence is ready by the time the current one ends.
    """

    def __init__(self, voice=DEFAULT_VOICE):
        self.output = PcSpeakers()  # may be replaced by anything with the same methods
        self.tts = load_model()
        self.style = self.tts.get_voice_style(voice)
        self.first_sound = None  # when the current answer became audible
        self.on_play = lambda: None  # called just before each sentence
        self.may_start = lambda: True  # asked once before the first sound of an answer
        self._pending = ""
        self._cut = threading.Event()  # the rest of the current answer is not wanted
        self._play_lock = threading.Lock()
        self._texts = queue.Queue()
        self._sounds = queue.Queue()
        self.synthesize("준비.")  # the first run is slower than the others
        for work, source in ((self._make_sound, self._texts), (self._play, self._sounds)):
            threading.Thread(target=self._worker, args=(work, source), daemon=True).start()

    def synthesize(self, text):
        """Return (samples, rate): 16-bit mono sound of the text."""
        text = to_hangul(re.sub(r"[*#`_]", "", text))
        _, unknown = self.tts.model.text_processor.validate_text(text)
        for char in unknown:
            text = text.replace(char, " ")
        if not re.search(r"\w", text):
            return np.zeros(0, np.int16), self.tts.sample_rate
        # Playing faster raises the pitch, so speak that much slower.
        sound, _ = self.tts.synthesize(text, self.style, speed=SPEED / PITCH, lang="ko")
        samples = (np.clip(sound[0] * GAIN, -1, 1) * 32767).astype(np.int16)
        return samples, round(self.tts.sample_rate * PITCH)

    def start(self):
        self._cut.clear()
        self.first_sound = None
        self._pending = ""

    def feed(self, piece):
        """Add the next piece of the answer."""
        self._pending += piece
        for match in SENTENCE_END.finditer(self._pending):
            if len(self._pending[:match.start()].strip()) >= SHORT:
                self._texts.put(self._pending[:match.start()])
                self._pending = self._pending[match.end():]
                break

    def finish(self):
        """Speak what is left and wait until everything has been said."""
        if self._pending.strip():
            self._texts.put(self._pending)
        self._pending = ""
        # Queue.join() would ignore Ctrl+C on Windows.
        while self._texts.unfinished_tasks or self._sounds.unfinished_tasks:
            time.sleep(0.02)

    def interrupt(self, samples, rate):
        """Play this at once and drop the rest of the current answer."""
        with self._play_lock:
            self._cut.set()
            self.output.play(samples, rate)

    def stop(self):
        """Stop what is being played and drop the rest of the current answer."""
        with self._play_lock:
            self._cut.set()
            self.output.stop()

    def drop(self):
        """Keep the rest of the current answer from being played."""
        self._cut.set()

    def _worker(self, work, source):
        while True:
            item = source.get()
            try:
                work(item)
            except Exception as error:  # a lost sentence must not end the chat
                print(f"\n      (소리를 내지 못했습니다: {error})", flush=True)
            finally:
                source.task_done()

    def _make_sound(self, text):
        if self._cut.is_set():
            return
        samples, rate = self.synthesize(text)
        if len(samples):
            self._sounds.put((samples, rate))

    def _play(self, sound):
        samples, rate = sound
        if not self.first_sound and not self._cut.is_set() and not self.may_start():
            self.drop()
        with self._play_lock:
            if self._cut.is_set():
                return
            self.on_play()
            self.first_sound = self.first_sound or time.perf_counter()
            self.output.play(samples, rate)
        self.output.wait(self._cut)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("text")
    parser.add_argument("-v", "--voice", default=DEFAULT_VOICE, choices=VOICES)
    args = parser.parse_args()
    speaker = Speaker(args.voice)
    speaker.feed(args.text)
    speaker.finish()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit()
