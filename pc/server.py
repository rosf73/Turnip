"""Turnip's brain for the robot: listens through it and answers.

Usage, from the project root:
    pc/.venv/Scripts/python pc/server.py

The robot finds this PC on the home Wi-Fi by itself. Press the record button
of the remote and speak; the answer comes from the PC speakers. After an
answer Turnip keeps listening for a moment, so a conversation needs only one
press. Nothing that is said is stored or sent anywhere else.

How the two talk (port 47800):
    The robot broadcasts "turnip?" over UDP and this PC replies "turnip!".
    The robot then opens a TCP connection. Every message on it is a type
    (1 letter), a length (2 bytes, little endian) and that many bytes:
        from the robot   T  the talk button was pressed
                         A  sound: 16-bit mono samples at 16 kHz
        to the robot     S  what to do: i(dle), l(isten), t(hink), s(peak)
                         M  how far to open the mouth: one byte, 0 to 10
        both ways        P  still here, every second
"""

import argparse
import queue
import socket
import struct
import sys
import threading
import time

import numpy as np

import chat
import stt
import tts
from faster_whisper.vad import VadOptions, get_speech_timestamps

PORT = 47800
RATE = 16000
LOST_AFTER = 6  # seconds without a word from the robot

FIRST_WAIT = 8    # seconds to wait for someone to start speaking
FOLLOW_WAIT = 5   # the same, after an answer
END_SILENCE = 1.2  # seconds of silence that end what someone says; people pause up to 0.9
MAX_SPEECH = 15   # seconds
CHECK_EVERY = 0.2
PADDING = 0.3     # seconds kept around the speech

MOUTH_STEP = 0.06     # seconds
MOUTH_FULL_RMS = 6000  # loudness of Turnip's voice that opens the mouth fully


