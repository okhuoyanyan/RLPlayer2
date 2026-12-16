add_library(rl_flac STATIC
  src/libFLAC/bitmath.c
  src/libFLAC/bitreader.c
  src/libFLAC/bitwriter.c
  src/libFLAC/cpu.c
  src/libFLAC/crc.c
  src/libFLAC/fixed.c
  src/libFLAC/fixed_intrin_sse2.c
  src/libFLAC/fixed_intrin_ssse3.c
  src/libFLAC/fixed_intrin_sse42.c
  src/libFLAC/fixed_intrin_avx2.c
  src/libFLAC/float.c
  src/libFLAC/format.c
  src/libFLAC/lpc.c
  src/libFLAC/lpc_intrin_neon.c
  src/libFLAC/lpc_intrin_sse2.c
  src/libFLAC/lpc_intrin_sse41.c
  src/libFLAC/lpc_intrin_avx2.c
  src/libFLAC/lpc_intrin_fma.c
  src/libFLAC/md5.c
  src/libFLAC/memory.c
  src/libFLAC/metadata_iterators.c
  src/libFLAC/metadata_object.c
  src/libFLAC/stream_decoder.c
  src/libFLAC/stream_encoder.c
  src/libFLAC/stream_encoder_framing.c
  src/libFLAC/stream_encoder_intrin_sse2.c
  src/libFLAC/stream_encoder_intrin_ssse3.c
  src/libFLAC/stream_encoder_intrin_avx2.c
  src/libFLAC/window.c
  src/share/win_utf8_io/win_utf8_io.c
)

target_compile_definitions(rl_flac
  PUBLIC FLAC__NO_DLL
  PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE
)

target_include_directories(rl_flac
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libFLAC/include"
)

if(MSVC)
  target_compile_options(rl_flac PRIVATE /w)
  set_source_files_properties(
    src/libFLAC/fixed_intrin_avx2.c
    src/libFLAC/lpc_intrin_avx2.c
    src/libFLAC/lpc_intrin_fma.c
    src/libFLAC/stream_encoder_intrin_avx2.c
    PROPERTIES COMPILE_FLAGS /arch:AVX2
  )
else()
  target_compile_options(rl_flac PRIVATE -w)
endif()
