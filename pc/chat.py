"""Talk to Turnip through a local LLM (Ollama).

Usage, from the project root:
    pc/.venv/Scripts/python pc/chat.py            type messages
    pc/.venv/Scripts/python pc/chat.py -w         answer the newest recording
    pc/.venv/Scripts/python pc/chat.py -w a.wav   answer that recording
    pc/.venv/Scripts/python pc/chat.py -v F3      speak with another voice
    pc/.venv/Scripts/python pc/chat.py -q         answer in text only

Turnip's personality is in pc/persona.md, and the facts it can look up are in
pc/knowledge. What is said here is forgotten at the end; only the conversations with
the robot (server.py) go into its memory. The first run downloads the models (about 9 GB) into pc/models.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

from knowledge import Knowledge, Note
from memory import TOLD

PC_DIR = Path(__file__).resolve().parent
OLLAMA_DIR = PC_DIR / "ollama"
HOST = "127.0.0.1:11435"  # not Ollama's usual port, to stay clear of other installs
DEFAULT_MODEL = "gemma4:12b"
SEARCH_MODEL = "bge-m3:latest"  # finds notes by meaning
CONTEXT = 8192  # tokens; a different value would load the model again
KEEP_LOADED = "2h"  # after the last question, so that the next answer is quick
MAX_HISTORY = 20  # messages remembered besides the personality
SHORT_QUESTION = 12  # letters; shorter ones ("why?") are searched with the one before
# Left to itself, the model quotes in every answer.
SAYING_REST = 2  # answers without a saying after one that could use it
ASKS_SAYING = re.compile(r"논어|공자|옛말|명언")
ASKS_ABOUT_SAYING = re.compile(r"원문|한자로|무슨 (뜻|말|소리)|뭔 (뜻|말|소리)")
NEW_TALK = 30 * 60  # seconds of silence after which only the memory tells what was said before
SELF = "턴입"  # origin of notes about Turnip itself: it simply knows these
ASKS_ORIGIN = re.compile(r"출처|근거|누가 (그래|그랬|알려|말했)|어디서 (들었|들은|봤|본|알았|나온)"
                         r"|어디(에)? ?(나온|나오는|적힌)|누가 한 말|누구 말")


def request(path, body=None, timeout=300):
    data = None if body is None else json.dumps(body).encode()
    return urllib.request.urlopen(f"http://{HOST}{path}", data=data, timeout=timeout)


def server_ready():
    try:
        with request("/api/version", timeout=1):
            return True
    except (urllib.error.URLError, OSError):
        return False


class OllamaServer:
    """Uses the running server, or runs our own until the block ends."""

    def __init__(self):
        self._process = None  # our own

    def __enter__(self):
        try:
            self.revive()
        except RuntimeError as error:
            sys.exit(str(error))
        return self

    def __exit__(self, *_):
        self._stop()

    def revive(self):
        """Start our own server unless one answers. Raises RuntimeError if that fails."""
        if server_ready():
            return
        self._stop()
        exe = OLLAMA_DIR / "ollama.exe"
        if not exe.exists():
            raise RuntimeError(f"Ollama가 없습니다: {exe}\n"
                               "CLAUDE.md의 빌드 항목을 참고해 설치하세요.")
        home = OLLAMA_DIR / "home"
        home.mkdir(exist_ok=True)
        env = os.environ | {
            "OLLAMA_HOST": HOST,
            "OLLAMA_MODELS": str(PC_DIR / "models" / "ollama"),
            "OLLAMA_NO_CLOUD": "1",  # conversations must stay on this PC
            "USERPROFILE": str(home),  # Ollama keeps its settings here, not in the user folder
        }
        with open(OLLAMA_DIR / "server.log", "w", encoding="utf-8") as log:
            self._process = subprocess.Popen(
                [str(exe), "serve"], env=env, stdout=log, stderr=log,
                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        deadline = time.monotonic() + 30
        try:
            while not server_ready():
                if self._process.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError(f"Ollama를 시작하지 못했습니다. 기록: {log.name}")
                time.sleep(0.2)
        except BaseException:  # Ctrl+C, too, must not leave it running
            self._stop()
            raise

    def _stop(self):
        if self._process:
            # Also ends the model runner that the server started.
            subprocess.run(["taskkill", "/PID", str(self._process.pid), "/T", "/F"],
                           capture_output=True)
            self._process.wait()
            self._process = None


def ensure_model(model):
    with request("/api/tags") as response:
        if any(m["name"] == model for m in json.load(response)["models"]):
            return
    print(f"모델을 내려받습니다: {model}", flush=True)
    last = None
    with request("/api/pull", {"model": model}) as response:
        for line in response:
            status = json.loads(line)
            if "error" in status:
                sys.exit(f"모델을 받지 못했습니다: {status['error']}")
            if status.get("total"):
                percent = status.get("completed", 0) * 100 // status["total"] // 10 * 10
                if status["total"] > 1e8 and percent != last:
                    last = percent
                    print(f"  {percent}%", flush=True)


def embed(texts):
    with request("/api/embed", {"model": SEARCH_MODEL, "input": texts,
                                "keep_alive": KEEP_LOADED}) as response:
        return json.load(response)["embeddings"]


def ask(instructions, text, form, stopped=lambda: False):
    """Return the answer in the given form (a JSON schema), or None once stopped() is true."""
    body = {
        "model": DEFAULT_MODEL,
        "messages": [{"role": "system", "content": instructions},
                     {"role": "user", "content": text}],
        "think": False,
        "keep_alive": KEEP_LOADED,
        "format": form,
        "options": {"temperature": 0, "num_ctx": CONTEXT, "num_predict": 1000},
    }
    answer = ""
    if stopped():
        return None
    with request("/api/chat", body) as response:
        for line in response:
            if stopped():
                return None
            piece = json.loads(line)
            if "error" in piece:
                raise RuntimeError(piece["error"])
            answer += piece["message"]["content"]
    return json.loads(answer)


# Deciding this separately is far more reliable than offering the tools while
# Turnip answers: then it often only says that it does something.
CHOOSE_TOOL = """친구가 로봇에게 한 말을 보고, 로봇이 지금 실행할 기능을 고른다.

