"""Turnip's brain for the robot: listens through it and answers.

Usage, from the project root:
    pc/.venv/Scripts/python pc/server.py

The robot finds this PC by itself, on the home Wi-Fi or from elsewhere through
Tailscale (docs/parts-and-roadmap.md). While this runs, the PC does not go to
sleep. Call Turnip by its name, together with what you want to say or alone, or
press the record button of the remote; the answer comes from the robot's
speaker. Pressing the button while speaking gets the answer at once. After an
answer Turnip keeps listening for a moment, so a conversation needs only one
call.

To notice its name this PC turns everything the robot hears into text. What was
not said to Turnip is thrown away at once, without printing it. What was said to
Turnip is kept in pc/memory (see memory.py) and sent nowhere else.

How the two talk (port 47800):
    The robot broadcasts "turnip?" over UDP and this PC replies "turnip!".
    The robot then opens a TCP connection. Every message on it is a type
    (1 letter), a length (2 bytes, little endian) and that many bytes.

    First each shows that it has the same key, main/link.key, without telling it
    (HMAC-SHA256), or anyone on the same Wi-Fi could pass for the other:
        from the robot   H  16 random bytes
        to the robot     H  16 random bytes and the HMAC of "pc" + both
        from the robot   H  the HMAC of "robot" + both
    Then:
        from the robot   T  the talk button was pressed
                         A  sound: 16-bit mono samples at 16 kHz
                         Q  quick tool mode started (1) or ended (0)
                         E  the sound with this number has been played
        to the robot     S  what to do: i(dle), w(ait for its name),
                            l(isten), t(hink), s(peak). It sends sound in
                            w, l and t
                         V  a piece of Turnip's voice: 16-bit mono samples
                            at 32 kHz, sent faster than they are played
                         E  the voice ends here; its number, 1 to 255
                         X  stop the voice and forget the rest of it
                         F  a piece of what to say once this PC is gone,
                            like V; an empty one after the last piece
                         O  open quick tool mode: nothing for its menu, or
                            the letter of a tool to start and data for it:
                            l  lottery, 7 numbers with the bonus last
                         L  volume one step up (1) or down (0); the robot says
                            so by itself. An E after it tells when that is over
        both ways        P  still here, every second
"""

import argparse
import ctypes
import hashlib
import hmac
import queue
import random
import re
import secrets
import socket
import struct
import sys
import threading
import time
from pathlib import Path

import numpy as np

import chat
import stt
import tts
from memory import Memory
from faster_whisper.vad import VadOptions, get_speech_timestamps

PORT = 47800
KEY_FILE = Path(__file__).resolve().parent.parent / "main" / "link.key"
RATE = 16000
VOICE_RATE = 32000  # the same as in main/voice.h, where it says what is possible
VOICE_PIECE = 1024  # bytes, the most that the robot takes at once
VOICE_LATE = 5  # seconds after which the robot must have played a sound
LOST_AFTER = 6  # seconds without a word from the robot
GREETING_LIMIT = 5  # seconds for a new connection to show that it is the robot
ERROR_REST = 1  # seconds after an error, so that a lasting one does not keep the PC busy

FIRST_WAIT = 8    # seconds to wait for someone to start speaking
FOLLOW_WAIT = 5   # the same, after an answer
END_SILENCE = 1.2  # seconds of silence that end what someone says; people pause up to 0.9
MAX_TURN = 30     # seconds from starting to listen until Turnip answers what it has heard
CALL_SILENCE = 0.5  # the same while waiting for the name, which is said in one go
LISTEN_SHOWN = 0.6  # seconds, at least, for which the face shows that Turnip listens
CHECK_CALL = 15   # seconds of talk after which to look for the name without waiting for its end
CALL_OVERLAP = 2  # seconds of it looked at again, as the name may be cut in two
CHECK_EVERY = 0.2
CHECK_LAST = 4    # seconds of sound looked at each time
PADDING = 0.3     # seconds kept around the speech

