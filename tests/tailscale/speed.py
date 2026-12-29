"""The PC's side of the Tailscale test (tests/tailscale/main/main.c).

Usage, from the project root:
    python tests/tailscale/speed.py

The robot opens a connection for each test and sends its letter:
    H  nothing, it only looks for this PC
    P  send every byte straight back
    D  send as much as possible for 8 seconds
    U  receive until the robot is done, then answer with one byte
    B  like a conversation: send 64 KB/s while the robot sends 32 KB/s
"""

import socket
import threading
import time

PORT = 47810
SECONDS = 8
VOICE = 64000  # bytes per second
PIECE = 1024


def talk(robot):
    def listen():
        total, longest, start = 0, 0, time.perf_counter()
        last = start
        try:
            while data := robot.recv(4096):
                now = time.perf_counter()
                total, longest, last = total + len(data), max(longest, now - last), now
        except OSError:
            pass
        print(f"대화처럼: 마이크 {total / 1000 / max(last - start, 0.001):.0f} KB/s, "
              f"가장 길게 끊긴 시간 {longest * 1000:.0f} ms", flush=True)

    threading.Thread(target=listen, daemon=True).start()
    start, sent = time.perf_counter(), 0
    while True:  # until the robot hangs up
        if sent <= (time.perf_counter() - start) * VOICE:
            robot.sendall(bytes(PIECE))
            sent += PIECE
        else:
            time.sleep(0.002)


def serve(robot):
    robot.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    robot.settimeout(15)
    try:
        test = robot.recv(1)
        if test == b"P":
            while data := robot.recv(64):
                robot.sendall(data)
        elif test == b"D":
            end = time.perf_counter() + SECONDS
            while time.perf_counter() < end:
                robot.sendall(bytes(4096))
        elif test == b"U":
            total, start = 0, time.perf_counter()
            while data := robot.recv(65536):
                total += len(data)
            print(f"턴입 → PC: {total / 1000 / (time.perf_counter() - start):.0f} KB/s", flush=True)
            robot.sendall(b"!")
        elif test == b"B":
            talk(robot)
    except OSError:  # it hung up
        pass
    finally:
        robot.close()


def main():
    door = socket.create_server(("", PORT))
    door.settimeout(0.5)  # so that Ctrl+C works
    print("시험 앱을 기다립니다. 끝내려면 Ctrl+C를 누르세요.", flush=True)
    while True:
        try:
            robot, _ = door.accept()
        except TimeoutError:
            continue
        threading.Thread(target=serve, args=(robot,), daemon=True).start()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print()