class Robot:
    """One connection to the robot."""

    def __init__(self, connection):
        self.connection = connection
        self.alive = True
        self.talk = threading.Event()
        self.sound = queue.Queue()
        self._lock = threading.Lock()
        connection.settimeout(LOST_AFTER)
        connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        threading.Thread(target=self._receive, daemon=True).start()
        threading.Thread(target=self._keep_alive, daemon=True).start()

    def send(self, kind, data=b""):
        try:
            with self._lock:
                self.connection.sendall(kind + struct.pack("<H", len(data)) + data)
        except OSError:
            self.close()

    def show(self, state):
        self.send(b"S", state)

    def close(self):
        self.alive = False
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.connection.close()

    def _read(self, count):
        data = b""
        while len(data) < count:
            part = self.connection.recv(count - len(data))
            if not part:
                raise ConnectionError
            data += part
        return data

    def _receive(self):
        try:
            while self.alive:
                kind, length = struct.unpack("<cH", self._read(3))
                data = self._read(length)
                if kind == b"A":
                    self.sound.put(np.frombuffer(data[:length // 2 * 2], "<i2"))
                elif kind == b"T":
                    self.talk.set()
        except OSError:  # includes timeouts and closed connections
            pass
        self.close()

    def _keep_alive(self):
        while self.alive:
            self.send(b"P")
            time.sleep(1)


class Door:
    """Lets the robot find this PC and connect. Only the newest robot counts."""

    def __init__(self, port=PORT):
        self.robot = None
        self._arrived = threading.Event()
        self._udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self._tcp = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        for listener in (self._udp, self._tcp):
            # Windows would otherwise let a second server share the port.
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            listener.bind(("", port))
        self._tcp.listen()
        threading.Thread(target=self._answer_calls, daemon=True).start()
        threading.Thread(target=self._let_in, daemon=True).start()

    def _answer_calls(self):
        while True:
            try:
                data, sender = self._udp.recvfrom(64)
                if data == b"turnip?":
                    self._udp.sendto(b"turnip!", sender)
            except OSError:  # Windows reports an earlier reply nobody wanted
                pass

    def _let_in(self):
        while True:
            connection, _ = self._tcp.accept()
            if self.robot:
                self.robot.close()
            self.robot = Robot(connection)
            self._arrived.set()

    def wait_for_robot(self):
        while not self._arrived.wait(0.5):  # short waits, so that Ctrl+C works
            pass
        self._arrived.clear()
        return self.robot


def find_speech(sound):
    """Return (start, end) of the speech in seconds, or None."""
    # The robot sends quiet sound, and the detector is used to louder voices.
    level = np.abs(sound).max(initial=0)
    options = VadOptions(min_silence_duration_ms=100, speech_pad_ms=0,
                         min_speech_duration_ms=200)
    louder = (sound * (0.6 / max(level, 0.02))).astype(np.float32)
    parts = get_speech_timestamps(louder, options)
    return (parts[0]["start"] / RATE, parts[-1]["end"] / RATE) if parts else None


def listen(robot, wait):
    """Return what someone says as samples, or None if nobody speaks."""
    while not robot.sound.empty():  # left over from the last time
        robot.sound.get()
    robot.show(b"l")
    sound = np.zeros(0, np.float32)
    checked = 0
    quiet_since = time.monotonic()
    while robot.alive:
        try:
            block = robot.sound.get(timeout=0.5)
        except queue.Empty:
            if time.monotonic() - quiet_since > wait:
                return None  # the robot sends no sound at all
            continue
        quiet_since = time.monotonic()
        sound = np.concatenate([sound, block.astype(np.float32) / 32768])
        length = len(sound) / RATE
        if length - checked < CHECK_EVERY:
            continue
        checked = length
        speech = find_speech(sound)
        if speech is None:
            if length > wait:
                return None
        elif length - speech[1] > END_SILENCE or length - speech[0] > MAX_SPEECH:
            start = max(0, int((speech[0] - PADDING) * RATE))
            heard = sound[start:int((speech[1] + PADDING) * RATE)]
            return heard / max(np.abs(heard).max(), 1e-4) * 0.7
    return None


def move_mouth(robot, samples, rate):
    """Open and close the robot's mouth along with the sound being played."""
    step = int(rate * MOUTH_STEP)
    start = time.perf_counter()
    for number, position in enumerate(range(0, len(samples), step)):
        loudness = np.sqrt(np.mean(samples[position:position + step].astype(np.float32) ** 2))
        robot.send(b"M", bytes([min(10, round(loudness / MOUTH_FULL_RMS * 10))]))
        time.sleep(max(0, start + (number + 1) * MOUTH_STEP - time.perf_counter()))
    robot.send(b"M", b"\0")


def converse(robot, whisper, turnip, speaker):
    """Talk until nobody answers any more."""
    def on_play(samples, rate):
        robot.show(b"s")
        threading.Thread(target=move_mouth, args=(robot, samples, rate), daemon=True).start()

    speaker.on_play = on_play
    wait = FIRST_WAIT
    while robot.alive:
        sound = listen(robot, wait)
        if sound is None:
            break
        robot.show(b"t")
        start = time.perf_counter()
        text = stt.transcribe(whisper, sound)
        print(f"나: {text or '(알아듣지 못했습니다)'}\n"
              f"      (받아쓰기 {time.perf_counter() - start:.1f}초)", flush=True)
        if text:
            chat.say(turnip, text, speaker)
            time.sleep(0.3)  # let the last word fade before listening again
        wait = FOLLOW_WAIT
    robot.show(b"i")
    robot.talk.clear()


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-v", "--voice", default=tts.DEFAULT_VOICE, choices=tts.VOICES)
    args = parser.parse_args()

    print("턴입의 두뇌를 준비합니다.", flush=True)
    whisper = stt.load_model("large-v3-turbo")
    speaker = tts.Speaker(args.voice)
    with chat.ollama_server():
        chat.ensure_model(chat.DEFAULT_MODEL)
        chat.ensure_model(chat.SEARCH_MODEL)
        turnip = chat.Turnip(chat.DEFAULT_MODEL)
        turnip.warm_up()
        try:
            door = Door()
        except OSError as error:
            sys.exit(f"포트 {PORT}을 열지 못했습니다. 이미 실행 중인지 확인하세요. ({error})")
        print("로봇을 기다립니다. 끝내려면 Ctrl+C를 누르세요.", flush=True)
        while True:
            robot = door.wait_for_robot()
            print("로봇이 연결됐습니다. 리모컨의 녹음 버튼을 누르고 말하세요.", flush=True)
            robot.show(b"i")
            while robot.alive:
                if robot.talk.wait(0.5):
                    robot.talk.clear()
                    converse(robot, whisper, turnip, speaker)
            print("로봇과 연결이 끊겼습니다. 다시 기다립니다.", flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print()
