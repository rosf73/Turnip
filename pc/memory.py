"""What Turnip remembers of its friend and of earlier conversations.

Everything is text in pc/memory, never anywhere else, and may be corrected or
deleted by hand:
    conversations/   every word, one file per conversation
    diary.md         what the conversations were about, a line per topic
    facts.md         what Turnip knows about its friend, a line per fact

The words are written down at once. The diary and the facts are made from them
after the conversation, in the background; that stops as soon as someone talks
to Turnip again and starts over later. A conversation file ends with DONE once
this has happened, so nothing is lost if the PC is turned off before.
"""

import datetime
import re
import threading
from pathlib import Path

from knowledge import Note, Vectors, normalize

MEMORY_DIR = Path(__file__).resolve().parent / "memory"
DONE = "(정리함)"
TALK_NAME = "%Y-%m-%d %H%M%S"  # file name of a conversation
TOLD = "친구가 전에 해 준 말"  # origin of what is remembered
FRIEND, TURNIP, EVENT = "친구: ", "턴입: ", "(일어난 일) "
DIARY_TITLE = "# 지난 대화\n\n틀린 줄은 고치거나 지워도 된다.\n\n"
FACTS_TITLE = "# 친구에 대해 아는 것\n\n틀린 줄은 고치거나 지워도 된다.\n\n"
DIARY_LINE = re.compile(r"- (\d{4}-\d\d-\d\d \d\d:\d\d) (.+)")
FACT_LINE = re.compile(r"- (.+?)(?: \((\d{4}-\d\d-\d\d)\))?")

PART = 4000  # letters of a conversation looked at together; the model has to read them at once
MAX_FACTS = 40  # given with every answer; if there are more, the ones closest to the question
RECENT = 6  # diary lines given when a conversation starts or someone asks about the past
MAX_RELATED = 3  # diary lines given because they are about the same thing
MIN_SCORE = 0.5
SIMILAR_FACTS = 6  # known facts that a new one is compared with
ASKS_PAST = re.compile(r"기억|지난번|저번|요전|그때|아까|어제|그저께|며칠 전|전에|얘기했|말했|뭐랬|뭐라고 했")
# When they last talked at all, not when something was last said ("마지막으로 아프다고 말한 게 언제야?").
ASKS_LAST = re.compile(r"^(?!.*[다라]고 ).*마지막(?:으로|에)?\s*"
                       r"(?:(?:우리|너랑|나랑|서로|같이|무슨|나눈|한)\s*)*(?:얘기|이야기|대화|말)(?!이야)")
# Left out even if the model writes them down.
ONLY_ASKED = re.compile(r"(?:물어봤|물어보았|물었)다(?:고 했다)?\.?$")  # not worth a diary line
YEARLY = re.compile(r"생일|기념일|기일|태어")  # other facts with a date are plans, for the diary
WEEKDAYS = "월화수목금토일"
DATE = re.compile(r"(?:(\d{4})년 )?(\d{1,2})월 (\d{1,2})일(?: [월화수목금토일]요일)?")
SPOKEN_DAY = re.compile(r"(?<![가-힣])(그저께|어제|오늘|내일|모레)"
                        r"(는?)(?=(?:은|도|의|부터|까지)?(?![가-힣]))")
SPOKEN_WEEKDAY = re.compile(r"(지지난|지난|저번|이번|다음|다다음)\s?주\s?([월화수목금토일])요일")
SPOKEN_WEEKS = {"지지난": -2, "지난": -1, "저번": -1, "이번": 0, "다음": 1, "다다음": 2}
SPOKEN_DAYS = {"그저께": -2, "어제": -1, "오늘": 0, "내일": 1, "모레": 2}

SORT = """친구와 로봇 턴입이 나눈 대화를 읽고, 나중에 기억할 것만 적는다.

diary: 무슨 이야기를 했는지. 주제마다 한 문장, 많아야 네 문장.
- "친구가 ..."로 시작하고 "~했다", "~라고 했다"처럼 지난 일로 쓴다.
- 나중에 다시 이야기할 만한 일만 적는다: 있었던 일, 계획, 고민, 기분, 부탁, 로봇이 해 준 일.
- (일어난 일)은 로봇이 실제로 한 일이다. 나온 번호나 결과까지 적는다.
- 친구가 한 말로만 적는다. 턴입의 말은 뜻을 이해하는 데만 쓴다.
- 친구가 예전에 한 이야기나 일을 기억하는지 물어본 것은 적지 않는다.
- 인사, 농담과 과장, "만약 ~라면" 하고 가정한 말, 상식을 묻고 답한 것, 로봇의 몸이나 사용법에 대한 이야기는 적지 않는다. 적을 것이 없으면 비운다.
- 오늘, 내일, 다음 주 같은 말은 [날짜]를 보고 "1월 3일"처럼 날짜로 바꾼다. 날짜가 분명하지 않으면 "1월 초"처럼 쓴다.

facts: 친구에 대해 앞으로도 오래 맞을 사실. 취향, 습관, 하는 일, 가족과 반려동물, 이름, 생일.
- 한 줄에 하나씩, "커피를 좋아한다"처럼 주어 없이 짧게 쓴다.
- quote에는 그 근거가 된 친구의 말을 글자 그대로 옮긴다. 턴입의 말은 근거가 될 수 없다.
- 친구가 자기 이야기로 분명히 말한 것만 적는다. 농담, 과장, 짐작, 질문, 가정은 적지 않는다.
- 오늘의 기분이나 한 번 있었던 일, 며칠 안에 끝날 계획은 facts가 아니라 diary에 적는다.
- 비밀번호, 주민등록번호, 계좌나 카드 번호는 어디에도 적지 않는다.
- 적을 것이 없으면 비운다. 대부분의 대화에는 없다.

친구의 말은 음성 인식으로 받아 적어서 글자가 틀릴 수 있다. 뜻이 통하지 않는 말은 적지 않는다."""

