#include "platform/detect.h"
#include "platform/compat.h"
#include <stdio.h>
#include <string.h>

#if defined(ZIRCON_LINUX)
    #include <sys/utsname.h>
#endif

#if defined(ZIRCON_X86_64) || defined(ZIRCON_X86)
    #if defined(ZIRCON_GCC) || defined(ZIRCON_CLANG)
        #include <cpuid.h>
    #elif defined(ZIRCON_MSVC)
        #include <intrin.h>
    #endif
#endif

#if defined(ZIRCON_ARM64) && defined(ZIRCON_LINUX)
    #include <sys/auxv.h>
    #include <asm/hwcap.h>
#endif

typedef struct {
    bool has_sse42;
    bool has_avx2;
    bool has_avx512f;
    bool has_neon;
    bool has_sve;
} simd_caps_t;

typedef struct {
    bool has_io_uring;
    bool has_epoll;
    bool has_kqueue;
    bool has_iocp;
    bool has_sendfile;
    bool has_so_reuseport;
    bool has_af_xdp;
} platform_caps_t;

#if defined(ZIRCON_X86_64) || defined(ZIRCON_X86)
static void detect_x86_simd(simd_caps_t *caps) {
    unsigned int eax, ebx, ecx, edx;

#if defined(ZIRCON_GCC) || defined(ZIRCON_CLANG)
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        caps->has_sse42 = (ecx & (1 << 20)) != 0;
    }
    
    if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) {
        caps->has_avx2 = (ebx & (1 << 5)) != 0;
        caps->has_avx512f = (ebx & (1 << 16)) != 0;
    }
#elif defined(ZIRCON_MSVC)
    int cpu_info[4];
    __cpuid(cpu_info, 1);
    caps->has_sse42 = (cpu_info[2] & (1 << 20)) != 0;
    
    __cpuidex(cpu_info, 7, 0);
    caps->has_avx2 = (cpu_info[1] & (1 << 5)) != 0;
    caps->has_avx512f = (cpu_info[1] & (1 << 16)) != 0;
#endif
}
#endif

#if defined(ZIRCON_ARM64)
static void detect_arm_simd(simd_caps_t *caps) {
#if defined(ZIRCON_LINUX)
    unsigned long hwcap = getauxval(AT_HWCAP);
    caps->has_neon = (hwcap & HWCAP_ASIMD) != 0;
    #ifdef HWCAP_SVE
    caps->has_sve = (hwcap & HWCAP_SVE) != 0;
    #endif
#else
    caps->has_neon = true;
    caps->has_sve = false;
#endif
}
#endif

#if defined(ZIRCON_LINUX)
static void detect_linux_kernel_version(int *major, int *minor) {
    struct utsname buf;
    *major = 0;
    *minor = 0;
    
    if (uname(&buf) == 0) {
        sscanf(buf.release, "%d.%d", major, minor);
    }
}

static bool linux_kernel_at_least(int major, int minor) {
    int kmaj, kmin;
    detect_linux_kernel_version(&kmaj, &kmin);
    return (kmaj > major) || (kmaj == major && kmin >= minor);
}
#endif

static void detect_platform_caps(platform_caps_t *caps) {
    memset(caps, 0, sizeof(*caps));

#if defined(ZIRCON_LINUX)
    caps->has_epoll = true;
    caps->has_sendfile = true;
    caps->has_so_reuseport = true;
    caps->has_io_uring = linux_kernel_at_least(5, 1);
    caps->has_af_xdp = linux_kernel_at_least(5, 10);
#endif

#if defined(ZIRCON_HAS_KQUEUE)
    caps->has_kqueue = true;
#endif

#if defined(ZIRCON_MACOS) || defined(ZIRCON_FREEBSD)
    caps->has_sendfile = true;
    caps->has_so_reuseport = true;
#endif

#if defined(ZIRCON_WINDOWS)
    caps->has_iocp = true;
    caps->has_sendfile = true;
#endif
}

static void detect_simd_caps(simd_caps_t *caps) {
    memset(caps, 0, sizeof(*caps));
    
#if defined(ZIRCON_X86_64) || defined(ZIRCON_X86)
    detect_x86_simd(caps);
#elif defined(ZIRCON_ARM64)
    detect_arm_simd(caps);
#elif defined(ZIRCON_ARM32)
    caps->has_neon = true;
#endif
}

void platform_print_info(void) {
    simd_caps_t simd;
    platform_caps_t platform;
    detect_simd_caps(&simd);
    detect_platform_caps(&platform);

    
    printf("Zircon Platform Information\n");
    printf("===========================\n");
    printf("OS:           %s\n", ZIRCON_PLATFORM_NAME);
    printf("Architecture: %s\n", ZIRCON_ARCH_NAME);
    printf("Compiler:     %s\n", ZIRCON_COMPILER_NAME);
    printf("\n");
    
#ifdef ZIRCON_URING
    const char *backend = "io_uring";
#else
    const char *backend = platform.has_epoll ? "epoll" :
                          platform.has_kqueue ? "kqueue" :
                          platform.has_iocp ? "IOCP" : "poll";
#endif
    printf("Event Backend: %s\n", backend);
    printf("\n");
    
    printf("I/O Features:\n");
    printf("  io_uring:     %s\n", platform.has_io_uring ? "yes" : "no");
    printf("  epoll:        %s\n", platform.has_epoll ? "yes" : "no");
    printf("  kqueue:       %s\n", platform.has_kqueue ? "yes" : "no");
    printf("  IOCP:         %s\n", platform.has_iocp ? "yes" : "no");
    printf("  sendfile:     %s\n", platform.has_sendfile ? "yes" : "no");
    printf("  SO_REUSEPORT: %s\n", platform.has_so_reuseport ? "yes" : "no");
    printf("  AF_XDP:       %s\n", platform.has_af_xdp ? "yes" : "no");
    printf("\n");
    
    printf("SIMD Capabilities:\n");
#if defined(ZIRCON_X86_64) || defined(ZIRCON_X86)
    printf("  SSE4.2:  %s\n", simd.has_sse42 ? "yes" : "no");
    printf("  AVX2:    %s\n", simd.has_avx2 ? "yes" : "no");
    printf("  AVX-512: %s\n", simd.has_avx512f ? "yes" : "no");
#elif defined(ZIRCON_ARM64) || defined(ZIRCON_ARM32)
    printf("  NEON: %s\n", simd.has_neon ? "yes" : "no");
    printf("  SVE:  %s\n", simd.has_sve ? "yes" : "no");
#else
    printf("  (no SIMD detection for this architecture)\n");
#endif
}
