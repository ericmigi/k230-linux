#define _GNU_SOURCE
#include <arpa/inet.h>
#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/if_addr.h>
#include <net/route.h>
#include <net/if.h>
#include <openssl/sha.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <stddef.h>

#define URL "https://httpbingo.org/uuid"
#define HOST "httpbingo.org"
#define IFACE "wlan0"
#define DNS "2606:4700:4700::1111"
#define SOCKPATH "/run/cyberdeck-service/net-result.sock"
#define MAX_BODY 192
static double uptime(void) {
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec + 1e-9 * t.tv_nsec;
}
#define EVENT(ev, fmt, ...)                                                                        \
    printf("{\"event\":\"" ev "\",\"uptime\":%.3f," fmt "}\n", uptime(), __VA_ARGS__)

static bool have_route(void) {
    FILE *f = fopen("/proc/net/ipv6_route", "r");
    if (!f) {
        return false;
    }
    char line[512], dest[33], dev[IF_NAMESIZE];
    unsigned plen, flags;
    bool ok = false;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%32s %x %*s %*s %*s %*s %*s %*s %x %15s", dest, &plen, &flags, dev) ==
                4 &&
            plen == 0 && !strcmp(dest, "00000000000000000000000000000000") && !strcmp(dev, IFACE) &&
            (flags & RTF_UP) && !(flags & RTF_REJECT)) {
            ok = true;
            break;
        }
    }
    fclose(f);
    return ok;
}

static bool address_ready(char out[INET6_ADDRSTRLEN]) {
    FILE *f = fopen("/proc/net/if_inet6", "r");
    if (!f) {
        return false;
    }
    char addr[33], dev[IF_NAMESIZE];
    unsigned int scope, flags;
    bool ok = false;
    while (fscanf(f, "%32s %*x %*x %x %x %15s", addr, &scope, &flags, dev) == 4) {
        if (strcmp(dev, IFACE) || scope ||
            (flags & (IFA_F_TENTATIVE | IFA_F_OPTIMISTIC | IFA_F_DADFAILED | IFA_F_DEPRECATED)) ||
            strlen(addr) != 32 || (addr[0] != '2' && addr[0] != '3')) {
            continue;
        }
        struct in6_addr ip;
        for (int i = 0; i < 16; i++) {
            ip.s6_addr[i] =
                (unsigned char)strtoul((char[3]){addr[i * 2], addr[i * 2 + 1], 0}, NULL, 16);
        }
        if (inet_ntop(AF_INET6, &ip, out, INET6_ADDRSTRLEN)) {
            ok = true;
            break;
        }
    }
    fclose(f);
    return ok && have_route();
}

static bool private_resolver(void) {
    // Always create our own namespace, even when invoked outside the bench wrapper.
    if (unshare(CLONE_NEWNS) || mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL)) {
        return false;
    }
    if (access("/etc/resolv.conf", F_OK)) {
        char link[PATH_MAX];
        ssize_t n = readlink("/etc/resolv.conf", link, sizeof(link) - 1);
        if (n < 0) {
            return false;
        }
        link[n] = 0;
        const char *target = NULL;
        if (!strcmp(link, "../run/systemd/resolve/stub-resolv.conf") ||
            !strcmp(link, "/run/systemd/resolve/stub-resolv.conf")) {
            target = "/run/systemd/resolve/stub-resolv.conf";
        }
        if (!strcmp(link, "../run/systemd/resolve/resolv.conf") ||
            !strcmp(link, "/run/systemd/resolve/resolv.conf")) {
            target = "/run/systemd/resolve/resolv.conf";
        }
        if (!target) {
            return false;
        }
        if ((mkdir("/run/systemd", 0755) && errno != EEXIST) ||
            (mkdir("/run/systemd/resolve", 0755) && errno != EEXIST) ||
            mount("tmpfs", "/run/systemd/resolve", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755")) {
            return false;
        }
        int fd = open(target, O_CREAT | O_WRONLY | O_CLOEXEC, 0644);
        if (fd < 0) {
            return false;
        }
        close(fd);
    }
    char src[] = "/run/blinix-v6-resolv.XXXXXX";
    int fd = mkostemp(src, O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const char config[] = "nameserver " DNS "\noptions timeout:1 attempts:2\n";
    bool ok = write(fd, config, sizeof(config) - 1) == (ssize_t)(sizeof(config) - 1);
    if (ok) {
        ok = mount(src, "/etc/resolv.conf", NULL, MS_BIND, NULL) == 0;
    }
    int saved = errno;
    close(fd);
    if (unlink(src) && ok) {
        return false;
    }
    errno = saved;
    return ok;
}

struct body {
    size_t len;
    unsigned char bytes[MAX_BODY];
};
static size_t append(void *data, size_t size, size_t count, void *arg) {
    struct body *b = arg;
    if (size && count > (MAX_BODY - b->len) / size) {
        return 0;
    }
    size_t n = size * count;
    memcpy(b->bytes + b->len, data, n);
    b->len += n;
    return n;
}

static bool authenticated_ack(int s, const char *expected, uint32_t id) {
    char buf[128];
    struct iovec v = {buf, sizeof(buf)};
    union {
        struct cmsghdr align;
        char bytes[CMSG_SPACE(sizeof(struct ucred))];
    } control;
    struct msghdr msg = {.msg_iov = &v,
                         .msg_iovlen = 1,
                         .msg_control = control.bytes,
                         .msg_controllen = sizeof(control.bytes)};
    ssize_t n = recvmsg(s, &msg, MSG_DONTWAIT);
    if (n < 0 || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC))) {
        return false;
    }
    bool root = false;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_CREDENTIALS &&
            c->cmsg_len == CMSG_LEN(sizeof(struct ucred))) {
            struct ucred cred;
            memcpy(&cred, CMSG_DATA(c), sizeof(cred));
            root = cred.uid == 0;
        }
    }
    (void)id;
    return root && n == (ssize_t)strlen(expected) && !memcmp(buf, expected, (size_t)n);
}

