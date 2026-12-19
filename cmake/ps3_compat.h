#ifndef LUANTI_PS3_COMPAT_H
#define LUANTI_PS3_COMPAT_H

/*
 * PS3 portlibs supplies pthread-emb. Newlib's sys/types.h otherwise imports
 * its own sys/_pthreadtypes.h before pthread-emb's pthread.h is included,
 * producing conflicting pthread_t/mutex/condition types and sched_param.
 * Keep Newlib from declaring its competing pthread types on this target.
 */
#ifndef _SYS__PTHREADTYPES_H_
#define _SYS__PTHREADTYPES_H_
#endif

#include <time.h>

/* Newlib hides the POSIX timezone initializer under _ANSI_SOURCE. */
#ifdef __cplusplus
extern "C" {
#endif
void tzset(void);
int strcasecmp(const char *left, const char *right);
#ifdef __cplusplus
}
#endif

/*
 * The PPU Newlib headers forward-declare in6_addr but do not provide its
 * layout with the feature set used by this port. Luanti stores IPv6 addresses
 * in its Address union even when PS3 hostname resolution is IPv4-only.
 */
struct in6_addr {
    unsigned char s6_addr[16];
};
#ifndef INET6_ADDRSTRLEN
#define INET6_ADDRSTRLEN 46
#endif

/*
 * Compatibility definitions for the PS3 PPU Newlib environment.
 * The PS3 PPU is big-endian and the build uses _ANSI_SOURCE, which hides
 * several non-ISO math and endian helpers expected by Luanti.
 */

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_PI_2
#define M_PI_2 1.57079632679489661923
#endif
#ifndef M_PI_4
#define M_PI_4 0.78539816339744830962
#endif
#ifndef M_E
#define M_E 2.7182818284590452354
#endif
#ifndef M_SQRT2
#define M_SQRT2 1.41421356237309504880
#endif

/* Newlib's strict ANSI mode may omit the BSD timeval conversion helper. */
#ifndef TIMEVAL_TO_TIMESPEC
#define TIMEVAL_TO_TIMESPEC(tv, ts) do { \
    (ts)->tv_sec = (tv)->tv_sec; \
    (ts)->tv_nsec = (tv)->tv_usec * 1000; \
} while (0)
#endif

/* Big-endian conversions are identity operations on the PPU. */
#ifndef be16toh
#define be16toh(x) (x)
#endif
#ifndef be32toh
#define be32toh(x) (x)
#endif
#ifndef be64toh
#define be64toh(x) (x)
#endif
#ifndef htobe16
#define htobe16(x) (x)
#endif
#ifndef htobe32
#define htobe32(x) (x)
#endif
#ifndef htobe64
#define htobe64(x) (x)
#endif

/* Little-endian conversions reverse byte order on the big-endian PPU. */
#ifndef le16toh
#define le16toh(x) __builtin_bswap16(x)
#endif
#ifndef le32toh
#define le32toh(x) __builtin_bswap32(x)
#endif
#ifndef le64toh
#define le64toh(x) __builtin_bswap64(x)
#endif
#ifndef htole16
#define htole16(x) __builtin_bswap16(x)
#endif
#ifndef htole32
#define htole32(x) __builtin_bswap32(x)
#endif
#ifndef htole64
#define htole64(x) __builtin_bswap64(x)
#endif

#endif /* LUANTI_PS3_COMPAT_H */
