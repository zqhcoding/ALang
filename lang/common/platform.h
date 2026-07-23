#ifndef __COMMON_PLATFORM_H__
#define __COMMON_PLATFORM_H__

#ifdef _WIN32
#ifndef ALANG_SSIZE_T_DEFINED
#define ALANG_SSIZE_T_DEFINED
#include <BaseTsd.h>
typedef SSIZE_T ssize_t;
#endif
#ifndef __attribute__
#define __attribute__(x)
#endif
#endif

#endif
