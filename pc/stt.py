"""Turn a WAV recording into text with a local Whisper model.

Usage, from the project root:
    pc/.venv/Scripts/python pc/stt.py [recording.wav]

Without a file it uses the newest recording of tests/mic_record. The first
run downloads the model (about 1.6 GB) into pc/models.
"""

import argparse
import os
import sys
import time
from pathlib import Path

PC_DIR = Path(__file__).resolve().parent
MODELS_DIR = PC_DIR / "models"
RECORDINGS_DIR = PC_DIR.parent / "tests" / "mic_record" / "recordings"

# Keep every download inside the project; must be set before the import below.
os.environ.setdefault("HF_HOME", str(MODELS_DIR / ".huggingface"))

from faster_whisper import WhisperModel, download_model  # noqa: E402


def load_model(name):
    path = MODELS_DIR / f"whisper-{name}"
    if not (path / "model.bin").exists():
        print(f"모델을 내려받습니다: {path}", flush=True)
        download_model(name, output_dir=str(path))
    # CPU only: this library does not support AMD GPUs.
    threads = max(1, (os.cpu_count() or 8) // 2)  # physical cores
    return WhisperModel(str(path), device="cpu", compute_type="int8", cpu_threads=threads)


def transcribe(model, sound, language="ko", prompt=None, once=False):
    """sound: path of a WAV file, or 16 kHz samples from -1 to 1.

    prompt: text that might have come just before, to show how names are spelled.
    once: do not try again, up to five times, when the text looks doubtful.
    """
    if isinstance(sound, Path):
        sound = str(sound)
    # The voice filter drops silence, where Whisper tends to invent sentences.
    segments, _ = model.transcribe(sound, language=language, vad_filter=True,
                                   initial_prompt=prompt,
                                   temperature=0 if once else (0, 0.2, 0.4, 0.6, 0.8, 1))
    return " ".join(segment.text.strip() for segment in segments)


def newest_recording():
    files = sorted(RECORDINGS_DIR.glob("*.wav"), key=lambda p: p.stat().st_mtime)
    if not files:
        sys.exit("녹음 파일이 없습니다. 먼저 tests/mic_record/record.py로 녹음하세요.")
    return files[-1]


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("wav", nargs="?", type=Path, help="default: newest recording")
    parser.add_argument("-m", "--model", default="large-v3-turbo")
    args = parser.parse_args()
    wav = args.wav or newest_recording()
    if not wav.exists():
        sys.exit(f"파일이 없습니다: {wav}")

    start = time.perf_counter()
    model = load_model(args.model)
    loaded = time.perf_counter()
    text = transcribe(model, wav)
    done = time.perf_counter()

    print(f"파일: {wav}")
    print(f"결과: {text or '(말소리를 찾지 못했습니다)'}")
    print(f"모델 준비 {loaded - start:.1f}초, 변환 {done - loaded:.1f}초")


if __name__ == "__main__":
    main()
