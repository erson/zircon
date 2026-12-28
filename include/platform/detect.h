#ifndef PLATFORM_DETECT_H
#define PLATFORM_DETECT_H

/*
 * Platform Detection
 * Compile-time detection of OS, architecture, and compiler
 */

/* Operating System Detection */
#if defined(__linux__)
    #define ZIRCON_LINUX 1
    #define ZIRCON_UNIX 1
    #define ZIRCON_PLATFORM_NAME "Linux"
#elif defined(__APPLE__) && defined(__MACH__)
    #include <TargetConditionals.h>
    #define ZIRCON_MACOS 1
    #define ZIRCON_UNIX 1
    #define ZIRCON_BSD_LIKE 1
    #define ZIRCON_PLATFORM_NAME "macOS"
#elif defined(__FreeBSD__)
    #define ZIRCON_FREEBSD 1
    #define ZIRCON_UNIX 1
    #define ZIRCON_BSD_LIKE 1
    #define ZIRCON_PLATFORM_NAME "FreeBSD"
#elif defined(__OpenBSD__)
    #define ZIRCON_UNIX 1
    #define ZIRCON_BSD_LIKE 1
    #define ZIRCON_PLATFORM_NAME "OpenBSD"
#elif defined(__NetBSD__)
    #define ZIRCON_UNIX 1
    #define ZIRCON_BSD_LIKE 1
    #define ZIRCON_PLATFORM_NAME "NetBSD"
#elif defined(__DragonFly__)
    #define ZIRCON_UNIX 1
    #define ZIRCON_BSD_LIKE 1
    #define ZIRCON_PLATFORM_NAME "DragonFlyBSD"
#elif defined(_WIN32) || defined(_WIN64)
    #define ZIRCON_WINDOWS 1
    #define ZIRCON_PLATFORM_NAME "Windows"
#elif defined(__sun) && defined(__SVR4)
    #define ZIRCON_UNIX 1
    #define ZIRCON_PLATFORM_NAME "Solaris"
#else
    #define ZIRCON_PLATFORM_NAME "Unknown"
#endif

/* Architecture Detection */
#if defined(__x86_64__) || defined(_M_X64) || defined(__amd64__)
    #define ZIRCON_X86_64 1
    #define ZIRCON_ARCH_NAME "x86_64"
#elif defined(__i386__) || defined(_M_IX86) || defined(__i686__)
    #define ZIRCON_X86 1
    #define ZIRCON_ARCH_NAME "x86"
#elif defined(__aarch64__) || defined(_M_ARM64)
    #define ZIRCON_ARM64 1
    #define ZIRCON_ARCH_NAME "ARM64"
#elif defined(__arm__) || defined(_M_ARM)
    #define ZIRCON_ARM32 1
    #define ZIRCON_ARCH_NAME "ARM32"
#elif defined(__powerpc64__) || defined(__ppc64__)
    #define ZIRCON_ARCH_NAME "PPC64"
#elif defined(__riscv) && __riscv_xlen == 64
    #define ZIRCON_ARCH_NAME "RISC-V 64"
#else
    #define ZIRCON_ARCH_NAME "Unknown"
#endif

/* Compiler Detection */
#if defined(__clang__)
    #define ZIRCON_CLANG 1
    #define ZIRCON_COMPILER_NAME "Clang"
#elif defined(__GNUC__)
    #define ZIRCON_GCC 1
    #define ZIRCON_COMPILER_NAME "GCC"
#elif defined(_MSC_VER)
    #define ZIRCON_MSVC 1
    #define ZIRCON_COMPILER_NAME "MSVC"
#else
    #define ZIRCON_COMPILER_NAME "Unknown"
#endif

/* kqueue: BSD and macOS */
#if defined(ZIRCON_BSD_LIKE)
    #define ZIRCON_HAS_KQUEUE 1
#endif

/* Export/Import for shared libraries */
#if defined(ZIRCON_WINDOWS)
    #ifdef ZIRCON_BUILD_DLL
        #define ZIRCON_API __declspec(dllexport)
    #elif defined(ZIRCON_USE_DLL)
        #define ZIRCON_API __declspec(dllimport)
    #else
        #define ZIRCON_API
    #endif
#elif defined(ZIRCON_GCC) || defined(ZIRCON_CLANG)
    #define ZIRCON_API __attribute__((visibility("default")))
#else
    #define ZIRCON_API
#endif

void platform_print_info(void);

#endif /* PLATFORM_DETECT_H */
