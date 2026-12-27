// One-boot Blinix timing experiment. Invoke only as kernel PID 1.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define GROUP "/sys/fs/cgroup/blinix-terminal"
#define DAEMON "/usr/local/libexec/cyberdeck_daemon-bench"
#define POLICY "/usr/local/share/blinix-terminal-policy.sha256"

static volatile sig_atomic_t stop;
static void request_stop(int signo) { (void)signo; stop = 1; }

static int write_control(const char *path, const char *value) {
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = write(fd, value, strlen(value));
    close(fd);
    return n == (ssize_t)strlen(value) ? 0 : -1;
}

static int mount_api(const char *type, const char *dir, unsigned long flags, const char *options) {
    return mount(type, dir, type, flags, options) == 0 || errno == EBUSY;
}

static time_t now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

enum role { POLICY_CHECK, PANEL, KEYBOARD, GETTY, OBSERVER };

static pid_t start(enum role role, const char *module) {
    int joined[2];
    if (pipe2(joined, O_CLOEXEC) < 0) return -1;
    pid_t pid = fork();
    if (pid != 0) {
        close(joined[1]);
        char ack;
        ssize_t n;
        do { n = read(joined[0], &ack, 1); } while (n < 0 && errno == EINTR);
        close(joined[0]);
        return n == 1 ? pid : -1;
    }
    close(joined[0]);
    if (write_control(GROUP "/cgroup.procs", "0") < 0 || setsid() < 0 ||
        write(joined[1], "1", 1) != 1) _exit(125);
    close(joined[1]);
    switch (role) {
    case POLICY_CHECK:
        execl("/usr/bin/sha256sum", "sha256sum", "--status", "--strict", "-c", POLICY, NULL);
        break;
    case PANEL:
        execl("/usr/sbin/insmod", "insmod", module, NULL);
        break;
    case KEYBOARD:
        // Match the package service's CapabilityBoundingSet=CAP_SYS_TTY_CONFIG.
        for (int cap = 0; cap <= CAP_LAST_CAP; ++cap) {
            if (cap != CAP_SYS_TTY_CONFIG && prctl(PR_CAPBSET_DROP, cap) < 0 && errno != EINVAL) _exit(125);
        }
        execl(DAEMON, "cyberdeck_daemon", "--native-uart", "--uart=/dev/ttyS2",
              "--uinput=/dev/uinput", "--jar=/usr/lib/cyberdeck-service/libpebble3-jvm-fat.jar",
              "--display=/dev/dri/card0", NULL);
        break;
    case GETTY:
        execl("/sbin/agetty", "agetty", "-o", "-- \\u", "--noclear", "--noreset",
              "--timeout", "35", "tty1", "linux", NULL);
        break;
    case OBSERVER:
        execl("/usr/local/libexec/blinix-boot-observe", "blinix-boot-observe", NULL);
        break;
    }
    _exit(127);
}

static int group_populated(void) {
    FILE *f = fopen(GROUP "/cgroup.events", "r");
    char key[64];
    int value;
    if (!f) return -1;
    while (fscanf(f, "%63s%d", key, &value) == 2) {
        if (!strcmp(key, "populated")) { fclose(f); return value; }
    }
    fclose(f);
    return -1;
}

static void drain(void) {
    FILE *f = fopen(GROUP "/cgroup.procs", "r");
    int pid;
    if (f) {
        while (fscanf(f, "%d", &pid) == 1) if (pid > 1) kill(pid, SIGTERM);
        fclose(f);
    }
    for (int i = 0; i < 40 && group_populated() != 0; ++i) usleep(25000);
    while (group_populated() != 0) {
        write_control(GROUP "/cgroup.kill", "1");
        usleep(25000);
    }
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
    rmdir(GROUP);
}

static void terminal(void) {
    const unsigned long safe = MS_NODEV | MS_NOSUID | MS_NOEXEC;
    if (!mount_api("proc", "/proc", safe, NULL) || !mount_api("sysfs", "/sys", safe, NULL) ||
        !mount_api("tmpfs", "/run", MS_NODEV | MS_NOSUID, "mode=0755") ||
        !mount_api("cgroup2", "/sys/fs/cgroup", safe, NULL)) return;
    if (access("/etc/nologin", F_OK) == 0 || access("/run/nologin", F_OK) == 0 ||
        access(DAEMON, X_OK) || access(POLICY, R_OK) || mkdir(GROUP, 0755) < 0) return;
    // Check cgroup.kill before starting anything. The kernel supplies atomic
    // descendant cleanup even if a login shell changes session or forks.
    if (access(GROUP "/cgroup.kill", W_OK)) { rmdir(GROUP); return; }
    struct utsname u;
    char module[256];
    if (uname(&u) < 0) { rmdir(GROUP); return; }
    snprintf(module, sizeof(module), "/lib/modules/%s/updates/sharp-drm.ko", u.release);
    pid_t policy = start(POLICY_CHECK, NULL), panel = start(PANEL, module);
    pid_t daemon = 0, getty = 0;
    int admitted = 0;
    time_t began = now();
    // This read-only observer emits UART timing only when installed on a bench.
    if (access("/usr/local/libexec/blinix-boot-observe", X_OK) == 0) start(OBSERVER, NULL);
    while (!stop && policy >= 0 && panel >= 0 && now() - began < 90) {
        int status;
        pid_t done = waitpid(-1, &status, WNOHANG);
        if (done > 0) {
            if (done == daemon || done == getty) break;
            if (done == policy) {
                if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) break;
                admitted = 1;
            }
            if (done == panel && access("/dev/dri/card0", F_OK) &&
                (!WIFEXITED(status) || WEXITSTATUS(status) != 0)) break;
        }
        if (!daemon && admitted && !access("/dev/dri/card0", F_OK) &&
            !access("/dev/ttyS2", F_OK) && !access("/dev/uinput", F_OK)) {
            daemon = start(KEYBOARD, NULL);
            getty = start(GETTY, NULL);
            if (daemon < 0 || getty < 0) break;
        }
        if (!getty && now() - began >= 5) break;
        if (done <= 0) usleep(10000);
    }
    drain();
}

int main(int argc, char **argv) {
    (void)argc;
    if (getpid() != 1) return 2;
    signal(SIGTERM, request_stop);
    signal(SIGINT, request_stop);
    signal(SIGUSR1, request_stop);
    setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
    terminal();
    argv[0] = "/sbin/init";
    // A PID 1 exit would panic. Keep retrying the stock boot executable if I/O fails.
    for (;;) { execv(argv[0], argv); perror("exec /sbin/init"); sleep(1); }
}
