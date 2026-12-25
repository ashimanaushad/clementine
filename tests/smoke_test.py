#!/usr/bin/env python3
import os
import pty
import select
import signal
import sys
import time

BINARY = "./build/clementine"
TIMEOUT = 5


def main():
    pid, fd = pty.fork()

    if pid == 0:
        os.execv(BINARY, [BINARY])

    output = b""
    deadline = time.time() + TIMEOUT

    try:
        # Wait until the TUI is displayed.
        while time.time() < deadline:
            ready, _, _ = select.select([fd], [], [], 0.2)

            if ready:
                try:
                    output += os.read(fd, 4096)
                except OSError:
                    break

                if b"Welcome to Clementine!" in output:
                    break

        if b"Welcome to Clementine!" not in output:
            raise RuntimeError("TUI did not start correctly")

        # Send the quit command.
        os.write(fd, b":q\r")

        # Wait for a clean exit.
        deadline = time.time() + TIMEOUT

        while time.time() < deadline:
            finished, status = os.waitpid(pid, os.WNOHANG)

            if finished == pid:
                exit_code = os.waitstatus_to_exitcode(status)

                if exit_code != 0:
                    raise RuntimeError(
                        f"Editor exited with status {exit_code}"
                    )

                print("PASS: TUI starts and exits with :q")
                return

            time.sleep(0.1)

        raise RuntimeError("Editor did not exit after :q")

    except Exception as error:
        print(f"FAIL: {error}")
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
