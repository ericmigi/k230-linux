// SPDX-License-Identifier: GPL-2.0-or-later
// Keep a stable service parent when pam_systemd assigns login to a user scope.
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2 || argv[1][0] != '/') return 2;
    sigset_t signals, previous;
    sigemptyset(&signals);
    sigaddset(&signals, SIGCHLD);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGHUP);
    if (sigprocmask(SIG_BLOCK, &signals, &previous) < 0) return 1;
    pid_t owner = getpid();
    pid_t login = fork();
    if (login < 0) return 1;
    if (login == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGHUP) < 0 || getppid() != owner) _exit(1);
        if (setsid() < 0 || sigprocmask(SIG_SETMASK, &previous, NULL) < 0) _exit(1);
        execv(argv[1], &argv[1]);
        perror("exec agetty");
        _exit(127);
    }
    for (;;) {
        int status, sig;
        pid_t done = waitpid(login, &status, WNOHANG);
        if (done == login) return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        if (done < 0 && errno != EINTR) return 1;
        if (sigwait(&signals, &sig)) return 1;
        if (sig != SIGCHLD && kill(login, sig) < 0 && errno != ESRCH) return 1;
    }
}