# In a conversation, quieter speech is not meant for Turnip. It is compared with
# the loudest 32 ms, on the scale of main/wake.c: a normal voice at 50 cm has
# 120000 to 170000, and half of that at twice the distance.
MIN_LOUDNESS = 50000
LOUDNESS = 1 << 20  # what a loudness of 1.0 in the received sound is on that scale
LOUD_BLOCK = 512    # samples in 32 ms
NEAR_LOUD = 0.5     # seconds around loud speech in which quieter speech belongs to it

# Ways in which speech recognition writes "턴입" and "턴입아". Forms with a
# particle, such as "턴입이", are left out: they talk about Turnip, not to it.
NAME = r"(?:턴입|턴닙|턴잎|터닙|터입|터니|터님|[Tt]urnip)(?:\s?(?:아|야|바|봐))?"
# What may have been the name. It is then heard once more with CALLS in mind,
# which helps, but alone would turn mere noise into "턴입".
LIKE_NAME = r"(?:[터턴토톤텀탄]|더[니닙])"
MAYBE_NAME = re.compile(rf"(?:^|[.,!?~]\s*){LIKE_NAME}|(?:^|\s){LIKE_NAME}\w{{0,2}}(?:$|[.,!?~])")
CALLS = "일어나, 턴입. 턴입, 뭐 해? 안녕, 턴입."
# Words that may come before the name without a pause.
BEFORE_NAME = r"(?:야|어이|이봐|헤이|저기|자|안녕|일어나|뭐\s?해)"
ONLY_NAME = re.compile(r"\W*(?:(?:턴입|야|어이|이봐|헤이|저기|자)(?:\W+|$))+")
CALL = re.compile(rf"^(?P<before>(?:{BEFORE_NAME}\s+)*){NAME}(?=\s|$)|(?<=\s){NAME}$")

# Said when quick tool mode starts and ends.
TOOLS_START = "빠른 도구 사용 모드로 전환합니다."
TOOLS_END = "빠른 도구 사용 모드 종료합니다."
# Said when the robot connects.
SERVER_FOUND = "서버 신호가 감지되었습니다. 오프라인 모드를 해제합니다."
# Said by the robot alone when it loses this server, so it gets it in advance.
SERVER_LOST = "서버 통신 감지 실패. 오프라인 모드로 전환합니다."