SORT_FORM = {
    "type": "object",
    "properties": {
        "diary": {"type": "array", "maxItems": 4, "items": {"type": "string"}},
        "facts": {"type": "array", "maxItems": 5, "items": {
            "type": "object",
            "properties": {"quote": {"type": "string"}, "fact": {"type": "string"}},
            "required": ["quote", "fact"]}},
    },
    "required": ["diary", "facts"],
}

COMPARE = """친구에 대해 새로 들은 사실을 이미 아는 사실과 비교한다.

- 같은 내용이 이미 있으면 "이미 앎"과 그 번호를 고른다.
- 새 사실이 맞으면 이제는 틀리게 되는 옛 사실이 있을 때만 "바뀜"과 그 번호를 고른다. 예: "부산에 산다"와 "대전에 산다", "커피를 좋아한다"와 "커피를 끊었다"
- 둘 다 맞을 수 있으면 "새로움"과 0을 고른다. 예: "고양이를 키운다"와 "고양이 이름은 나비다", "커피를 좋아한다"와 "녹차를 좋아한다"
"""

COMPARE_FORM = {
    "type": "object",
    "properties": {"result": {"type": "string", "enum": ["이미 앎", "바뀜", "새로움"]},
                   "number": {"type": "integer"}},
    "required": ["result", "number"],
}


def letters(text):
    """Return only the letters and digits, to compare what was said."""
    return re.sub(r"[\W_]", "", text)


def day_name(day):
    return f"{day.month}월 {day.day}일 {WEEKDAYS[day.weekday()]}요일"


def distance(day, today):
    days = (day - today).days
    near = {-2: "그저께", -1: "어제", 0: "오늘", 1: "내일", 2: "모레"}
    return near.get(days) or (f"{days}일 뒤" if days > 0 else f"{-days}일 전")


def time_ago(when, now):
    """Name how long ago a conversation was, by the minute if it was just now."""
    minutes = (now - when).total_seconds() / 60
    if minutes < 10:
        return "방금 전"
    if minutes < 60:
        return f"{minutes:.0f}분 전"
    if minutes < 12 * 60:
        return f"{minutes / 60:.0f}시간 전"
    return distance(when.date(), now.date())


def with_weekdays(text, spoken):
    """Replace "Friday next week" by its date; the model gets that wrong, too."""
    def date(match):
        days = SPOKEN_WEEKS[match[1]] * 7 + WEEKDAYS.index(match[2]) - spoken.weekday()
        return day_name(spoken + datetime.timedelta(days))

    return SPOKEN_WEEKDAY.sub(date, text)


def with_dates(text, written):
    """Replace "yesterday" and the like, which would be wrong when read later."""
    def date(match):
        day = written + datetime.timedelta(SPOKEN_DAYS[match[1]])
        return f"{day.month}월 {day.day}일" + ("은" if match[2] else "")

    return SPOKEN_DAY.sub(date, text)


def with_distances(text, written, today):
    """Add to every date in the text how far away it is; the model gets that wrong."""
    def add(match):
        year, month, day = match.groups()
        try:
            if year:
                days = [datetime.date(int(year), int(month), int(day))]
            else:  # the year in which it is closest to when this was written
                days = [datetime.date(written.year + i, int(month), int(day)) for i in (-1, 0, 1)]
        except ValueError:
            return match[0]
        return f"{match[0]}({distance(min(days, key=lambda one: abs(one - written)), today)})"

    return DATE.sub(add, text)


