import os
import time

master, slave = os.openpty()
os.write(master, b"before\n")
if os.fork() == 0:
    while True:
        time.sleep(1)
with open("/run/ready", "w") as f:
    f.write(str(os.getpid()))
while not os.path.exists("/run/adopted"):
    time.sleep(.01)
with open("/run/input", "wb") as f:
    f.write(os.read(slave, 20))
while True:
    time.sleep(1)
