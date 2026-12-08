// SPDX-License-Identifier: MIT
// Galaxy S7 port: with HERO_LOG_STDERR=1 (the kernel sets it for backboardd, bsd/dev/herolte_gl.c), this
// process's stderr becomes a pipe whose lines go to the kernel log through the libdrm stand-in's herodrm_log
// (gpu/mesa/herodrm.c), so the shim's and Mesa's messages from inside a system daemon reach the USERDATA log
// ring that TWRP can read. At most HERO_LOG_MAX lines (default 3000), then one line saying the rest is dropped.
#include <fcntl.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* say() is defined in eagl.c (same dylib): write a diagnostic line to stderr. */
extern void say(const char *format, ...);

static void (*klog)(const char *fmt, ...);
static int log_fd = -1;

/*
 * A line in the drop zone's shim.log, like eagl.c's mark(): this file is the one piece of evidence that does not
 * depend on herodrm_log() reaching the kernel ring (which needs a HeroGPU connection) or on the kernel log keeping
 * it. The pump's own failures are written here, so "no lines from backboardd" can be told apart from "the shim
 * never loaded".
 */
static void
note(const char *format, ...)
{
    char line[256];
    va_list ap;
    int n, fd;

    va_start(ap, format);
    n = vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if (n > (int)sizeof(line) - 1) {
        n = sizeof(line) - 1;
    }
    fd = open("/private/var/herolte/shim.log", O_WRONLY | O_APPEND | O_CREAT, 0644);
    if (fd >= 0) {
        write(fd, line, (size_t)n);
        close(fd);
    }
}

/*
 * herodrm_log(), from the library behind libOSMesa. dlsym(RTLD_DEFAULT) finds it when the image is already in the
 * process's global scope (hero-run links it, and that is where this worked). In backboardd it was inserted by the
 * kernel and libdrm is only a dependency of the inserted library: there was no line from the shim in the kernel log
 * at all (edge-klog7). Loading it by name here, globally, settles it either way: if it loads, the pump works and says
 * who failed; if the file is missing, there is nothing to say and the log stays empty.
 */
static void *
find_klog(void)
{
    void *found = dlsym(RTLD_DEFAULT, "herodrm_log");
    if (found == NULL) {
        void *drm = dlopen("/private/var/herolte/lib/libdrm.2.dylib", RTLD_LAZY | RTLD_GLOBAL);
        if (drm != NULL) {
            found = dlsym(drm, "herodrm_log");
        }
    }
    return found;
}

static void *pump(void *arg) {
    (void)arg;
    char buf[1024], line[512];
    size_t len = 0;
    long max = getenv("HERO_LOG_MAX") ? atol(getenv("HERO_LOG_MAX")) : 3000, sent = 0;
    const char *prog = getprogname();
    for (;;) {
        ssize_t n = read(log_fd, buf, sizeof buf);
        if (n <= 0) {
            // iOS 26 backboardd went quiet after its first 13 lines (boots 26k7/26k7b): say why, if this is it
            klog("%s: stderr pump stopped: read %zd, errno %d", prog, n, errno);
            return NULL;
        }
        for (ssize_t i = 0; i < n; i++) {
            char c = buf[i];
            if (c != '\n' && len < sizeof line - 1) { line[len++] = c; continue; }
            line[len] = 0;
            // herodrm_log() also prints its line to stderr: it is already in the kernel log.
            if (len && strncmp(line, "herodrm: ", 9) != 0) {
                if (sent < max) klog("%s: %s", prog, line);
                else if (sent == max) klog("%s: further stderr lines dropped (HERO_LOG_MAX %ld)", prog, max);
                sent++;
            }
            len = 0;
        }
    }
}

// Extra KEY=VALUE lines for the shim (debug and trace switches) from the drop zone, so they change without a new
// kernel: the kernel only sets DYLD_INSERT_LIBRARIES and HERO_LOG_STDERR.
static void load_gl_env(void) {
    FILE *f = fopen("/private/var/herolte/gl.env", "r");
    char line[256];
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
    }
    if (f) fclose(f);
}

__attribute__((constructor)) static void hero_log_init(void) {
    if (getenv("HERO_LOG_STDERR")) load_gl_env();
    const char *on = getenv("HERO_LOG_STDERR");
    if (!on || *on != '1') return;
    klog = (void (*)(const char *, ...))find_klog();
    if (!klog) {
        note("shim: %s (pid %d): herodrm_log not found, the kernel log stays empty\n", getprogname(), getpid());
        say("shim: %s (pid %d): herodrm_log not found, the kernel log stays empty\n", getprogname(), getpid());
        return;
    }
    int fds[2];
    if (pipe(fds) != 0) {
        note("shim: %s (pid %d): no pipe for stderr (errno %d)\n", getprogname(), getpid(), errno);
        klog("%s: EAGL shim loaded (pid %d), no pipe for stderr (errno %d)", getprogname(), getpid(), errno);
        return;
    }
    if (dup2(fds[1], STDERR_FILENO) < 0) { close(fds[0]); close(fds[1]);
        note("shim: %s (pid %d): stderr not redirected (errno %d)\n", getprogname(), getpid(), errno);
        klog("%s: EAGL shim loaded (pid %d), stderr not redirected (errno %d)", getprogname(), getpid(), errno);
        return;
    }
    close(fds[1]);
    log_fd = fds[0];
    setvbuf(stderr, NULL, _IOLBF, 0);
    pthread_t t;
    if (pthread_create(&t, NULL, pump, NULL) == 0) pthread_detach(t);
    note("shim: %s (pid %d): stderr -> kernel log\n", getprogname(), getpid());
    klog("%s: EAGL shim loaded (pid %d), stderr -> kernel log", getprogname(), getpid());
}
