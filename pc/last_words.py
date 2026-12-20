"""Says something through the PC speakers when the program that started it ends.

The robot has no speaker yet, so once pc/server.py is gone nobody could tell
that it is. LastWords starts this file as a program of its own, which outlives
the server even if that crashes or is killed.
"""

import struct
import subprocess
import sys
import winsound


class LastWords:
    """Kept by the program whose end is to be announced."""

    def __init__(self, sound):
        """sound: a whole WAV file as bytes."""
        # Without a window of its own, Ctrl+C in the terminal would end it too.
        self._watcher = subprocess.Popen([sys.executable, __file__], stdin=subprocess.PIPE,
                                         creationflags=subprocess.CREATE_NO_WINDOW)
        self._send(struct.pack("<I", len(sound)) + sound)

    def wanted(self, wanted):
        """Whether the end of this program, from now on, should be announced."""
        self._send(b"\1" if wanted else b"\0")

    def _send(self, data):
        try:
            self._watcher.stdin.write(data)
            self._watcher.stdin.flush()
        except OSError:  # the watcher is gone; the server works without it
            pass


def main():
    source = sys.stdin.buffer
    size, = struct.unpack("<I", source.read(4))
    sound = source.read(size)
    wanted = False
    while data := source.read(1):  # ends when the other program does, however it ends
        wanted = data == b"\1"
    if wanted:
        winsound.PlaySound(sound, winsound.SND_MEMORY)


if __name__ == "__main__":
    main()
