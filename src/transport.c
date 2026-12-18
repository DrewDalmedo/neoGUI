#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "transport.h"

#include "util.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <limits.h>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

enum { KIND_PIPES, KIND_SOCKET };

struct Transport {
    int kind;
    HANDLE read;    /* child's stdout, or the named pipe */
    HANDLE write;   /* child's stdin, or the named pipe (same handle) */
    HANDLE process; /* NULL for a connection */
    SOCKET sock;
};

static void win_error(char *err, size_t errlen, const char *what)
{
    DWORD code = GetLastError();
    char text[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, text,
                   (DWORD)sizeof(text), NULL);
    size_t n = strlen(text);
    while (n > 0 && (text[n - 1] == '\r' || text[n - 1] == '\n' || text[n - 1] == '.')) {
        text[--n] = '\0';
    }
    snprintf(err, errlen, "%s: %s (error %lu)", what, text, (unsigned long)code);
}

static wchar_t *to_wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = xmalloc(sizeof(wchar_t) * (size_t)(n > 0 ? n : 1));
    if (n <= 0 || MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        w[0] = 0;
    }
    return w;
}

/* One argument as CommandLineToArgvW reads it back. */
static void quote_arg(Buf *cmd, const char *arg)
{
    if (cmd->len) {
        buf_append_char(cmd, ' ');
    }
    if (arg[0] != '\0' && strpbrk(arg, " \t\n\v\"") == NULL) {
        buf_append_str(cmd, arg);
        return;
    }
    buf_append_char(cmd, '"');
    for (const char *p = arg;; ++p) {
        size_t backslashes = 0;
        while (*p == '\\') {
            ++p;
            ++backslashes;
        }
        if (*p == '\0') {
            for (size_t i = 0; i < backslashes * 2; ++i) {
                buf_append_char(cmd, '\\');
            }
            break;
        }
        if (*p == '"') {
            for (size_t i = 0; i < backslashes * 2 + 1; ++i) {
                buf_append_char(cmd, '\\');
            }
        } else {
            for (size_t i = 0; i < backslashes; ++i) {
                buf_append_char(cmd, '\\');
            }
        }
        buf_append_char(cmd, *p);
    }
    buf_append_char(cmd, '"');
}

Transport *transport_spawn(const char *const *argv, char *err, size_t errlen)
{
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE in_read = NULL, in_write = NULL, out_read = NULL, out_write = NULL;
    if (!CreatePipe(&in_read, &in_write, &sa, 0) || !CreatePipe(&out_read, &out_write, &sa, 0)) {
        win_error(err, errlen, "could not create a pipe");
        return NULL;
    }
    /* Only the child's ends are inherited. */
    SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

    Buf cmd = {0};
    for (size_t i = 0; argv[i]; ++i) {
        quote_arg(&cmd, argv[i]);
    }
    wchar_t *wcmd = to_wide(buf_cstr(&cmd));

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    /* A GUI program has no console, and Neovim should not open one. */
    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                             NULL, NULL, &si, &pi);
    free(wcmd);
    CloseHandle(in_read);
    CloseHandle(out_write);
    if (!ok) {
        char what[512];
        snprintf(what, sizeof(what), "could not start %s", argv[0]);
        win_error(err, errlen, what);
        buf_free(&cmd);
        CloseHandle(in_write);
        CloseHandle(out_read);
        return NULL;
    }
    buf_free(&cmd);
    CloseHandle(pi.hThread);
    Transport *t = xcalloc(1, sizeof(*t));
    t->kind = KIND_PIPES;
    t->read = out_read;
    t->write = in_write;
    t->process = pi.hProcess;
    t->sock = INVALID_SOCKET;
    return t;
}

