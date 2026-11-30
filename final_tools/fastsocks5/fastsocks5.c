#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#define DEFAULT_ADDR "127.0.0.1"
#define DEFAULT_PORT 1080
#define MAX_CREDENTIAL 255
#define RELAY_BUF 16384

static char listen_addr[INET6_ADDRSTRLEN] = DEFAULT_ADDR;
static int listen_port = DEFAULT_PORT;
static int use_ipv6 = 0;
static char username[MAX_CREDENTIAL + 1];
static char password[MAX_CREDENTIAL + 1];
static int credentials_set = 0;

static int read_exact(int fd, void *buf, size_t len) {
    unsigned char *p = (unsigned char *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = recv(fd, p + done, len - done, 0);
        if (n == 0) return -1;
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

static int write_exact(int fd, const void *buf, size_t len) {
    const unsigned char *p = (const unsigned char *)buf;
    size_t done = 0;
    while (done < len) {
#ifdef MSG_NOSIGNAL
        ssize_t n = send(fd, p + done, len - done, MSG_NOSIGNAL);
#else
        ssize_t n = send(fd, p + done, len - done, 0);
#endif
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        done += (size_t)n;
    }
    return 0;
}

/* Constant-time comparison for equal-length credential strings. */
static int secure_equal(const unsigned char *a, size_t alen,
                        const char *b, size_t blen) {
    size_t i;
    unsigned int diff = (unsigned int)(alen ^ blen);
    size_t n = alen > blen ? alen : blen;
    for (i = 0; i < n; ++i) {
        unsigned char x = i < alen ? a[i] : 0;
        unsigned char y = i < blen ? (unsigned char)b[i] : 0;
        diff |= (unsigned int)(x ^ y);
    }
    return diff == 0;
}

static int authenticate_userpass(int client_fd) {
    unsigned char ver, ulen, plen;
    unsigned char user[MAX_CREDENTIAL], pass[MAX_CREDENTIAL];
    unsigned char reply[2] = {0x01, 0x01};

    if (read_exact(client_fd, &ver, 1) < 0 ||
        read_exact(client_fd, &ulen, 1) < 0) return -1;
    if (ver != 0x01 || ulen == 0) goto send_reply;
    if (read_exact(client_fd, user, ulen) < 0 ||
        read_exact(client_fd, &plen, 1) < 0) return -1;
    if (plen == 0) goto send_reply;
    if (read_exact(client_fd, pass, plen) < 0) return -1;

    if (secure_equal(user, ulen, username, strlen(username)) &&
        secure_equal(pass, plen, password, strlen(password))) {
        reply[1] = 0x00;
    }

send_reply:
    if (write_exact(client_fd, reply, sizeof(reply)) < 0) return -1;
    return reply[1] == 0x00 ? 0 : -1;
}

static int negotiate_method(int client_fd) {
    unsigned char header[2];
    unsigned char methods[255];
    unsigned char reply[2] = {0x05, 0xFF};
    unsigned int i;

    if (read_exact(client_fd, header, sizeof(header)) < 0) return -1;
    if (header[0] != 0x05 || header[1] == 0) {
        (void)write_exact(client_fd, reply, sizeof(reply));
        return -1;
    }
    if (read_exact(client_fd, methods, header[1]) < 0) return -1;

    /* This server deliberately NEVER accepts SOCKS5 no-auth (0x00). */
    for (i = 0; i < header[1]; ++i) {
        if (methods[i] == 0x02) {
            reply[1] = 0x02;
            break;
        }
    }
    if (write_exact(client_fd, reply, sizeof(reply)) < 0) return -1;
    if (reply[1] != 0x02) return -1;
    return authenticate_userpass(client_fd);
}

static unsigned char connect_target(int *remote_fd, unsigned char atyp,
                                   const unsigned char *addr, uint16_t port) {
    struct addrinfo hints, *res = NULL, *p;
    char service[6], host[256];
    unsigned char rep = 0x01;

    memset(&hints, 0, sizeof(hints));
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_family = AF_UNSPEC;

    if (atyp == 0x01) {
        hints.ai_family = AF_INET;
        if (!inet_ntop(AF_INET, addr, host, sizeof(host))) return 0x01;
    } else if (atyp == 0x04) {
        hints.ai_family = AF_INET6;
        if (!inet_ntop(AF_INET6, addr, host, sizeof(host))) return 0x01;
    } else if (atyp == 0x03) {
        /* Domain address is already NUL-terminated by the request parser. */
        if (strlen((const char *)addr) == 0) return 0x04;
        strncpy(host, (const char *)addr, sizeof(host) - 1);
        host[sizeof(host) - 1] = '\0';
    } else {
        return 0x08;
    }

    snprintf(service, sizeof(service), "%u", (unsigned int)port);
    if (getaddrinfo(host, service, &hints, &res) != 0) return 0x04;

    for (p = res; p != NULL; p = p->ai_next) {
        int fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
            *remote_fd = fd;
            rep = 0x00;
            break;
        }
        if (errno == ECONNREFUSED) rep = 0x05;
        else if (errno == ENETUNREACH || errno == EHOSTUNREACH) rep = 0x03;
        else if (errno == ETIMEDOUT) rep = 0x06;
        close(fd);
    }
    freeaddrinfo(res);
    return rep;
}

static int send_socks_reply(int client_fd, unsigned char rep,
                            const struct sockaddr_storage *bound,
                            socklen_t bound_len) {
    unsigned char out[22];
    size_t n = 0;
    (void)bound_len;
    out[n++] = 0x05;
    out[n++] = rep;
    out[n++] = 0x00;
    if (bound && bound->ss_family == AF_INET6) {
        const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)bound;
        out[n++] = 0x04;
        memcpy(out + n, &a->sin6_addr, 16); n += 16;
        memcpy(out + n, &a->sin6_port, 2); n += 2;
    } else if (bound && bound->ss_family == AF_INET) {
        const struct sockaddr_in *a = (const struct sockaddr_in *)bound;
        out[n++] = 0x01;
        memcpy(out + n, &a->sin_addr, 4); n += 4;
        memcpy(out + n, &a->sin_port, 2); n += 2;
    } else {
        out[n++] = 0x01;
        memset(out + n, 0, 6); n += 6;
    }
    return write_exact(client_fd, out, n);
}

