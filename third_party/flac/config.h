#ifndef RL_FLAC_CONFIG_H
#define RL_FLAC_CONFIG_H

#define CPU_IS_BIG_ENDIAN 0
#define WORDS_BIGENDIAN 0
#define FLAC__CPU_X86_64 1
#define ENABLE_64_BIT_WORDS 1
#define FLAC__ALIGN_MALLOC_DATA 1
#define OGG_FOUND 0
#define FLAC__HAS_OGG 0
#define FLAC__HAS_NEONINTRIN 0
#define FLAC__HAS_A64NEONINTRIN 0

#if defined(_MSC_VER)
#  define FLAC__HAS_X86INTRIN 1
#else
#  define HAVE_X86INTRIN_H 1
#  define HAVE_CPUID_H 1
#  define FLAC__HAS_X86INTRIN 1
#  define HAVE_BSWAP16 1
#  define HAVE_BSWAP32 1
#endif

#define WITH_AVX 1
#define FLAC__USE_AVX 1
#define HAVE_INTTYPES_H 1
#define HAVE_STDINT_H 1
#define HAVE_STDBOOL_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_LROUND 1
#define PACKAGE_VERSION "1.5.0"
#define SIZEOF_VOIDP 8
#ifndef _FILE_OFFSET_BITS
#  define _FILE_OFFSET_BITS 64
#endif

#endif
