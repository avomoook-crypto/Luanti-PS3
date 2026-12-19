#ifndef LUANTI_PS3_POLL_H
#define LUANTI_PS3_POLL_H

/*
 * Minimal poll(2) compatibility for PSL1GHT/Newlib.
 * Luanti's UDP socket backend only needs readability checks for one fd.
 */
#include <sys/select.h>
#include <sys/time.h>

#ifndef POLLIN
#define POLLIN 0x0001
#endif

#ifndef POLLERR
#define POLLERR 0x0008
#endif

#ifndef POLLHUP
#define POLLHUP 0x0010
#endif

#ifndef POLLNVAL
#define POLLNVAL 0x0020
#endif

struct pollfd {
    int fd;
    short events;
    short revents;
};

static inline int poll(struct pollfd *fds, unsigned long nfds, int timeout_ms)
{
    fd_set readfds;
    fd_set exceptfds;
    struct timeval timeout;
    struct timeval *timeout_ptr = 0;
    int max_fd = -1;
    unsigned long i;
    int result;
    int ready = 0;

    FD_ZERO(&readfds);
    FD_ZERO(&exceptfds);

    for (i = 0; i < nfds; ++i) {
        fds[i].revents = 0;
        if (fds[i].fd < 0) {
            fds[i].revents = POLLNVAL;
            ++ready;
            continue;
        }
        if (fds[i].events & POLLIN)
            FD_SET(fds[i].fd, &readfds);
        FD_SET(fds[i].fd, &exceptfds);
        if (fds[i].fd > max_fd)
            max_fd = fds[i].fd;
    }

    if (timeout_ms >= 0) {
        timeout.tv_sec = timeout_ms / 1000;
        timeout.tv_usec = (timeout_ms % 1000) * 1000;
        timeout_ptr = &timeout;
    }

    if (max_fd < 0)
        return ready;

    result = select(max_fd + 1, &readfds, 0, &exceptfds, timeout_ptr);
    if (result <= 0)
        return result;

    for (i = 0; i < nfds; ++i) {
        if (fds[i].fd < 0)
            continue;
        if ((fds[i].events & POLLIN) && FD_ISSET(fds[i].fd, &readfds))
            fds[i].revents |= POLLIN;
        if (FD_ISSET(fds[i].fd, &exceptfds))
            fds[i].revents |= POLLERR;
        if (fds[i].revents)
            ++ready;
    }
    return ready;
}

#endif