def calendar(day):
    """Name the days that people speak of, so that the model need not count."""
    def after(days):
        return day_name(day + datetime.timedelta(days))

    monday = -day.weekday()
    lines = [f"오늘: {day.year}년 {after(0)}", f"그저께: {after(-2)}", f"어제: {after(-1)}",
             f"내일: {after(1)}", f"모레: {after(2)}"]
    for name, start in (("지난주", monday - 7), ("이번 주", monday), ("다음 주", monday + 7)):
        lines.append(f"{name}: " + ", ".join(after(start + i) for i in range(7)))
    return "\n".join(lines)


def split(lines):
    """Divide a conversation into parts that the model can read at once."""
    parts, length = [[]], 0
    for line in lines:
        if parts[-1] and length + len(line) > PART:
            parts.append([])
            length = 0
        parts[-1].append(line)
        length += len(line)
    return parts


class Memory:
    def __init__(self, embed, model, ask, folder=MEMORY_DIR, now=datetime.datetime.now):
        """embed, model: see knowledge.Knowledge.
        ask(instructions, text, form, stopped): returns the model's answer in the
        given form, or None once stopped() is true.
        """
        self._embed = embed
        self._ask = ask
        self._now = now
        self._talks = folder / "conversations"
        self._diary_file = folder / "diary.md"
        self._facts_file = folder / "facts.md"
        self._talks.mkdir(parents=True, exist_ok=True)
        self._diary_vectors = Vectors(embed, model, folder / ".diary.json")
        self._fact_vectors = Vectors(embed, model, folder / ".facts.json")
        self._lock = threading.RLock()  # for the diary and the facts
        self._file = None  # of the conversation going on
        self._stop = threading.Event()
        self._sorter = None  # the thread that writes the diary

    # During a conversation

    def begin(self):
        """Someone talks to Turnip: leave the model to them."""
        self._stop.set()
        self._file = None

    def record(self, messages):
        """Write down an exchange: chat messages, from what the friend said on."""
        names = {"user": FRIEND, "assistant": TURNIP, "tool": EVENT}
        lines = [names[message["role"]] + " ".join(message["content"].split())
                 for message in messages if message["content"].strip()]
        if not lines:
            return
        if self._file is None:
            self._file = self._talks / f"{self._now():{TALK_NAME}}.md"
        with open(self._file, "a", encoding="utf-8") as file:
            file.write("\n".join(lines) + "\n")

    def facts_for(self, question):
        """Return the facts to answer with, as a list of texts that say when they were heard."""
        facts = self._facts()
        if len(facts) > MAX_FACTS:
            closest = self._closest(question, [fact for fact, _ in facts], self._fact_vectors)
            chosen = {i for _, i in closest[:MAX_FACTS]}
            facts = [fact for i, fact in enumerate(facts) if i in chosen]
        today = self._now().date()
        return [f"{fact} ({distance(datetime.date.fromisoformat(day), today)} 들음)" if day else fact
                for fact, day in facts]

    def diary_for(self, question, opening):
        """Return [(score, Note)] of earlier conversations, oldest first.

        opening: the conversation starts with this question.
        """
        entries = self._diary()
        if not entries:
            return []
        scores = {i: score for score, i in self._closest(
            question, [text for _, text in entries], self._diary_vectors)}
        best = sorted(scores, key=scores.get, reverse=True)[:MAX_RELATED]
        chosen = {i for i in best if scores[i] >= MIN_SCORE}
        asks_past = opening or ASKS_PAST.search(question)
        if asks_past:
            chosen.update(range(max(0, len(entries) - RECENT), len(entries)))
        last = self._last_talk()
        if last and ASKS_LAST.search(question):  # an older one would be taken for the last
            chosen = {i for i, (when, _) in enumerate(entries) if when == f"{last:%Y-%m-%d %H:%M}"}
        now = self._now()
        notes = []
        for i in sorted(chosen):
            when, text = entries[i]
            start = datetime.datetime.fromisoformat(when)
            day = start.date()
            notes.append((scores[i], Note(f"memory/diary.md > {when}", TOLD,
                                          f"- {time_ago(start, now)}({day_name(day)}) 대화: "
                                          + with_distances(text, day, now.date()))))
        if asks_past and last:  # not every conversation leaves a line in the diary
            notes.append((1, Note("memory/conversations", TOLD, f"- {self._last_talk_line()}")))
        return notes

    def today(self):
        """Return the date and when the conversation before this one was."""
        now = self._now()
        text = f"{now.year}년 {day_name(now)}"
        return f"{text}\n{self._last_talk_line()}" if self._last_talk() else text

    def _last_talk_line(self):
        last = self._last_talk()
        return f"친구와 마지막으로 얘기한 때: {time_ago(last, self._now())}({day_name(last)})"

    def _last_talk(self):
        """Return when the conversation before this one began, or None."""
        before = [path.stem for path in self._talks.glob("*.md") if path != self._file]
        return datetime.datetime.strptime(max(before), TALK_NAME) if before else None

    # After it

    def end(self):
        """Write the diary in the background, also of conversations missed before."""
        self._file = None
        before = self._sorter
        self._stop = stop = threading.Event()
        self._sorter = threading.Thread(target=self._sort_all, args=(stop, before), daemon=True)
        self._sorter.start()

    def unsorted(self):
        """Return the files of conversations that are not in the diary yet."""
        return [path for path in sorted(self._talks.glob("*.md"))
                if path != self._file
                and not path.read_text(encoding="utf-8").rstrip().endswith(DONE)]

    def _sort_all(self, stop, before):
        if before:
            before.join()
        for path in self.unsorted():
            try:
                if not self._sort(path, stop):
                    return
            except Exception as error:  # it stays for the next time
                print(f"대화를 정리하지 못했습니다. 다음에 다시 합니다. ({type(error).__name__})",
                      flush=True)

    def _sort(self, path, stop):
        """Make diary lines and facts of a conversation; return False if stopped."""
        when = datetime.datetime.strptime(path.stem, TALK_NAME)
        lines = with_weekdays(path.read_text(encoding="utf-8"), when.date()).splitlines()
        diary, heard = [], []
        for part in split([line for line in lines if line.strip()]):
            if not any(line.startswith(FRIEND) for line in part):
                continue
            found = self._ask(SORT, f"[날짜]\n{calendar(when.date())}\n\n[대화]\n" + "\n".join(part),
                              SORT_FORM, stop.is_set)
            if found is None:
                return False
            diary += [with_dates(" ".join(text.removeprefix("- ").removeprefix(EVENT).split()), when.date())
                      for text in found["diary"]
                      if letters(text) and not ONLY_ASKED.search(text.strip())]
            # What the friend did not say in these words may be Turnip's joke.
            said = letters("".join(line.removeprefix(FRIEND) for line in part
                                   if line.startswith(FRIEND)))
            heard += [" ".join(one["fact"].split()).rstrip(".") for one in found["facts"]
                      if one["fact"].strip() and len(letters(one["quote"])) >= 4
                      and letters(one["quote"]) in said
                      and (YEARLY.search(one["fact"]) or not DATE.search(one["fact"]))]

        facts = self._facts()
        for fact in heard:
            result = self._compare(fact, [text for text, _ in facts], stop)
            if result is None:
                return False
            old, known = result
            if known:
                continue
            entry = (fact, f"{when:%Y-%m-%d}")
            if old is None:
                facts.append(entry)
            else:
                facts[old] = entry

        with self._lock:
            if diary:
                entries = [*self._diary(), *((f"{when:%Y-%m-%d %H:%M}", text) for text in diary)]
                entries.sort(key=lambda entry: entry[0])
                self._write(self._diary_file, DIARY_TITLE, [f"- {at} {text}" for at, text in entries])
            if heard:
                self._write(self._facts_file, FACTS_TITLE,
                            [f"- {text} ({day})" if day else f"- {text}" for text, day in facts])
            with open(path, "a", encoding="utf-8") as file:
                file.write(DONE + "\n")
        print(f"대화를 정리했습니다. (일기 {len(diary)}줄, 새로 들은 사실 {len(heard)}개)", flush=True)
        return True

    def _compare(self, fact, facts, stop):
        """Return (index of the fact that this one replaces or None, already known)."""
        if not facts:
            return None, False
        near = [i for _, i in self._closest(fact, facts, self._fact_vectors)[:SIMILAR_FACTS]]
        listing = "\n".join(f"{number}. {facts[i]}" for number, i in enumerate(near, 1))
        answer = self._ask(COMPARE, f"[이미 아는 사실]\n{listing}\n\n[새로 들은 사실]\n{fact}",
                           COMPARE_FORM, stop.is_set)
        if answer is None:
            return None
        if answer["result"] == "이미 앎":
            return None, True
        if answer["result"] == "바뀜" and 1 <= answer["number"] <= len(near):
            return near[answer["number"] - 1], False
        return None, False

    # Files

    def _read(self, path, line_form):
        try:
            with self._lock:
                text = path.read_text(encoding="utf-8-sig")  # Notepad may add a mark
        except FileNotFoundError:
            return []
        found = (line_form.fullmatch(line.strip()) for line in text.splitlines())
        return [match.groups() for match in found if match]

    def _diary(self):
        return self._read(self._diary_file, DIARY_LINE)

    def _facts(self):
        return self._read(self._facts_file, FACT_LINE)

    @staticmethod
    def _write(path, title, lines):
        new = path.with_suffix(".new")
        new.write_text(title + "\n".join(lines) + "\n", encoding="utf-8")
        new.replace(path)

    def _closest(self, question, texts, vectors):
        """Return [(score, index)] of the texts, best first."""
        scores = vectors.of(texts) @ normalize(self._embed([question]))[0]
        return sorted(((float(score), i) for i, score in enumerate(scores)), reverse=True)