static int handle_connect_request(int client_fd, int *remote_fd) {
    unsigned char h[4], addr[256], len, portbuf[2];
    uint16_t port;
    unsigned char rep;
    struct sockaddr_storage bound;
    socklen_t bound_len = sizeof(bound);

    if (read_exact(client_fd, h, sizeof(h)) < 0) return -1;
    if (h[0] != 0x05 || h[2] != 0x00) return -1;
    if (h[1] != 0x01) {
        (void)send_socks_reply(client_fd, 0x07, NULL, 0);
        return -1;
    }

    if (h[3] == 0x01) {
        if (read_exact(client_fd, addr, 4) < 0) return -1;
        addr[4] = '\0';
    } else if (h[3] == 0x04) {
        if (read_exact(client_fd, addr, 16) < 0) return -1;
        addr[16] = '\0';
    } else if (h[3] == 0x03) {
        if (read_exact(client_fd, &len, 1) < 0 || len == 0) return -1;
        if (read_exact(client_fd, addr, len) < 0) return -1;
        addr[len] = '\0';
    } else {
        (void)send_socks_reply(client_fd, 0x08, NULL, 0);
        return -1;
    }
    if (read_exact(client_fd, portbuf, 2) < 0) return -1;
    memcpy(&port, portbuf, 2);
    port = ntohs(port);

    rep = connect_target(remote_fd, h[3], addr, port);
    if (rep != 0x00) {
        (void)send_socks_reply(client_fd, rep, NULL, 0);
        return -1;
    }

    memset(&bound, 0, sizeof(bound));
    if (getsockname(*remote_fd, (struct sockaddr *)&bound, &bound_len) < 0) {
        close(*remote_fd); *remote_fd = -1;
        (void)send_socks_reply(client_fd, 0x01, NULL, 0);
        return -1;
    }
    if (send_socks_reply(client_fd, 0x00, &bound, bound_len) < 0) {
        close(*remote_fd); *remote_fd = -1;
        return -1;
    }
    return 0;
}

struct relay_args { int src; int dst; };
static void *relay_copy(void *arg) {
    struct relay_args *a = (struct relay_args *)arg;
    unsigned char buf[RELAY_BUF];
    for (;;) {
        ssize_t n = recv(a->src, buf, sizeof(buf), 0);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (write_exact(a->dst, buf, (size_t)n) < 0) break;
    }
    (void)shutdown(a->dst, SHUT_WR);
    return NULL;
}

static void relay(int client_fd, int remote_fd) {
    pthread_t t1, t2;
    struct relay_args a = {client_fd, remote_fd};
    struct relay_args b = {remote_fd, client_fd};
    int r1 = pthread_create(&t1, NULL, relay_copy, &a);
    int r2 = pthread_create(&t2, NULL, relay_copy, &b);
    if (r1 == 0) pthread_join(t1, NULL);
    else (void)shutdown(remote_fd, SHUT_RDWR);
    if (r2 == 0) pthread_join(t2, NULL);
    else (void)shutdown(client_fd, SHUT_RDWR);
}

