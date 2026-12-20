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
                         Q  quick tool mode started (1) or ended (0)
        to the robot     S  what to do: i(dle), l(isten), t(hink), s(peak)
                         M  how far to open the mouth: one byte, 0 to 10
                         O  open quick tool mode: nothing for its menu, or
                            the letter of a tool to start and data for it:
                            l  lottery, 7 numbers with the bonus last
        both ways        P  still here, every second
"""

import argparse
import queue
import random
import socket
import struct
import sys
import threading
import time

import numpy as np

import chat
import last_words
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

# Said when quick tool mode starts and ends.
TOOLS_START = "빠른 도구 사용 모드로 전환합니다."
TOOLS_END = "빠른 도구 사용 모드 종료합니다."
# Said when the robot connects.
SERVER_FOUND = "서버 신호가 감지되었습니다. 오프라인 모드를 해제합니다."
# Said when this server ends while the robot is connected.
SERVER_LOST = "서버 통신 감지 실패. 오프라인 모드로 전환합니다."

MOUTH_STEP = 0.06     # seconds
MOUTH_FULL_RMS = 6000  # loudness of Turnip's voice that opens the mouth fully


class Robot:
    """One connection to the robot."""

    def __init__(self, connection):
        self.connection = connection
        self.alive = True
        self.talk = threading.Event()
        self.interrupted = threading.Event()  # the robot wants no conversation now
        self.on_tools = lambda active: None  # called when quick tool mode changes
        self.to_open = None  # for open_tools(), once Turnip has finished speaking
        self._opened_tool = False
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
        if state == b"i" or not self.interrupted.is_set():
            self.send(b"S", state)

    def open_tools(self):
        """Do what to_open says: b"" is the menu, anything else starts a tool."""
        request, self.to_open = self.to_open, None
        if request is None or self.interrupted.is_set():
            return
        # Turnip has just said what comes now, so a tool needs no notice.
        self._opened_tool = request != b""
        self.send(b"O", request)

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
                    self.interrupted.clear()
                    self.talk.set()
                elif kind == b"Q":
                    if data == b"\1":
                        self.interrupted.set()
                        self.talk.clear()
                        self.to_open = None
                        self.show(b"i")
                    if not self._opened_tool:
                        self.on_tools(data == b"\1")
                    self._opened_tool = False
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
    while robot.alive and not robot.interrupted.is_set():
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
        if robot.interrupted.is_set():
            break
        loudness = np.sqrt(np.mean(samples[position:position + step].astype(np.float32) ** 2))
        robot.send(b"M", bytes([min(10, round(loudness / MOUTH_FULL_RMS * 10))]))
        time.sleep(max(0, start + (number + 1) * MOUTH_STEP - time.perf_counter()))
    robot.send(b"M", b"\0")


def make_notice(speaker, text):
    """Return (samples, rate) of the text without the silence before it."""
    samples, rate = speaker.synthesize(text)
    start = np.argmax(np.abs(samples.astype(np.int32)) > 300)
    return samples[max(0, start - rate // 50):], rate


def tools_for(robot):
    """What Turnip can do when asked to. The robot does it after the answer."""
    def open_menu():
        robot.to_open = b""
        return None, "빠른 도구 사용 모드로 바꿨다."

    def draw_lottery():
        numbers = random.SystemRandom().sample(range(1, 46), 7)
        robot.to_open = b"l" + bytes(numbers)
        return ("네 대답이 끝나면 화면에서 추첨이 시작된다. 추첨을 시작한다는 말만 네 말투로 한 문장 "
                "해라. 무슨 번호가 나올지는 너도 모르니 번호를 말하거나 추천하지 마라.",
                f"추첨이 끝났다. 나온 번호는 {', '.join(map(str, numbers[:6]))}이고 "
                f"보너스 번호는 {numbers[6]}이다.")

    return [
        chat.Tool("빠른 도구 모드 열기",
                  "화면을 빠른 도구 사용 모드(도구 메뉴)로 바꾼다. "
                  "예: 빠른 도구 모드로 가줘, 도구 메뉴 열어줘",
                  open_menu),
        chat.Tool("로또 추첨",
                  "로또 번호를 무작위로 뽑아 화면에 보여 준다. "
                  "예: 로또 추첨해줘, 로또 번호 추천해줘, 로또 도구 열어줘",
                  draw_lottery),
    ]


def converse(robot, whisper, turnip, speaker):
    """Talk until nobody answers any more or the robot has something else to do."""
    def on_play(samples, rate):
        robot.show(b"s")
        threading.Thread(target=move_mouth, args=(robot, samples, rate), daemon=True).start()

    speaker.on_play = on_play
    speaker.stop()  # or the microphone would hear a notice
    turnip.tools = {tool.name: tool for tool in tools_for(robot)}
    robot.to_open = None
    wait = FIRST_WAIT
    while robot.alive and not robot.interrupted.is_set():
        sound = listen(robot, wait)
        if sound is None:
            break
        robot.show(b"t")
        start = time.perf_counter()
        text = stt.transcribe(whisper, sound)
        print(f"나: {text or '(알아듣지 못했습니다)'}\n"
              f"      (받아쓰기 {time.perf_counter() - start:.1f}초)", flush=True)
        if text and not robot.interrupted.is_set():
            chat.say(turnip, text, speaker)
            if robot.to_open is not None:
                robot.open_tools()
                break  # quick tool mode has no conversation
            time.sleep(0.3)  # let the last word fade before listening again
        wait = FOLLOW_WAIT
    robot.show(b"i")
    if not robot.interrupted.is_set():
        robot.talk.clear()


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-v", "--voice", default=tts.DEFAULT_VOICE, choices=tts.VOICES)
    args = parser.parse_args()

    print("턴입의 두뇌를 준비합니다.", flush=True)
    whisper = stt.load_model("large-v3-turbo")
    speaker = tts.Speaker(args.voice)
    # Made in advance, to be heard the moment the screen changes.
    notices = {True: make_notice(speaker, TOOLS_START), False: make_notice(speaker, TOOLS_END)}
    greeting = make_notice(speaker, SERVER_FOUND)
    farewell = last_words.LastWords(tts.to_wav(*make_notice(speaker, SERVER_LOST)))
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
            robot.on_tools = lambda active: speaker.interrupt(*notices[active])
            print("로봇이 연결됐습니다. 리모컨의 녹음 버튼을 누르고 말하세요.", flush=True)
            robot.show(b"i")
            speaker.interrupt(*greeting)
            farewell.wanted(True)
            while robot.alive:
                if robot.talk.wait(0.5):
                    robot.talk.clear()
                    converse(robot, whisper, turnip, speaker)
            farewell.wanted(False)
            print("로봇과 연결이 끊겼습니다. 다시 기다립니다.", flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print()
