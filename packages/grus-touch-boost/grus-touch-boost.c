/*
 * Mi 9 SE: while a finger is on the screen and shortly after, raise the lowest clock of the graphics chip
 * and let the apps run on the fast cores.
 *
 * The graphics chip's clock follows its load in steps of 50 ms, but a page slides in within 300 ms. Without
 * help the whole movement is drawn at the idle clock of 180 MHz, where a frame takes 13 ms of the 16.7 ms
 * there are. Likewise an app that is started by a tap begins on a slow core at a low clock.
 *
 * Measured on the Mi 9 SE, 28 Dec 2026:
 *   opening and closing the app list, late frames of 37
 *     180 MHz 18-22    267 MHz 8-20    355 MHz 12-20    430 MHz 3-10    504 MHz 1-3    610 MHz 1
 *
 * The kernel is told to wake this program for "finger down", "last finger up" and the side buttons only,
 * not for movements. It sleeps the rest of the time.
 *
 * Some things move without a finger: the display is turned, a message arrives. Whatever draws that (phoc) writes
 * a byte to the pipe given with -p, that's worth as much as a short touch.
 *
 * Usage: grus-touch-boost [-c HERTZ] [-u PERCENT] [-t MILLISECONDS] [-p PIPE] [EVENT-DEVICE...]
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_DEVICES 8
#define LONGEST 10000
#define BITS(n) (((n) + 63) / 64)
#define TEST(a, b) ((a)[(b) / 64] >> ((b) % 64) & 1)

static volatile sig_atomic_t quit;
static bool boosted;

/* A file and what's in it with and without a finger on the screen */
typedef struct {
  const char *pattern;
  char        path[256];
  char        normal[32];
  char        boost[32];
  /* So many groups above have to allow it as well */
  int         parents;
  int         fd;
} Target;

static Target targets[] = {
  { .pattern = "/sys/class/devfreq/5000000.gpu/min_freq", .boost = "504000000", .fd = -1 },
  /* All apps of the user, also those that are just being started */
  { .pattern = "/sys/fs/cgroup/user.slice/user-1*.slice/user@*.service/app.slice/cpu.uclamp.min",
    .boost = "50", .parents = 3, .fd = -1 },
};
#define N_TARGETS (sizeof targets / sizeof *targets)

static void on_signal (int sig) { (void)sig; quit = 1; }

/* The user's files only exist while somebody is logged in */
static bool
find_target (Target *t)
{
  glob_t found = { 0 };
  bool ok = false;

  if (t->fd >= 0)
    close (t->fd);
  t->fd = -1;

  if (glob (t->pattern, 0, NULL, &found) == 0) {
    int fd = open (found.gl_pathv[0], O_RDWR | O_CLOEXEC);
    ssize_t len = fd < 0 ? -1 : read (fd, t->normal, sizeof t->normal - 1);

    ok = len > 0 && snprintf (t->path, sizeof t->path, "%s", found.gl_pathv[0]) < (int) sizeof t->path;
    if (ok) {
      t->normal[len] = 0;
      t->normal[strcspn (t->normal, "\n")] = 0;
      t->fd = fd;
    } else if (fd >= 0) {
      close (fd);
    }
  }
  globfree (&found);

  /* A group's floor is limited by the ones above. Raising those has no effect on their other groups */
  for (int i = 0; ok && i < t->parents; i++) {
    const char *name = strrchr (t->path, '/');
    char dir[sizeof t->path], path[sizeof t->path + 32];
    int fd;

    snprintf (dir, sizeof dir, "%s", t->path);
    for (int up = 0; up < i + 2; up++)
      *strrchr (dir, '/') = 0;
    snprintf (path, sizeof path, "%s%s", dir, name);
    fd = open (path, O_WRONLY | O_CLOEXEC);
    if (fd < 0 || write (fd, "max", 3) < 0)
      fprintf (stderr, "Can't change %s: %s\n", path, strerror (errno));
    if (fd >= 0)
      close (fd);
  }

  return ok;
}

/* Fails if the file is gone, also when there's a new one of that name after the next login */
static bool
write_target (const Target *t, const char *value)
{
  return t->fd >= 0 && pwrite (t->fd, value, strlen (value), 0) > 0;
}

/* Raising is repeated each time, in case something else changed the values in between */
static void
set_boost (bool on)
{
  if (!on && !boosted)
    return;

  for (size_t i = 0; i < N_TARGETS; i++) {
    Target *t = &targets[i];

    if (!write_target (t, on ? t->boost : t->normal) && on && find_target (t))
      write_target (t, t->boost);
  }
  boosted = on;
}

