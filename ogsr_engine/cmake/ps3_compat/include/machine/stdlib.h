/* PlayStation 3 newlib fix: <machine/stdlib.h> declares AltiVec vec_malloc/vec_free
 * without extern "C", conflicting with <machine/malloc.h> which wraps them in extern "C". */
#ifndef _PS3_COMPAT_MACHINE_STDLIB_H
#define _PS3_COMPAT_MACHINE_STDLIB_H

#ifdef __cplusplus
extern "C" {
#endif

#include_next <machine/stdlib.h>

#ifdef __cplusplus
}
#endif

#endif /* _PS3_COMPAT_MACHINE_STDLIB_H */
