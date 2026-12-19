// Luanti PS3 Newlib compatibility shims.
// These APIs are absent from the PS3 Newlib port or are not meaningful on
// the console's single-user filesystem.
#include <cerrno>
#include <cstddef>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

extern "C" int lstat(const char *path, struct stat *st)
{
    // PS3's application filesystem does not expose POSIX symlinks.
    return stat(path, st);
}

extern "C" int fchmod(int, mode_t) { return 0; }
extern "C" int fchown(int, uid_t, gid_t) { return 0; }
extern "C" uid_t geteuid(void) { return 0; }
extern "C" ssize_t readlink(const char *, char *, size_t)
{
    errno = ENOSYS;
    return -1;
}
extern "C" int utimes(const char *, const struct timeval *) { return 0; }

extern "C" int nanosleep(const struct timespec *req, struct timespec *rem)
{
    if (!req || req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec >= 1000000000L) {
        errno = EINVAL;
        return -1;
    }
    if (rem) {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    unsigned long long usec =
        static_cast<unsigned long long>(req->tv_sec) * 1000000ULL +
        (static_cast<unsigned long long>(req->tv_nsec) + 999ULL) / 1000ULL;
    while (usec) {
        useconds_t chunk = usec > 1000000ULL ? 1000000U : static_cast<useconds_t>(usec);
        if (usleep(chunk) != 0)
            return -1;
        usec -= chunk;
    }
    return 0;
}
