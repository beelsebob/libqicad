// The platform, compiler and processor PDFium is built for, as its sources
// ask with BUILDFLAG(IS_...), COMPILER_..., ARCH_CPU_... and WCHAR_T_IS_....
// PDFium takes this header from the build tools it is usually built with,
// which kicad_rw does not use; this is kicad_rw's own, for its tests' build of
// PDFium (ThirdParty/PdfiumBuild/CMakeLists.txt).

#ifndef KICAD_RW_PDFIUM_BUILD_CONFIG_H
#define KICAD_RW_PDFIUM_BUILD_CONFIG_H

#define BUILDFLAG(flag) (KICAD_RW_PDFIUM_FLAG_##flag)

#if defined(_WIN32)
#define KICAD_RW_PDFIUM_FLAG_IS_WIN 1
#else
#define KICAD_RW_PDFIUM_FLAG_IS_WIN 0
#endif

#if defined(__APPLE__)
#include <TargetConditionals.h>
#define KICAD_RW_PDFIUM_FLAG_IS_APPLE 1
#if TARGET_OS_IPHONE
#define KICAD_RW_PDFIUM_FLAG_IS_IOS 1
#define KICAD_RW_PDFIUM_FLAG_IS_MAC 0
#else
#define KICAD_RW_PDFIUM_FLAG_IS_IOS 0
#define KICAD_RW_PDFIUM_FLAG_IS_MAC 1
#endif
#else
#define KICAD_RW_PDFIUM_FLAG_IS_APPLE 0
#define KICAD_RW_PDFIUM_FLAG_IS_IOS 0
#define KICAD_RW_PDFIUM_FLAG_IS_MAC 0
#endif

#if defined(__ANDROID__)
#define KICAD_RW_PDFIUM_FLAG_IS_ANDROID 1
#else
#define KICAD_RW_PDFIUM_FLAG_IS_ANDROID 0
#endif

#if defined(__linux__) && !defined(__ANDROID__)
#define KICAD_RW_PDFIUM_FLAG_IS_LINUX 1
#else
#define KICAD_RW_PDFIUM_FLAG_IS_LINUX 0
#endif

#define KICAD_RW_PDFIUM_FLAG_IS_CHROMEOS 0
#define KICAD_RW_PDFIUM_FLAG_IS_FUCHSIA 0

#if defined(__unix__) || defined(__APPLE__)
#define KICAD_RW_PDFIUM_FLAG_IS_POSIX 1
#else
#define KICAD_RW_PDFIUM_FLAG_IS_POSIX 0
#endif

// GCC and Clang (but not Clang standing in for MSVC) are COMPILER_GCC.
#if defined(_MSC_VER)
#define COMPILER_MSVC 1
#elif defined(__GNUC__)
#define COMPILER_GCC 1
#else
#error "PDFium needs GCC, Clang or MSVC"
#endif

#if defined(__x86_64__) || defined(_M_X64)
#define ARCH_CPU_X86_FAMILY 1
#define ARCH_CPU_X86_64 1
#define ARCH_CPU_64_BITS 1
#define ARCH_CPU_LITTLE_ENDIAN 1
#elif defined(__i386__) || defined(_M_IX86)
#define ARCH_CPU_X86_FAMILY 1
#define ARCH_CPU_X86 1
#define ARCH_CPU_32_BITS 1
#define ARCH_CPU_LITTLE_ENDIAN 1
#elif defined(__aarch64__) || defined(_M_ARM64)
#define ARCH_CPU_ARM_FAMILY 1
#define ARCH_CPU_ARM64 1
#define ARCH_CPU_64_BITS 1
#define ARCH_CPU_LITTLE_ENDIAN 1
#elif defined(__arm__) || defined(_M_ARM)
#define ARCH_CPU_ARM_FAMILY 1
#define ARCH_CPU_ARMEL 1
#define ARCH_CPU_32_BITS 1
#define ARCH_CPU_LITTLE_ENDIAN 1
#elif defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define ARCH_CPU_LITTLE_ENDIAN 1
#elif defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define ARCH_CPU_BIG_ENDIAN 1
#else
#error "PDFium's build here does not know this processor"
#endif

#if defined(_WIN32)
#define WCHAR_T_IS_16_BIT 1
#else
#define WCHAR_T_IS_32_BIT 1
#endif

#if !defined(ARCH_CPU_64_BITS) && !defined(ARCH_CPU_32_BITS)
#if defined(__LP64__) || defined(_WIN64)
#define ARCH_CPU_64_BITS 1
#else
#define ARCH_CPU_32_BITS 1
#endif
#endif

#endif  // KICAD_RW_PDFIUM_BUILD_CONFIG_H
