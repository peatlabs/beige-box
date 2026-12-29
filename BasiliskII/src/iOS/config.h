/*
 *  config.h - What iPadOS has (on other systems, configure finds this out)
 *
 *  Beige Box (C) 2026, based on Basilisk II (C) 1997-2008 Christian Bauer
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef BEIGEBOX_IOS_CONFIG_H
#define BEIGEBOX_IOS_CONFIG_H

#define HAVE_ACOSHL 1
#define HAVE_ACOSL 1
#define HAVE_ARPA_INET_H 1
#define HAVE_ASINHL 1
#define HAVE_ASINL 1
#define HAVE_ATANH 1
#define HAVE_ATANHL 1
#define HAVE_ATANL 1
#define HAVE_CADDR_T 1
#define HAVE_CEILL 1
#define HAVE_CFMAKERAW 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_COSHL 1
#define HAVE_COSL 1
#define HAVE_EXPL 1
#define HAVE_FABSL 1
#define HAVE_FCNTL_H 1
#define HAVE_FLOORL 1
#define HAVE_FRAMEWORK_COREFOUNDATION 1
#define HAVE_FRAMEWORK_COREMIDI 1
#define HAVE_INET_ATON 1
#define HAVE_INTTYPES_H 1
#define HAVE_ISINF 1
#define HAVE_ISNAN 1
#define HAVE_LOG10L 1
#define HAVE_LOGL 1
#define HAVE_MACH_EXCEPTIONS 1
#define HAVE_MACH_MACH_H 1
#define HAVE_MACH_TASK_SELF 1
#define HAVE_MACH_VM 1
#define HAVE_MACH64_VM 1
#define HAVE_MPROTECT 1
#define HAVE_MUNMAP 1
#define HAVE_NET_IF_H 1
#define HAVE_POLL 1
#define HAVE_POWL 1
#define HAVE_PTHREAD_CANCEL 1
#define HAVE_PTHREAD_TESTCANCEL 1
#define HAVE_PTHREADS 1
#define HAVE_PTHREAD_COND_INIT 1
#define HAVE_PTHREAD_MUTEXATTR_SETPROTOCOL 1
#define HAVE_PTHREAD_MUTEXATTR_SETPSHARED 1
#define HAVE_PTHREAD_MUTEXATTR_SETTYPE 1
#define HAVE_SEM_INIT 1
#define HAVE_SIGACTION 1
#define HAVE_SIGNAL 1
#define HAVE_SIGSEGV_SKIP_INSTRUCTION 1
#define HAVE_SINHL 1
#define HAVE_SINL 1
#define HAVE_SLIRP 1
#define BEIGEBOX_HOST_DNS 1			/* Slirp asks host_dns.h instead of a DNS server */
#define HAVE_SQRTL 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRDUP 1
#define HAVE_STRERROR 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_STRLCPY 1
#define HAVE_SYS_FILIO_H 1
#define HAVE_SYS_IOCTL_H 1
#define HAVE_SYS_MMAN_H 1
#define HAVE_SYS_POLL_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_WAIT_H 1
#define HAVE_TANHL 1
#define HAVE_TANL 1
#define HAVE_UNISTD_H 1
#define HAVE_VM_ALLOCATE 1
#define HAVE_VM_DEALLOCATE 1
#define HAVE_VM_PROTECT 1
#define HAVE_WCHAR_H 1

#define SIZEOF_DOUBLE 8
#define SIZEOF_FLOAT 4
#define SIZEOF_INT 4
#define SIZEOF_LONG 8
#define SIZEOF_LONG_DOUBLE 8
#define SIZEOF_LONG_LONG 8
#define SIZEOF_SHORT 2
#define SIZEOF_VOID_P 8
#define HOST_FLOAT_FORMAT IEEE_FLOAT_FORMAT
#define RETSIGTYPE void
#define STDC_HEADERS 1
#define TIME_WITH_SYS_TIME 1
#define PACKAGE "Beige Box"
#define VERSION "1.0"

// A tablet for the old Mac, which the Pencil uses (see tablet.cpp)
#define BEIGEBOX_TABLET 1

// The old Mac can sleep in a file (see saved_state.h)
#define BEIGEBOX_SLEEP 1

/*
 *  The emulator was made to start once and then quit. An app stays, so before each start,
 *  main_ios.cpp puts all of the emulator's variables back to what they were when the app
 *  started. For this, they have sections of their own. Files that go on working between two
 *  old Macs define BEIGEBOX_KEEPS_VARIABLES.
 */
#ifndef BEIGEBOX_KEEPS_VARIABLES
#pragma clang section data="__DATA,__oldmac_data" bss="__DATA,__oldmac_bss"
#endif

#endif