static bool deliver(uint32_t id, const struct body *body, double end) {
    uint32_t netid = htonl(id);
    uint16_t status = htons(200);
    char ack[40];
    snprintf(ack, sizeof(ack), "DELIVERED %u", id);
    unsigned char frame[6 + MAX_BODY];
    memcpy(frame, &netid, 4);
    memcpy(frame + 4, &status, 2);
    memcpy(frame + 6, body->bytes, body->len);
    int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    struct sockaddr_un local = {.sun_family = AF_UNIX},
                       peer = {.sun_family = AF_UNIX, .sun_path = SOCKPATH};
    int n = snprintf(local.sun_path + 1, sizeof(local.sun_path) - 1, "blinix-v6-%ld-%u",
                     (long)getpid(), id);
    int enable = 1;
    if (s < 0) {
        return false;
    }
    bool ok = false;
    if (setsockopt(s, SOL_SOCKET, SO_PASSCRED, &enable, sizeof(enable)) ||
        bind(s, (struct sockaddr *)&local, offsetof(struct sockaddr_un, sun_path) + 1 + n)) {
        goto done;
    }
    while (uptime() < end) {
        if (connect(s, (struct sockaddr *)&peer, sizeof(peer)) == 0 &&
            send(s, frame, 6 + body->len, MSG_NOSIGNAL) == (ssize_t)(6 + body->len)) {
            struct pollfd p = {.fd = s, .events = POLLIN};
            if (poll(&p, 1, 400) > 0 && authenticated_ack(s, ack, id)) {
                ok = true;
                break;
            }
        }
        usleep(50000);
    }
done:
    close(s);
    return ok;
}

static pid_t ping_start(void) {
    pid_t parent = getpid(), p = fork();
    if (p != 0) {
        return p;
    }
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent) {
        _exit(1);
    }
    int fd = open("/dev/null", O_RDWR);
    if (fd < 0) {
        _exit(1);
    }
    dup2(fd, 1);
    dup2(fd, 2);
    close(fd);
    execl("/usr/bin/ping", "ping", "-6", "-n", "-I", IFACE, "-c", "1", "-W", "2", "-w", "4", HOST,
          NULL);
    _exit(127);
}

