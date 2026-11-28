# Private PID namespace only. Both ends of the pseudo-terminal belong to this fixture.
import os
import select
import time

master, slave = os.openpty()
os.symlink(os.ttyname(slave), "/dev/tty1")

def until(needle):
    deadline = time.monotonic() + 15
    text = b""
    while needle not in text:
        remaining = deadline - time.monotonic()
        if remaining <= 0 or not select.select([master], [], [], remaining)[0]:
            raise RuntimeError("terminal timeout waiting for protocol step")
        text += os.read(master, 4096)

def flag(name):
    with open("/run/" + name, "w"):
        pass

until(b"login:")
os.write(master, b"seat")
flag("terminal-ready")
while not os.path.exists("/run/continue"):
    time.sleep(.02)
os.write(master, b"test\r")
until(b"Password:")
os.write(master, b"fixture-only-test\r")
until(b"$")
os.write(master, b"printf 'seat-uid=%s\\n' \"$(id -u)\"\r")
until(b"seat-uid=1000")
flag("login-verified")
while True:
    time.sleep(1)
