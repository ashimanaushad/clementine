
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
        f"Expected output not found: {marker.decode(errors='replace')}"
    )


def main():
    pid, fd = pty.fork()

    if pid == 0:
        os.execv(BINARY, [BINARY])

    child_finished = False

    try:
        read_until(fd, b"Welcome to Clementine!", TIMEOUT)

        # Insert text, backspace once, insert newline,
        # leave insert mode, and submit an invalid command.
        os.write(fd, b"iabc\x7f\r\x1b:invalid\r")

        # Verify that the UI displays its invalid-command message.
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

                print("PASS: UI startup, editing interaction, "
                      "invalid command and quit")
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
