#ifndef __APPLE__
#define _POSIX_C_SOURCE 200809L
#endif
#include "agent.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach_time.h>
#define CURL_BIN "/opt/local/bin/curl"
static double now(void) {
    mach_timebase_info_data_t info;
    mach_timebase_info(&info);
    return (double)mach_absolute_time() * info.numer / info.denom / 1e9;
}
#else
#include <time.h>
#define CURL_BIN "/usr/bin/curl"
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
#endif

static volatile sig_atomic_t interrupted;
static void cancel(int sig) { (void)sig; interrupted = 1; }

static void close_fd(int *fd) {
    if (*fd >= 0) close(*fd);
    *fd = -1;
}

/* Nonblocking in both directions. The child never reads the terminal as stdin.
   Keep the process group leader unreaped until its output pipe has closed. */
char *process(const char *const argv[], const char *input, int timeout,
              size_t limit, int *status) {
    int in[2] = {-1,-1}, out[2] = {-1,-1}, w = 0;
    struct sigaction action, oldint, oldpipe;
    size_t left = input ? strlen(input) : 0, used = 0;
    char *result;
    double end = now() + timeout;
    pid_t pid;
    *status = 126;
    if (limit == SIZE_MAX || !(result = malloc(limit + 1))) return NULL;
    if (pipe(in) || pipe(out) || in[0] <= 2 || in[1] >= FD_SETSIZE ||
        out[0] >= FD_SETSIZE || fcntl(in[1], F_SETFL, O_NONBLOCK) < 0 ||
        fcntl(out[0], F_SETFL, O_NONBLOCK) < 0) goto done;
    memset(&action, 0, sizeof action);
    sigemptyset(&action.sa_mask);
    interrupted = 0;
    action.sa_handler = cancel;
    if (sigaction(SIGINT, &action, &oldint)) goto done;
    action.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &action, &oldpipe)) {
        sigaction(SIGINT, &oldint, NULL);
        goto done;
    }
    pid = fork();
    if (pid == 0) {
        action.sa_handler = SIG_DFL;
        sigaction(SIGINT, &action, NULL);
        sigaction(SIGPIPE, &action, NULL);
        unsetenv("DEEPSEEK_API_KEY");
        if (getenv("DEEPSEEK_API_KEY") || setpgid(0,0) || dup2(in[0], 0) < 0 ||
            dup2(out[1], 1) < 0 || dup2(out[1], 2) < 0) _exit(126);
        close(in[0]); close(in[1]); close(out[0]); close(out[1]);
        execvp(argv[0], (char *const *)argv);
        _exit(errno == ENOENT ? 127 : 126);
    }
    if (pid < 0) goto restore;
    setpgid(pid, pid);
    close_fd(&in[0]); close_fd(&out[1]);
    for (;;) {
        struct timeval tv = {0, 50000};
        fd_set reads, writes;
        int nfd, ready;
        if (interrupted || now() >= end) {
            *status = interrupted ? 130 : 124;
            break;
        }
        if (!left) close_fd(&in[1]);
        if (out[0] < 0) {
            pid_t r = waitpid(pid, &w, WNOHANG);
            if (r == pid) {
                *status = WIFEXITED(w) ? WEXITSTATUS(w) :
                          WIFSIGNALED(w) ? 128 + WTERMSIG(w) : 126;
                goto restore;
            }
            if (r < 0 && errno != EINTR) goto restore;
        }
        FD_ZERO(&reads); FD_ZERO(&writes);
        if (out[0] >= 0) FD_SET(out[0], &reads);
        if (in[1] >= 0) FD_SET(in[1], &writes);
        nfd = (out[0] > in[1] ? out[0] : in[1]) + 1;
        ready = select(nfd, &reads, &writes, NULL, &tv);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (in[1] >= 0 && FD_ISSET(in[1], &writes)) {
            ssize_t n = write(in[1], input, left > 8192 ? 8192 : left);
            if (n > 0) { input += n; left -= (size_t)n; }
            else if (n < 0 && errno != EINTR && errno != EAGAIN) close_fd(&in[1]);
        }
        if (out[0] >= 0 && FD_ISSET(out[0], &reads)) {
            char buf[8192];
            ssize_t n = read(out[0], buf, sizeof buf);
            if (n == 0) close_fd(&out[0]);
            else if (n > 0) {
                size_t room = limit - used;
                size_t count = (size_t)n > room ? room : (size_t)n;
                memcpy(result + used, buf, count);
                used += count;
                if (count < (size_t)n) { *status = 125; break; }
            } else if (errno != EAGAIN && errno != EINTR) break;
        }
    }
    kill(-pid, SIGKILL);
    kill(pid, SIGKILL);
    while (waitpid(pid, &w, 0) < 0 && errno == EINTR) {}