Transport *transport_connect(const char *address, char *err, size_t errlen)
{
    const char *colon = strrchr(address, ':');
    bool tcp = !str_starts_with(address, "\\\\") && colon && colon != address && colon[1] != '\0';
    if (!tcp) {
        wchar_t *w = to_wide(address);
        HANDLE pipe = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        free(w);
        if (pipe == INVALID_HANDLE_VALUE) {
            char what[512];
            snprintf(what, sizeof(what), "could not open %s", address);
            win_error(err, errlen, what);
            return NULL;
        }
        Transport *t = xcalloc(1, sizeof(*t));
        t->kind = KIND_PIPES;
        t->read = pipe;
        t->write = pipe;
        t->sock = INVALID_SOCKET;
        return t;
    }

    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        snprintf(err, errlen, "could not start Windows sockets");
        return NULL;
    }
    char *host = xstrndup(address, (size_t)(colon - address));
    if (host[0] == '[' && host[strlen(host) - 1] == ']') {
        memmove(host, host + 1, strlen(host));
        host[strlen(host) - 1] = '\0';
    }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(host, colon + 1, &hints, &res);
    free(host);
    if (rc != 0) {
        snprintf(err, errlen, "could not resolve %s", address);
        return NULL;
    }
    SOCKET sock = INVALID_SOCKET;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock == INVALID_SOCKET) {
            continue;
        }
        if (connect(sock, ai->ai_addr, (int)ai->ai_addrlen) == 0) {
            break;
        }
        closesocket(sock);
        sock = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (sock == INVALID_SOCKET) {
        snprintf(err, errlen, "could not connect to %s", address);
        return NULL;
    }
    Transport *t = xcalloc(1, sizeof(*t));
    t->kind = KIND_SOCKET;
    t->sock = sock;
    return t;
}

long transport_read(Transport *t, void *buf, size_t len)
{
    if (t->kind == KIND_SOCKET) {
        int n = recv(t->sock, buf, (int)MIN(len, (size_t)INT_MAX), 0);
        return n < 0 ? -1 : n;
    }
    DWORD got = 0;
    if (!ReadFile(t->read, buf, (DWORD)MIN(len, (size_t)0x7fffffff), &got, NULL)) {
        DWORD code = GetLastError();
        return (code == ERROR_BROKEN_PIPE || code == ERROR_PIPE_NOT_CONNECTED) ? 0 : -1;
    }
    return (long)got;
}

bool transport_write(Transport *t, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        if (t->kind == KIND_SOCKET) {
            int n = send(t->sock, p, (int)MIN(len, (size_t)INT_MAX), 0);
            if (n <= 0) {
                return false;
            }
            p += n;
            len -= (size_t)n;
        } else {
            DWORD put = 0;
            if (!t->write || !WriteFile(t->write, p, (DWORD)MIN(len, (size_t)0x7fffffff), &put, NULL)) {
                return false;
            }
            p += put;
            len -= put;
        }
    }
    return true;
}

void transport_shutdown(Transport *t)
{
    if (t->kind == KIND_SOCKET) {
        shutdown(t->sock, SD_BOTH);
    } else if (t->process) {
        if (t->write) {
            CloseHandle(t->write);
            t->write = NULL;
        }
    } else {
        /* A named pipe: cancel the reader's pending read. */
        CancelIoEx(t->read, NULL);
    }
}

int transport_wait(Transport *t)
{
    if (!t->process) {
        return 0;
    }
    WaitForSingleObject(t->process, INFINITE);
    DWORD code = 0;
    if (!GetExitCodeProcess(t->process, &code)) {
        return -1;
    }
    return (int)code;
}

void transport_free(Transport *t)
{
    if (!t) {
        return;
    }
    if (t->kind == KIND_SOCKET) {
        closesocket(t->sock);
        WSACleanup();
    } else {
        if (t->write && t->write != t->read) {
            CloseHandle(t->write);
        }
        if (t->read) {
            CloseHandle(t->read);
        }
    }
    if (t->process) {
        CloseHandle(t->process);
    }
    free(t);
}

#else /* POSIX */

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

struct Transport {
    int read_fd;
    int write_fd; /* the same as read_fd for a socket */
    pid_t pid;    /* 0 for a connection */
    bool socket;
};

static void ignore_sigpipe(void)
{
    /* A write to a Neovim that has gone returns an error rather than
       ending this program. */
    signal(SIGPIPE, SIG_IGN);
}

