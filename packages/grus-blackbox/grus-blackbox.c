// SPDX-License-Identifier: MIT
/* grus-blackbox: says which program was running on a processor core that stopped answering.
 *
 * One small thread sits on every core and writes down the time once a second. When the note of one core
 * is older than STALE_MS, another core's thread writes a report to DIR: who was running on the silent core
 * (from the scheduler's debug file), which programs wait behind it, which interrupts it handled last, and
 * the end of the kernel log. Each part is forced to disk before the next one is read, because the system
 * may die while the report is written. Nothing else is done: no restart, no kill.
 *
 * Build: gcc -O2 -Wall -pthread -o grus-blackbox grus-blackbox.c        Run as root (service grus-blackbox).
 * Test:  grus-blackbox test N    pretends that core N is silent and writes a report once.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DIR_OUT   "/var/log/grus-blackbox"
#define STALE_MS  6000
#define MAXCPU    16
#define IRQBUF    (96 * 1024)

static int ncpu;
static volatile long long beat[MAXCPU];          /* monotonic ms of the last note; -1: core not watched (offline) */
static volatile int reported[MAXCPU];
static volatile int fake = -1;                   /* test: this core's thread stops writing notes */
static char irq_now[IRQBUF], irq_before[IRQBUF]; /* two pictures of /proc/interrupts, about 10 s apart */
static volatile int irq_len_now, irq_len_before;

static long long now_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

static int slurp(const char *path, char *buf, int size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK), n = 0, r;
    if (fd < 0) return -1;
    while (n < size - 1 && (r = read(fd, buf + n, size - 1 - n)) > 0) n += r;
    close(fd); buf[n] = 0; return n;
}

static void out(int fd, const char *fmt, ...)
{
    char line[2048]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line, fmt, ap); va_end(ap);
    if (n > (int)sizeof line - 1) n = sizeof line - 1;
    if (write(fd, line, n) < 0) { /* nothing to be done */ }
}

static void copy(int fd, const char *title, const char *path, int limit)
{
    static __thread char buf[64 * 1024];
    int n = slurp(path, buf, limit < (int)sizeof buf ? limit : (int)sizeof buf);
    out(fd, "--- %s (%s)\n", title, path);
    if (n < 0) out(fd, "(not readable: %s)\n", strerror(errno));
    else { if (write(fd, buf, n) < 0) { } if (n && buf[n - 1] != '\n') out(fd, "\n"); }
}

/* cmdline has NUL between words */
static void copy_words(int fd, const char *title, const char *path)
{
    char buf[1024]; int n = slurp(path, buf, sizeof buf);
    for (int i = 0; i < n - 1; i++) if (!buf[i]) buf[i] = ' ';
    out(fd, "--- %s (%s)\n%s\n", title, path, n > 0 ? buf : "(empty or not readable)");
}

/* the part "cpu#N" of the scheduler's debug file, and curr->pid of every core */
static int sched_part(int fd, int cpu)
{
    static char buf[768 * 1024];
    int n = slurp("/sys/kernel/debug/sched/debug", buf, sizeof buf), curr = -1, c = -1;
    if (n <= 0) { out(fd, "--- scheduler debug file not readable: %s\n", strerror(errno)); return -1; }
    out(fd, "--- running on each core (pid 0 = idle)\n");
    for (char *l = buf, *e; l < buf + n; l = e + 1) {
        e = strchr(l, '\n'); if (!e) e = buf + n;
        if (!strncmp(l, "cpu#", 4)) c = atoi(l + 4);
        char *p = strstr(l, ".curr->pid");
        if (p && p < e) {
            int pid = atoi(strchr(p, ':') + 1); char comm[64] = "?", path[64];
            snprintf(path, sizeof path, "/proc/%d/comm", pid);
            if (pid > 0 && slurp(path, comm, sizeof comm) > 0) comm[strcspn(comm, "\n")] = 0;
            out(fd, "core %d: pid %d %s%s\n", c, pid, pid > 0 ? comm : "(idle)", c == cpu ? "   <-- the silent core" : "");
            if (c == cpu) curr = pid;
        }
    }
    char tag[16]; snprintf(tag, sizeof tag, "cpu#%d", cpu);
    char *s = strstr(buf, tag);
    if (s) {
        char *e = strstr(s + 4, "\ncpu#"); int len = e ? (int)(e - s) : (int)strlen(s);
        if (len > 48 * 1024) len = 48 * 1024;
        out(fd, "--- scheduler's view of core %d\n", cpu);
        if (write(fd, s, len) < 0) { }
        out(fd, "\n");
    }
    return curr;
}