restore:
    sigaction(SIGPIPE, &oldpipe, NULL);
    sigaction(SIGINT, &oldint, NULL);
done:
    close_fd(&in[0]); close_fd(&in[1]); close_fd(&out[0]); close_fd(&out[1]);
    result[used] = '\0';
    return result;
}

static int loopback(const char *url) {
    const char *p;
    if (!strncmp(url, "http://127.0.0.1", 16)) p = url + 16;
    else if (!strncmp(url, "http://localhost", 16)) p = url + 16;
    else if (!strncmp(url, "http://[::1]", 12)) p = url + 12;
    else return 0;
    if (*p == ':') {
        size_t digits = strspn(++p, "0123456789");
        if (!digits || digits > 5) return 0;
        p += digits;
    }
    return !*p || *p == '/';
}

/* Feed curl a private config over a pipe. Neither the bearer token nor the
   request body appears in argv, the curl environment or a temporary file. */
static char *config(const char *key, const char *body) {
    size_t len = strlen(body);
    char *cfg, *p;
    if (len > 4 * 1024 * 1024) return NULL;
    cfg = malloc(2 * len + strlen(key) + 128);
    if (!cfg) return NULL;
    p = cfg + sprintf(cfg, "header = \"Authorization: Bearer %s\"\n"
                           "data-binary = \"", key);
    for (; *body; body++) {
        if (*body == '"' || *body == '\\') *p++ = '\\';
        *p++ = *body;
    }
    strcpy(p, "\"\n");
    return cfg;
}

cJSON *chat(cJSON *request) {
    const char *url = getenv("TURBOAGENT_URL");
    const char *key = getenv("DEEPSEEK_API_KEY");
    char *body, *cfg, *response, *code;
    cJSON *json = NULL;
    int status;
    if (!url || !*url) url = "https://api.deepseek.com/chat/completions";
    if (!key || !*key || strlen(key) > 4096 ||
        strspn(key,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.~+/=") != strlen(key)) {
        fprintf(stderr, "Missing or invalid DEEPSEEK_API_KEY.\n");
        return NULL;
    }
    if (strncmp(url,"https://",8) && !loopback(url)) {
        fprintf(stderr, "TURBOAGENT_URL requires HTTPS or HTTP on loopback.\n");
        return NULL;
    }
    body = cJSON_PrintUnformatted(request);
    if (!body) return NULL;
    cfg = config(key, body);
    cJSON_free(body);
    if (!cfg) {
        fprintf(stderr, "Cannot encode request (4 MiB limit).\n");
        return NULL;
    }
    {
        const char *args[] = {
            CURL_BIN, "-q", "--silent", "--show-error", "--globoff",
            "--connect-timeout", "15", "--max-time", "180",
            "--noproxy", loopback(url) ? "*" : "localhost,127.0.0.1,::1",
            "--header", "Content-Type: application/json",
            "--write-out", "\n%{http_code}", "--config", "-", "--url", url, NULL
        };
        response = process(args, cfg, 185, 4 * 1024 * 1024, &status);
    }
    {
        volatile char *p = cfg;
        while (*p) *p++ = 0;
        free(cfg);
    }
    if (!response) return NULL;
    if (status) {
        fprintf(stderr, "%s exited with status %d%s\n", CURL_BIN, status,
            status == 127 ? " (curl missing)" : status == 125 ? " (response too large)" :
            status == 130 ? " (cancelled)" : status == 60 ? " (certificate verification failed)" :
            status == 28 || status == 124 ? " (timeout)" : "");
    } else if (!(code = strrchr(response, '\n')) || strlen(code+1) != 3 ||
               strspn(code+1, "0123456789") != 3) {
        fprintf(stderr, "Missing HTTP status.\n");
    } else if (code[1] != '2') {
        fprintf(stderr, "Chat API HTTP %s\n", code+1);
    } else {
        *code = 0;
        json = cJSON_ParseWithOpts(response, NULL, 1);
        if (!cJSON_IsObject(json)) {
            fprintf(stderr, "Invalid JSON response from chat API.\n");
            cJSON_Delete(json);
            json = NULL;
        }
    }
    free(response);
    return json;
}
