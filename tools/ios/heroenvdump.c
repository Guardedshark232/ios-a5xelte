/*
 * heroenvdump: the environment backboardd and SpringBoard really got.
 *
 * The kernel's herolte_gl_env() puts DYLD_INSERT_LIBRARIES and the dyld
 * print variables into their environment, and the AMFI hook answers
 * 0x37 - yet dyld 1066 writes no dyld.log and loads no shim. KERN_PROCARGS2
 * returns the strings on the process's initial stack, so this proves
 * whether the variables arrived, independently of dyld and of the AMFI hook.
 *
 * Runs as /private/var/herolte/test (root, autorun). It retries for a
 * while: backboardd and SpringBoard may still be starting when hero-run
 * launches it. Every line goes to the kernel log through libdrm's
 * herodrm_log(), and to /private/var/herolte/envdump.log as a fallback.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <dlfcn.h>

#define DROP_DIR "/private/var/herolte/"
#define MAX_BUF  (2 * 1024 * 1024)

static void (*klog)(const char *, ...);
static FILE *logfile;

static void
log_to_file(const char *line)
{
	if (logfile == NULL) {
		logfile = fopen(DROP_DIR "envdump.log", "a");
	}
	if (logfile != NULL) {
		fprintf(logfile, "%s\n", line);
		fflush(logfile);
	}
}

static void
logmsg(const char *fmt, ...)
{
	char line[1200];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (klog != NULL) {
		klog("%s", line);
	} else {
		printf("%s\n", line);
	}
	log_to_file(line);
}

static void
find_klog(void)
{
	void *drm = dlopen(DROP_DIR "lib/libdrm.2.dylib", RTLD_LAZY | RTLD_GLOBAL);

	klog = dlsym(RTLD_DEFAULT, "herodrm_log");
	if (klog == NULL && drm != NULL) {
		klog = dlsym(drm, "herodrm_log");
	}
}

/*
 * Print argc, the executable path, and every DYLD_/HERO/EAGL/OS_ACTIVITY
 * string of the process's environment. The data is: int argc, the
 * executable path (the kernel strips the "executable_path=" prefix), NUL
 * alignment, argc argv strings, then the environment strings.
 */
static int
dump_env(pid_t pid, const char *why)
{
	int mib[3] = { CTL_KERN, KERN_PROCARGS2, pid };
	size_t size = 0, got;
	char *buf, *p, *end;
	int argc, envn = 0, shown = 0, insert = 0, printfile = 0;

	if (sysctl(mib, 3, NULL, &size, NULL, 0) != 0 || size < sizeof(int) || size > MAX_BUF) {
		logmsg("heroenvdump: %s[%d]: size query failed: errno %d, size %zu", why, pid, errno, size);
		return 0;
	}
	/* Slack: a running process may have grown its argument area since the query. */
	buf = malloc(size + 4096);
	if (buf == NULL) {
		return 0;
	}
	got = size + 4096;
	if (sysctl(mib, 3, buf, &got, NULL, 0) != 0 || got < sizeof(int)) {
		logmsg("heroenvdump: %s[%d]: read failed: errno %d, got %zu", why, pid, errno, got);
		free(buf);
		return 0;
	}
	end = buf + got;
	argc = *(int *)buf;
	p = buf + sizeof(int);
	logmsg("heroenvdump: %s[%d]: argc %d, args %zu bytes, exec %s", why, pid, argc, got - sizeof(int),
	    p < end ? p : "(none)");
	while (p < end && *p != '\0') {
		p++;
	}
	if (p < end) {
		p++;
	}
	while (p < end && *p == '\0') {
		p++;
	}
	for (int i = 0; i < argc && p < end; i++) {
		p += strlen(p) + 1;
	}
	while (p < end && *p != '\0') {
		bool interesting = strncmp(p, "DYLD_", 5) == 0 || strncmp(p, "OS_ACTIVITY", 11) == 0 ||
		    strstr(p, "hero") != NULL || strstr(p, "HERO") != NULL || strstr(p, "EAGL") != NULL;
		if (strncmp(p, "DYLD_INSERT_LIBRARIES=", 22) == 0) {
			insert = 1;
		}
		if (strncmp(p, "DYLD_PRINT_TO_FILE=", 19) == 0) {
			printfile = 1;
		}
		if (interesting && shown < 60) {
			logmsg("heroenvdump: %s[%d]: env[%d] %.700s", why, pid, envn, p);
			shown++;
		}
		envn++;
		p += strlen(p) + 1;
	}
	logmsg("heroenvdump: %s[%d]: %d environment strings, DYLD_INSERT_LIBRARIES %d, DYLD_PRINT_TO_FILE %d",
	    why, pid, envn, insert, printfile);
	free(buf);
	return 1;
}

static pid_t
find_pid(const char *name)
{
	int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
	size_t size = 0, count;
	struct kinfo_proc *procs;
	pid_t found = -1;

	if (sysctl(mib, 3, NULL, &size, NULL, 0) != 0 || size == 0) {
		return -1;
	}
	procs = malloc(size);
	if (procs == NULL) {
		return -1;
	}
	if (sysctl(mib, 3, procs, &size, NULL, 0) == 0) {
		count = size / sizeof(*procs);
		for (size_t i = 0; i < count; i++) {
			if (strcmp(procs[i].kp_proc.p_comm, name) == 0) {
				found = procs[i].kp_proc.p_pid;
				break;
			}
		}
	}
	free(procs);
	return found;
}

int
main(void)
{
	int dumped_self = 0, dumped_bbd = 0, dumped_sb = 0;

	find_klog();
	logmsg("heroenvdump: pid %d, KERN_PROCARGS2 of backboardd and SpringBoard", getpid());
	if (!dumped_self) {
		dumped_self = dump_env(getpid(), "self");
	}
	for (int i = 0; i < 40 && !(dumped_bbd && dumped_sb); i++) {
		pid_t pid;
		if (!dumped_bbd && (pid = find_pid("backboardd")) > 0) {
			dumped_bbd = dump_env(pid, "backboardd");
		}
		if (!dumped_sb && (pid = find_pid("SpringBoard")) > 0) {
			dumped_sb = dump_env(pid, "SpringBoard");
		}
		if (!(dumped_bbd && dumped_sb)) {
			sleep(2);
		}
	}
	if (!dumped_bbd) {
		logmsg("heroenvdump: backboardd was not there");
	}
	if (!dumped_sb) {
		logmsg("heroenvdump: SpringBoard was not there");
	}
	logmsg("heroenvdump: done");
	return 0;
}
