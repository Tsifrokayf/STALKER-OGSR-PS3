/* PlayStation 3 (PSL1GHT newlib) <time.h> extension adding POSIX clock_gettime & CLOCK_* IDs.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#ifndef _PS3_COMPAT_TIME_H
#define _PS3_COMPAT_TIME_H

#include_next <time.h>

#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME  0
#endif
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#endif
#ifndef CLOCK_MONOTONIC_RAW
#define CLOCK_MONOTONIC_RAW 4
#endif

#ifdef __cplusplus
extern "C" {
#endif

int clock_gettime(int clk_id, struct timespec* tp);

#ifdef __cplusplus
}
#endif

#endif /* _PS3_COMPAT_TIME_H */
