"""Find the notes in pc/knowledge that are closest in meaning to a question.

Every "## " section of a Markdown file is one note. A line "출처: ..." above the
first section names where the whole file comes from. Vectors are cached in
pc/knowledge/.index.json, so only new or edited notes are processed again.
"""

import hashlib
import json
from dataclasses import dataclass
from pathlib import Path

import numpy as np

KNOWLEDGE_DIR = Path(__file__).resolve().parent / "knowledge"
INDEX_FILE = KNOWLEDGE_DIR / ".index.json"
MAX_NOTES = 4
# Scores of related and unrelated notes overlap (bge-m3: 0.31-0.67 and 0.35-0.52),
# so this only drops hopeless matches. The model is told to ignore the rest.
MIN_SCORE = 0.3


@dataclass
class Note:
    place: str   # "turnip/body.md > 얼굴"
    origin: str  # who or what the fact comes from: an author, a site
    text: str


def read_notes():
    notes = []
    for path in sorted(KNOWLEDGE_DIR.rglob("*.md")):
        title, origin, heading, sections = path.stem, "알 수 없음", None, {}
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.startswith("# "):
                title = line[2:].strip()
            elif line.startswith("## "):
                heading = line[3:].strip()
                sections[heading] = []
            elif heading is None and line.startswith("출처:"):
                origin = line.removeprefix("출처:").strip()
            elif heading:
                sections[heading].append(line)
        for heading, lines in sections.items():
            body = "\n".join(lines).strip()
            if body:
                place = f"{path.relative_to(KNOWLEDGE_DIR).as_posix()} > {heading}"
                notes.append(Note(place, origin, f"{title} - {heading}\n{body}"))
    return notes


class Knowledge:
    def __init__(self, embed, model):
        """embed: turns a list of texts into a list of vectors."""
        self.embed = embed
        self.notes = read_notes()
        if not self.notes:
            return
        try:
            cache = json.loads(INDEX_FILE.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            cache = {}
        keys = [hashlib.sha256(f"{model}\n{n.text}".encode()).hexdigest() for n in self.notes]
        missing = [i for i, key in enumerate(keys) if key not in cache]
        if missing:
            vectors = embed([self.notes[i].text for i in missing])
            cache.update(zip((keys[i] for i in missing), vectors))
        if missing or len(cache) != len(set(keys)):
            INDEX_FILE.write_text(json.dumps({key: cache[key] for key in keys}), encoding="utf-8")
        self.vectors = self._normalize([cache[key] for key in keys])

    @staticmethod
    def _normalize(vectors):
        vectors = np.array(vectors, dtype=np.float32)
        return vectors / np.linalg.norm(vectors, axis=1, keepdims=True)

    def search(self, question):
        """Return [(score, note)], best first, without unrelated notes."""
        if not self.notes:
            return []
        scores = self.vectors @ self._normalize(self.embed([question]))[0]
        best = np.argsort(-scores)[:MAX_NOTES]
        return [(float(scores[i]), self.notes[i]) for i in best if scores[i] >= MIN_SCORE]