/* programs that are runnable and were last on this core */
static void waiting(int fd, int cpu)
{
    DIR *d = opendir("/proc"); struct dirent *e; int shown = 0;
    out(fd, "--- runnable (state R) and last seen on core %d: pid, name, kernel time ticks\n", cpu);
    while (d && (e = readdir(d)) && shown < 60) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char tdir[300]; snprintf(tdir, sizeof tdir, "/proc/%s/task", e->d_name);
        DIR *t = opendir(tdir); struct dirent *te;
        while (t && (te = readdir(t)) && shown < 60) {
            if (te->d_name[0] < '0' || te->d_name[0] > '9') continue;
            char path[600], st[1024]; snprintf(path, sizeof path, "%s/%s/stat", tdir, te->d_name);
            if (slurp(path, st, sizeof st) <= 0) continue;
            char *rp = strrchr(st, ')'); if (!rp) continue;
            char state = rp[2]; long stime = 0; int proc = -1, f = 3;   /* field 3 = state */
            for (char *p = rp + 2; *p; p++) if (*p == ' ') { f++; if (f == 15) stime = atol(p + 1); if (f == 39) { proc = atoi(p + 1); break; } }
            if (state == 'R' && proc == cpu) { *rp = 0; out(fd, "%s %s) stime=%ld\n", te->d_name, strchr(st, '(') ? strchr(st, '(') : "?", stime); shown++; }
        }
        if (t) closedir(t);
    }
    if (d) closedir(d);
    if (!shown) out(fd, "(none)\n");
}

/* interrupts whose count on this core changed between the two last pictures */
static void irqs(int fd, int cpu)
{
    static char a[IRQBUF], b[IRQBUF];
    int la = irq_len_before, lb = irq_len_now, shown = 0;
    if (la <= 0 || lb <= 0) { out(fd, "--- interrupts: no two pictures yet\n"); return; }
    memcpy(a, irq_before, la); a[la] = 0; memcpy(b, irq_now, lb); b[lb] = 0;
    out(fd, "--- interrupts that core %d handled in the last ~10-20 s before it went silent: count, line\n", cpu);
    for (char *l = b, *e; *l; l = e + 1) {
        e = strchr(l, '\n'); if (!e) break; *e = 0;
        char *colon = strchr(l, ':'); if (!colon) continue;
        int klen = colon - l + 1; char key[40]; if (klen >= (int)sizeof key) continue;
        memcpy(key, l, klen); key[klen] = 0;
        char *o = strstr(a, key);
        while (o && o != a && o[-1] != '\n') o = strstr(o + 1, key);
        if (!o) continue;
        unsigned long vn = 0, vo = 0; char *p = colon + 1, *q = o + klen;
        for (int i = 0; i <= cpu; i++) { vn = strtoul(p, &p, 10); vo = strtoul(q, &q, 10); }
        if (vn != vo) { out(fd, "%8lu  %.150s\n", vn - vo, l); shown++; }
    }
    if (!shown) out(fd, "(none changed)\n");
}

static void kernel_log(int fd)
{
    static char ring[200][512]; char rec[2048]; int n = 0, r;
    int k = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    out(fd, "--- end of the kernel log\n");
    if (k < 0) { out(fd, "(not readable)\n"); return; }
    while ((r = read(k, rec, sizeof rec - 1)) > 0 || (r < 0 && errno == EPIPE)) {
        if (r < 0) continue;
        rec[r] = 0; char *semi = strchr(rec, ';'); char *text = semi ? semi + 1 : rec;
        text[strcspn(text, "\n")] = 0;
        long long us = 0; sscanf(rec, "%*d,%*d,%lld", &us);
        snprintf(ring[n % 200], 512, "[%7lld.%03lld] %.480s", us / 1000000, us / 1000 % 1000, text); n++;
    }
    close(k);
    for (int i = n > 200 ? n - 200 : 0; i < n; i++) out(fd, "%s\n", ring[i % 200]);
}