/* Only wake up for the given keys of a device, false if it has none of them */
static bool
watch_keys (int fd)
{
  static const int wanted[] = { BTN_TOUCH, KEY_POWER, KEY_VOLUMEUP, KEY_VOLUMEDOWN };
  __u64 has[BITS (KEY_CNT)] = { 0 }, keys[BITS (KEY_CNT)] = { 0 }, none[BITS (KEY_CNT)] = { 0 };
  bool any = false;

  if (ioctl (fd, EVIOCGBIT (EV_KEY, sizeof has), has) < 0)
    return false;

  for (size_t i = 0; i < sizeof wanted / sizeof *wanted; i++) {
    if (TEST (has, wanted[i])) {
      keys[wanted[i] / 64] |= 1ULL << (wanted[i] % 64);
      any = true;
    }
  }

  for (int type = EV_SYN + 1; any && type < EV_CNT; type++) {
    struct input_mask mask = { .type = type, .codes_size = sizeof keys,
                               .codes_ptr = (__u64) (unsigned long) (type == EV_KEY ? keys : none) };

    ioctl (fd, EVIOCSMASK, &mask);
  }

  return any;
}

/* Anybody may write to it: all one can get is a faster clock for a moment */
static int
make_pipe (const char *path)
{
  int fd;

  unlink (path);
  if (mkfifo (path, 0622) < 0 || chmod (path, 0622) < 0) {
    fprintf (stderr, "Can't make %s: %s\n", path, strerror (errno));
    return -1;
  }

  /* With our own writer there's never an end of file */
  fd = open (path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  return fd;
}

static long long
now_ms (void)
{
  struct timespec ts;

  clock_gettime (CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

int
main (int argc, char *argv[])
{
  struct pollfd fds[MAX_DEVICES];
  int hold = 1500, n = 0, opt, pipe_fd = -1;
  long long until = 0;
  glob_t found = { 0 };
  struct sigaction sa = { .sa_handler = on_signal };

  while ((opt = getopt (argc, argv, "c:p:t:u:")) != -1) {
    switch (opt) {
    case 'c': snprintf (targets[0].boost, sizeof targets[0].boost, "%s", optarg); break;
    case 'p': pipe_fd = make_pipe (optarg); break;
    case 't': hold = atoi (optarg); break;
    case 'u': snprintf (targets[1].boost, sizeof targets[1].boost, "%s", optarg); break;
    default: return 2;
    }
  }

  for (size_t i = 0; i < N_TARGETS; i++)
    find_target (&targets[i]);

  if (optind == argc)
    glob ("/dev/input/event*", 0, NULL, &found);
  for (int i = optind; i < argc && n < MAX_DEVICES - 1; i++) {
    int fd = open (argv[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);

    if (fd >= 0) {
      watch_keys (fd);
      fds[n++] = (struct pollfd) { fd, POLLIN, 0 };
    }
  }
  for (size_t i = 0; i < found.gl_pathc && n < MAX_DEVICES - 1; i++) {
    int fd = open (found.gl_pathv[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);

    if (fd >= 0 && watch_keys (fd))
      fds[n++] = (struct pollfd) { fd, POLLIN, 0 };
    else if (fd >= 0)
      close (fd);
  }
  globfree (&found);
  if (n == 0) {
    fprintf (stderr, "No touchscreen found\n");
    return 1;
  }
  if (pipe_fd >= 0)
    fds[n++] = (struct pollfd) { pipe_fd, POLLIN, 0 };

  sigaction (SIGTERM, &sa, NULL);
  sigaction (SIGINT, &sa, NULL);
  printf ("%d devices, lowest clock %s, while touched %s; floor for apps %s, while touched %s\n",
          n, targets[0].normal, targets[0].boost, targets[1].normal, targets[1].boost);
  fflush (stdout);

  while (!quit) {
    int wait = -1;

    if (boosted) {
      long long left = until - now_ms ();

      if (left <= 0) {
        set_boost (false);
        continue;
      }
      wait = left;
    }

    if (poll (fds, n, wait) < 0 && errno != EINTR)
      break;

    for (int i = 0; i < n; i++) {
      struct input_event ev[16];
      ssize_t got;

      if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        /* The device is gone, start over */
        quit = 2;
        break;
      }

      if (fds[i].fd == pipe_fd) {
        char bytes[256];

        if (fds[i].revents & POLLIN && read (pipe_fd, bytes, sizeof bytes) > 0) {
          long long then = now_ms () + hold;

          set_boost (true);
          /* A finger may be there for longer */
          if (then > until)
            until = then;
        }
        continue;
      }

      while (fds[i].revents & POLLIN && (got = read (fds[i].fd, ev, sizeof ev)) >= (ssize_t) sizeof *ev) {
        for (size_t e = 0; e < got / sizeof *ev; e++) {
          if (ev[e].type != EV_KEY || ev[e].value > 1)
            continue;

          if (ev[e].value)
            set_boost (true);
          /* The chip finds the right clock by itself when a finger stays for long */
          until = now_ms () + (ev[e].value ? LONGEST : hold);
        }
      }
    }
  }

  set_boost (false);
  return quit == 1 ? 0 : 1;
}
