// SPDX-License-Identifier: GPL-2.0-or-later
// Install the bench keyboard's device policy in its private cgroup before exec.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/bpf.h>
#include <linux/capability.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define INSN(op, dst, src, off, imm) ((struct bpf_insn){op, dst, src, off, imm})
#define LD(dst, field) INSN(BPF_LDX|BPF_MEM|BPF_W, dst, BPF_REG_1, offsetof(struct bpf_cgroup_dev_ctx, field), 0)
#define NE(reg, imm, skip) INSN(BPF_JMP|BPF_JNE|BPF_K, reg, 0, skip, imm)
#define RET(val) INSN(BPF_ALU64|BPF_MOV|BPF_K, BPF_REG_0, 0, 0, val)
#define EXIT INSN(BPF_JMP|BPF_EXIT, 0, 0, 0, 0)

static int bpf_call(enum bpf_cmd cmd, union bpf_attr *attr) {
    return syscall(SYS_bpf, cmd, attr, sizeof(*attr));
}

static int install_device_policy(const char *group) {
    const char *paths[] = {"/dev/null", "/dev/zero", "/dev/full", "/dev/random", "/dev/urandom",
                           "/dev/tty", "/dev/tty1", "/dev/ttyS2", "/dev/uinput", "/dev/dri/card0"};
    struct bpf_insn prog[80];
    int i = 0;
    prog[i++] = LD(BPF_REG_2, access_type);
    // Low 16 bits identify block vs char. Upper bits contain read/write/mknod.
    prog[i++] = INSN(BPF_ALU64|BPF_AND|BPF_K, BPF_REG_2, 0, 0, 0xffff | (BPF_DEVCG_ACC_MKNOD << 16));
    prog[i++] = INSN(BPF_JMP|BPF_JEQ|BPF_K, BPF_REG_2, 0, 2, BPF_DEVCG_DEV_CHAR);
    prog[i++] = RET(0);
    prog[i++] = EXIT;
    prog[i++] = LD(BPF_REG_2, major);
    prog[i++] = LD(BPF_REG_3, minor);
    for (size_t n = 0; n < sizeof(paths)/sizeof(paths[0]); ++n) {
        struct stat st;
        if (stat(paths[n], &st) || !S_ISCHR(st.st_mode)) return -1;
        prog[i++] = NE(BPF_REG_2, major(st.st_rdev), 3);
        prog[i++] = NE(BPF_REG_3, minor(st.st_rdev), 2);
        prog[i++] = RET(1);
        prog[i++] = EXIT;
    }
    prog[i++] = RET(0);
    prog[i++] = EXIT;
    union bpf_attr attr = {.prog_type=BPF_PROG_TYPE_CGROUP_DEVICE, .insn_cnt=i,
                           .insns=(uintptr_t)prog, .license=(uintptr_t)"GPL"};
    int program = bpf_call(BPF_PROG_LOAD, &attr);
    if (program < 0) return -1;
    int dir = open(group, O_DIRECTORY|O_RDONLY|O_CLOEXEC);
    if (dir < 0) { close(program); return -1; }
    attr=(union bpf_attr){.target_fd=dir, .attach_bpf_fd=program, .attach_type=BPF_CGROUP_DEVICE,
                           .attach_flags=BPF_F_ALLOW_MULTI};
    int rc=bpf_call(BPF_PROG_ATTACH,&attr);
    close(program);
    close(dir);
    return rc;
}

int main(int argc, char **argv) {
    if (argc < 3 || geteuid() != 0) return 2;
    if (install_device_policy(argv[1])) { perror("early keyboard device filter"); return 1; }
    // Linux clears all dropped bounding capabilities on exec of this ordinary root binary.
    for (int cap=0; ; ++cap) {
        if (prctl(PR_CAPBSET_READ, cap) < 0) {
            if (errno == EINVAL) break;
            return 1;
        }
        if (cap != CAP_SYS_TTY_CONFIG && prctl(PR_CAPBSET_DROP, cap)) return 1;
    }
    execv(argv[2], &argv[2]);
    perror("exec keyboard");
    return 1;
}