static void report(int cpu, long long age)
{
    char name[128], when[32]; time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm);
    strftime(when, sizeof when, "%Y%m%d-%H%M%S", &tm);
    snprintf(name, sizeof name, DIR_OUT "/silent-core%d-%s.txt", cpu, when);
    int fd = open(name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return;
    long long now = now_ms();
    out(fd, "core %d has not answered for %lld ms (report written %s, %lld ms after start of the system)\n", cpu, age, when, now);
    for (int i = 0; i < ncpu; i++) out(fd, "core %d: last note %lld ms ago%s\n", i, beat[i] < 0 ? -1 : now - beat[i], beat[i] < 0 ? " (not watched)" : "");
    fsync(fd);
    int curr = sched_part(fd, cpu); fsync(fd);
    int k = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
    if (k >= 0) { char comm[64] = "?", path[64]; snprintf(path, sizeof path, "/proc/%d/comm", curr); if (curr > 0 && slurp(path, comm, sizeof comm) > 0) comm[strcspn(comm, "\n")] = 0;
        out(k, "<4>grus-blackbox: core %d silent for %lld ms; it was running pid %d (%s); report %s\n", cpu, age, curr, curr > 0 ? comm : curr == 0 ? "idle" : "unknown", name); close(k); }
    waiting(fd, cpu); fsync(fd);
    irqs(fd, cpu); fsync(fd);
    kernel_log(fd); fsync(fd);
    if (curr > 0) {                    /* last, because these can block if that program holds its own locks */
        char p[64];
        snprintf(p, sizeof p, "/proc/%d/stat", curr); copy(fd, "its stat line", p, 1024); fsync(fd);
        snprintf(p, sizeof p, "/proc/%d/wchan", curr); copy(fd, "where it waits, if it waits", p, 256);
        snprintf(p, sizeof p, "/proc/%d/syscall", curr); copy(fd, "system call it is in", p, 256); fsync(fd);
        snprintf(p, sizeof p, "/proc/%d/stack", curr); copy(fd, "kernel stack as last saved (stale while it runs)", p, 8192); fsync(fd);
        snprintf(p, sizeof p, "/proc/%d/cmdline", curr); copy_words(fd, "its command line", p); fsync(fd);
    }
    out(fd, "--- report complete\n"); fsync(fd); close(fd);
}

static void *watch(void *arg)
{
    int cpu = (long)arg;
    for (unsigned i = 0;; i++) {
        if (i % 30 == 0) {             /* a core that was switched off and on again loses its thread: put it back */
            cpu_set_t set; CPU_ZERO(&set); CPU_SET(cpu, &set);
            if (sched_setaffinity(0, sizeof set, &set)) { beat[cpu] = -1; sleep(5); continue; }
        }
        if (cpu != fake) beat[cpu] = now_ms();
        if (cpu == 0 && i % 10 == 0) {  /* core 0 also keeps the two pictures of the interrupt counts */
            memcpy(irq_before, irq_now, irq_len_now > 0 ? irq_len_now : 0); irq_len_before = irq_len_now;
            irq_len_now = slurp("/proc/interrupts", irq_now, IRQBUF);
        }
        long long now = now_ms();
        for (int c = 0; c < ncpu; c++) {
            if (c == cpu || beat[c] < 0) continue;
            long long age = now - beat[c];
            if (age > STALE_MS && __sync_bool_compare_and_swap(&reported[c], 0, 1)) report(c, age);
            else if (age < 2000 && reported[c] == 1 && __sync_bool_compare_and_swap(&reported[c], 1, 0)) {
                int k = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
                if (k >= 0) { out(k, "<5>grus-blackbox: core %d answers again\n", c); close(k); }
            }
        }
        struct timespec one = { 1, 0 }; nanosleep(&one, NULL);
    }
    return NULL;
}

int main(int argc, char **argv)
{
    ncpu = sysconf(_SC_NPROCESSORS_CONF); if (ncpu > MAXCPU) ncpu = MAXCPU;
    mkdir(DIR_OUT, 0700);
    if (mlockall(MCL_CURRENT | MCL_FUTURE)) { /* works without */ }
    if (nice(-10) == -1) { /* works without */ }
    long long start = now_ms();
    for (int c = 0; c < ncpu; c++) beat[c] = start;
    pthread_t th[MAXCPU]; pthread_attr_t small;         /* small stacks: all memory is locked, the default would lock 8 MB a thread */
    pthread_attr_init(&small); pthread_attr_setstacksize(&small, 256 * 1024);
    for (long c = 0; c < ncpu; c++) if (pthread_create(&th[c], &small, watch, (void *)c)) { perror("thread"); return 1; }
    if (argc == 3 && !strcmp(argv[1], "test")) {
        sleep(12); fake = atoi(argv[2]);
        fprintf(stderr, "test: core %d stops writing notes; a report should appear in " DIR_OUT " within %d s\n", fake, STALE_MS / 1000 + 2);
        sleep(STALE_MS / 1000 + 4); fake = -1; sleep(3); return 0;
    }
    pause();
    return 0;
}
