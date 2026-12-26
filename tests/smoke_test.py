#!/usr/bin/env python3
import os
import pty
import select
import signal
import sys
import time

BINARY = os.environ.get("CLEMENTINE_BIN", "./build/clementine")
TIMEOUT = 5


def read_ready(fd, output):
    while True:
        ready, _, _ = select.select([fd], [], [], 0)
        if not ready:
            return output
        try:
            chunk = os.read(fd, 4096)
        except OSError:
            return output
        if not chunk:
            return output
        output += chunk


def fail(message, output):
    print(f"FAIL: {message}", file=sys.stderr)
    if output:
        print("--- child PTY output ---", file=sys.stderr)
        print(output.decode("utf-8", errors="replace"), file=sys.stderr)
        print("--- end child PTY output ---", file=sys.stderr)
    raise RuntimeError(message)


def main():
    pid, fd = pty.fork()

    if pid == 0:
        os.execv(BINARY, [BINARY])

    output = b""
    deadline = time.time() + TIMEOUT
    child_finished = False

    try:
        while time.time() < deadline:
            ready, _, _ = select.select([fd], [], [], 0.2)
            if ready:
                try:
                    output += os.read(fd, 4096)
                except OSError:
                    break
                if b"Welcome to Clementine!" in output:
                    break

            finished, status = os.waitpid(pid, os.WNOHANG)
            if finished == pid:
                child_finished = True
                output = read_ready(fd, output)
                exit_code = os.waitstatus_to_exitcode(status)
                fail(f"Editor exited before TUI startup with status {exit_code}",
                     output)

        if b"Welcome to Clementine!" not in output:
            fail("TUI did not start correctly before timeout", output)

        # Exercise both fixed input limits before quitting. Extra characters
        # must be ignored without writing past the document or command arrays.
        payload = (b"i" + b"a" * 4300 + b"\x1b" + b":" +
                   b"x" * 100 + b"\r:q\r")
        view = memoryview(payload)
        while view:
            written = os.write(fd, view)
            view = view[written:]
        deadline = time.time() + TIMEOUT

        while time.time() < deadline:
            finished, status = os.waitpid(pid, os.WNOHANG)
            if finished == pid:
                child_finished = True
                output = read_ready(fd, output)
                exit_code = os.waitstatus_to_exitcode(status)
                if exit_code != 0:
                    fail(f"Editor exited with status {exit_code}", output)
                print("PASS: TUI starts and exits with :q")
                return
            ready, _, _ = select.select([fd], [], [], 0.1)
            if ready:
                try:
                    output += os.read(fd, 4096)
                except OSError:
                    pass

        fail("Editor did not exit after :q", output)
    except Exception as error:
        if not isinstance(error, RuntimeError):
            print(f"FAIL: smoke test error: {error}", file=sys.stderr)
            if output:
                print(output.decode("utf-8", errors="replace"), file=sys.stderr)
        if not child_finished:
            try:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)
            except ProcessLookupError:
                pass
        sys.exit(1)
    finally:
        os.close(fd)


if __name__ == "__main__":
    main()