def for_robot(samples, rate):
    """Return the sound the way the robot plays it."""
    count = round(len(samples) * VOICE_RATE / rate)
    # Leaves out what is too high for the lower rate instead of distorting it.
    spectrum = np.fft.rfft(samples)[:count // 2 + 1]
    sound = np.fft.irfft(spectrum, count) * (count / len(samples))
    return np.clip(sound, -32768, 32767).astype("<i2").tobytes()


class RobotSpeaker:
    """Where Turnip's voice comes out: the speaker of the robot. See tts.PcSpeakers."""

    def __init__(self, robot):
        self._robot = robot
        self._lock = threading.Lock()
        self._number = 0  # of the newest sound
        self._over = threading.Event()  # it has been played, or will not be
        self._latest = 0  # when it must be over

    def play(self, samples, rate):
        sound = for_robot(samples, rate)
        with self._lock:
            number = self._next()
            self._over.clear()
            self._latest = time.perf_counter() + len(samples) / rate + VOICE_LATE
        # In the background, so that it can be stopped before all of it is sent.
        threading.Thread(target=self._send, args=(number, sound), daemon=True).start()

    def stop(self):
        with self._lock:
            self._next()

    def wait(self, cut):
        while (self._robot.alive and not self._over.is_set() and not cut.is_set()
               and time.perf_counter() < self._latest):
            self._over.wait(0.02)

    def ended(self, number):
        """The robot has played this sound to its end."""
        with self._lock:
            if number == self._number:
                self._over.set()

    def change_volume(self, step):
        """Have the robot change its volume and say so; wait() works for this, too."""
        with self._lock:
            number = self._next()
            self._over.clear()
            self._latest = time.perf_counter() + VOICE_LATE
            self._robot.send(b"L", bytes([step > 0]))
            self._robot.send(b"E", bytes([number]))

    def _next(self):
        """End the current sound and return the number for another."""
        self._number = self._number % 255 + 1
        self._over.set()
        self._robot.send(b"X")
        return self._number

    def _send(self, number, sound):
        pieces = [(b"V", sound[start:start + VOICE_PIECE])
                  for start in range(0, len(sound), VOICE_PIECE)]
        for kind, data in pieces + [(b"E", bytes([number]))]:
            with self._lock:
                if number != self._number:
                    return
                self._robot.send(kind, data)


def link_key():
    """Return the key that the robot has, too. Whichever is built or run first makes it."""
    try:
        with open(KEY_FILE, "xb") as file:
            file.write(secrets.token_bytes(32))
        print("로봇과 함께 쓸 새 키를 만들었습니다. .\\flash로 로봇에도 넣어야 연결됩니다.", flush=True)
    except FileExistsError:
        pass
    key = KEY_FILE.read_bytes()
    if len(key) != 32:
        sys.exit(f"키가 잘못되었습니다. 지우고 다시 실행한 뒤 .\\flash 하세요: {KEY_FILE}")
    return key


def read_exactly(connection, count, until=None):
    """Return that many bytes. until: when to give up, in time.monotonic()."""
    data = b""
    while len(data) < count:
        if until is not None:
            connection.settimeout(max(0.001, until - time.monotonic()))
        part = connection.recv(count - len(data))
        if not part:
            raise ConnectionError
        data += part
    return data


def is_robot(connection, key):
    """Return whether the other side has the key, after showing it that this one does."""
    until = time.monotonic() + GREETING_LIMIT

    def hear(length):
        if read_exactly(connection, 3, until) != struct.pack("<cH", b"H", length):
            raise ConnectionError
        return read_exactly(connection, length, until)

    def proof(who):
        return hmac.digest(key, who + both, hashlib.sha256)

    try:
        theirs, ours = hear(16), secrets.token_bytes(16)
        both = theirs + ours
        answer = ours + proof(b"pc")
        connection.sendall(struct.pack("<cH", b"H", len(answer)) + answer)
        return hmac.compare_digest(hear(32), proof(b"robot"))
    except OSError:  # includes timeouts and closed connections
        return False


class Robot:
    """One connection to the robot."""

    def __init__(self, connection):
        self.connection = connection
        self.alive = True
        self.talk = threading.Event()
        self.interrupted = threading.Event()  # stop the conversation, see friend_mode()
        self.on_tools = lambda active: None  # called when quick tool mode changes
        self.to_open = None  # for open_tools(), once Turnip has finished speaking
        self.volume_step = None  # the same for change_volume(): 1 or -1
        self._opened_tool = False
        self._tools = False  # it is in quick tool mode
        self.sound = queue.Queue()
        self.speaker = RobotSpeaker(self)
        self._lock = threading.Lock()
        connection.settimeout(LOST_AFTER)
        connection.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        # Little may wait here, or stopping the voice would come late.
        connection.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 16 * 1024)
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

    def friend_mode(self):
        """Return whether there may be a conversation, and allow one if so."""
        self.interrupted.clear()
        if self._tools:
            self.interrupted.set()
        return not self._tools

    def open_tools(self):
        """Do what to_open says: b"" is the menu, anything else starts a tool."""
        request, self.to_open = self.to_open, None
        if request is None or self.interrupted.is_set():
            return
        # Turnip has just said what comes now, so a tool needs no notice. When the
        # tool ends, the face simply comes back.
        self._opened_tool = request != b""
        self.send(b"O", request)

    def change_volume(self):
        """Do what volume_step says, and wait until the robot has said so."""
        step, self.volume_step = self.volume_step, None
        if step is None or self.interrupted.is_set():
            return
        self.show(b"s")
        self.speaker.change_volume(step)
        self.speaker.wait(self.interrupted)

    def keep_farewell(self, sound):
        """Give the robot what to say once this PC is gone."""
        for start in range(0, len(sound), VOICE_PIECE):
            self.send(b"F", sound[start:start + VOICE_PIECE])
        self.send(b"F")

    def close(self):
        self.alive = False
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.connection.close()

    def _receive(self):
        try:
            while self.alive:
                kind, length = struct.unpack("<cH", read_exactly(self.connection, 3))
                data = read_exactly(self.connection, length)
                if kind == b"A":
                    self.sound.put(np.frombuffer(data[:length // 2 * 2], "<i2"))
                elif kind == b"T":
                    self.talk.set()
                elif kind == b"E" and length == 1:
                    self.speaker.ended(data[0])
                elif kind == b"Q":
                    self._tools = data == b"\1"
                    if self._tools:
                        self.interrupted.set()
                        self.talk.clear()
                        self.to_open = self.volume_step = None
                        self.show(b"i")
                    if not self._opened_tool:
                        self.on_tools(data == b"\1")
                    if not self._tools:
                        self._opened_tool = False
        except OSError:  # includes timeouts and closed connections
            pass
        self.close()

    def _keep_alive(self):
        while self.alive:
            self.send(b"P")
            time.sleep(1)


class Door:
    """Lets the robot find this PC and connect. Only its newest connection counts."""

    def __init__(self, key, port=PORT):
        self.robot = None
        self._key = key
        self._refused = False
        self._lock = threading.Lock()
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
            # In the background, so that a stranger who says nothing keeps nobody waiting.
            threading.Thread(target=self._check, args=(connection,), daemon=True).start()

    def _check(self, connection):
        if not is_robot(connection, self._key):
            connection.close()
            if not self._refused:
                self._refused = True
                print("키가 다른 기기의 접속을 거절했습니다. 턴입이 연결되지 않으면 "
                      ".\\flash로 펌웨어를 다시 올리세요.", flush=True)
            return
        with self._lock:
            if self.robot:
                self.robot.close()
            self.robot = Robot(connection)
            self._arrived.set()

    def wait_for_robot(self):
        while not self._arrived.wait(0.5):  # short waits, so that Ctrl+C works
            pass
        self._arrived.clear()
        return self.robot


def loudness_of(sound):
    """Return the loudness of each 32 ms, on the scale of MIN_LOUDNESS."""
    blocks = sound[:len(sound) // LOUD_BLOCK * LOUD_BLOCK].reshape(-1, LOUD_BLOCK)
    return np.sqrt((blocks ** 2).mean(axis=1)) * LOUDNESS


def find_speech(sound, level, min_loudness=0):
    """Return (start, end) of the speech in seconds, or None.

    level: the loudest sample around; the sound may be only a part of it.
    min_loudness: leave out speech that is quieter and not next to louder speech.
    """
    # The robot sends quiet sound, and the detector is used to louder voices.
    options = VadOptions(min_silence_duration_ms=100, speech_pad_ms=0,
                         min_speech_duration_ms=200)
    louder = (sound * (0.6 / max(level, 0.02))).astype(np.float32)
    parts = [(part["start"] / RATE, part["end"] / RATE)
             for part in get_speech_timestamps(louder, options)]
    if min_loudness:
        loud = np.flatnonzero(loudness_of(sound) >= min_loudness) * LOUD_BLOCK / RATE
        kept = []
        for start, end in parts:
            near = loud[(loud > start - NEAR_LOUD) & (loud < end + NEAR_LOUD)]
            if len(near):
                kept.append((max(start, near[0] - NEAR_LOUD), min(end, near[-1] + NEAR_LOUD)))
        parts = kept
    return (parts[0][0], parts[-1][1]) if parts else None


class Ear:
    """What the robot has heard since forget(), and where in it someone speaks.

    All times are in seconds of sound.
    """

    def __init__(self, robot):
        self.robot = robot
        self.min_loudness = 0  # of speech that counts
        self.end_silence = END_SILENCE
        self.forget()

    def forget(self):
        while not self.robot.sound.empty():
            self.robot.sound.get()
        self._keep(0)

    def _keep(self, seconds):
        """Keep only this much of the sound, as if nobody had spoken in it."""
        kept = round(seconds * RATE)
        self.sound = self.sound[-kept:] if kept else np.zeros(0, np.float32)
        self.start = self.end = None  # of the speech

    @property
    def length(self):
        return len(self.sound) / RATE

    @property
    def spoken(self):
        return self.length - self.start if self.start is not None else 0

    @property
    def finished(self):
        """Whether someone has spoken and then stopped."""
        return self.start is not None and self.length - self.end > self.end_silence

    @property
    def behind(self):
        """Whether there is more to hear without waiting for it."""
        return self.robot.sound.qsize() * LOUD_BLOCK >= CHECK_EVERY * RATE

    @property
    def loudness(self):
        """Of the speech, or of what was too quiet to count as such; 0 without any."""
        speech = (self.start, self.end)
        if self.start is None and len(self.sound):
            speech = find_speech(self.sound, np.abs(self.sound).max())
        if not speech or speech[0] is None:
            return 0
        start, end = (round(seconds * RATE) for seconds in speech)
        return loudness_of(self.sound[start:end]).max(initial=0)

    def hear(self):
        """Wait for the next CHECK_EVERY seconds of sound."""
        blocks, missing = [], round(CHECK_EVERY * RATE)
        while missing > 0:
            try:
                block = self.robot.sound.get(timeout=2 * CHECK_EVERY)
            except queue.Empty:  # the robot sends nothing: silence
                block = np.zeros(missing, np.int16)
            blocks.append(block.astype(np.float32) / 32768)
            missing -= len(block)
        self.sound = np.concatenate([self.sound, *blocks])
        skipped = max(0, len(self.sound) - round(CHECK_LAST * RATE))
        speech = find_speech(self.sound[skipped:], np.abs(self.sound).max(), self.min_loudness)
        if speech:
            if self.start is None:
                self.start = skipped / RATE + speech[0]
            self.end = max(self.end or 0, skipped / RATE + speech[1])
        elif self.start is None and self.length > 2 * CHECK_LAST:
            self._keep(CHECK_LAST)

    def speech(self):
        """Return what was said, at an even loudness."""
        start = max(0, round((self.start - PADDING) * RATE))
        said = self.sound[start:round((self.end + PADDING) * RATE)]
        return said / max(np.abs(said).max(), 1e-4) * 0.7

    def drop_speech(self, overlap=0):
        """Forget what was said, except its last seconds (overlap) and what came after it."""
        self._keep(max(0, self.length - self.end - PADDING) + overlap)


def find_call(text):
    """Return the text with the name spelled right if it calls Turnip, or None.

    It does when the name stands alone, first or last in a part of a sentence:
    "일어나, 턴입", "턴입, 뭐 해?", but not "어제 턴입이 넘어졌어".
    """
    parts = re.split(r"([.,!?~]+\s*)", text)
    called = False
    for i in range(0, len(parts), 2):
        parts[i], count = CALL.subn(lambda m: (m["before"] or "") + "턴입", parts[i].strip())
        called |= count > 0
    return "".join(parts) if called else None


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

    def louder():
        robot.volume_step = 1
        return None, "볼륨을 한 단계 키웠다."

    def quieter():
        robot.volume_step = -1
        return None, "볼륨을 한 단계 줄였다."

    return [
        chat.Tool("볼륨 키우기",
                  "로봇의 목소리를 한 단계 크게 한다. "
                  "예: 볼륨 키워줘, 소리 좀 높여줘, 목소리가 작아서 안 들려, 더 크게 말해줘",
                  louder),
        chat.Tool("볼륨 줄이기",
                  "로봇의 목소리를 한 단계 작게 한다. "
                  "예: 볼륨 줄여줘, 소리 좀 낮춰줘, 목소리가 너무 커, 조용히 말해줘",
                  quieter),
        chat.Tool("빠른 도구 모드 열기",
                  "화면을 빠른 도구 사용 모드(도구 메뉴)로 바꾼다. "
                  "예: 빠른 도구 모드로 가줘, 도구 메뉴 열어줘",
                  open_menu),
        chat.Tool("로또 추첨",
                  "로또 번호를 무작위로 뽑아 화면에 보여 준다. "
                  "예: 로또 추첨해줘, 로또 번호 추천해줘, 로또 도구 열어줘",
                  draw_lottery),
    ]


def hear_call(whisper, sound, unwanted=lambda: False):
    """Return what is said in the sound if it calls Turnip, or None.

    unwanted: tells whether the answer is no longer needed.
    """
    text = stt.transcribe(whisper, sound, once=True)
    call = find_call(text)
    if call or not MAYBE_NAME.search(text) or unwanted():
        return call
    call = find_call(stt.transcribe(whisper, sound, prompt=CALLS, once=True))
    # Noise becomes the name again and again.
    return call if call and call.count("턴입") == 1 else None


class CallCheck(threading.Thread):
    """Runs hear_call(), so that the button works meanwhile."""

    def __init__(self, whisper, sound, unwanted):
        super().__init__(daemon=True)
        self.text = self.error = None
        self._work = lambda: hear_call(whisper, sound, unwanted)
        self.start()

    def run(self):
        try:
            self.text = self._work()
        except Exception as error:
            self.error = error


def wait_for_call(robot, ear, whisper):
    """Return what someone says to Turnip by its name, or None without a call.

    They may still be speaking then.
    """
    def stopped():
        return not robot.alive or robot.interrupted.is_set() or robot.talk.is_set()

    ear.min_loudness = 0  # hear the name from afar, too
    ear.end_silence = CALL_SILENCE
    ear.forget()
    robot.show(b"w")
    while not stopped():
        ear.hear()
        # A check takes longer than many a sentence, so the next one covers all that
        # was said meanwhile, or it would fall behind while people talk.
        if ear.spoken < CHECK_CALL and (ear.behind or not ear.finished):
            continue
        check = CallCheck(whisper, ear.speech(), stopped)
        while check.is_alive() and not stopped():
            check.join(0.02)
        if check.error:
            raise check.error
        if check.text:
            return check.text
        ear.drop_speech(0 if ear.finished else CALL_OVERLAP)
    return None


class Answer(threading.Thread):
    """Works out an answer and speaks it, unless it is cancelled before that."""

    def __init__(self, robot, whisper, turnip, speaker, ear, text, before):
        """ear: has heard what to answer.
        text: what that is, if already known.
        before: the cancelled answer that this one replaces, or None.
        """
        super().__init__(daemon=True)
        self.robot = robot
        self.whisper = whisper
        self.turnip = turnip
        self.speaker = speaker
        self.sound = ear.speech()
        self.loudness = ear.loudness
        self.text = text
        self.begun = False  # Turnip speaks, so it is too late to cancel
        self.error = None
        self._before = before
        self._saved = None
        self._cancelled = False
        self._lock = threading.Lock()
        self.start()

    def cancel(self):
        """Return False if it is too late."""
        with self._lock:
            self._cancelled = not self.begun
        if self._cancelled:
            self.speaker.drop()
        return self._cancelled

    def show_thinking(self):
        with self._lock:  # or it might come after the face that speaks
            if not self.begun:
                self.robot.show(b"t")

    def _begin(self):
        with self._lock:
            if not self.begun and not self._cancelled and not self.robot.interrupted.is_set():
                self.begun = True
                print(f"나: {self.text}", flush=True)
        return self.begun

    def run(self):
        try:
            if self._before:
                self._before.join()  # it uses the same models
                self._before = None
            self._answer()
        except Exception as error:
            self.speaker.drop()
            self.robot.to_open = self.robot.volume_step = None
            if self._saved:  # or a question without an answer would stay in the talk
                self.turnip.restore(self._saved)
            self.error = error

    def _answer(self):
        start = time.perf_counter()
        if self.text is None and not self._cancelled:
            text = stt.transcribe(self.whisper, self.sound)
            self.text = find_call(text) or text
        heard = time.perf_counter()
        if self._cancelled or not self.text:
            return
        self._saved = self.turnip.save()
        self.speaker.may_start = self._begin
        self.speaker.on_play = lambda: self.robot.show(b"s")
        self.speaker.start()
        answer = ""
        reply = self.turnip.reply(self.text)
        for piece in reply:
            if self._cancelled:
                reply.close()  # stops the model
                break
            answer += piece
            self.speaker.feed(piece)
        self.speaker.finish()
        if not self._begin():  # it may have been an answer without words
            self.turnip.restore(self._saved)
            self.robot.to_open = self.robot.volume_step = None
            return
        times = f"소리 크기 {self.loudness:.0f}, 받아쓰기 {heard - start:.1f}초"
        if self.speaker.first_sound:
            times += f", 첫 소리 {self.speaker.first_sound - start:.1f}초"
        print(f"턴입: {answer.strip()}\n      ({times})", flush=True)
        chat.print_notes(self.turnip)
        self.turnip.remember_exchange()


def goes_on(robot, ear, answer, until):
    """Listen until Turnip begins to answer; return whether someone spoke again.

    until: when to stop listening in any case. The talk button does so, too.
    """
    said_until = ear.end
    while answer.is_alive() and not answer.begun and not robot.interrupted.is_set():
        if time.monotonic() > until or robot.talk.is_set():
            answer.join(CHECK_EVERY)
            continue
        ear.hear()
        if ear.end > said_until + END_SILENCE / 2:
            return answer.cancel()
    return False


def converse(robot, ear, whisper, turnip, speaker, text=None):
    """Talk until nobody answers any more or the robot has something else to do.

    text: what the ear has already heard, if Turnip was called by its name.
    """
    turnip.begin_conversation()
    speaker.stop()  # or the microphone would hear a notice
    turnip.tools = {tool.name: tool for tool in tools_for(robot)}
    robot.to_open = robot.volume_step = None
    ear.min_loudness = MIN_LOUDNESS
    ear.end_silence = END_SILENCE
    wait = FIRST_WAIT
    answer = None
    begun = time.monotonic()  # to listen
    until = begun + MAX_TURN
    robot.show(b"l")
    if text is None:
        ear.forget()
    elif ONLY_NAME.fullmatch(text):
        ear.drop_speech()  # what comes next matters, and may have begun already
        text = None
    else:
        said_until = ear.end
        while ear.behind:
            ear.hear()
        if not ear.finished or ear.end > said_until + END_SILENCE / 2:
            text = None  # there is more to it
    while robot.alive and not robot.interrupted.is_set():
        if robot.talk.is_set():
            robot.talk.clear()
            if ear.start is not None:  # or there would be nothing to answer
                ear.hear()  # the last word
                until = 0
        # In a noisy place someone always seems to be speaking.
        if not ear.finished and time.monotonic() < until:
            ear.hear()
            if ear.start is None and time.monotonic() - begun > wait:
                if ear.loudness:
                    print(f"(작은 말소리는 듣지 않았습니다: 크기 {ear.loudness:.0f}, "
                          f"기준 {MIN_LOUDNESS})", flush=True)
                break
            continue
        answer = Answer(robot, whisper, turnip, speaker, ear, text, before=answer)
        text = None
        answer.join(max(0, begun + LISTEN_SHOWN - time.monotonic()))
        answer.show_thinking()
        if goes_on(robot, ear, answer, until):
            robot.show(b"l")
            continue
        if robot.interrupted.is_set():
            answer.cancel()
        while answer.is_alive():  # join() alone would ignore Ctrl+C on Windows
            answer.join(0.1)
        if answer.error:
            raise answer.error
        if not answer.text:
            print("나: (알아듣지 못했습니다)", flush=True)
        if robot.to_open is not None:
            robot.open_tools()
            break  # quick tool mode has no conversation
        robot.change_volume()
        time.sleep(0.3)  # let the last word fade before listening again
        wait = FOLLOW_WAIT
        answer = None
        begun = time.monotonic()
        until = begun + MAX_TURN
        robot.talk.clear()  # pressed while Turnip was speaking
        ear.forget()
        robot.show(b"l")
    if answer:
        answer.cancel()
        while answer.is_alive():
            answer.join(0.1)
    turnip.end_conversation()
    robot.show(b"i")
    if not robot.interrupted.is_set():
        robot.talk.clear()


def talk_when_called(robot, ear, whisper, turnip, speaker, ollama):
    """Wait for someone to call Turnip and talk with them.

    An error ends only this conversation: nobody may be near to start this program again.
    """
    try:
        text = wait_for_call(robot, ear, whisper)
        if text or robot.talk.is_set():
            robot.talk.clear()
            converse(robot, ear, whisper, turnip, speaker, text)
    except Exception as error:
        # Only its kind: the rest might quote what was said.
        print(f"문제가 생겨 대화를 멈췄습니다. 다시 부르면 됩니다. ({type(error).__name__})",
              flush=True)
        speaker.stop()
        turnip.end_conversation()
        robot.talk.clear()
        robot.show(b"i")
        try:
            ollama.revive()
        except (RuntimeError, OSError):
            print("Ollama가 응답하지 않습니다. 계속 다시 시도합니다.", flush=True)
        time.sleep(ERROR_REST)


def stay_awake():
    """Keep Windows from going to sleep until this program ends. The screen may turn off."""
    ES_CONTINUOUS, ES_SYSTEM_REQUIRED = 0x80000000, 0x00000001
    ctypes.windll.kernel32.SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-v", "--voice", default=tts.DEFAULT_VOICE, choices=tts.VOICES)
    args = parser.parse_args()

    key = link_key()
    stay_awake()
    print("턴입의 두뇌를 준비합니다.", flush=True)
    whisper = stt.load_model("large-v3-turbo")
    speaker = tts.Speaker(args.voice)
    # Made in advance, to be heard the moment the screen changes.
    notices = {True: make_notice(speaker, TOOLS_START), False: make_notice(speaker, TOOLS_END)}
    greeting = make_notice(speaker, SERVER_FOUND)
    farewell = for_robot(*make_notice(speaker, SERVER_LOST))
    with chat.OllamaServer() as ollama:
        chat.ensure_model(chat.DEFAULT_MODEL)
        chat.ensure_model(chat.SEARCH_MODEL)
        memory = Memory(chat.embed, chat.SEARCH_MODEL, chat.ask)
        turnip = chat.Turnip(chat.DEFAULT_MODEL, memory=memory)
        turnip.warm_up()
        memory.end()  # catches up on what was left when the server was last closed
        try:
            door = Door(key)
        except OSError as error:
            sys.exit(f"포트 {PORT}을 열지 못했습니다. 이미 실행 중인지 확인하세요. ({error})")
        print("로봇을 기다립니다. 끝내려면 Ctrl+C를 누르세요.", flush=True)
        while True:
            robot = door.wait_for_robot()
            robot.on_tools = lambda active: speaker.interrupt(*notices[active])
            print("로봇이 연결됐습니다. \"턴입\"이라고 부르거나 리모컨의 녹음 버튼을 누르세요.",
                  flush=True)
            robot.show(b"i")
            speaker.output = robot.speaker
            speaker.interrupt(*greeting)
            threading.Thread(target=robot.keep_farewell, args=(farewell,), daemon=True).start()
            ear = Ear(robot)
            while robot.alive:
                if not robot.friend_mode():
                    time.sleep(0.1)
                    continue
                talk_when_called(robot, ear, whisper, turnip, speaker, ollama)
            print("로봇과 연결이 끊겼습니다. 다시 기다립니다.", flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print()
