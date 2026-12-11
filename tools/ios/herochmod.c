/*
 * herochmod: give the drop zone the permissions backboardd needs.
 *
 * /private/var/herolte was created 0744 root:wheel. Launchd runs
 * backboardd as mobile (com.apple.backboardd.plist, UserName= mobile),
 * so mobile cannot traverse the drop zone: dyld cannot read the
 * injected libheroeagl.dylib or create DYLD_PRINT_TO_FILE, and both
 * failures are silent (launchd sends stderr to /dev/null). The kernel
 * injects the environment and answers AMFI 0x37 correctly - the files
 * are just unreachable for that user.
 *
 * The kernel's drop installer calls hdrop_mkdir(DROP_DIR, 0755) on
 * every boot, but keeps an existing directory as it is (EEXIST). This
 * tool runs as root through hero-run's test hook and fixes the mode;
 * the change is journaled and survives the next mount.
 *
 * HERO_RESTART_BACKBOARD=1 in test.env also restarts backboardd, so
 * the shim loads in the same boot instead of the next one.
 */
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <unistd.h>

#define DROP_DIR "/private/var/herolte"
#define LOG_PATH DROP_DIR "/chmod.log"

static FILE *logfile;

static void
logmsg(const char *format, ...)
{
	va_list ap;

	if (logfile == NULL) {
		logfile = fopen(LOG_PATH, "a");
	}
	va_start(ap, format);
	if (logfile != NULL) {
		vfprintf(logfile, format, ap);
		fputc('\n', logfile);
		fflush(logfile);
	}
	va_end(ap);

	va_start(ap, format);
	vprintf(format, ap);
	putchar('\n');
	fflush(stdout);
	va_end(ap);
}

static void
fix_mode(const char *path, mode_t mode)
{
	struct stat st;

	if (stat(path, &st) != 0) {
		logmsg("herochmod: %s: %s", path, strerror(errno));
		return;
	}
	if (chmod(path, mode) != 0) {
		logmsg("herochmod: chmod %s to %04o: %s", path, (unsigned)mode, strerror(errno));
		return;
	}
	logmsg("herochmod: %s: %04o -> %04o", path, (unsigned)(st.st_mode & 07777), (unsigned)mode);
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
	const char *restart = getenv("HERO_RESTART_BACKBOARD");

	logmsg("herochmod: pid %d, fixing the drop zone", getpid());
	fix_mode(DROP_DIR, 0755);
	fix_mode(DROP_DIR "/shim.log", 0666);
	fix_mode(DROP_DIR "/dyld.log", 0666);
	fix_mode(DROP_DIR "/envdump.log", 0666);

	if (restart != NULL && restart[0] != '\0' && strcmp(restart, "0") != 0) {
		pid_t pid = find_pid("backboardd");
		if (pid <= 0) {
			logmsg("herochmod: backboardd is not running");
		} else if (kill(pid, SIGKILL) != 0) {
			logmsg("herochmod: kill backboardd[%d]: %s", pid, strerror(errno));
		} else {
			logmsg("herochmod: backboardd[%d] killed; launchd restarts it with the shim", pid);
		}
	}
	logmsg("herochmod: done");
	return 0;
}