기능
{tools}
- 없음: 그 밖의 모든 말

규칙
- 친구가 그 기능을 지금 해 달라고 로봇에게 시킬 때만 기능을 고른다.
- 있었던 일, 다른 사람 이야기, 감상, 의견이나 정보를 묻는 말, 기능을 쓰는 방법을 묻는 말은 같은 낱말이 나와도 "없음"이다.
- [방금 실행한 기능]이 있고 친구가 한 번 더, 또, 다시 해 달라고 하면 그 기능을 고른다.
- 확실하지 않으면 "없음"이다."""
NO_TOOL = "없음"


@dataclass
class Tool:
    """Something Turnip can do when asked to.

    run() prepares it and returns two texts for the model: what is happening, to
    answer from now, and what happened, to remember for later questions. The
    first is None if Turnip should say nothing. The answer may still be thrown
    away, so run() must not do anything yet that cannot be undone.
    """
    name: str  # in Korean, the model chooses by it
    description: str
    run: Callable[[], tuple[str | None, str]]


class Turnip:
    def __init__(self, model, tools=(), memory=None):
        """memory: a memory.Memory, or None to forget everything in the end."""
        self.model = model
        self.memory = memory
        self._talked = 0  # when the last conversation ended
        self.tools = {tool.name: tool for tool in tools}
        self.knowledge = Knowledge(embed, SEARCH_MODEL)
        self.found = []  # notes used for the last answer: [(score, note)]
        self.recalled = []  # the same, from the memory
        self.last_tool = None  # name of the tool that the last answer used
        self.last_saying = None  # (score, note)
        self._saying_rest = 0  # answers to go until the next saying
        self.last_fact = None  # (question, answer, notes) that "says who?" refers to
        self.persona = (PC_DIR / "persona.md").read_text(encoding="utf-8")
        self.history = []

    def warm_up(self):
        """Load the models now, so that the first answer is not slow."""
        embed(["준비"])
        with request("/api/chat", {"model": self.model, "messages": [], "stream": False,
                                   "options": {"num_ctx": CONTEXT}, "keep_alive": KEEP_LOADED}):
            pass

    def begin_conversation(self):
        if not self.memory:
            return
        self.memory.begin()
        if time.monotonic() - self._talked > NEW_TALK and not self.memory.unsorted():
            self.history = []
            self.last_tool = self.last_fact = self.last_saying = None

    def end_conversation(self):
        self._talked = time.monotonic()
        if self.memory:
            self.memory.end()

    def remember_exchange(self):
        """Write down the last thing the friend said and the answer."""
        if self.memory:
            start = max(i for i, m in enumerate(self.history) if m["role"] == "user")
            self.memory.record(self.history[start:])

    def origin_of_last_fact(self):
        """Name where the last answer came from, or None if no note says it.

        Asked as a separate question, because in the middle of a chat the model
        tends to credit whatever note it happens to see.
        """
        question, answer, notes = self.last_fact
        if not notes:
            return None
        listing = "\n\n".join(f"자료 {i}\n{note.text}" for i, (_, note) in enumerate(notes, 1))
        prompt = (f"{listing}\n\n질문: {question}\n대답: {answer}\n\n"
                  "대답의 핵심 사실이 그대로 적혀 있는 자료의 번호를 골라라. "
                  "주제나 단어만 비슷하고 그 사실이 적혀 있지 않으면 0을 골라라.")
        body = {
            "model": self.model,
            "messages": [{"role": "user", "content": prompt}],
            "think": False,
            "stream": False,
            "format": {"type": "object", "properties": {"number": {"type": "integer"}},
                       "required": ["number"]},
            "options": {"temperature": 0, "num_ctx": CONTEXT, "num_predict": 20},
        }
        with request("/api/chat", body) as response:
            number = json.loads(json.load(response)["message"]["content"])["number"]
        return notes[number - 1][1].origin if 1 <= number <= len(notes) else None

    def choose_tool(self, text):
        """Return the tool that the friend asks for now, or None."""
        if not self.tools:
            return None
        tools = "\n".join(f"- {tool.name}: {tool.description}" for tool in self.tools.values())
        last = f"[방금 실행한 기능]\n{self.last_tool}\n\n" if self.last_tool else ""
        body = {
            "model": self.model,
            "messages": [{"role": "system", "content": CHOOSE_TOOL.format(tools=tools)},
                         {"role": "user", "content": f"{last}[친구의 말]\n{text}"}],
            "think": False,
            "keep_alive": KEEP_LOADED,
            "format": {"type": "string", "enum": [NO_TOOL, *self.tools]},
            "options": {"temperature": 0, "num_ctx": CONTEXT, "num_predict": 20},
        }
        return self.tools.get("".join(self._stream(body)).strip().strip('"'))

    def save(self):
        """Return what restore() needs to forget the answers given from now on."""
        kept = ("found", "recalled", "last_tool", "last_saying", "_saying_rest", "last_fact")
        return {name: getattr(self, name) for name in kept} | {"history": list(self.history)}

    def restore(self, saved):
        for name, value in saved.items():
            setattr(self, name, value)

    def _stream(self, body):
        """Yield an answer of the model piece by piece."""
        with request("/api/chat", body) as response:
            for line in response:
                piece = json.loads(line)
                if "error" in piece:
                    raise RuntimeError(piece["error"])
                yield piece["message"]["content"]

    def _pick_saying(self, text, question):
        """Return the saying that this answer may quote, or None."""
        if self.last_saying and ASKS_ABOUT_SAYING.search(text):
            return self.last_saying
        asked = bool(ASKS_SAYING.search(text))
        if self._saying_rest and not asked:
            self._saying_rest -= 1
            return None
        saying = self.knowledge.find_saying(question, asked)
        if saying:
            self.last_saying = saying
            self._saying_rest = SAYING_REST
        return saying

    def reply(self, text):
        """Yield the answer piece by piece and remember the exchange."""
        tool = self.choose_tool(text)
        asks_origin = bool(self.last_fact and ASKS_ORIGIN.search(text))
        question = text
        if len(text) < SHORT_QUESTION and self.history:
            before = next(m["content"] for m in reversed(self.history) if m["role"] == "user")
            question = f"{before} {text}"
        self.found = []
        self.recalled = []
        persona = self.persona
        known = []
        if self.memory:
            persona += f"\n\n[오늘]\n{self.memory.today()}"
            facts = self.memory.facts_for(question)
            if facts:
                known = [(1, Note("memory/facts.md", TOLD, "\n".join(f"- {fact}" for fact in facts)))]
                persona += f"\n\n[친구에 대해 아는 것]\n{known[0][1].text}"
            if not asks_origin:
                self.recalled = self.memory.diary_for(question, opening=not self.history)
        if not asks_origin:
            self.found = self.knowledge.search(question)
            saying = self._pick_saying(text, question)
            if saying:
                self.found.append(saying)
        self.history.append({"role": "user", "content": text})
        self.history = self.history[-MAX_HISTORY:]
        while self.history[0]["role"] != "user":  # never start in the middle of an exchange
            self.history.pop(0)
        # Notes go with this question only; the history keeps just the words.
        prompt = text
        if asks_origin:
            origin = self.origin_of_last_fact() or "없음"
            if origin == SELF:
                origin = "너 자신"
            prompt = f"[방금 한 말의 출처]\n{origin}\n\n[친구의 말]\n{text}"
        elif self.found or self.recalled:
            prompt = f"[친구의 말]\n{text}"
            if self.found:
                notes = "\n\n".join(note.text for _, note in self.found)
                prompt = f"[참고 자료]\n{notes}\n\n{prompt}"
            if self.recalled:
                notes = "\n".join(note.text for _, note in self.recalled)
                prompt = f"[지난 대화]\n{notes}\n\n{prompt}"
        messages = [{"role": "system", "content": persona}, *self.history[:-1],
                    {"role": "user", "content": prompt}]
        body = {
            "model": self.model,
            "messages": messages,
            "think": False,  # answer at once instead of reasoning first
            "keep_alive": KEEP_LOADED,
            "options": {"temperature": 0.8, "num_ctx": CONTEXT, "num_predict": 300},
        }
        self.last_tool = tool.name if tool else None
        if tool:
            now, later = tool.run()
            call = {"role": "assistant", "content": "", "tool_calls": [
                {"function": {"name": tool.name, "arguments": {}}}]}
            result = {"role": "tool", "tool_name": tool.name}
            self.history += [call, result | {"content": later}]
            if now is None:
                return
            body["messages"] = [*messages, call, result | {"content": now}]
        answer = ""
        for content in self._stream(body):
            answer += content
            yield content
        self.history.append({"role": "assistant", "content": answer.strip()})
        if not asks_origin:
            self.last_fact = (question, answer.strip(), self.found + self.recalled + known)


def say(turnip, text, speaker=None):
    start = time.perf_counter()
    first = None
    print("턴입: ", end="", flush=True)
    if speaker:
        speaker.start()
    for piece in turnip.reply(text):
        first = first or time.perf_counter()
        print(piece, end="", flush=True)
        if speaker:
            speaker.feed(piece)
    end = time.perf_counter()
    times = f"첫 글자 {(first or end) - start:.1f}초, 전체 {end - start:.1f}초"
    print(flush=True)
    if speaker:
        speaker.finish()
        if speaker.first_sound:
            times += f", 첫 소리 {speaker.first_sound - start:.1f}초"
    print(f"      ({times})")
    print_notes(turnip)


def print_notes(turnip):
    """Print which notes the last answer had to go by."""
    if turnip.found:
        print("      찾은 자료: " + ", ".join(f"{note.place} {score:.2f} [{note.origin}]"
                                          for score, note in turnip.found))
    if turnip.recalled:
        print("      떠올린 기억: " + ", ".join(f"{note.place} {score:.2f}"
                                           for score, note in turnip.recalled))


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-w", "--wav", nargs="*", type=Path,
                        help="answer recordings instead of typed messages (default: newest)")
    parser.add_argument("-m", "--model", default=DEFAULT_MODEL)
    parser.add_argument("-v", "--voice", help="F1-F5 or M1-M5 (default: the one in tts.py)")
    parser.add_argument("-q", "--quiet", action="store_true", help="do not speak")
    args = parser.parse_args()
    for wav in args.wav or []:
        if not wav.exists():
            sys.exit(f"파일이 없습니다: {wav}")

    speaker = None
    if not args.quiet:
        import tts  # slow to import, so only when needed
        voice = args.voice or tts.DEFAULT_VOICE
        if voice not in tts.VOICES:
            sys.exit(f"없는 목소리입니다: {voice} (가능: {', '.join(tts.VOICES)})")
        speaker = tts.Speaker(voice)

    with OllamaServer():
        ensure_model(args.model)
        ensure_model(SEARCH_MODEL)
        turnip = Turnip(args.model)
        if args.wav is not None:
            import stt  # slow to import, so only when needed
            whisper = stt.load_model("large-v3-turbo")
            for wav in args.wav or [stt.newest_recording()]:
                text = stt.transcribe(whisper, wav)
                print(f"나: {text or '(말소리를 찾지 못했습니다)'}")
                if text:
                    say(turnip, text, speaker)
            return
        print("턴입과 대화합니다. 끝내려면 빈 줄에서 Enter를 누르세요.")
        while text := input("나: ").strip():
            say(turnip, text, speaker)


if __name__ == "__main__":
    try:
        main()
    except (KeyboardInterrupt, EOFError):
        print()
