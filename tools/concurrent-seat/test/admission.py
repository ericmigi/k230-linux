# Verify the image's ordinary non-root login is gated by each nologin file.
import os
import select
import time

def wait_for(master, token):
    deadline = time.monotonic() + 10
    data = b""
    while token not in data:
        left = deadline - time.monotonic()
        if left <= 0 or not select.select([master], [], [], left)[0]:
            raise RuntimeError("PAM did not return the expected login response")
        data += os.read(master, 4096)

for lock in ["/run/nologin", "/etc/nologin"]:
    with open(lock, "w") as stream:
        stream.write("PROFILE_ADMISSION_CLOSED\n")
    master, slave = os.openpty()
    os.symlink(os.ttyname(slave), "/dev/tty1")
    child = os.fork()
    if child == 0:
        os.setsid()
        os.execv("/sbin/agetty", ["agetty", "-o", r"-- \u", "--noclear", "tty1", "linux"])
    try:
        wait_for(master, b"login:")
        os.write(master, b"seattest\r")
        wait_for(master, b"PROFILE_ADMISSION_CLOSED")
    finally:
        try:
            os.kill(child, 9)
        except ProcessLookupError:
            pass
        os.waitpid(child, 0)
        os.close(master)
        os.close(slave)
        os.unlink(lock)
        os.unlink("/dev/tty1")
print("Debian PAM refused uid 1000 with /run/nologin and /etc/nologin")
