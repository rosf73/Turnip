"""Find the notes in pc/knowledge that are closest in meaning to a question.

Every "## " section of a Markdown file is one note. A line "출처: ..." above the
first section names where the whole file comes from, inside a section where only that
section does. A line "종류: 옛말" there marks a collection of sayings: they are
for quoting now and then, so they are searched apart from the facts, and also
by each situation in their line "- 이럴 때: ... / ...". Vectors are cached in
pc/knowledge/.index.json, so only new or edited notes are processed again.
"""

import hashlib
import json
import random
import threading
from dataclasses import dataclass
from pathlib import Path

import numpy as np

KNOWLEDGE_DIR = Path(__file__).resolve().parent / "knowledge"
INDEX_FILE = KNOWLEDGE_DIR / ".index.json"
MAX_NOTES = 4
# Scores of related and unrelated notes overlap (bge-m3: 0.31-0.67 and 0.35-0.52),
# so this only drops hopeless matches. The model is told to ignore the rest.
MIN_SCORE = 0.3
MIN_SAYING_SCORE = 0.62  # fitting situations mostly score 0.62-0.8, other talk up to 0.66
ALIKE = 0.03  # sayings this close to the best one answer a direct question as well
SITUATIONS = "- 이럴 때:"


@dataclass
class Note:
    place: str   # "turnip/body.md > 얼굴"
    origin: str  # who or what the fact comes from: an author, a site
    text: str
    saying: bool = False

    def keys(self):
        """Return the texts that a question is compared with."""
        if self.saying:
            for line in self.text.splitlines():
                if line.startswith(SITUATIONS):
                    situations = line.removeprefix(SITUATIONS).split("/")
                    return [self.text, *(part.strip() for part in situations)]
        return [self.text]


def read_notes():
    notes = []
    for path in sorted(KNOWLEDGE_DIR.rglob("*.md")):
        title, origin, heading, sections = path.stem, "알 수 없음", None, {}
        origins = {}  # of single sections
        saying = False
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.startswith("# "):
                title = line[2:].strip()
            elif line.startswith("## "):
                heading = line[3:].strip()
                sections[heading] = []
            elif line.startswith("출처:"):
                named = line.removeprefix("출처:").strip()
                if heading is None:
                    origin = named
                else:
                    origins[heading] = named
            elif heading is None and line.startswith("종류:"):
                saying = line.removeprefix("종류:").strip() == "옛말"
            elif heading:
                sections[heading].append(line)
        for heading, lines in sections.items():
            body = "\n".join(lines).strip()
            if body:
                place = f"{path.relative_to(KNOWLEDGE_DIR).as_posix()} > {heading}"
                notes.append(Note(place, origins.get(heading, origin), f"{title} - {heading}\n{body}", saying))
    return notes


def normalize(vectors):
    vectors = np.array(vectors, dtype=np.float32)
    return vectors / np.linalg.norm(vectors, axis=1, keepdims=True)


class Vectors:
    """Turns texts into vectors and keeps those in a file, to work them out only once."""

    def __init__(self, embed, model, file):
        self._embed = embed
        self._model = model
        self._file = file
        self._lock = threading.Lock()
        try:
            cache = json.loads(file.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            cache = {}
        self._cache = dict(zip(cache, normalize(list(cache.values())))) if cache else {}

    def of(self, texts):
        """Return the normalized vectors, one row for each text, and forget all others."""
        keys = [hashlib.sha256(f"{self._model}\n{text}".encode()).hexdigest() for text in texts]
        with self._lock:
            missing = {key: text for key, text in zip(keys, texts) if key not in self._cache}
            if missing:
                self._cache.update(zip(missing, normalize(self._embed(list(missing.values())))))
            if missing or len(self._cache) != len(set(keys)):
                self._cache = {key: self._cache[key] for key in keys}
                self._file.write_text(json.dumps({key: vector.tolist() for key, vector
                                                  in self._cache.items()}), encoding="utf-8")
            return np.stack([self._cache[key] for key in keys])


class Knowledge:
    def __init__(self, embed, model):
        """embed: turns a list of texts into a list of vectors."""
        self.embed = embed
        self.notes = read_notes()
        self._asked = self._scores = None
        if not self.notes:
            return
        texts = [(i, text) for i, note in enumerate(self.notes) for text in note.keys()]
        self._owners = np.array([i for i, _ in texts])  # which note each vector is for
        self.vectors = Vectors(embed, model, INDEX_FILE).of([text for _, text in texts])

    def search(self, question):
        """Return [(score, note)], best first, without unrelated notes or sayings."""
        found = self._rank(question, saying=False)[:MAX_NOTES]
        return [(score, note) for score, note in found if score >= MIN_SCORE]

    def find_saying(self, question, asked=False):
        """Return the (score, note) of the saying that fits, or None.

        asked: someone asks for a saying, so there is always one, not always the same.
        """
        found = self._rank(question, saying=True)
        if asked and found:
            return random.choice([one for one in found if one[0] >= found[0][0] - ALIKE])
        return found[0] if found and found[0][0] >= MIN_SAYING_SCORE else None

    def _rank(self, question, saying):
        if not self.notes:
            return []
        if question != self._asked:  # both searches are for the same question
            self._asked = question
            scores = self.vectors @ normalize(self.embed([question]))[0]
            self._scores = np.full(len(self.notes), -1.0)
            np.maximum.at(self._scores, self._owners, scores)  # the best one of each note
        return [(float(self._scores[i]), self.notes[i]) for i in np.argsort(-self._scores)
                if self.notes[i].saying == saying]