static void *client_worker(void *arg) {
    int client_fd = *(int *)arg;
    int remote_fd = -1;
    free(arg);

    if (negotiate_method(client_fd) == 0 &&
        handle_connect_request(client_fd, &remote_fd) == 0) {
        relay(client_fd, remote_fd);
    }
    if (remote_fd >= 0) close(remote_fd);
    close(client_fd);
    return NULL;
}

static int start_listener(void) {
    int fd, yes = 1;
    if (use_ipv6) {
        struct sockaddr_in6 a;
        memset(&a, 0, sizeof(a));
        a.sin6_family = AF_INET6;
        a.sin6_port = htons((uint16_t)listen_port);
        if (inet_pton(AF_INET6, listen_addr, &a.sin6_addr) != 1) {
            fprintf(stderr, "Invalid IPv6 listen address: %s\n", listen_addr);
            return -1;
        }
        fd = socket(AF_INET6, SOCK_STREAM, 0);
        if (fd < 0) return -1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) { close(fd); return -1; }
    } else {
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_port = htons((uint16_t)listen_port);
        if (inet_pton(AF_INET, listen_addr, &a.sin_addr) != 1) {
            fprintf(stderr, "Invalid IPv4 listen address: %s\n", listen_addr);
            return -1;
        }
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) return -1;
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0) { close(fd); return -1; }
    }
    if (listen(fd, 128) < 0) { close(fd); return -1; }
    return fd;
}

static void usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s -u USER -P PASS [-6] [-a ADDRESS] [-p PORT]\n"
        "  -u USER     SOCKS5 username (1..255 bytes)\n"
        "  -P PASS     SOCKS5 password (1..255 bytes)\n"
        "  -a ADDRESS  listen address (default 127.0.0.1; IPv6 with -6)\n"
        "  -p PORT     listen port (default 1080)\n"
        "  -6          use IPv6 listener\n", prog);
}

int main(int argc, char **argv) {
    int opt, listen_fd;
    signal(SIGPIPE, SIG_IGN);

    while ((opt = getopt(argc, argv, "6a:p:u:P:h")) != -1) {
        switch (opt) {
        case '6': use_ipv6 = 1; strncpy(listen_addr, "::1", sizeof(listen_addr) - 1); break;
        case 'a':
            if (strlen(optarg) >= sizeof(listen_addr)) {
                fprintf(stderr, "Listen address too long\n"); return EXIT_FAILURE;
            }
            strcpy(listen_addr, optarg); break;
        case 'p': {
            char *end = NULL; long v = strtol(optarg, &end, 10);
            if (!end || *end || v < 1 || v > 65535) {
                fprintf(stderr, "Invalid port: %s\n", optarg); return EXIT_FAILURE;
            }
            listen_port = (int)v; break;
        }
        case 'u':
            if (strlen(optarg) == 0 || strlen(optarg) > MAX_CREDENTIAL) {
                fprintf(stderr, "Username must be 1..255 bytes\n"); return EXIT_FAILURE;
            }
            strcpy(username, optarg); credentials_set |= 1; break;
        case 'P':
            if (strlen(optarg) == 0 || strlen(optarg) > MAX_CREDENTIAL) {
                fprintf(stderr, "Password must be 1..255 bytes\n"); return EXIT_FAILURE;
            }
            strcpy(password, optarg); credentials_set |= 2; break;
        case 'h': usage(argv[0]); return EXIT_SUCCESS;
        default: usage(argv[0]); return EXIT_FAILURE;
        }
    }
    if (credentials_set != 3) {
        fprintf(stderr, "Authentication credentials are required; use -u USER -P PASS\n");
        usage(argv[0]); return EXIT_FAILURE;
    }

    listen_fd = start_listener();
    if (listen_fd < 0) {
        perror("listen socket"); return EXIT_FAILURE;
    }
    fprintf(stderr, "SOCKS5 server listening on %s:%d (username/password required)\n",
            listen_addr, listen_port);

    for (;;) {
        int client_fd = accept(listen_fd, NULL, NULL);
        int *arg;
        pthread_t tid;
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            perror("accept"); continue;
        }
        arg = (int *)malloc(sizeof(*arg));
        if (!arg) { close(client_fd); continue; }
        *arg = client_fd;
        if (pthread_create(&tid, NULL, client_worker, arg) != 0) {
            close(client_fd); free(arg); continue;
        }
        pthread_detach(tid);
    }
}
