add_library(rl_lame STATIC
  libmp3lame/VbrTag.c
  libmp3lame/bitstream.c
  libmp3lame/encoder.c
  libmp3lame/fft.c
  libmp3lame/gain_analysis.c
  libmp3lame/id3tag.c
  libmp3lame/lame.c
  libmp3lame/newmdct.c
  libmp3lame/presets.c
  libmp3lame/psymodel.c
  libmp3lame/quantize.c
  libmp3lame/quantize_pvt.c
  libmp3lame/reservoir.c
  libmp3lame/set_get.c
  libmp3lame/tables.c
  libmp3lame/takehiro.c
  libmp3lame/util.c
  libmp3lame/vbrquantize.c
  libmp3lame/version.c
  libmp3lame/vector/xmm_quantize_sub.c
)

target_compile_definitions(rl_lame
  PRIVATE HAVE_CONFIG_H _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE
)

target_include_directories(rl_lame
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/libmp3lame"
)

if(MSVC)
  target_compile_options(rl_lame PRIVATE /w)
else()
  target_compile_options(rl_lame PRIVATE -w)
endif()