static bool fetch(CURL *h, struct body *body, double end) {
    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Cache-Control: no-cache");
#define OPT(key, value)                                                                            \
    if (curl_easy_setopt(h, key, value) != CURLE_OK)                                               \
    goto done
    bool ok = false;
    OPT(CURLOPT_URL, URL);
    OPT(CURLOPT_PROTOCOLS_STR, "https");
    OPT(CURLOPT_PROXY, "");
    OPT(CURLOPT_IPRESOLVE, (long)CURL_IPRESOLVE_V6);
    OPT(CURLOPT_INTERFACE, "if!" IFACE);
    OPT(CURLOPT_SSL_VERIFYPEER, 1L);
    OPT(CURLOPT_SSL_VERIFYHOST, 2L);
    OPT(CURLOPT_CAINFO, "/etc/ssl/certs/ca-certificates.crt");
    OPT(CURLOPT_FOLLOWLOCATION, 0L);
    OPT(CURLOPT_WRITEFUNCTION, append);
    OPT(CURLOPT_WRITEDATA, body);
    OPT(CURLOPT_USERAGENT, "Cyberdeck/1");
    OPT(CURLOPT_HTTPHEADER, headers);
    OPT(CURLOPT_NOSIGNAL, 1L);
    while (uptime() < end) {
        long remaining = (long)((end - uptime()) * 1000);
        if (remaining < 1) {
            break;
        }
        OPT(CURLOPT_TIMEOUT_MS, remaining < 5000 ? remaining : 5000L);
        body->len = 0;
        double t = uptime();
        CURLcode rc = curl_easy_perform(h);
        if (rc == CURLE_OK) {
            char *local = NULL, *remote = NULL;
            long status = 0, verify = 1;
            curl_off_t connect = 0, tls = 0;
            curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &status);
            curl_easy_getinfo(h, CURLINFO_SSL_VERIFYRESULT, &verify);
            curl_easy_getinfo(h, CURLINFO_PRIMARY_IP, &remote);
            curl_easy_getinfo(h, CURLINFO_LOCAL_IP, &local);
            curl_easy_getinfo(h, CURLINFO_CONNECT_TIME_T, &connect);
            curl_easy_getinfo(h, CURLINFO_APPCONNECT_TIME_T, &tls);
            struct in6_addr ip;
            if (status != 200 || verify || !body->len || !remote || !local ||
                inet_pton(AF_INET6, remote, &ip) != 1 || inet_pton(AF_INET6, local, &ip) != 1) {
                break;
            }
            printf("{\"event\":\"tcp\",\"uptime\":%.3f,\"remote\":\"%s\",\"local\":\"%s\"}\n",
                   t + connect * 1e-6, remote, local);
            printf("{\"event\":\"tls\",\"uptime\":%.3f,\"verified\":true}\n", t + tls * 1e-6);
            ok = true;
            break;
        }
        if (rc != CURLE_COULDNT_RESOLVE_HOST && rc != CURLE_COULDNT_CONNECT &&
            rc != CURLE_OPERATION_TIMEDOUT && rc != CURLE_RECV_ERROR) {
            fprintf(stderr, "HTTPS transfer failed: %s\n", curl_easy_strerror(rc));
            break;
        }
        EVENT("retry", "\"curl_code\":%d", (int)rc);
        usleep(150000);
    }
done:
    curl_slist_free_all(headers);
    return ok;
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], URL)) {
        return 2;
    }
    long timeout = 60;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--interface") && i + 1 < argc && !strcmp(argv[i + 1], IFACE)) {
            ++i;
        } else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) {
            char *e;
            timeout = strtol(argv[++i], &e, 10);
            if (*e || timeout < 1 || timeout > 300) {
                return 2;
            }
        } else {
            return 2;
        }
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    alarm((unsigned)timeout + 1);
    double end = uptime() + timeout;
    uint32_t id = 0;
    while (!id) {
        if (getrandom(&id, sizeof(id), 0) != (ssize_t)sizeof(id)) {
            return 1;
        }
    }
    EVENT("start", "\"request_id\":%u,\"host\":\"" HOST "\"", id);
    if (!private_resolver()) {
        perror("private resolver");
        return 1;
    }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        return 1;
    }
    CURL *h = curl_easy_init();
    if (!h) {
        return 1;
    }
    char addr[INET6_ADDRSTRLEN];
    while (!address_ready(addr)) {
        if (uptime() >= end) {
            return 1;
        }
        usleep(20000);
    }
    EVENT("ipv6_ready",
          "\"address\":\"%s\",\"resolver_source\":\"bench-cloudflare\",\"resolver\":\"" DNS "\"",
          addr);
    pid_t ping = ping_start();
    struct body body = {0};
    bool ok = fetch(h, &body, end);
    if (ok) {
        unsigned char digest[SHA256_DIGEST_LENGTH];
        char hex[2 * SHA256_DIGEST_LENGTH + 1];
        SHA256(body.bytes, body.len, digest);
        for (size_t i = 0; i < sizeof(digest); i++) {
            snprintf(hex + 2 * i, 3, "%02x", digest[i]);
        }
        EVENT("https_reply", "\"request_id\":%u,\"status\":200,\"length\":%zu,\"sha256\":\"%s\"",
              id, body.len, hex);
        ok = deliver(id, &body, end);
        if (ok) {
            EVENT("transport_ack", "\"request_id\":%u", id);
        }
    }
    int status = 0;
    bool pong = ping > 0 && waitpid(ping, &status, 0) == ping && WIFEXITED(status) &&
                WEXITSTATUS(status) == 0;
    EVENT("icmp", "\"success\":%s", pong ? "true" : "false");
    curl_easy_cleanup(h);
    curl_global_cleanup();
    return ok && pong ? 0 : 1;
}