Transport *transport_spawn(const char *const *argv, char *err, size_t errlen)
{
    ignore_sigpipe();
    int in[2], out[2];
    if (pipe(in) != 0) {
        snprintf(err, errlen, "could not create a pipe: %s", strerror(errno));
        return NULL;
    }
    if (pipe(out) != 0) {
        snprintf(err, errlen, "could not create a pipe: %s", strerror(errno));
        close(in[0]);
        close(in[1]);
        return NULL;
    }
    /* This side's ends stay out of the child and of any later child. */
    fcntl(in[1], F_SETFD, FD_CLOEXEC);
    fcntl(out[0], F_SETFD, FD_CLOEXEC);

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&fa, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&fa, in[0]);
    posix_spawn_file_actions_addclose(&fa, out[1]);
    pid_t pid = 0;
    int rc = posix_spawnp(&pid, argv[0], &fa, NULL, (char *const *)argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(in[0]);
    close(out[1]);
    if (rc != 0) {
        snprintf(err, errlen, "could not start %s: %s", argv[0], strerror(rc));
        close(in[1]);
        close(out[0]);
        return NULL;
    }
    Transport *t = xcalloc(1, sizeof(*t));
    t->read_fd = out[0];
    t->write_fd = in[1];
    t->pid = pid;
    return t;
}

static int connect_unix(const char *path, char *err, size_t errlen)
{
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof(addr.sun_path)) {
        snprintf(err, errlen, "the socket path is too long: %s", path);
        return -1;
    }
    memcpy(addr.sun_path, path, strlen(path));
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(err, errlen, "could not create a socket: %s", strerror(errno));
        return -1;
    }
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        snprintf(err, errlen, "could not connect to %s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static int connect_tcp(const char *address, const char *colon, char *err, size_t errlen)
{
    char *host = xstrndup(address, (size_t)(colon - address));
    size_t hl = strlen(host);
    if (hl >= 2 && host[0] == '[' && host[hl - 1] == ']') {
        memmove(host, host + 1, hl - 2);
        host[hl - 2] = '\0';
    }
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(host, colon + 1, &hints, &res);
    free(host);
    if (rc != 0) {
        snprintf(err, errlen, "could not resolve %s: %s", address, gai_strerror(rc));
        return -1;
    }
    int fd = -1;
    int last_errno = 0;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            last_errno = errno;
            continue;
        }
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            break;
        }
        last_errno = errno;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        snprintf(err, errlen, "could not connect to %s: %s", address, strerror(last_errno));
    }
    return fd;
}

Transport *transport_connect(const char *address, char *err, size_t errlen)
{
    ignore_sigpipe();
    const char *colon = strrchr(address, ':');
    bool tcp = strchr(address, '/') == NULL && colon && colon != address && colon[1] != '\0';
    int fd = tcp ? connect_tcp(address, colon, err, errlen) : connect_unix(address, err, errlen);
    if (fd < 0) {
        return NULL;
    }
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    Transport *t = xcalloc(1, sizeof(*t));
    t->read_fd = fd;
    t->write_fd = fd;
    t->socket = true;
    return t;
}

long transport_read(Transport *t, void *buf, size_t len)
{
    for (;;) {
        ssize_t n = read(t->read_fd, buf, len);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return (long)n;
    }
}

bool transport_write(Transport *t, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        if (t->write_fd < 0) {
            return false;
        }
        ssize_t n = write(t->write_fd, p, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        p += n;
        len -= (size_t)n;
    }
    return true;
}

void transport_shutdown(Transport *t)
{
    if (t->socket) {
        shutdown(t->read_fd, SHUT_RDWR);
    } else if (t->write_fd >= 0) {
        close(t->write_fd);
        t->write_fd = -1;
    }
}

int transport_wait(Transport *t)
{
    if (t->pid <= 0) {
        return 0;
    }
    int status = 0;
    pid_t r;
    do {
        r = waitpid(t->pid, &status, 0);
    } while (r < 0 && errno == EINTR);
    t->pid = 0;
    if (r < 0) {
        return -1;
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return -1;
}

void transport_free(Transport *t)
{
    if (!t) {
        return;
    }
    if (t->write_fd >= 0 && t->write_fd != t->read_fd) {
        close(t->write_fd);
    }
    if (t->read_fd >= 0) {
        close(t->read_fd);
    }
    free(t);
}

#endif
