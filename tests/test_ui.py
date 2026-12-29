
#!/usr/bin/env python3
import os
import pty
import select
import signal
import sys
import time

BINARY = os.environ.get("CLEMENTINE_BIN", "./build/clementine")
TIMEOUT = 5


def read_until(fd, marker, timeout):
    output = b""
    deadline = time.time() + timeout

    while time.time() < deadline:
        ready, _, _ = select.select([fd], [], [], 0.1)

        if not ready:
            continue

        try:
            chunk = os.read(fd, 4096)
        except OSError:
            break

        if not chunk:
            break

        output += chunk

        if marker in output:
            return output

    raise RuntimeError(
        f"Expected output not found: {marker.decode(errors='replace')}. "
        f"Received terminal bytes: {output[-2000:]!r}"
    )


def main():
    pid, fd = pty.fork()

    if pid == 0:
        os.execv(BINARY, [BINARY])

    child_finished = False

    try:
        read_until(fd, b"Welcome to Clementine!", TIMEOUT)

        # Insert abc, backspace c, and insert a newline.
        for key in [b"i", b"a", b"b", b"c", b"\x7f", b"\r"]:
            os.write(fd, key)
            time.sleep(0.2)

        # Wait for the next rendered screen update.
        output = read_until(fd, b"\x1b[5d", TIMEOUT)

        if b"ab" not in output:
            raise RuntimeError("Expected edited text 'ab' was not rendered")

        if b"\x1b[24;9H3" not in output:
            raise RuntimeError("Expected document length 3 after editing")

        # Leave insert mode and submit an invalid command.
        os.write(fd, b"\x1b:invalid\r")
        read_until(fd, b"Error: Unknown command", TIMEOUT)

        # Quit only after the error message has been observed.
        os.write(fd, b":q\r")

        deadline = time.time() + TIMEOUT

        while time.time() < deadline:
            finished, status = os.waitpid(pid, os.WNOHANG)

            if finished == pid:
                child_finished = True
                code = os.waitstatus_to_exitcode(status)

                if code != 0:
                    raise RuntimeError(
                        f"Editor exited with status {code}"
                    )

                print(
                    "PASS: UI startup, insertion, backspace, "
                    "newline, invalid command and quit"
                )
                return

            time.sleep(0.05)

        raise RuntimeError("Editor did not exit")

    finally:
        if not child_finished:
            try:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)
            except (ProcessLookupError, ChildProcessError):
                pass

        os.close(fd)


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print(f"FAIL: {error}", file=sys.stderr)
        sys.exit(1)
