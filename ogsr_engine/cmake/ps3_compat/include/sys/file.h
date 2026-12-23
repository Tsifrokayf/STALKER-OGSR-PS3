/* PlayStation 3 (PSL1GHT newlib) <sys/file.h> extension adding BSD flock() flags & prototype.
 * Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team
 */
#ifndef _PS3_COMPAT_SYS_FILE_H
#define _PS3_COMPAT_SYS_FILE_H

#include_next <sys/file.h>

#ifndef LOCK_SH
#define LOCK_SH 1
#endif
#ifndef LOCK_EX
#define LOCK_EX 2
#endif
#ifndef LOCK_NB
#define LOCK_NB 4
#endif
#ifndef LOCK_UN
#define LOCK_UN 8
#endif

#ifdef __cplusplus
extern "C" {
#endif

int flock(int fd, int operation);

#ifdef __cplusplus
}
#endif

#endif /* _PS3_COMPAT_SYS_FILE_H */
