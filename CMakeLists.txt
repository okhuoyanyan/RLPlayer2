cmake_minimum_required(VERSION 3.20)
# Fail before compiler detection. Use tools/configure_windows.py to validate -B
# before CMake itself creates its initial cache and metadata directories.
if(CMAKE_HOST_WIN32)
  cmake_path(GET CMAKE_BINARY_DIR PARENT_PATH rta_build_parent)
  cmake_path(GET CMAKE_BINARY_DIR ROOT_PATH rta_build_drive)
  if(rta_build_parent STREQUAL rta_build_drive OR CMAKE_BINARY_DIR STREQUAL rta_build_drive)
    message(FATAL_ERROR "Build directory cannot be a drive root or its immediate child: ${CMAKE_BINARY_DIR}")
  endif()
  file(REAL_PATH "${CMAKE_SOURCE_DIR}" rta_workspace)
  cmake_path(GET rta_workspace PARENT_PATH rta_source_parent)
  cmake_path(GET rta_source_parent FILENAME rta_source_parent_name)
  if(rta_source_parent_name STREQUAL "_development")
    cmake_path(GET rta_source_parent PARENT_PATH rta_outer_workspace)
    if(EXISTS "${rta_outer_workspace}/CMakeLists.txt")
      set(rta_workspace "${rta_outer_workspace}")
    endif()
  endif()
  cmake_path(GET rta_workspace ROOT_PATH rta_workspace_drive)
  string(TOLOWER "${rta_workspace_drive}" rta_workspace_drive)
  string(TOLOWER "${rta_workspace}" rta_workspace)
  set(rta_build_existing "${CMAKE_BINARY_DIR}")
  while(NOT EXISTS "${rta_build_existing}")
    cmake_path(GET rta_build_existing PARENT_PATH rta_existing_parent)
    if(rta_existing_parent STREQUAL rta_build_existing OR rta_existing_parent STREQUAL "")
      break()
    endif()
    set(rta_build_existing "${rta_existing_parent}")
  endwhile()
  file(REAL_PATH "${rta_build_existing}" rta_real_build)
  string(TOLOWER "${CMAKE_BINARY_DIR}" rta_lexical_build)
  string(TOLOWER "${rta_real_build}" rta_real_build_lower)
  cmake_path(IS_PREFIX rta_workspace "${rta_lexical_build}" NORMALIZE rta_lexical_inside)
  cmake_path(IS_PREFIX rta_workspace "${rta_real_build_lower}" NORMALIZE rta_resolved_inside)
  if(rta_lexical_inside AND NOT rta_resolved_inside)
    message(FATAL_ERROR "Build directory resolves outside the project: ${CMAKE_BINARY_DIR}")
  endif()
  foreach(rta_output IN ITEMS "${CMAKE_BINARY_DIR}" "${rta_real_build}")
    cmake_path(GET rta_output ROOT_PATH rta_output_drive)
    string(TOLOWER "${rta_output_drive}" rta_output_drive)
    string(TOLOWER "${rta_output}" rta_output_lower)
    cmake_path(IS_PREFIX rta_workspace "${rta_output_lower}" NORMALIZE rta_inside_workspace)
    if(rta_output_drive STREQUAL rta_workspace_drive AND NOT rta_inside_workspace)
      message(FATAL_ERROR "Build directory cannot write outside the project on the same drive: ${rta_output}")
    endif()
  endforeach()
endif()
project(RLPlayer LANGUAGES C CXX)

# ---------------- 鍒嗗彂鍏煎鎬у熀绾匡紙2026-10-21 浜嬫晠锛?march=znver5 鍦?5900X 涓?0xC000001D锛?----------------
# RTA_ARCH 榛樿 x86-64-v2锛?009 骞翠互鍚庣殑 x86-64 閮借兘璺戯級锛岀粷涓嶆妸 AVX-512 甯﹁繘鍒嗗彂鐗堛€?
# 鏈満寮€鍙戞兂瑕佹瀬闄愭€ц兘鍙樉寮?-DRTA_ARCH=znver5锛屼絾閭ｆ牱浜х墿鍙兘鍦ㄦ湰鏈鸿窇銆?
set(RTA_ARCH "x86-64-v2" CACHE STRING "CPU baseline for the distribution build (x86-64-v2 default)")
# 闈欐€侀摼鎺?MSVC CRT锛氬垎鍙戠増涓嶅啀瑕佹眰鐢ㄦ埛瀹夎 VC++ 2015-2022 杩愯搴擄紙鍚﹀垯骞插噣绯荤粺鐩存帴 0xC000007B锛?
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Bind update migration to the exact application assets in this build.
set(RLPLAYER_UPDATE_ASSET_ENTRIES "")
foreach(lang ar en es fr ja ru)
  set(asset "${CMAKE_SOURCE_DIR}/data/i18n/${lang}.json")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${asset}")
  file(SHA256 "${asset}" digest)
  string(APPEND RLPLAYER_UPDATE_ASSET_ENTRIES "    {\"data/i18n/${lang}.json\", \"${digest}\"},\n")
endforeach()


configure_file(src/net/update_assets_hashes.h.in generated/net/update_assets_hashes.h @ONLY)


if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  # /utf-8锛氭湰浠撴簮鐮佹槸 UTF-8 鏃?BOM锛孧SVC 榛樿鎸夌郴缁熶唬鐮侀〉锛堟湰鏈?936/GBK锛夎В閲婏紝
  # 浜庢槸涓枃瀛楃涓插父閲忔姤 "C2001 甯搁噺涓湁鎹㈣绗?銆佷腑鏂囨敞閲婃姤 C4819銆俢lang 涓嬮粯璁ゅ氨鏄?
  # UTF-8锛屾墍浠?/utf-8 鏄涓や釜缂栬瘧鍣ㄨ涓哄榻愶紝涓嶆槸缁?MSVC 寮€鐗逛緥銆?
  add_compile_options(/W4 /permissive- /Zc:__cplusplus /utf-8)
  add_compile_options($<$<CONFIG:Release>:/O2>)
else()
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
  # 鍒嗗彂鍩虹嚎锛氫笉瑕佹敼鎴?native/znver5 鈥斺€?閭ｄ細鎶?AVX-512 缂栬繘浜х墿锛岃€?CPU 鐩存帴闈炴硶鎸囦护宕╂簝
  # -ffast-math 鐨?-ffinite-math-only/-fno-honor-nans 浼氳"NaN 闃叉姢"琚暣娈典紭鍖栨帀
  # 锛堝疄娴嬶細finite_bits_u64 鍦ㄦ敞鍏?NaN 鏃朵粛杩斿洖 true锛夈€備繚鐣欏叾浣?fast-math 浼樺寲锛?
  # 浣嗘仮澶?NaN/Inf 璇箟锛岃 DSP 鐜矾閲岀殑闈炴湁闄愬€兼鏌ョ湡姝ｇ敓鏁堛€?
  add_compile_options(-O3 -march=${RTA_ARCH} -ffast-math -fno-finite-math-only
                      -fhonor-nans -fhonor-infinities -fno-math-errno)
  add_compile_options(-fno-strict-aliasing)
  # 2026-10-25锛堢Щ妞嶈嚜鍗忎綔鑰?macOS 鍒嗘敮 01f8787 鐨勩€岀紪璇戦€夐」銆嶉偅涓€灞傦級锛?
  # FMA 鏀剁缉浼氳 DSP 鐨勫畾鐐?娴偣杞ㄨ抗鍦?*鎸囦护闆嗕笉鍚?*鏃朵骇鐢熷彲娴嬪樊寮?鈥斺€?瀹炴祴鍦?-DRTA_ARCH=znver5
  # 鐨勫紑鍙戞瀯寤洪噷锛孍C-7@DSD512 鐨勫甫鍐?SNR 浠?121.8 dB 濉屽埌 60.9 dB锛?39 鏉?vfmadd 铻嶅悎锛夈€?
  # 鍒嗗彂鍩虹嚎 x86-64-v2 娌℃湁 FMA锛岃繖涓棗鏍囧鍙戝竷浜х墿鏄?*閫愬瓧鑺?no-op**锛堝凡鐢?SHA256 楠岃瘉锛夈€?
  # 闇€瑕佹瀬闄愭€ц兘鏃跺彲鏄惧紡 -DRTA_FP_CONTRACT=fast 鍏虫帀鏈畧鍗€?
  set(RTA_FP_CONTRACT "off" CACHE STRING "FP contraction: off (deterministic) | fast")
  if (RTA_FP_CONTRACT STREQUAL "off")
    add_compile_options(-ffp-contract=off)
  endif()
  add_compile_options($<$<CONFIG:Release>:-DNDEBUG>)
endif()

# ---------------- 宸ュ叿锛歐ASAPI 鑳藉姏鎺㈤拡 ----------------
add_executable(wasapi_probe tools/wasapi_probe.cpp)
target_link_libraries(wasapi_probe PRIVATE ole32 uuid mmdevapi)

# ---------------- 宸ュ叿锛歐ebView2 鐜鎺㈤拡锛堜笉渚濊禆 SDK锛?---------------
add_executable(wv2_probe tools/wv2_probe.cpp)
target_link_libraries(wv2_probe PRIVATE ole32 uuid)

# ---------------- 宸ュ叿锛氶€愬儚绱犳祴绐楀彛杈圭紭锛堝彧璇昏瘖鏂紝UI 杈圭紭缂洪櫡鐨勫敮涓€鍒ゆ嵁锛?---------------
# 瑙嗚妯″瀷浼氬悶鎺?1-4px 绐勬潯锛堢鍗佷簲杞暀璁級锛岃竟缂橀棶棰樹竴寰嬩互鏈伐鍏风殑鏁板€间负鍑嗐€?
add_executable(pxprobe tools/pxprobe.cpp)
target_link_libraries(pxprobe PRIVATE user32 gdi32)

# ---------------- 宸ュ叿锛欰SIO 鑳藉姏鎺㈤拡锛堝垎姝ラ獙璇?vtable锛屼笉鍙戝０锛?---------------
add_executable(asio_probe tools/asio_probe.cpp)
target_include_directories(asio_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(asio_probe PRIVATE ole32 uuid)

# ---------------- 鎾斁鍣?CLI ----------------
add_executable(rtaplay tools/rtaplay.cpp)
target_link_libraries(rtaplay PRIVATE rtadsp ole32 uuid mmdevapi ws2_32)

# ---------------- WASAPI 閲囬泦 CLI ----------------
add_executable(rtacapture tools/rtacapture.cpp)
target_link_libraries(rtacapture PRIVATE rtadsp ole32 uuid mmdevapi ws2_32)

# ---------------- UPnP 璁惧鍙戠幇锛堝彧璇绘帰娴嬶級 ----------------
add_executable(upnp_scan tools/upnp_scan.cpp)
target_link_libraries(upnp_scan PRIVATE ws2_32)

# ---------------- UPnP/DLNA 鎶曟斁 CLI锛圧OADMAP P5a锛?----------------
add_executable(rtacast tools/rtacast.cpp)
target_include_directories(rtacast PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(rtacast PRIVATE rtadsp winhttp ws2_32)

# ---------------- GPU 鍗囬鏍搁獙璇?----------------
add_executable(gpu_resample_test tools/gpu_resample_test.cpp)
target_include_directories(gpu_resample_test PRIVATE ${CMAKE_SOURCE_DIR}/src)   # dsp/gpu_pref.h锛氬€欓€?DLL 椤哄簭涓庣绾垮悓婧?
target_link_libraries(gpu_resample_test PRIVATE ws2_32)

# ---------------- 妯℃嫙 Navidrome锛堥泦鎴愭祴璇曠敤锛?---------------
add_executable(mockemby tools/mockemby.cpp)
target_include_directories(mockemby PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(mockemby PRIVATE winhttp ws2_32)

add_executable(mocksub tools/mocksub.cpp)
target_include_directories(mocksub PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(mocksub PRIVATE winhttp ws2_32)

# ---------------- HTTP 瀹㈡埛绔嚜妫€ ----------------
add_executable(httptest tools/httptest.cpp)
target_include_directories(httptest PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(httptest PRIVATE winhttp ws2_32)

# ---------------- 涓€閿弽棣堣嚜妫€锛堣瘖鏂墦鍖?+ 鑷湁鏈嶅姟鍣ㄤ笂浼狅級----------------
add_executable(feedback_probe tools/feedback_probe.cpp)
target_include_directories(feedback_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(feedback_probe PRIVATE winhttp psapi user32 shell32 bcrypt)

# ---------------- 鍦ㄧ嚎鏇存柊鑷 / 婕旂粌 ----------------
add_executable(update_probe tools/update_probe.cpp)
target_include_directories(update_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(update_probe PRIVATE winhttp ws2_32 bcrypt)
add_test(NAME update_selftest COMMAND update_probe --selftest)
add_executable(test_update_assets tests/test_update_assets.cpp)
target_include_directories(test_update_assets PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_update_assets PRIVATE winhttp ws2_32 bcrypt)
target_compile_definitions(test_update_assets PRIVATE UPDATE_ASSET_SOURCE="${CMAKE_SOURCE_DIR}")
add_test(NAME update_assets COMMAND test_update_assets)
add_executable(test_update_unicode tests/test_update_unicode.cpp)
target_include_directories(test_update_unicode PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_update_unicode PRIVATE winhttp ws2_32 bcrypt)
add_test(NAME update_unicode COMMAND test_update_unicode)
add_executable(test_update_signature tests/test_update_signature.cpp)
target_include_directories(test_update_signature PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_update_signature PRIVATE winhttp ws2_32 bcrypt)
target_compile_definitions(test_update_signature PRIVATE RLPLAYER_UPDATE_SIGNATURE_TEST_MAIN)
add_test(NAME update_signature COMMAND test_update_signature)
add_executable(test_update_protocol tests/test_update_protocol.cpp)
target_include_directories(test_update_protocol PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_update_protocol PRIVATE winhttp ws2_32 bcrypt)
target_compile_definitions(test_update_protocol PRIVATE RLPLAYER_UPDATE_PROTOCOL_TEST_MAIN)
add_test(NAME update_protocol COMMAND test_update_protocol)

target_include_directories(update_probe PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_include_directories(test_update_assets PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# ---------------- 妗岄潰鍚姩鍣紙Win32 GUI锛屽弻鍑诲嵆鐢級----------------
# 浜у搧鍚嶏細RLPlayer
add_executable(rta_launcher WIN32 tools/launcher.cpp)
set_target_properties(rta_launcher PROPERTIES OUTPUT_NAME "RLPlayer")
# ole32/uuid/mmdevapi:鍚姩妯箙鍙鏋氫妇杈撳嚭绔偣(wasapi_out.h);dbghelp:宕╂簝杞偍(crash_dump.h)
# 鏇存柊钀藉湴鍙戠敓鍦ㄥ惎鍔ㄥ櫒 main() 寮€澶达紝rtaweb 灏氭湭鍚姩銆佹枃浠舵湭琚崰鐢ㄣ€?
target_link_libraries(rta_launcher PRIVATE ws2_32 shell32 user32 gdi32 gdiplus ole32 uuid mmdevapi dbghelp winhttp bcrypt wintrust crypt32)
target_include_directories(rta_launcher PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tools "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(rta_launcher PRIVATE UNICODE _UNICODE)
# 鍐呯疆 WebView2锛氬畼鏂?SDK 澶存枃浠讹紙third_party/webview2/include锛夛紝杩愯鏃剁敤鍚岀洰褰曠殑 WebView2Loader.dll
target_include_directories(rta_launcher PRIVATE ${CMAKE_SOURCE_DIR}/third_party/webview2/include)
# WebView2Loader.dll 蹇呴』鍜?exe 鍚岀洰褰曪紙鍐呯疆鐣岄潰闈犲畠鍒涘缓 WebView2锛?
add_custom_command(TARGET rta_launcher POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          "${CMAKE_SOURCE_DIR}/third_party/webview2/x64/WebView2Loader.dll"
          "$<TARGET_FILE_DIR:rta_launcher>/WebView2Loader.dll")

# 鍥炬爣 + 鐗堟湰淇℃伅锛氱敤 Windows SDK 鐨?rc.exe 缂栬瘧 res/rlplayer.rc
# 锛坈lang/lld 鑷甫涓嶄簡璧勬簮缂栬瘧鍣紱鎵句笉鍒?rc 灏辫烦杩囷紝绋嬪簭浠嶅彲杩愯锛屽彧鏄病鍥炬爣锛?
find_program(RC_EXE NAMES rc
             PATHS "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
             NO_DEFAULT_PATH)
if(NOT RC_EXE)
  find_program(RC_EXE NAMES rc)
endif()
if(RC_EXE)
  # 2026-10-25锛氱増鏈彿鍗曚竴鏉ユ簮 鈥斺€?浠?src/version.h 瑙ｆ瀽锛屼唬鍏?res/rlplayer.rc.in銆?
  # 涔嬪墠 rc 閲屽洓澶勶紙FILEVERSION / PRODUCTVERSION / FileVersion 瀛楃涓?/ ProductVersion 瀛楃涓诧級
  # 闈犳墜鏀癸紝缁撴灉 1.3.17~1.5.0 鐨勫寘灞炴€ч噷涓€鐩村啓鐫€ 1.3.16.0銆?
  # 鈽?2026-10-30锛歷ersion.h 蹇呴』鏄?*閰嶇疆渚濊禆**锛屽惁鍒欐敼鐗堟湰鍙蜂笉浼氶噸鏂?configure_file锛?
  #   rlplayer.rc 杩樻槸涓婁竴娆＄殑鍊硷紝鑰岃嚜瀹氫箟鍛戒护鍙寜 DEPENDS 閲嶈窇 rc.exe 鉄?浼氱紪鍑轰竴涓?
  #   銆屽寘鍚?2.0.7銆乪xe 璧勬簮 2.0.6銆嶇殑鍖咃紙瀹炴祴韪╁埌锛歮ake_dist 鎶?2.0.7锛屾枃浠跺睘鎬?2.0.6.0锛夈€?
  #   閾佸緥 10.4銆岀増鏈彿鍗曚竴鏉ユ簮銆嶅彧鏈夊湪瀹冪湡鐨勮兘浼犳挱鏃舵墠鎴愮珛銆?
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/src/version.h")
  file(STRINGS "${CMAKE_SOURCE_DIR}/src/version.h" RL_VER_LINE REGEX "#define[ ]+RLPLAYER_VERSION")
  string(REGEX MATCH "\"([0-9]+)\\.([0-9]+)\\.([0-9]+)\"" RL_VER_MATCH "${RL_VER_LINE}")
  set(RL_VER_MAJOR "${CMAKE_MATCH_1}")
  set(RL_VER_MINOR "${CMAKE_MATCH_2}")
  set(RL_VER_PATCH "${CMAKE_MATCH_3}")
  if(NOT RL_VER_MAJOR)
    set(RL_VER_MAJOR 0)
    set(RL_VER_MINOR 0)
    set(RL_VER_PATCH 0)
  endif()
  set(RL_FILEVER "${RL_VER_MAJOR},${RL_VER_MINOR},${RL_VER_PATCH},0")
  set(RL_STRVER "${RL_VER_MAJOR}.${RL_VER_MINOR}.${RL_VER_PATCH}.0")
  configure_file("${CMAKE_SOURCE_DIR}/res/rlplayer.rc.in" "${CMAKE_BINARY_DIR}/rlplayer.rc" @ONLY)
  message(STATUS "RLPlayer version resource: ${RL_STRVER}")
  set(RL_RC_FILE ${CMAKE_BINARY_DIR}/rlplayer.rc)

  set(RL_ICON_RES ${CMAKE_BINARY_DIR}/rlplayer.res)
  add_custom_command(
    OUTPUT ${RL_ICON_RES}
    COMMAND "${RC_EXE}" /nologo /fo "${RL_ICON_RES}"
            /I "${CMAKE_SOURCE_DIR}/res"
            /I "C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0/um"
            /I "C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0/shared"
            "${RL_RC_FILE}"
    DEPENDS ${RL_RC_FILE} ${CMAKE_SOURCE_DIR}/res/rlplayer.rc.in ${CMAKE_SOURCE_DIR}/src/version.h ${CMAKE_SOURCE_DIR}/res/rlplayer.ico
    VERBATIM)
  set_source_files_properties(${RL_ICON_RES} PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
  add_custom_target(rl_icon_res DEPENDS ${RL_ICON_RES})
  add_dependencies(rta_launcher rl_icon_res)
  target_sources(rta_launcher PRIVATE ${RL_ICON_RES})
  message(STATUS "RLPlayer icon: ${RC_EXE}")
else()
  message(WARNING "鎵句笉鍒?rc.exe锛岃烦杩囧浘鏍囦笌鐗堟湰淇℃伅")
endif()

# ---------------- 澶氭牸寮忚В鐮侀獙璇?----------------
add_executable(aidecode tools/aidecode.cpp)
target_link_libraries(aidecode PRIVATE rtadsp)

# ---------------- 缃戦〉鎾斁鍣?----------------
# dbghelp:宕╂簝杞偍(crash_dump.h,SetUnhandledExceptionFilter + MiniDumpWriteDump)
add_subdirectory(third_party/flac)
add_subdirectory(third_party/lame)
add_executable(rtaweb tools/rtaweb.cpp)
# iphlpapi: /api/naa/discover 閫氳繃 tools/naa_discover.h 鏋氫妇鏈満缃戝崱锛堣嚜鍔ㄩ€夌綉娈碉級
target_link_libraries(rtaweb PRIVATE rtadsp rl_flac rl_lame ws2_32 winmm avrt dbghelp iphlpapi winhttp bcrypt crypt32 windowscodecs ole32 oleaut32 powrprof pdh)

# ---------------- NAA 绔偣鍙戠幇锛?026-10-24 鐢ㄦ埛瑕佹眰褰诲簳鍒犻櫎锛?---------------
# 涓轰粈涔堝垹锛氭暟鎾殑 NAA 鍙 HQPlayer 绉佹湁鎻℃墜锛堟湇鍔＄鍏堝彂 16 瀛楄妭鎸戞垬锛屽鎴风瑕佺敤鏈叕寮€
# 绠楁硶鍥炲簲锛汦ULA 绂佹閫嗗悜銆佷篃绂佹闈?HQPlayer 鎺ㄦ祦锛夈€傚洖鏄?鍏ㄩ浂/MD5/鍙彂 XML 绛?8 绉嶇粍鍚堝疄娴?
# 鍏ㄩ儴鏃犲洖搴?鉄?杩欐潯閫氳矾涓嶅彲鑳藉鎺ユ垚鍔熴€傜敤鎴枫€孨AA 鏀惧純锛屽交搴曞垹闄よ繖涓€鍔熻兘銆嶃€?
# 鍒犻櫎鍐呭锛歯aa_scan / naa_probe 涓や釜宸ュ叿 + tools/naa_discover.h + rtaweb 鐨?/api/naa/discover
#          + 鍓嶇 NAA 鍚庣閫夐」銆?
# 淇濈暀锛氬簳灞?RLNet锛堟垜浠嚜宸辩殑鍗忚锛夆€斺€攔taplay --net 涓?rtanet_rx 浠嶈鍥炲綊娴嬭瘯浣跨敤銆?

# ---------------- 鍏冩暟鎹伐鍏凤紙ffprobe 鏍囩 + 鏂囦欢鍚?LLM 瑙ｆ瀽 + MetaBase 瀛樺彇锛涗笉鍙戝０闊筹紝
# parse 涓嶅甫 --llm 鏃堕櫎鏈湴 ffprobe 澶栭浂缃戠粶璇锋眰锛?----------------
add_executable(rtatag tools/rtatag.cpp)
target_link_libraries(rtatag PRIVATE rtadsp)

# ---------------- DoP 鏍￠獙宸ュ叿 ----------------
add_executable(dopinfo tools/dopinfo.cpp)
target_link_libraries(dopinfo PRIVATE rtadsp)

# ---------------- 閫愪綅姣斿宸ュ叿 ----------------
add_executable(wavcmp tools/wavcmp.cpp)
target_link_libraries(wavcmp PRIVATE rtadsp)

# ---------------- 婊ゆ尝鍣ㄥ彉浣撳姣旀姤鍛婄敓鎴愬櫒锛圧OADMAP P2锛?----------------
add_executable(filter_report tools/filter_report.cpp)
target_link_libraries(filter_report PRIVATE rtadsp)

# ---------------- RLNet 绔偣锛堣窇鍦ㄦ帴 DAC 鐨勬満鍣ㄤ笂锛?----------------
add_executable(rtanet_rx tools/rtanet_rx.cpp)
target_link_libraries(rtanet_rx PRIVATE rtadsp ole32 uuid mmdevapi ws2_32)
add_custom_command(TARGET rtanet_rx POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "$<TARGET_FILE:rtanet_rx>" "$<TARGET_FILE_DIR:rtanet_rx>/rlnet_rx.exe" VERBATIM)

# ---------------- DSP 鏍稿績锛堝ご鏂囦欢搴擄級 ----------------
add_library(rtadsp INTERFACE)
target_include_directories(rtadsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# ---------------- 娴嬭瘯 ----------------
enable_testing()
# 261024-02 #2锛氬涓?postMessage 鍗忚 + 澶栭摼鍗忚鐧藉悕鍗曪紙绾嚱鏁帮紝鍙崟娴嬶級
add_executable(test_host_msg tests/test_host_msg.cpp)
target_link_libraries(test_host_msg PRIVATE rtadsp)
add_test(NAME host_msg COMMAND test_host_msg)

# 261031锛氬钩鍙板眰鑷韩鐨勫绾︽祴璇曪紙text/env/fs/sysinfo/time/http锛夈€?
# 鍒ゆ嵁涓嶆槸"鑳界紪璇?锛岃€屾槸"涓庤縼绉诲墠鐨?Win32 璋冪敤閫愰」绛変环"锛氭樉寮忛暱搴﹁涔夈€乪nv 鐨勪笁绉嶈繑鍥炪€?
# DeleteFileW/CopyFileW/MoveFileExW 鐨勮繑鍥炲€艰涔夈€佹椂鍖虹畻寮忋€丟etTickCount64 鍚屼竴鏃跺熀銆丳UT 閫氶亾銆?
# ws2_32锛氱 5 缁勭敤鏈満鍥炵幆鏈嶅姟鍣ㄩ獙璇?http_upload 鐪熺殑鍙?PUT锛堜笉鑱旂綉锛夈€?
add_executable(test_platform tests/test_platform.cpp)
target_link_libraries(test_platform PRIVATE rtadsp ws2_32)
add_test(NAME platform COMMAND test_platform)

add_executable(test_resampler tests/test_resampler.cpp)
target_link_libraries(test_resampler PRIVATE rtadsp)
add_test(NAME resampler COMMAND test_resampler)

# ---------------- IR 閲囨牱鐜囨崲绠楋紙鎴块棿鏍℃ IR 涓庡伐绋嬮噰鏍风巼涓嶅悓鏃跺繀椤婚噸閲囨牱锛屽惁鍒欐椂闂村熀鍑嗛敊 2.18 鍊嶏級----------------
add_executable(test_ir_resample tests/test_ir_resample.cpp)
target_link_libraries(test_ir_resample PRIVATE rtadsp)
add_test(NAME ir_resample COMMAND test_ir_resample)

add_executable(test_dither tests/test_dither.cpp)
target_link_libraries(test_dither PRIVATE rtadsp)
add_test(NAME dither COMMAND test_dither)

add_executable(test_modulator tests/test_modulator.cpp)
target_link_libraries(test_modulator PRIVATE rtadsp)
add_test(NAME modulator COMMAND test_modulator)

add_executable(test_modulator_families tests/test_modulator_families.cpp)
target_link_libraries(test_modulator_families PRIVATE rtadsp)
add_test(NAME modulator_families COMMAND test_modulator_families)

# 7 闃?SDM 鍏ㄩ€熺巼绋冲畾锛堢敤鎴?261027-01 #5锛夛細鍥涢€熺巼 脳 涓冮樁 MSSA/鍣０/THD+N + 閾佸緥 7 鎭㈠
add_executable(test_modulator_rates tests/test_modulator_rates.cpp)
target_link_libraries(test_modulator_rates PRIVATE rtadsp)
add_test(NAME modulator_rates COMMAND test_modulator_rates)

add_executable(test_filters tests/test_filters.cpp)
target_link_libraries(test_filters PRIVATE rtadsp)
add_test(NAME filters COMMAND test_filters)

# ---------------- 鍒囪毒锛圓podizing锛夋护娉㈠櫒 ----------------
add_executable(test_apodizing tests/test_apodizing.cpp)
target_link_libraries(test_apodizing PRIVATE rtadsp)
add_test(NAME apodizing COMMAND test_apodizing)

add_executable(test_pipeline tests/test_pipeline.cpp)
target_link_libraries(test_pipeline PRIVATE rtadsp)
add_test(NAME pipeline COMMAND test_pipeline)

# 2026-10-29锛堜袱杞鏌?F17锛夛細DSP 娴佺粨鏉熸帓绌?鈥斺€?鏈熬婧愬唴瀹逛笉寰椾涪鍦ㄥ嵎绉?閲嶉噰鏍峰唴閮ㄧ紦鍐查噷銆?
add_executable(test_pipeline_drain tests/test_pipeline_drain.cpp)
target_link_libraries(test_pipeline_drain PRIVATE rtadsp)
add_test(NAME pipeline_drain COMMAND test_pipeline_drain)

add_executable(test_conv_matrix tests/test_conv_matrix.cpp)
target_link_libraries(test_conv_matrix PRIVATE rtadsp)
add_test(NAME conv_matrix COMMAND test_conv_matrix)

add_executable(test_volume_eq tests/test_volume_eq.cpp)
target_link_libraries(test_volume_eq PRIVATE rtadsp)
add_test(NAME volume_eq COMMAND test_volume_eq)

# ---------------- 20 娈靛弬鏁板潎琛?PEQ锛?61024-02 #6锛夛細0dB 鐩撮€?/ 6dB@fc / Q 甯﹀ /
#                  閲囨牱鐜囬噸寤?/ 婊″箙杩囪浇鎭㈠ / 鐑洿鏂颁氦鍙夋贰鍏ワ紙閾佸緥 7锛?---------------
add_executable(test_peq tests/test_peq.cpp)
target_link_libraries(test_peq PRIVATE rtadsp)
add_test(NAME peq COMMAND test_peq)

add_executable(test_chain tests/test_chain.cpp)
target_link_libraries(test_chain PRIVATE rtadsp)
add_test(NAME chain COMMAND test_chain)

add_executable(test_rtanet tests/test_rtanet.cpp)
target_link_libraries(test_rtanet PRIVATE rtadsp ws2_32)
add_test(NAME rtanet COMMAND test_rtanet)

add_executable(test_mobile_rtanet_pcm tests/test_mobile_rtanet_channel_map.cpp)
target_link_libraries(test_mobile_rtanet_pcm PRIVATE rtadsp ws2_32)
add_test(NAME mobile_rtanet_pcm COMMAND test_mobile_rtanet_pcm)
add_executable(test_mobile_firewall tests/test_mobile_firewall.cpp)
target_link_libraries(test_mobile_firewall PRIVATE rtadsp ws2_32 iphlpapi ole32 oleaut32)
add_test(NAME mobile_firewall COMMAND test_mobile_firewall)

add_executable(test_rtanet_e2e tests/test_rtanet_e2e.cpp)
target_link_libraries(test_rtanet_e2e PRIVATE rtadsp ws2_32)
add_test(NAME rtanet_e2e COMMAND test_rtanet_e2e)

add_executable(test_drift tests/test_drift.cpp)
target_link_libraries(test_drift PRIVATE rtadsp)
add_test(NAME drift COMMAND test_drift)

add_executable(test_clock_loop tests/test_clock_loop.cpp)
target_link_libraries(test_clock_loop PRIVATE rtadsp)
add_test(NAME clock_loop COMMAND test_clock_loop)

add_executable(test_status tests/test_status.cpp)
target_link_libraries(test_status PRIVATE rtadsp)
add_test(NAME status COMMAND test_status)

add_executable(test_loudness tests/test_loudness.cpp)
target_link_libraries(test_loudness PRIVATE rtadsp)
add_test(NAME loudness COMMAND test_loudness)

add_executable(test_emby tests/test_emby.cpp)
target_include_directories(test_emby PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_emby PRIVATE winhttp ws2_32)
add_test(NAME emby COMMAND test_emby)

add_executable(test_subsonic tests/test_subsonic.cpp)
target_include_directories(test_subsonic PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_subsonic PRIVATE winhttp ws2_32)
add_test(NAME subsonic COMMAND test_subsonic)

add_executable(test_md5 tests/test_md5.cpp)
target_include_directories(test_md5 PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME md5 COMMAND test_md5)

add_executable(test_dop tests/test_dop.cpp)
target_link_libraries(test_dop PRIVATE rtadsp)
add_test(NAME dop COMMAND test_dop)

add_executable(test_dop_stream tests/test_dop_stream.cpp)
target_link_libraries(test_dop_stream PRIVATE rtadsp)
add_test(NAME dop_stream COMMAND test_dop_stream)

add_executable(test_parallel tests/test_parallel.cpp)
target_link_libraries(test_parallel PRIVATE rtadsp)
add_test(NAME parallel COMMAND test_parallel)

add_executable(test_two_stage tests/test_two_stage.cpp)
target_link_libraries(test_two_stage PRIVATE rtadsp)
add_test(NAME two_stage COMMAND test_two_stage)

add_executable(test_isp tests/test_isp.cpp)
target_link_libraries(test_isp PRIVATE rtadsp)
add_test(NAME isp COMMAND test_isp)

add_executable(test_ui_page_rates tests/test_ui_page_rates.cpp)
target_include_directories(test_ui_page_rates PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME ui_page_rates COMMAND test_ui_page_rates)

add_executable(test_lyrics_echo tests/test_lyrics_echo.cpp)
target_include_directories(test_lyrics_echo PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME lyrics_echo COMMAND test_lyrics_echo)

# 2026-11-02锛?61102-01 #2锛夛細婧愮珯鍗犱綅璇嶏紙銆岀函闊充箰锛岃娆ｈ祻銆嶏級琚綋鎴愭瓕璇嶆樉绀?
add_executable(test_lyric_placeholder tests/test_lyric_placeholder.cpp)
target_include_directories(test_lyric_placeholder PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME lyric_placeholder COMMAND test_lyric_placeholder)

add_executable(test_dsd1024_offline tests/test_dsd1024_offline.cpp)
target_include_directories(test_dsd1024_offline PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dsd1024_offline PRIVATE rtadsp)
add_test(NAME dsd1024_offline COMMAND test_dsd1024_offline)

add_executable(test_filter_cache tests/test_filter_cache.cpp)
target_include_directories(test_filter_cache PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_filter_cache PRIVATE rtadsp)
add_test(NAME filter_cache COMMAND test_filter_cache)

add_executable(test_library tests/test_library.cpp)
target_include_directories(test_library PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME library COMMAND test_library)

# 2026-10-25锛?61025-01 浜?3锛塁UE 鏁磋建鍒嗚建锛氳В鏋愬櫒 src/meta/cue.h + 搴撲晶铏氭嫙鍒嗚建灞曞紑锛坙ibrary.h锛夈€?
# 绾绾匡細涓嶆墦寮€闊抽璁惧銆佷笉闇€瑕?ffprobe锛堟帰娴嬬粨鏋滅敱澶瑰叿鏋勯€狅級锛屽垽鎹槸閫愬瓧娈垫柇瑷€ + 鍏蜂綋閲囨牱鏁般€?
# 2026-10-25锛堢浜岄噷绋嬬锛夛細library 渚ф帴鍏ュ凡鎭㈠锛圠ibTrack 鐨?cue* 瀛楁 + lib_cue_expand 绾嚱鏁?+
# startScan 閲岀殑鏁磋建璁ら/灞曞紑锛夛紝test_cue 閲嶆柊娉ㄥ唽杩?ctest銆?
add_executable(test_cue tests/test_cue.cpp)
target_include_directories(test_cue PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME cue COMMAND test_cue)

add_executable(test_scanpool tests/test_scanpool.cpp)
target_include_directories(test_scanpool PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME scanpool COMMAND test_scanpool)

add_executable(test_stream_baseline tests/test_stream_baseline.cpp)
target_link_libraries(test_stream_baseline PRIVATE rtadsp)
add_test(NAME stream_baseline COMMAND test_stream_baseline)

# 姣忓０閬撳鐩?/ 澶氬０閬撹矾鐢?
add_executable(test_channel_gain tests/test_channel_gain.cpp)
target_link_libraries(test_channel_gain PRIVATE rtadsp)
add_test(NAME channel_gain COMMAND test_channel_gain)

# GPU 鍗风Н妗ユ帴锛欴LL 閲岀殑绗﹀彿蹇呴』鐪熺殑琚彇鍒帮紙Windows 鍒嗘敮鏇炬紡 GetProcAddress锛?
add_executable(test_gpu_bridge tests/test_gpu_bridge.cpp)
target_link_libraries(test_gpu_bridge PRIVATE rtadsp)
add_test(NAME gpu_bridge COMMAND test_gpu_bridge)

# DSF / DFF 鍘熺敓璇诲彇锛圧OADMAP P0-1锛夛細鍐欏洖璇婚€愪綅涓€鑷?+ 鏂囦欢甯冨眬鐙珛鏍￠獙
add_executable(test_dsd_reader tests/test_dsd_reader.cpp)
target_link_libraries(test_dsd_reader PRIVATE rtadsp)
add_test(NAME dsd_reader COMMAND test_dsd_reader)

# 2026-10-29锛堜袱杞鏌?F16锛夛細DSD 娴佸紡瑙ｇ爜鐨勩€屾崯鍧忓繀椤绘槑纭け璐ャ€嶉棬绂併€?
# 鍚屼竴浠芥埅鏂す鍏蜂互鍓嶆暣鏇茶鎷掔粷銆佹祦寮?open=true 涓?read=declared銆乪rr 涓虹┖锛堣ˉ闆讹級銆?
# 鍒ゆ嵁锛氬ご閮ㄤ吉閫犻暱搴?/ 鎾斁涓埅鐭?/ DFF 鎴柇 閮藉繀椤诲け璐ワ紱鍚堟硶鏈潡 padding 浠嶉』閫氳繃銆?
add_executable(test_dsd_stream_corrupt tests/test_dsd_stream_corrupt.cpp)
target_include_directories(test_dsd_stream_corrupt PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME dsd_stream_corrupt COMMAND test_dsd_stream_corrupt)

# 2026-10-29锛堜袱杞鏌?F28/F29/F30/F32锛夛細JSON 涓ユ牸瑙ｆ瀽 + 浠ｇ悊瀵?+ Knowledge 璇█韬唤
# + HealthStore 鍏ㄥ瓧娈靛線杩斻€傚叏閮ㄧ绾匡紙涓嶈仈缃戙€佷笉寮€璁惧銆佸彧鍐?%TEMP%锛夈€?
add_executable(test_review2_json_cache tests/test_review2_json_cache.cpp)
target_include_directories(test_review2_json_cache PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_review2_json_cache PRIVATE winhttp ws2_32)
add_test(NAME review2_json_cache COMMAND test_review2_json_cache)

# 婊″箙 PCM 璧板畬鏁寸绾跨殑绋冲畾鎬э紙2026-10-21 鐜板満"鎾嚑绉掑彉鍣煶"鍥炲綊锛?
add_executable(test_fullscale tests/test_fullscale.cpp)
target_link_libraries(test_fullscale PRIVATE rtadsp)
add_test(NAME fullscale COMMAND test_fullscale)

# DSD 閫氳矾锛圥0-2 绱犳潗鐢熸垚 / P0-3 DirectSDM / P0-4 鎶藉彇鍣級
add_executable(test_dsd_path tests/test_dsd_path.cpp)
target_link_libraries(test_dsd_path PRIVATE rtadsp)
add_test(NAME dsd_path COMMAND test_dsd_path)

# 鍏冩暟鎹笁浠跺锛圥0锛夛細store / parse / llm 鈥斺€?鍏ㄧ绾匡紙llm 鍙祴绾嚱鏁伴摼璺笌绌?key 蹇€熷け璐ワ紝涓嶅彂缃戠粶锛?
add_executable(test_metastore tests/test_metastore.cpp)
target_include_directories(test_metastore PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME metastore COMMAND test_metastore)

add_executable(test_metaparse tests/test_metaparse.cpp)
target_include_directories(test_metaparse PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME metaparse COMMAND test_metaparse)

add_executable(test_metallm tests/test_metallm.cpp)
target_include_directories(test_metallm PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_metallm PRIVATE winhttp)
add_test(NAME metallm COMMAND test_metallm)

# DeepSeek Search/Fetch 鐨?function calling 鐜矾锛?61026-06 #2锛夛細璧蜂竴涓湡鐨勬湰鍦板亣鏈嶅姟绔紝
# 璧?winhttp 鈫?鏈満 socket 鐨勫畬鏁村線杩斻€倃s2_32 鏄亣鏈嶅姟绔嚜韬殑鐩戝惉/鏀跺彂锛屼笉鏄骇鍝佷緷璧栥€?
add_executable(test_llmtools tests/test_llmtools.cpp)
target_include_directories(test_llmtools PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_llmtools PRIVATE winhttp ws2_32)
add_test(NAME llmtools COMMAND test_llmtools)

# 鍏冩暟鎹?P1锛歱roviders / match / enrich 鈥斺€?鍏ㄧ绾匡紙providers 鍙杺鍐欐鎶ユ枃锛宔nrich 鍙祴绾嚱鏁帮級
add_executable(test_metaproviders tests/test_metaproviders.cpp)
target_include_directories(test_metaproviders PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_metaproviders PRIVATE winhttp)   # provider.h 鈫?http_client.h
add_test(NAME metaproviders COMMAND test_metaproviders)

add_executable(test_metamatch tests/test_metamatch.cpp)
target_include_directories(test_metamatch PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME metamatch COMMAND test_metamatch)

add_executable(test_enrich tests/test_enrich.cpp)
target_include_directories(test_enrich PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_enrich PRIVATE winhttp)          # enrich.h 鈫?provider.h 鈫?http_client.h
add_test(NAME enrich COMMAND test_enrich)

# dizzylab 婧愶紙鍚屼汉鏇茬洰绗竴浼樺厛锛宲rovider.h銆宒izzylab銆嶈妭锛夛細绂荤嚎涓轰富锛屽杺 2026-10-22 鐪熷疄
# 鎶撳彇鐨勯〉闈㈠垏鐗囷紱鐪熺綉鐢ㄤ緥鍙湪 RTA_NET_TESTS=1 鏃惰窇锛堥粯璁ゆ柇缃戜篃蹇呴』鍏ㄧ豢锛?
add_executable(test_dizzylab tests/test_dizzylab.cpp)
target_include_directories(test_dizzylab PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dizzylab PRIVATE winhttp)        # provider.h 鈫?http_client.h
add_test(NAME dizzylab COMMAND test_dizzylab)

# 缃戦〉鍙栧浘 / URL 瀹夊叏绛栫暐 / 鍥剧墖闂革紙261026-04 #7/#9锛?026-10-27锛夛細鍏ㄧ绾跨函鍑芥暟銆?
# 瑕嗙洊鍏矾鎶藉彇锛坥g/twitter/JSON-LD/image_src/itemprop/JS 鍙橀噺/<img>锛夈€佸煙鍚嶇櫧鍚嶅崟鍒犻櫎鍚庣殑
# 鍏綉鍒ゆ嵁銆?脳1 鍗犱綅鍥惧繀椤昏鎷掋€佺畝绻?鍘绘嫭鍙风殑鍚嶅瓧楠屾敹锛屼互鍙婃墿灞曟簮"鍙鍚屽悕"鐨勭邯寰嬨€?
add_executable(test_artpage tests/test_artpage.cpp)
target_include_directories(test_artpage PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_artpage PRIVATE winhttp)   # artwork.h 鈫?http_client.h
add_test(NAME artpage COMMAND test_artpage)

# P2 鍐欏洖 PCM 閫愪綅闂ㄧ(writeback.h):闇€瑕佺幆澧冮噷鏈?ffmpeg/ffprobe 鈥斺€?宸ュ叿缂哄け鍗虫祴璇?
# 澶辫触,涓嶈烦杩?闂ㄧ灏辨槸瑕佸湪鏈?ffmpeg 鐨勭幆澧冭窇)銆傜礌鏉愮幇鍦虹敓鎴愪簬 %TEMP%,涓嶇 MUSIC銆?
add_executable(test_writeback tests/test_writeback.cpp)
target_include_directories(test_writeback PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME writeback COMMAND test_writeback)

# P1 绮剧畝 ffmpeg 鐨勯煶棰戞牸寮忕煩闃甸棬绂侊紙2026-10-22锛夛細
# 鐢ㄤ骇鍝佽嚜宸辩殑 rta::audio::read_any 閫愭牸寮忔柇瑷€ rate/channels/frames/鐢靛钩锛屾牱鏈敱 ffmpeg
# 鐜板満鍚堟垚锛堚垝60 dBFS锛屼笉鎵撳紑浠讳綍闊抽璁惧锛夈€傝娴嬩簩杩涘埗鏄?build/ffmpeg-lite/锛堣嚜寤虹簿绠€鐗堬級锛?
# 璇ョ洰褰曚笉瀛樺湪鏃舵墦鍗?[SKIP] 涓嶅垽澶辫触锛圕I 浜戞満娌℃湁 MSYS2锛岀紪涓嶅嚭绮剧畝鐗堬級銆?
# RTA_SOURCE_DIR 鐢ㄤ簬璇诲彇 tools/ffmpeg_lite_required.txt锛堜笌鍑哄寘瀹堝崼鍚屼竴浠界櫧鍚嶅崟锛夈€?
add_executable(test_ffmpeg_matrix tests/test_ffmpeg_matrix.cpp)
target_include_directories(test_ffmpeg_matrix PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(test_ffmpeg_matrix PRIVATE RTA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME ffmpeg_matrix COMMAND test_ffmpeg_matrix)

# 鐑慨澶嶅畧鍗紙HF-03 瑙ｇ爜/涓存椂WAV/鍒嗛厤鍔犲浐 + HF-01/02 probe/OpenFail 鍦板熀锛夛細鍏ㄧ绾匡紝涓嶅紑璁惧
add_executable(test_hotfix_guard tests/test_hotfix_guard.cpp)
target_include_directories(test_hotfix_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME hotfix_guard COMMAND test_hotfix_guard)

# WASAPI 鍏变韩鍚庣锛?026-10-22 VM 浜嬫晠锛夛細搂1 绾绾匡紙int32鈫抐loat32 杈圭晫 / 鍙啓甯ф暟閽冲埗锛夛紝
# 搂2 璁惧 smoke 鍙啓銆愭暟瀛楅潤闊炽€戔墹1 绉掞紙杈撳嚭鍏堟墦鍗伴啋鐩í骞咃紝閾佸緥 1锛?
add_executable(test_wasapi_shared tests/test_wasapi_shared.cpp)
target_include_directories(test_wasapi_shared PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_wasapi_shared PRIVATE ole32 uuid mmdevapi)
add_test(NAME wasapi_shared COMMAND test_wasapi_shared)

# 娓叉煋涓诲惊鐜?RENDERFAIL 褰掑洜鍥炲綊锛圴M 浜嬫晠锛歸rite_available 鎭?0 闈欓粯 break 鈫?error=""锛?
# 鐢?mock 鍋囨 sink 鐪熻窇 src/audio/render_loop.h 鐨勫惊鐜?鈥斺€?rtaweb 涓庢祴璇曞叡鐢ㄥ悓涓€浠藉疄鐜?
add_executable(test_renderfail tests/test_renderfail.cpp)
target_include_directories(test_renderfail PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME renderfail COMMAND test_renderfail)

# 2026-10-24锛圢300 娆犺浇鏂规 C4锛夛細C1 缂撳啿绛栫暐 + C2/C3 閬ユ祴/绔偣娑堝け锛屽叏閮?mock 椹卞姩锛?
# 缁濅笉鎵撳紑闊抽璁惧锛堥搧寰?1锛夈€傝娴嬪疄鐜帮細src/audio/buffer_policy.h銆乻rc/audio/render_loop.h銆?
add_executable(test_buffer_policy tests/test_buffer_policy.cpp)
target_link_libraries(test_buffer_policy PRIVATE rtadsp)
add_test(NAME buffer_policy COMMAND test_buffer_policy)

add_executable(test_render_loop_dry tests/test_render_loop_dry.cpp)
target_link_libraries(test_render_loop_dry PRIVATE rtadsp)
add_test(NAME render_loop_dry COMMAND test_render_loop_dry)

# 闊抽鍥炴斁閾捐矾杈圭晫/鏁板€煎洖褰掞紙2026-10-25 娣卞害 DEBUG 璺嚎锛夛細鍗曞０閬?鈫?澶氬０閬撲笂娣枫€?
# NaN/Inf 瀹瑰櫒涓嶅彉寮忋€佹瘡澹伴亾寤惰繜璺ㄥ潡杩炵画鎬с€乄AV 閲囨牱鐜?0銆丷ENDERFAIL 褰掑洜鏃堕暱鍙ｅ緞銆?
# 鍏ㄩ儴绂荤嚎锛坢ock sink / 鍐呭瓨 WAV锛夛紝缁濅笉鎵撳紑闊抽璁惧锛堥搧寰?1锛夈€?
add_executable(test_playback_edges tests/test_playback_edges.cpp)
target_link_libraries(test_playback_edges PRIVATE rtadsp)
add_test(NAME playback_edges COMMAND test_playback_edges)

# 杈撳嚭閲囨牱鐜囬€夋嫨绾€昏緫锛?026-10-22 浜嬫晠锛氱浜岄 44.1k 鎸?44100 寮€娴侊紝鍥?rate=max 鎺㈡祴鐬椂涓虹┖
# 琚綋鎴愩€岃窡闅忔簮鐜囥€嶏級鈥斺€?鍏ㄧ绾匡紝涓嶅紑璁惧锛堥搧寰?1锛?
add_executable(test_ratepick tests/test_ratepick.cpp)
target_include_directories(test_ratepick PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME ratepick COMMAND test_ratepick)

# rateAuto锛堣嚜鍔ㄦ崲鐜囷級绛栫暐绾嚱鏁板崟娴嬶紙鍏冩暟鎹枃妗?1.6.E #10锛夆€斺€?鍏ㄧ绾匡紝涓嶅紑璁惧锛堥搧寰?1锛?
add_executable(test_rate_decision tests/test_rate_decision.cpp)
target_include_directories(test_rate_decision PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME rate_decision COMMAND test_rate_decision)
add_executable(test_rate_family_policy tests/test_rate_family_policy.cpp)
target_include_directories(test_rate_family_policy PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME rate_family_policy COMMAND test_rate_family_policy)
# 261030-01 瑙勬牸 v2.1锛氶璁炬寚鏍囦笌鎺掗櫎瑙勫垯锛堝鏃忓ぉ鑺辨澘 / D-15 鎺掗櫎鍒ゆ嵁锛?
add_executable(test_preset_metrics tests/test_preset_metrics.cpp)
target_include_directories(test_preset_metrics PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME preset_metrics COMMAND test_preset_metrics)

# 鏈€灏?ZIP锛圫TORE锛夋墦鍖呯粨鏋勶紙2026-10-22 鍔熻兘3銆屽鍑鸿瘖鏂?= 涓€涓帇缂╁寘銆嶏級銆?
# 绾唴瀛樸€侀浂澶栭儴渚濊禆銆佷笉璋?PowerShell锛堢悊鐢辫 src/net/zipstore.h 澶存敞锛夈€?
add_executable(test_zipstore tests/test_zipstore.cpp)
target_include_directories(test_zipstore PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME zipstore COMMAND test_zipstore)

# P3鈶?瀹炰綋妯″瀷锛坰chema/褰掍竴鍖?鏄惧紡杈?钀界洏锛夛細鍏ㄧ绾匡紝涓嶈皟浠讳綍缃戠粶 API 鈥斺€?
# 褰掍竴鍖栦笌 id 鏄函鍑芥暟锛涜惤鐩樺埌 %TEMP%锛涚湡瀹炴洸搴撴牱鏈彧璇?D:\RTA-hqplayer\MUSIC
#锛堢己澶辨椂鎵?[SKIP]锛屼笉浼€犳垚閫氳繃锛夈€傞搧寰?3锛氭柇瑷€銆屽叏鍗婅涓嶆姌鍙犲繀鐒?FAIL銆嶆湁鍙嶅悜楠岃瘉銆?
add_executable(test_entities tests/test_entities.cpp)
target_include_directories(test_entities PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME entities COMMAND test_entities)

# E-15: 鍙ゅ吀 COMPOSER鈫扺ork 鍥涘眰绔埌绔紙鍚堟垚鏍锋湰 + 鐪熷疄鎵归噺鍏ュ彛锛?
add_executable(test_classical_e2e tests/test_classical_e2e.cpp)
target_include_directories(test_classical_e2e PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_classical_e2e PRIVATE winhttp)
add_test(NAME classical_e2e COMMAND test_classical_e2e)

# E-14 骞翠唤娓呮礂绾嚱鏁帮紙缁熶竴绐楀彛 [1000, 2100] 涓庢竻娲楄鍒欙級锛氬叏绂荤嚎
add_executable(test_year tests/test_year.cpp)
target_include_directories(test_year PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME year COMMAND test_year)

# probe_media 鐨?duration 瀛楁锛?026-10-22 璺ㄦā鍧楃己闄凤級锛歠fprobe 鍘熷弬鏁板彧鏈?format_tags锛?
# MediaInfo::duration 鎭?0 鈫?enrich 鐨?fileSec 鎭?0 鈫?match 鐨勩€屾椂闀垮樊 卤3s銆嶅己淇″彿浠庢湭鐢熸晥銆?
# 鏈祴璇曢渶瑕佺幆澧冮噷鐨?ffprobe锛堝伐鍏风己澶卞嵆澶辫触锛屼笉璺宠繃锛屼笌 writeback 鍚岀被闂ㄧ锛夛紱
# 宸茬煡鏃堕暱鐨勫悎鎴?WAV 钀藉湪 %TEMP%锛屼笉纰?MUSIC锛涚湡瀹?FLAC 绱犳潗缂哄け鏃舵墦 [SKIP]銆?
add_executable(test_media_duration tests/test_media_duration.cpp)
target_include_directories(test_media_duration PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME media_duration COMMAND test_media_duration)

# ffmpeg 瑙ｇ爜澶辫触褰掑洜 + 鐬椂鏁呴殰閲嶈瘯锛堝弽棣?20261022-01 鐜拌薄 B锛氭棩鏂囧悕 FLAC 闂存瓏鎬?
# "Illegal byte sequence" / 閫€鍑虹爜 -42锛夈€傚垽鎹細-42 鏄?ffmpeg 鍦ㄩ潪 ASCII 璺緞涓婂洖閫€ ANSI
# 浠ｇ爜椤靛悗鐨勩€愭帺鐮併€戯紝鐪熷疄鍘熷洜蹇呴』鐢?Win32 鎺㈤拡缁欏嚭锛圗RROR_SHARING_VIOLATION 绛夛級锛?
# 涓旂灛鏃跺崰鐢ㄩ噴鏀惧悗搴旇嚜鍔ㄩ噸璇曟垚鍔熴€傜礌鏉愬叏鍦?%TEMP%锛堝惈鏃ユ枃鍚嶏級锛屼笉纰?MUSIC锛涗笉寮€闊抽璁惧銆?
add_executable(test_decode_retry tests/test_decode_retry.cpp)
target_include_directories(test_decode_retry PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME decode_retry COMMAND test_decode_retry)

# P3 璧勬枡灞傗憽 鐩磋繛灞傦細瀹炰綋 -> 鏉冨▉鏂囨湰鏉愭枡锛堢淮鍩?钀屽鐧剧 + 缂撳瓨/绂荤嚎鍥為€€ + 浠ょ墝妗堕檺棰?鐔旀柇锛?
add_executable(test_knowledge tests/test_knowledge.cpp)
target_include_directories(test_knowledge PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_knowledge PRIVATE winhttp)
add_test(NAME knowledge COMMAND test_knowledge)

# P3 璧勬枡灞傗憿 妫€绱㈠眰锛欴eepSeek search/fetch + rerank/authority/鐧藉悕鍗曡繃婊?+ 寮曠敤绾緥
add_executable(test_retrieval tests/test_retrieval.cpp)
target_include_directories(test_retrieval PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_retrieval PRIVATE winhttp)
add_test(NAME retrieval COMMAND test_retrieval)

# 2026-10-24锛堢敤鎴?261024-04 #6/#4 鍚庣渚э級锛氬疄浣撹祫鏂欑紦瀛樻槸鍚?*鍏辩敤**銆佺浜屾鏄惁**闆?LLM 璋冪敤**銆?
# 鍛戒腑鏄惁 鈮?00ms銆傚叏绂荤嚎锛歀2 鏉愭枡鐩存帴鍐欑紦瀛橈紝chat/search/fetch 璧拌鏁板瀷 mock transport
# 锛圠lmConfig::transport 閽╁瓙锛夛紝鍒ゆ嵁鏄?璋冪敤璁℃暟涓嶅彉"鑰屼笉鏄?鑰楁椂涓嶆姈"銆?
add_executable(test_metacache tests/test_metacache.cpp)
target_include_directories(test_metacache PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_metacache PRIVATE winhttp)
add_test(NAME metacache COMMAND test_metacache)

# 2026-10-24锛堢敤鎴?261024-04 #8锛夛細/api/status 鐨?gpu锛堝彲鐢ㄦ€э級涓?gpuUsed锛堟湰娆＄湡鐨勫弬涓庯級
# 缁勫悎璇箟鐪熷€艰〃銆傜函鍑芥暟锛坰rc/meta/statusflags.h锛夛紝涓嶇 GPU銆佷笉寮€璁惧銆?
add_executable(test_playback_gpu tests/test_playback_gpu.cpp)
target_include_directories(test_playback_gpu PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME playback_gpu COMMAND test_playback_gpu)

# OPRA 鑰虫満 EQ 閫傞厤闂ㄧ锛堢绾跨函鍑芥暟 + RTA_NET_TESTS=1 鐪熺綉 opt-in锛?
add_executable(test_opra_eq tests/test_opra_eq.cpp)
target_include_directories(test_opra_eq PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_opra_eq PRIVATE rtadsp winhttp ws2_32)
add_test(NAME opra_eq COMMAND test_opra_eq)

# P3 璧勬枡灞傗懀b锛欴iscogs L4 鍙ゅ吀浣滃搧鐗堟湰鎺ㄨ崘锛堜护鐗屾《/鐔旀柇 + 缂撳瓨 + 鐗堟湰鎺ㄨ崘鍒楄〃锛?
add_executable(test_discogs tests/test_discogs.cpp)
target_include_directories(test_discogs PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_discogs PRIVATE winhttp)
add_test(NAME discogs COMMAND test_discogs)

# 娴嬭瘯绱犳潗鐢熸垚鍣細璋冨埗鍣?-> DSF/DFF锛堟湰鏈哄師鏈竴涓?DSD 鏂囦欢閮芥病鏈夛級
add_executable(make_dsd tools/make_dsd.cpp)
target_link_libraries(make_dsd PRIVATE rtadsp)

# DSD 鍩熻浆鎹細鎶藉彇 / DirectSDM / 淇℃伅锛堝懡浠よ闂幆楠岃瘉锛?
add_executable(dsdconv tools/dsdconv.cpp)
target_link_libraries(dsdconv PRIVATE rtadsp)

# WASAPI 閲囬泦鏍稿績锛圧OADMAP P4a锛夛細鐜舰缂撳啿 / 鏍煎紡杞崲 / 绂荤嚎鍒嗘瀽 / --src null 闂ㄧ
add_executable(test_capture tests/test_capture.cpp)
target_include_directories(test_capture PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_capture PRIVATE rtadsp ole32 uuid mmdevapi ws2_32)
target_compile_definitions(test_capture PRIVATE RTA_CAPTURE_EXE="$<TARGET_FILE:rtacapture>")
add_test(NAME capture COMMAND test_capture)

# ---------------- UPnP 鎶曟斁鎺у埗闈笌 HTTP 渚涙簮娴嬭瘯锛圧OADMAP P5a锛?----------------
add_executable(test_upnp_control tests/test_upnp_control.cpp)
target_include_directories(test_upnp_control PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_upnp_control PRIVATE rtadsp winhttp ws2_32)
add_test(NAME upnp_control COMMAND test_upnp_control)

# WebView2 鍙岃建鐗堟湰鎶ゆ爮绾€昏緫闂ㄧ锛圥3 鍙岃建杩愯搴撴姢鏍忥級
add_executable(test_wv2_version tests/test_wv2_version.cpp)
target_include_directories(test_wv2_version PRIVATE
    ${CMAKE_SOURCE_DIR}/tools
    ${CMAKE_SOURCE_DIR}/third_party/webview2/include
)
target_link_libraries(test_wv2_version PRIVATE version user32 ole32 advapi32)
add_test(NAME wv2_version COMMAND test_wv2_version)

add_executable(test_wv2_bootstrap tests/test_wv2_bootstrap.cpp)
target_include_directories(test_wv2_bootstrap PRIVATE
    ${CMAKE_SOURCE_DIR}/tools
    ${CMAKE_SOURCE_DIR}/third_party/webview2/include
)
target_link_libraries(test_wv2_bootstrap PRIVATE winhttp wintrust crypt32 version user32 ole32 advapi32 ws2_32)
add_test(NAME wv2_bootstrap COMMAND test_wv2_bootstrap)

# ---------------- UPnP 鎶曟斁鍚庡彴鏈嶅姟涓庣紪鎺掓祴璇曪紙ROADMAP P5b锛?----------------
add_executable(test_cast_service tests/test_cast_service.cpp)
target_include_directories(test_cast_service PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_cast_service PRIVATE rtadsp winhttp ws2_32)
add_test(NAME cast_service COMMAND test_cast_service)

# ---------------- 瑙ｇ爜鍏嶄复鏃?WAV锛堟祦寮忚 ffmpeg 杈撳嚭锛孯OADMAP P6b锛?----------------
add_executable(test_stream_decode tests/test_stream_decode.cpp)
target_include_directories(test_stream_decode PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_stream_decode PRIVATE rtadsp)
add_test(NAME stream_decode COMMAND test_stream_decode)

# ---------------- DSD 涓ょ骇鎶藉彇娴嬭瘯锛圧OADMAP P6c锛?----------------
add_executable(test_dsd_two_stage tests/test_dsd_two_stage.cpp)
target_include_directories(test_dsd_two_stage PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_dsd_two_stage PRIVATE rtadsp psapi)
add_test(NAME dsd_two_stage COMMAND test_dsd_two_stage)


# ---------------- ASIO 鍘熺敓 DSD锛?61024-05锛?---------------
add_executable(test_asio_native_dsd tests/test_asio_native_dsd.cpp)
target_link_libraries(test_asio_native_dsd PRIVATE rtadsp ole32 uuid advapi32)
add_test(NAME asio_native_dsd COMMAND test_asio_native_dsd)

# ---------------- 鐩戝惉璧?DSP锛?61024-05锛?---------------
add_executable(test_monitor_dsp tests/test_monitor_dsp.cpp)
target_link_libraries(test_monitor_dsp PRIVATE rtadsp ole32 uuid advapi32)
add_test(NAME monitor_dsp COMMAND test_monitor_dsp)

# ---------------- 澶?DSD 娴佸紡瑙ｇ爜锛?61024-06 #2锛?---------------
add_executable(test_dsd_stream_decode tests/test_dsd_stream_decode.cpp)
target_link_libraries(test_dsd_stream_decode PRIVATE rtadsp)
add_test(NAME dsd_stream_decode COMMAND test_dsd_stream_decode)

# ---------------- 鍘熺敓鏍囩蹇€熼€氶亾锛?61025-01 涓€.1/8锛?---------------
add_executable(test_tags_native tests/test_tags_native.cpp)
target_include_directories(test_tags_native PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME tags_native COMMAND test_tags_native)

# ---------------- 涓夋。瀹樻柟鎺ㄨ崘棰勮鐨勫喅绛栫函鍑芥暟锛?026-10-25锛?---------------
# 鍙?include engine/preset_profiles.h锛氫笉寮€璁惧銆佷笉璇绘枃浠?鉄?鏃犲０鍗?鏃犻┍鍔ㄤ篃鑳借窇銆?
# 鎺㈡祴渚э紙WASAPI IsFormatSupported / ASIO canSampleRate銆乲AsioCanDoIoFormat锛夊湪 rtaweb 閲岋紝
# 鐢?GET /api/preset/caps 鐨勫疄娴嬭緭鍑洪獙璇?鈥斺€?鎺㈤拡涓庡喅绛栧垎寮€娴嬶紝鍒ゆ嵁鎵嶄笉浜掔浉姹℃煋銆?
add_executable(test_preset_profiles tests/test_preset_profiles.cpp)
target_include_directories(test_preset_profiles PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME preset_profiles COMMAND test_preset_profiles)

# ================= 闊抽鍩熷叚鍖咃紙澶栭儴璇勫浼氳瘽 audio-health锛?026-10-26 浜ゆ帴锛?================
# A 鍖咃細GPU 绮惧害鎺㈤拡锛堜緷璧栨湰鏈?GPU锛屼笉娉ㄥ唽 add_test锛涙棤鍗℃満鍣ㄤ細鎵撳嵃"涓嶅彲鐢?骞?exit 2锛?
add_executable(gpu_precision tools/gpu_precision.cpp)
target_include_directories(gpu_precision PRIVATE ${CMAKE_SOURCE_DIR}/src)

# B1a锛氬姩鎬佹祴閲忥紙TT DR / BS.1770-4 LUFS / LRA锛? 鍋囨棤鎹熸娴?
add_executable(test_dynamics tests/test_dynamics.cpp)
target_include_directories(test_dynamics PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME dynamics COMMAND test_dynamics)

add_executable(test_fake_lossless tests/test_fake_lossless.cpp)
target_include_directories(test_fake_lossless PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME fake_lossless COMMAND test_fake_lossless)

# B1b锛氫綋妫€缂栨帓 + 缂撳瓨 + CLI
add_executable(rtahealth tools/rtahealth.cpp)
target_link_libraries(rtahealth PRIVATE rtadsp)
target_include_directories(rtahealth PRIVATE ${CMAKE_SOURCE_DIR}/src)

# B2锛氶煶璐ㄥ垎鏋愶紙THD+N / 鏈簳鍣０ / SNR / 棰戝搷 / 鍓婃尝 / 绔嬩綋澹?/ 鍔ㄦ€佺粏鍖栵級
add_executable(test_quality tests/test_quality.cpp)
target_include_directories(test_quality PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME quality COMMAND test_quality)

# B2 缃俊搴︿笓椤癸紙DEBUG锛夛細19 椤圭殑閲嶅鎬?/ 鏈夋晥鍔ㄦ€佽寖鍥?/ 璇姤杈圭晫 / 璇磋皫鍦烘櫙
# 涓?test_quality 鐨勫垎宸ワ細閭ｈ竟璇佹槑"缁欏畾宸茬煡绛旀娴嬪緱瀵?锛岃繖杈归噺鍖?浠€涔堟椂鍊欏畠浼氶敊"銆?
add_executable(test_quality_confidence tests/test_quality_confidence.cpp)
target_include_directories(test_quality_confidence PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME quality_confidence COMMAND test_quality_confidence)

# B2 鐪熷疄鏂囦欢鎺㈤拡锛堜笉娉ㄥ唽 add_test锛氫緷璧栨湰鏈烘洸搴擄紱鍙鍒嗘瀽锛屼笉寮€闊抽璁惧锛?
add_executable(quality_probe tools/quality_probe.cpp)
target_link_libraries(quality_probe PRIVATE rtadsp)
target_include_directories(quality_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)

# B3锛氬悓涓€棣栧鐗堟湰瀵规瘮锛堝寘缁滀簰鐩稿叧瀵归綈 / 鍙瘮鎬ф爣娉?/ 鍔犳潈鎺掑簭 / 纭畾鎬цВ閲婏級
add_executable(test_version_compare tests/test_version_compare.cpp)
target_link_libraries(test_version_compare PRIVATE rtadsp)
target_include_directories(test_version_compare PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME version_compare COMMAND test_version_compare)

# B4锛欰I 瑙ｉ噴灞傦紙KEY.txt / 闄嶇骇 / 鑴辨晱锛涚绾挎敞鍏?transport锛屼笉鑱旂綉锛?
add_executable(test_quality_ai tests/test_quality_ai.cpp)
target_link_libraries(test_quality_ai PRIVATE rtadsp)
target_include_directories(test_quality_ai PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME quality_ai COMMAND test_quality_ai)

# B2/B3/B4 鐪熷疄鏇插簱娴嬮噺宸ュ叿锛堜笉娉ㄥ唽 add_test锛氫緷璧栨湰鏈烘洸搴撲笌缃戠粶锛?
add_executable(measure_quality_lib tests/measure_quality_lib.cpp)
target_link_libraries(measure_quality_lib PRIVATE rtadsp)
target_include_directories(measure_quality_lib PRIVATE ${CMAKE_SOURCE_DIR}/src)

add_executable(test_lyrics_ai tests/test_lyrics_ai.cpp)
target_include_directories(test_lyrics_ai PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_lyrics_ai PRIVATE winhttp)
add_test(NAME lyrics_ai COMMAND test_lyrics_ai)

add_executable(test_track_health tests/test_track_health.cpp)
target_link_libraries(test_track_health PRIVATE rtadsp)
target_include_directories(test_track_health PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME track_health COMMAND test_track_health)

# C1锛氭埧闂存牎姝ｇ畻娉曟牳蹇?
add_executable(test_room_correction tests/test_room_correction.cpp)
target_link_libraries(test_room_correction PRIVATE rtadsp)
target_include_directories(test_room_correction PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME room_correction COMMAND test_room_correction)

# C2锛氭祴閲忎細璇濈紪鎺掞紙浼犺緭鎺ュ彛娉ㄥ叆锛?
add_executable(test_room_measurement tests/test_room_measurement.cpp)
target_link_libraries(test_room_measurement PRIVATE rtadsp)
target_include_directories(test_room_measurement PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME room_measurement COMMAND test_room_measurement)

# GPU 鍗风Н娴佸紡姝ｇ‘鎬э紙261026-07锛夛細CPU 娴佸紡蹇呴』涓庢暣鍧楅€愪綅涓€鑷达紱GPU 閮ㄥ垎鍙瘖鏂€?
# 鏃犲崱/鏃?rtagpu.dll 鐨勬満鍣?GPU 娈佃嚜鍔?SKIP锛孋PU 鍒ゆ嵁鐓ц窇銆?
add_executable(test_gpu_stream tests/test_gpu_stream.cpp)
target_link_libraries(test_gpu_stream PRIVATE rtadsp)
target_include_directories(test_gpu_stream PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME gpu_stream COMMAND test_gpu_stream)

# ---------------- DSD鈫扗SD 閫熺巼杞崲锛?026-10-27锛孌SD 璋冨埗涓撶嚎骞跺叆涓荤嚎锛?---------------
# 鍒ゆ嵁锛歍HD+N / 閫氬甫骞冲潶搴?/ 鎶樺彔娈嬬暀 / 绾ц仈 / 婊″箙涓庡崟鏍锋湰瓒婄晫鎭㈠ / 鐪熷疄 DSF 绔埌绔€?
# 鍏ㄧ▼绂荤嚎锛氫笉寮€浠讳綍闊抽璁惧锛堥搧寰?1锛夛紱鐪熷疄绱犳潗缂哄け鏃惰鑺傝嚜鍔?SKIP銆?
add_executable(test_dsd_rate_convert tests/test_dsd_rate_convert.cpp)
target_link_libraries(test_dsd_rate_convert PRIVATE rtadsp)
add_test(NAME dsd_rate_convert COMMAND test_dsd_rate_convert)

# ================= ReplayGain / Album Gain锛?61027-01 #2锛岀敤鎴锋槑纭帴鍙楃牬鍧?bit-perfect锛?================
# 鍚庣锛歴rc/dsp/replaygain.h锛堟爣绛捐鍙?+ RG2.0 鎹㈢畻 + 涓夋ā寮忕瓥鐣?+ 闃插墛娉級銆?
# 鐙珛楠岃瘉绋嬪簭锛歳g_probe锛堝彧璇绘爣绛?闊抽锛宖fmpeg 瑙ｇ爜璧板唴瀛樼閬擄紝涓嶈惤鐩樸€佷笉寮€闊抽璁惧锛夈€?
add_executable(rg_probe tools/rg_probe.cpp)
target_link_libraries(rg_probe PRIVATE rtadsp)
target_include_directories(rg_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)

# 闂ㄧ锛氬鍣ㄩ敭鍚嶅疄璇伙紙ffmpeg 鐜板満鍐欏す鍏?+ ffprobe 浜ゅ弶楠岃瘉锛? 闃插墛娉?/ 涓夋ā寮忓樊寮?/
# 涓?loudness 涓茶仈涓嶅弻鍊嶆彁鍗?/ 涓撹緫褰掔粍 / 鐪熷疄搴撳彧璇荤粺璁°€?
# 鐜閲屾病鏈?ffmpeg 鏃?[2] 鑺傛墦鍗?[SKIP] 涓嶅垽澶辫触锛堜笌 writeback/ffmpeg_matrix 鍚岀被澶勭悊锛夛紝
# 鍏朵綑鍚勮妭锛圼1][3]~[7]锛夌函鍚堟垚淇″彿锛屼笉渚濊禆浠讳綍澶栭儴宸ュ叿銆?
add_executable(test_replaygain tests/test_replaygain.cpp)
target_link_libraries(test_replaygain PRIVATE rtadsp)
target_include_directories(test_replaygain PRIVATE ${CMAKE_SOURCE_DIR}/src)
# [10] 鑺傝鐢?rg_probe 鍋氭枃浠剁骇绔埌绔棴鐜紙鏍囩 鈫?瑙ｇ爜 鈫?鍒ゅ畾锛夛紝璺緞缂栬瘧鏈熸敞鍏?
target_compile_definitions(test_replaygain PRIVATE RTA_RG_PROBE="$<TARGET_FILE:rg_probe>")
add_dependencies(test_replaygain rg_probe)
add_test(NAME replaygain COMMAND test_replaygain)

# ==================== 2026-10-27 DEBUG 鏂板娴嬭瘯锛堜富鎺х粺涓€鐧昏锛?====================
# 鏉ユ簮锛? 鏉?DEBUG 绾匡紙19 椤圭疆淇″害 / 鍋囨棤鎹熸爣瀹?/ 鐗堟湰瀵规瘮绋冲畾鎬?/ 绔埌绔?fuzz / 鐪熺獥鍙?UI锛夈€?
# 姣忎釜娴嬭瘯閮借鑳?澶辫触"锛堥搧寰?3锛夛紝涓嶆槸鍙柇瑷€涓嶅穿銆?

# 銆恏ealth 濂戠害銆態UG-2锛氬洓绉嶉敊璇搷搴旈€愬瓧娈靛悓鏋勶紙65 鏉￠敭璺緞锛夛紱
# BUG-3锛氬崐鎴枃浠跺繀椤绘姤 incomplete锛堝鍣ㄥ０鏄庢椂闀?vs 瀹為檯瑙ｇ爜鏃堕暱锛夈€?
# 缂虹渷 SKIP锛堜笉璇绘湰鏈烘洸搴擄級锛涘甫涓€涓湡 FLAC 璺緞鍙傛暟鍙窇绔埌绔€?
add_executable(test_health_completeness tests/test_health_completeness.cpp)
target_include_directories(test_health_completeness PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME health_completeness COMMAND test_health_completeness)

# 銆恏ealth 鍋ュ．鎬с€?8 鏉℃柇瑷€锛氶潪娉?UTF-8 / 缂哄け鍙傛暟 / 鐩綍 / 0 瀛楄妭 / 鍋囨墿灞曞悕 / 瓒呴暱璺緞銆?
# 闇€瑕?psapi锛堝唴瀛樹笌鍙ユ焺缁熻锛夈€?
add_executable(test_health_robust tests/test_health_robust.cpp)
target_include_directories(test_health_robust PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_health_robust PRIVATE psapi)
add_test(NAME health_robust COMMAND test_health_robust)

# 銆愮増鏈姣旂ǔ瀹氭€с€懧? 纭畾鎬?/ 搂2 瀹瑰櫒浜掓崲 螖=0 / 搂3 瀵归綈 / 搂4 涓嶅悓褰曢煶鎷掔粷 / 搂5 鍙瘮鎬?/
# 搂6 鍒嗗樊<1 鎻愮ず / 搂7 绗?8 缁村甫瀹姐€?
add_executable(test_version_compare_stability tests/test_version_compare_stability.cpp)
target_include_directories(test_version_compare_stability PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_version_compare_stability PRIVATE rtadsp)
add_test(NAME version_compare_stability COMMAND test_version_compare_stability)

# ---- 鎺㈤拡锛氭晠鎰忎笉娉ㄥ唽 add_test锛堣璇绘湰鏈烘洸搴撴垨鏍囧畾绱犳潗锛岃繘 ctest 蹇呯劧绾級 ----
add_executable(fl_probe tools/fl_probe.cpp)
target_include_directories(fl_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)

add_executable(vc_probe tools/vc_probe.cpp)
target_include_directories(vc_probe PRIVATE ${CMAKE_SOURCE_DIR}/src)

add_executable(health_fuzz tools/health_fuzz.cpp)
target_include_directories(health_fuzz PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(health_fuzz PRIVATE psapi winhttp)

# tools/wv2_shot.cpp 鏁呮剰涓嶇櫥璁帮細瀹冩槸涓€娆℃€у彇璇佺敤鐨勬渶灏?WebView2 瀹夸富锛?
# 涓庝骇鍝佹棤鍏筹紝杩涙瀯寤哄彧浼氭嫋鎱㈠叏閲忋€?

# ---------------- 绂荤嚎婊ゆ尝鍣ㄥ叏閲忔祴閲忓伐鍏凤紙261030-01锛?----------------
add_executable(filter_sweep tools/filter_sweep.cpp)
target_link_libraries(filter_sweep PRIVATE rtadsp)
# Strict production quality: original F1, DD dense scan and peak refinement.
# No failure allowance; historical known failures remain in the identity fixture.
add_test(NAME filter_sweep COMMAND filter_sweep --output ${CMAKE_CURRENT_BINARY_DIR}/filter_sweep_audit.tsv)

add_executable(apod_check tools/apod_check.cpp)
target_include_directories(apod_check PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME apod_design COMMAND apod_check)
# ---------------- int64/int128 绮剧‘鍗风Н楠屾敹锛?61030-01 D-11锛?----------------
add_executable(test_fixed_conv tests/test_fixed_conv.cpp)
target_include_directories(test_fixed_conv PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME fixed_conv COMMAND test_fixed_conv)
# 261030-01锛?-bit 璋冨埗鍣ㄥ墠绾т綑閲忕洰鏍囩殑瀹夊叏鎬ч獙鏀?
add_executable(test_sdm_headroom tests/test_sdm_headroom.cpp)
target_include_directories(test_sdm_headroom PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME sdm_headroom COMMAND test_sdm_headroom)

# 261030-01锛歋DM 绋冲畾鎬?瑁曞害鐭╅樀锛堣瘖鏂伐鍏凤紝涓嶆敞鍐?add_test 鈥斺€?29 绉掞紝鍒ゆ嵁宸茬敱 sdm_headroom 瑕嗙洊锛?
add_executable(sdm_matrix tools/sdm_matrix.cpp)
target_include_directories(sdm_matrix PRIVATE ${CMAKE_SOURCE_DIR}/src)

# 2026-10-31 闆嗕腑瀹℃牳锛氱湡瀹炵敓浜ц矾寰勭殑绂荤嚎鍥炲綊锛屼笉鎵撳紑闊抽璁惧銆?
add_executable(test_audit_dsd tests/test_audit_dsd.cpp)
target_link_libraries(test_audit_dsd PRIVATE rtadsp)
add_test(NAME audit_dsd COMMAND test_audit_dsd)
add_executable(test_audit_app tests/test_audit_app.cpp)
target_include_directories(test_audit_app PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_audit_app PRIVATE winhttp ws2_32)
add_test(NAME audit_app COMMAND test_audit_app)
add_executable(test_audit_pcm tests/test_audit_pcm.cpp)
target_link_libraries(test_audit_pcm PRIVATE rtadsp)
add_test(NAME audit_pcm COMMAND test_audit_pcm)

# Independent DSP fixes and negative-control regressions.
foreach(name dsp_phase dsp_linear_quality dsp_apod_quality)
  add_executable(test_${name} tests/test_${name}.cpp)
  target_include_directories(test_${name} PRIVATE src tools)
  add_test(NAME ${name} COMMAND test_${name})
endforeach()

add_executable(review2_spectrum tools/review2_spectrum.cpp)
target_link_libraries(review2_spectrum PRIVATE rtadsp)
foreach(name review2_spectrum review2_apod sdm_block)
  add_executable(test_${name} tests/test_${name}.cpp)
  target_include_directories(test_${name} PRIVATE src tools)
  add_test(NAME ${name} COMMAND test_${name})
endforeach()
add_executable(test_review2_apod_mutant tests/test_review2_apod.cpp)
target_include_directories(test_review2_apod_mutant PRIVATE src)
target_compile_definitions(test_review2_apod_mutant PRIVATE REVIEW2_APOD_MUTANT_WEAK_BOUNDARY)
add_test(NAME review2_apod_mutant COMMAND test_review2_apod_mutant)
set_tests_properties(review2_apod_mutant PROPERTIES WILL_FAIL TRUE)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
if(WIN32)
    add_library(test_gpu_startup_fixture SHARED tests/test_gpu_startup_fixture.cpp)
    add_test(NAME gpu_startup_safety COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_SOURCE_DIR}/tests/test_gpu_startup.py"
      "$<TARGET_FILE:rtaweb>" "$<TARGET_FILE:test_gpu_startup_fixture>"
      --evidence-dir "gpu-startup-evidence")
    set_tests_properties(gpu_startup_safety PROPERTIES TIMEOUT 150 RUN_SERIAL TRUE)
endif()
if(WIN32)
  file(GLOB_RECURSE RLCLOUD_SOURCES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/cloudcore/*.go")
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/rlcloud.dll"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/build_cloudcore.py" --build "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS ${RLCLOUD_SOURCES} cloudcore/go.mod cloudcore/go.sum tools/build_cloudcore.py
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/rlcloud.h" VERBATIM)
  add_custom_target(rlcloud DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/rlcloud.dll")
  # prebuilt rlcloud.dll
endif()
add_test(NAME dsp_measure_cli COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_dsp_measure_cli.py --exe $<TARGET_FILE:filter_sweep>)
add_test(NAME filter_report_cli COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_SOURCE_DIR}/tests/test_filter_report_cli.py --exe $<TARGET_FILE:filter_report>
    --sweep $<TARGET_FILE:filter_sweep>)

add_executable(test_dsp_routing tests/test_dsp_routing.cpp)
target_link_libraries(test_dsp_routing PRIVATE rtadsp)
add_test(NAME dsp_routing COMMAND test_dsp_routing)
add_executable(dsp_pipeline_benchmark tools/dsp_pipeline_benchmark.cpp)
target_link_libraries(dsp_pipeline_benchmark PRIVATE rtadsp psapi)

add_executable(test_dsp_phase_even tests/test_dsp_phase_even.cpp)
target_include_directories(test_dsp_phase_even PRIVATE src tools)
add_test(NAME dsp_phase_even COMMAND test_dsp_phase_even)
add_executable(dsp_measure_dsd tools/dsp_measure_dsd.cpp)
target_include_directories(dsp_measure_dsd PRIVATE src tools)
add_test(NAME dsd_streamed_fft COMMAND dsp_measure_dsd --selftest)

# Reference envelopes are regenerated from current production coefficients at build time.
add_executable(dsp_ringing_reference tools/dsp_ringing_reference.cpp)
target_include_directories(dsp_ringing_reference PRIVATE src tools)
target_link_libraries(dsp_ringing_reference PRIVATE bcrypt)
set(RING_HEADER ${CMAKE_CURRENT_BINARY_DIR}/generated/dsp_ringing_reference.h)
file(GLOB RING_DSP_DEPENDENCIES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/dsp/*.h)
add_custom_command(OUTPUT ${RING_HEADER}
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
  COMMAND dsp_ringing_reference --production --header ${RING_HEADER}
          --json ${CMAKE_CURRENT_BINARY_DIR}/generated/dsp_ringing_reference.json
  DEPENDS dsp_ringing_reference ${RING_DSP_DEPENDENCIES}
  VERBATIM)
add_custom_target(generate_ringing_reference DEPENDS ${RING_HEADER})
add_dependencies(rtaweb generate_ringing_reference)
target_include_directories(rtaweb PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)

add_test(NAME dsp_ringing_definition COMMAND dsp_ringing_reference --selftest)

# 婊ゆ尝鍣ㄨ鎯呴潤鎬佹暟鎹細鐢熶骇绯绘暟鍦ㄦ瀯寤烘湡娴嬮噺锛孶I 鍙礋璐ｇ敾銆?
add_executable(filter_detail_reference tools/filter_detail_reference.cpp)
target_include_directories(filter_detail_reference PRIVATE src tools)
set(FILTER_DETAIL_HEADER ${CMAKE_CURRENT_BINARY_DIR}/generated/filter_detail_reference.h)
file(GLOB FILTER_DETAIL_TOOL_DEPS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tools/*.h)
add_custom_command(OUTPUT ${FILTER_DETAIL_HEADER}
  COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/generated
  COMMAND filter_detail_reference --header ${FILTER_DETAIL_HEADER}
  DEPENDS filter_detail_reference ${RING_DSP_DEPENDENCIES} ${FILTER_DETAIL_TOOL_DEPS}
  VERBATIM)
add_custom_target(generate_filter_detail DEPENDS ${FILTER_DETAIL_HEADER})
add_dependencies(rtaweb generate_filter_detail)
add_executable(test_filter_detail_reference tests/test_filter_detail_reference.cpp)
target_include_directories(test_filter_detail_reference PRIVATE src tools ${CMAKE_CURRENT_BINARY_DIR}/generated)
add_dependencies(test_filter_detail_reference generate_filter_detail)
add_test(NAME filter_detail_reference COMMAND test_filter_detail_reference)
add_executable(test_asio_buffer_policy tests/test_asio_buffer_policy.cpp)
target_include_directories(test_asio_buffer_policy PRIVATE src tools)
add_test(NAME asio_buffer_policy COMMAND test_asio_buffer_policy)
add_executable(test_native_dsd_pack tests/test_native_dsd_pack.cpp)
target_include_directories(test_native_dsd_pack PRIVATE src tools)
add_test(NAME native_dsd_pack COMMAND test_native_dsd_pack)

add_executable(test_cda_path tests/test_cda_path.cpp)
target_include_directories(test_cda_path PRIVATE src tools)
target_link_libraries(test_cda_path PRIVATE winmm)
add_test(NAME cda_path COMMAND test_cda_path)
if(WIN32)
  add_executable(test_cda_time_format tests/test_cda_time_format.cpp)
  target_include_directories(test_cda_time_format PRIVATE src)
  target_link_libraries(test_cda_time_format PRIVATE winmm user32)
  add_test(NAME cda_time_format COMMAND test_cda_time_format)
  set_tests_properties(cda_time_format PROPERTIES TIMEOUT 30)
endif()
add_test(NAME cd_owner_route COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cd_owner_route.py" "$<TARGET_FILE:rtaweb>")
set_tests_properties(cd_owner_route PROPERTIES TIMEOUT 45)
if(WIN32)
  add_test(NAME paired_mobile_handoff COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_mobile_handoff.py" "$<TARGET_FILE:rtaweb>")
  set_tests_properties(paired_mobile_handoff PROPERTIES TIMEOUT 75)
  add_test(NAME cd_natural_queue COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_cd_natural_queue.py" "$<TARGET_FILE:rtaweb>")
  set_tests_properties(cd_natural_queue PROPERTIES TIMEOUT 70)
  add_test(NAME cd_handoff_claim COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_cd_handoff_claim.py" "$<TARGET_FILE:rtaweb>")
  set_tests_properties(cd_handoff_claim PROPERTIES TIMEOUT 55)
  add_test(NAME mobile_library_media COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_mobile_library.py" "$<TARGET_FILE:rtaweb>")
  set_tests_properties(mobile_library_media PROPERTIES TIMEOUT 60)
  add_test(NAME mobile_library_audio COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tests/test_mobile_library_audio.py" "$<TARGET_FILE:rtaweb>")
  set_tests_properties(mobile_library_audio PROPERTIES TIMEOUT 75)
endif()


add_executable(test_dsp_measure_stages tests/test_dsp_measure_stages.cpp)
target_include_directories(test_dsp_measure_stages PRIVATE src tools)
add_test(NAME dsp_measure_stages COMMAND test_dsp_measure_stages)

add_executable(dsp_dop_benchmark tools/dsp_dop_benchmark.cpp)
target_link_libraries(dsp_dop_benchmark PRIVATE rtadsp bcrypt)
add_executable(dsp_sdm_block_benchmark tools/dsp_sdm_block_benchmark.cpp)
target_link_libraries(dsp_sdm_block_benchmark PRIVATE rtadsp)
# GPU observation fixture integration: append to source/CMakeLists.txt.
# All test DLLs live in private executable directories. Never copy them to
# a release directory or the root build directory containing production DLLs.
add_executable(test_dsp_gpu_observation tests/test_dsp_gpu_observation.cpp)
target_link_libraries(test_dsp_gpu_observation PRIVATE rtadsp)
set_target_properties(test_dsp_gpu_observation PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/gpu-observation/common")

function(add_gpu_observation_fixture fixture_name fixture_mode)
    set(fixture_target "gpu_observation_fixture_${fixture_name}")
    set(fixture_dir "${CMAKE_BINARY_DIR}/gpu-observation/${fixture_name}")
    add_library(${fixture_target} SHARED tests/test_dsp_gpu_observation_fixture.cpp)
    target_compile_definitions(${fixture_target} PRIVATE FIXTURE_MODE=${fixture_mode})
    set_target_properties(${fixture_target} PROPERTIES
        OUTPUT_NAME rtagpu PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${fixture_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${fixture_dir}"
        ARCHIVE_OUTPUT_DIRECTORY "${fixture_dir}")
    # A custom target runs every build so the copied executable cannot lag
    # behind a header-only production change when the fixture DLL did not relink.
    add_custom_target(gpu_observation_prepare_${fixture_name} ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:test_dsp_gpu_observation>"
            "$<TARGET_FILE_DIR:${fixture_target}>/test_dsp_gpu_observation.exe"
        DEPENDS test_dsp_gpu_observation ${fixture_target}
        VERBATIM)
    add_test(NAME dsp_gpu_observation_${fixture_name}
        COMMAND "$<TARGET_FILE_DIR:${fixture_target}>/test_dsp_gpu_observation.exe"
                "${fixture_name}")
    set_tests_properties(dsp_gpu_observation_${fixture_name} PROPERTIES
        WORKING_DIRECTORY "$<TARGET_FILE_DIR:${fixture_target}>")
endfunction()

add_gpu_observation_fixture(fail 0)
add_gpu_observation_fixture(first 1)
add_gpu_observation_fixture(second 2)
add_gpu_observation_fixture(success 3)

# Hardware verification is explicit; the four injected cases do not need GPU
# hardware and remain normal gates. This workstation already passed 'real'.
option(RTA_GPU_OBSERVATION_REAL_TEST "Run real GPU dispatch observation test" OFF)
set(RTA_GPU_OBSERVATION_REAL_DLL "${CMAKE_SOURCE_DIR}/build/rtagpu.dll"
    CACHE FILEPATH "Production HIP backend for isolated observation test")
set(RTA_GPU_OBSERVATION_HIP_RUNTIME "${CMAKE_SOURCE_DIR}/build/amdhip64_7.dll"
    CACHE FILEPATH "Bundled HIP runtime for isolated observation test")
if(RTA_GPU_OBSERVATION_REAL_TEST)
    if(NOT EXISTS "${RTA_GPU_OBSERVATION_REAL_DLL}" OR
       NOT EXISTS "${RTA_GPU_OBSERVATION_HIP_RUNTIME}")
        message(FATAL_ERROR "Real GPU observation requested but backend/runtime is missing")
    endif()
    set(real_dir "${CMAKE_BINARY_DIR}/gpu-observation/real")
    add_custom_target(gpu_observation_prepare_real ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${real_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:test_dsp_gpu_observation>"
            "${real_dir}/test_dsp_gpu_observation.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${RTA_GPU_OBSERVATION_REAL_DLL}" "${real_dir}/rtagpu.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${RTA_GPU_OBSERVATION_HIP_RUNTIME}" "${real_dir}/amdhip64_7.dll"
        DEPENDS test_dsp_gpu_observation
        VERBATIM)
    add_test(NAME dsp_gpu_observation_real
        COMMAND "${real_dir}/test_dsp_gpu_observation.exe" real)
    set_tests_properties(dsp_gpu_observation_real PROPERTIES WORKING_DIRECTORY "${real_dir}")
endif()


add_executable(test_dsp_fixed_quality tests/test_dsp_fixed_quality.cpp)
target_include_directories(test_dsp_fixed_quality PRIVATE src tools)
target_link_libraries(test_dsp_fixed_quality PRIVATE rtadsp)
add_test(NAME dsp_fixed_quality COMMAND test_dsp_fixed_quality)

# Append to the project's test section. Production source has no fault switches.
add_executable(test_dsp_gpu_compact tests/test_dsp_gpu_compact.cpp)
target_link_libraries(test_dsp_gpu_compact PRIVATE rtadsp)
set_target_properties(test_dsp_gpu_compact PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/gpu-compact/common")

function(add_gpu_compact_fixture fixture_name export_compact)
    set(fixture_target "gpu_compact_fixture_${fixture_name}")
    set(fixture_dir "${CMAKE_BINARY_DIR}/gpu-compact/${fixture_name}")
    add_library(${fixture_target} SHARED tests/test_dsp_gpu_compact_fixture.cpp)
    target_link_libraries(${fixture_target} PRIVATE rtadsp)
    target_compile_definitions(${fixture_target} PRIVATE COMPACT_EXPORT=${export_compact})
    set_target_properties(${fixture_target} PROPERTIES
        OUTPUT_NAME rtagpu PREFIX ""
        RUNTIME_OUTPUT_DIRECTORY "${fixture_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${fixture_dir}"
        ARCHIVE_OUTPUT_DIRECTORY "${fixture_dir}")
    add_custom_target(gpu_compact_prepare_${fixture_name} ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:test_dsp_gpu_compact>"
            "$<TARGET_FILE_DIR:${fixture_target}>/test_dsp_gpu_compact.exe"
        DEPENDS test_dsp_gpu_compact ${fixture_target}
        VERBATIM)
    add_test(NAME dsp_gpu_compact_${fixture_name}
        COMMAND "$<TARGET_FILE_DIR:${fixture_target}>/test_dsp_gpu_compact.exe" "${fixture_name}")
    set_tests_properties(dsp_gpu_compact_${fixture_name} PROPERTIES
        WORKING_DIRECTORY "$<TARGET_FILE_DIR:${fixture_target}>")
endfunction()
add_gpu_compact_fixture(legacy 0)
add_gpu_compact_fixture(fail 1)


# Private real-HIP failure injection is built from current source, never packaged.
option(RTA_GPU_COMPACT_FAULT_TEST "Enable developer-only real HIP fault fixture" OFF)
set(RTA_GPU_COMPACT_HIP_RUNTIME "${CMAKE_SOURCE_DIR}/build/amdhip64_7.dll"
    CACHE FILEPATH "HIP runtime for the private developer test")
if(RTA_GPU_COMPACT_FAULT_TEST)
    find_program(RTA_HIPCC NAMES hipcc.bat hipcc
        HINTS "$ENV{HIP_PATH}/bin" "C:/Program Files/AMD/ROCm/7.2/bin" REQUIRED)
    if(NOT EXISTS "${RTA_GPU_COMPACT_HIP_RUNTIME}")
        message(FATAL_ERROR "Real HIP fault test requested but runtime is missing")
    endif()
    set(fault_dir "${CMAKE_BINARY_DIR}/gpu-compact/real")
    set(fault_dll "${fault_dir}/rtagpu.dll")
    add_custom_command(OUTPUT "${fault_dll}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${fault_dir}"
        COMMAND "${RTA_HIPCC}" --offload-arch=gfx1201 -O3 -march=x86-64-v2
            -ffp-contract=off -shared -I "${CMAKE_SOURCE_DIR}/src"
            "${CMAKE_SOURCE_DIR}/tests/test_dsp_gpu_compact_fault_fixture.cpp" -o "${fault_dll}"
        DEPENDS tests/test_dsp_gpu_compact_fault_fixture.cpp src/gpu/gpu_resample_hip.cpp
        VERBATIM)
    add_custom_target(gpu_compact_prepare_real ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:test_dsp_gpu_compact>" "${fault_dir}/test_dsp_gpu_compact.exe"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${RTA_GPU_COMPACT_HIP_RUNTIME}" "${fault_dir}/amdhip64_7.dll"
        DEPENDS test_dsp_gpu_compact "${fault_dll}"
        VERBATIM)
    add_test(NAME dsp_gpu_compact_fault_real COMMAND "${fault_dir}/test_dsp_gpu_compact.exe" real)
    set_tests_properties(dsp_gpu_compact_fault_real PROPERTIES WORKING_DIRECTORY "${fault_dir}")
endif()

add_executable(test_dop_render_seek tests/test_dop_render_seek.cpp)
target_include_directories(test_dop_render_seek PRIVATE src)
add_test(NAME dop_render_seek COMMAND test_dop_render_seek)

# Exact-output performance regression gates (offline; no device API).
add_executable(test_resampler_simd tests/test_resampler_simd.cpp)
target_link_libraries(test_resampler_simd PRIVATE rtadsp)
add_test(NAME resampler_simd COMMAND test_resampler_simd)
add_executable(test_resampler_rational_simd tests/test_resampler_rational_simd.cpp)
target_link_libraries(test_resampler_rational_simd PRIVATE rtadsp)
add_test(NAME resampler_rational_simd COMMAND test_resampler_rational_simd)
add_executable(test_resampler_rational_scalar tests/test_resampler_rational_simd.cpp)
target_compile_definitions(test_resampler_rational_scalar PRIVATE RTA_RESAMPLER_DISABLE_AVX2=1)
target_link_libraries(test_resampler_rational_scalar PRIVATE rtadsp)
add_test(NAME resampler_rational_scalar COMMAND test_resampler_rational_scalar)
add_executable(test_resampler_simd_early tests/test_resampler_simd.cpp)
target_compile_definitions(test_resampler_simd_early PRIVATE RTA_TEST_EARLY_INTRINSICS=1)
target_link_libraries(test_resampler_simd_early PRIVATE rtadsp)
add_test(NAME resampler_simd_early COMMAND test_resampler_simd_early)
add_executable(test_resampler_rational_early tests/test_resampler_rational_simd.cpp)
target_compile_definitions(test_resampler_rational_early PRIVATE RTA_TEST_EARLY_INTRINSICS=1)
target_link_libraries(test_resampler_rational_early PRIVATE rtadsp)
add_test(NAME resampler_rational_early COMMAND test_resampler_rational_early)
add_executable(test_fixed_resampler_simd tests/test_fixed_resampler_simd.cpp)
target_link_libraries(test_fixed_resampler_simd PRIVATE rtadsp)
add_test(NAME fixed_resampler_simd COMMAND test_fixed_resampler_simd)
add_executable(test_resampler_fixed_simd tests/test_resampler_fixed_simd.cpp)
target_link_libraries(test_resampler_fixed_simd PRIVATE rtadsp)
add_test(NAME resampler_fixed_simd COMMAND test_resampler_fixed_simd)
add_executable(test_resampler_fixed_scalar tests/test_resampler_fixed_simd.cpp)
target_compile_definitions(test_resampler_fixed_scalar PRIVATE RTA_RESAMPLER_DISABLE_AVX2=1)
target_link_libraries(test_resampler_fixed_scalar PRIVATE rtadsp)
add_test(NAME resampler_fixed_scalar COMMAND test_resampler_fixed_scalar)
add_executable(test_fft_precision tests/test_fft_precision.cpp)
target_link_libraries(test_fft_precision PRIVATE rtadsp)
add_test(NAME fft_precision COMMAND test_fft_precision)
add_executable(filter_numerical_audit tools/filter_numerical_audit.cpp)
target_link_libraries(filter_numerical_audit PRIVATE rtadsp)
add_executable(test_parallel_pool tests/test_parallel_pool.cpp)
target_link_libraries(test_parallel_pool PRIVATE rtadsp)
add_test(NAME parallel_pool COMMAND test_parallel_pool)
add_executable(test_sdm_fast tests/test_sdm_fast.cpp)
target_link_libraries(test_sdm_fast PRIVATE rtadsp)
add_test(NAME sdm_fast COMMAND test_sdm_fast)
add_executable(test_sdm_round2 tests/test_sdm_round2.cpp)
target_link_libraries(test_sdm_round2 PRIVATE rtadsp)
add_test(NAME sdm_stereo_state COMMAND test_sdm_round2)
add_executable(test_sdm_sections tests/test_sdm_sections.cpp)
target_link_libraries(test_sdm_sections PRIVATE rtadsp)
add_test(NAME sdm_sections COMMAND test_sdm_sections)
add_executable(test_sdm_multilevel tests/test_sdm_multilevel.cpp)
target_link_libraries(test_sdm_multilevel PRIVATE rtadsp)
add_test(NAME sdm_multilevel COMMAND test_sdm_multilevel)
add_test(NAME sdm_multilevel_441_1024 COMMAND test_sdm_multilevel --rate 45158400)
add_test(NAME sdm_multilevel_48_1024 COMMAND test_sdm_multilevel --rate 49152000)
add_executable(test_sdm_highrate_quality tests/test_sdm_highrate_quality.cpp)
target_link_libraries(test_sdm_highrate_quality PRIVATE rtadsp)
add_test(NAME sdm_highrate_quality COMMAND test_sdm_highrate_quality --full)
add_test(NAME sdm_highrate_ahm_quality COMMAND test_sdm_highrate_quality --full --ahm)
add_executable(test_dop_stereo tests/test_dop_stereo.cpp)
target_link_libraries(test_dop_stereo PRIVATE rtadsp)
add_test(NAME dop_stereo COMMAND test_dop_stereo)
add_executable(test_dop_stereo_scalar tests/test_dop_stereo.cpp)
target_compile_definitions(test_dop_stereo_scalar PRIVATE RTA_DISABLE_SDM_STEREO_SIMD=1)
target_link_libraries(test_dop_stereo_scalar PRIVATE rtadsp)
add_test(NAME dop_stereo_scalar COMMAND test_dop_stereo_scalar)
add_executable(dsp_efficiency_benchmark tools/dsp_efficiency_benchmark.cpp)
target_link_libraries(dsp_efficiency_benchmark PRIVATE rtadsp psapi bcrypt)
add_test(NAME dsp_efficiency_selftest COMMAND dsp_efficiency_benchmark --selftest)

add_executable(test_dop_async tests/test_dop_async.cpp)
target_link_libraries(test_dop_async PRIVATE rtadsp)
add_test(NAME dop_async COMMAND test_dop_async)

add_executable(test_dop_async_integration tests/test_dop_async_integration.cpp)
target_link_libraries(test_dop_async_integration PRIVATE rtadsp)
add_test(NAME dop_async_integration COMMAND test_dop_async_integration)

add_executable(test_pcm_pack tests/test_pcm_pack.cpp)
target_link_libraries(test_pcm_pack PRIVATE rtadsp)
add_test(NAME pcm_pack COMMAND test_pcm_pack)
add_executable(test_dsd_native_fast tests/test_dsd_native_fast.cpp)
target_link_libraries(test_dsd_native_fast PRIVATE rtadsp)
add_test(NAME dsd_native_fast COMMAND test_dsd_native_fast)

# Optional developer-only real HIP cache regression; never shipped in the app.
option(RTA_GPU_MULTIPHASE_CACHE_TEST "Enable developer HIP cache regression" OFF)
if(RTA_GPU_MULTIPHASE_CACHE_TEST)
  find_program(RTA_CACHE_HIPCC NAMES hipcc.bat hipcc
    HINTS "$ENV{HIP_PATH}/bin" "C:/Program Files/AMD/ROCm/7.2/bin" REQUIRED)
  set(cache_test "${CMAKE_BINARY_DIR}/test_gpu_multiphase_cache.exe")
  add_custom_command(OUTPUT "${cache_test}"
    COMMAND "${RTA_CACHE_HIPCC}" --offload-arch=gfx1201 -O3
      -march=x86-64-v2 -ffp-contract=off -std=c++17
      "${CMAKE_SOURCE_DIR}/tests/test_gpu_multiphase_cache.cpp" -o "${cache_test}"
    DEPENDS tests/test_gpu_multiphase_cache.cpp src/gpu/gpu_resample_hip.cpp
    VERBATIM)
  add_custom_target(gpu_multiphase_cache_prepare ALL DEPENDS "${cache_test}")
  add_test(NAME gpu_multiphase_cache_real COMMAND "${cache_test}")
endif()

# Round 4 independent measurement gates and source/toolchain-bound filter cache.
file(GLOB_RECURSE RTA_FILTER_CACHE_INPUTS CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/src/dsp/*.h" "${CMAKE_SOURCE_DIR}/src/dsp/*.hpp"
     "${CMAKE_SOURCE_DIR}/src/dsp/*.inl")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${RTA_FILTER_CACHE_INPUTS} "${CMAKE_SOURCE_DIR}/tools/review4_cache_fingerprint.py"
    "${CMAKE_CXX_COMPILER}")
get_directory_property(RTA_DIRECTORY_COMPILE_OPTIONS COMPILE_OPTIONS)
string(REPLACE ";" " " RTA_DIRECTORY_COMPILE_OPTIONS "${RTA_DIRECTORY_COMPILE_OPTIONS}")
string(TOUPPER "${CMAKE_BUILD_TYPE}" RTA_BUILD_CONFIG)
set(RTA_FILTER_FINGERPRINT_FLAGS "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${RTA_BUILD_CONFIG}} ${RTA_DIRECTORY_COMPILE_OPTIONS} config=${CMAKE_BUILD_TYPE} arch=${RTA_ARCH} fp=${RTA_FP_CONTRACT} crt=${CMAKE_MSVC_RUNTIME_LIBRARY} system=${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR} compiler=${CMAKE_CXX_COMPILER_ID}/${CMAKE_CXX_COMPILER_VERSION}")
set(RTA_FILTER_RUNTIME_BINDING_DEFAULT OFF)
if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND NOT MSVC)
    set(RTA_FILTER_RUNTIME_BINDING_DEFAULT ON)
endif()
option(RTA_FILTER_CACHE_BIND_RUNTIME "Bind Windows Clang static runtime archives to the cache key" ${RTA_FILTER_RUNTIME_BINDING_DEFAULT})
set(RTA_FILTER_RUNTIME_ARGS)
if(RTA_FILTER_CACHE_BIND_RUNTIME)
    list(APPEND RTA_FILTER_RUNTIME_ARGS --auto-runtime-libs
        "--runtime-probe-arg=-march=${RTA_ARCH}" --runtime-probe-arg=-D_MT
        --runtime-probe-arg=-Xclang --runtime-probe-arg=--dependent-lib=libcmt)
else()
    message(WARNING "Filter cache runtime is UNBOUND on this toolchain; runtime identity is not certified")
endif()
set(RTA_FILTER_FINGERPRINT_COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/review4_cache_fingerprint.py"
    --source "${CMAKE_SOURCE_DIR}" --compiler "${CMAKE_CXX_COMPILER}"
    "--flags=${RTA_FILTER_FINGERPRINT_FLAGS}"
    ${RTA_FILTER_RUNTIME_ARGS}
    --output "${CMAKE_BINARY_DIR}/generated/dsp/filter_build_fingerprint.h")
execute_process(COMMAND ${RTA_FILTER_FINGERPRINT_COMMAND}
    RESULT_VARIABLE RTA_CACHE_FINGERPRINT_EXIT OUTPUT_VARIABLE RTA_CACHE_FINGERPRINT_RESULT)
if(NOT RTA_CACHE_FINGERPRINT_EXIT EQUAL 0)
    message(FATAL_ERROR "Filter cache build fingerprint generation failed")
endif()
file(READ "${CMAKE_BINARY_DIR}/generated/dsp/filter_build_fingerprint.json" RTA_FILTER_FINGERPRINT_JSON)
string(JSON RTA_RUNTIME_COUNT LENGTH "${RTA_FILTER_FINGERPRINT_JSON}" linked_runtime_artifacts)
if(RTA_RUNTIME_COUNT GREATER 0)
    math(EXPR RTA_RUNTIME_LAST "${RTA_RUNTIME_COUNT} - 1")
    foreach(i RANGE 0 ${RTA_RUNTIME_LAST})
        string(JSON RTA_RUNTIME_PATH MEMBER "${RTA_FILTER_FINGERPRINT_JSON}" linked_runtime_artifacts ${i})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RTA_RUNTIME_PATH}")
    endforeach()
endif()
# Re-run at every build as well: a changed driver environment can select a new
# SDK without touching the previously discovered archives. Unchanged content
# preserves the generated header timestamp and does not force recompilation.
add_custom_target(review4_cache_fingerprint_refresh
    COMMAND ${RTA_FILTER_FINGERPRINT_COMMAND}
    BYPRODUCTS "${CMAKE_BINARY_DIR}/generated/dsp/filter_build_fingerprint.h"
               "${CMAKE_BINARY_DIR}/generated/dsp/filter_build_fingerprint.json"
    VERBATIM)
include_directories("${CMAKE_BINARY_DIR}/generated")
add_executable(test_review4_measurement tests/test_review4_measurement.cpp)
target_link_libraries(test_review4_measurement PRIVATE rtadsp)
add_test(NAME review4_reference_contract COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/test_review4_reference.py" --exe $<TARGET_FILE:test_review4_measurement>)
add_executable(test_review4_cache tests/test_review4_cache.cpp)
target_link_libraries(test_review4_cache PRIVATE rtadsp psapi)
target_compile_definitions(test_review4_cache PRIVATE REVIEW4_FIXED _CRT_SECURE_NO_WARNINGS)
add_test(NAME review4_cache_contract COMMAND test_review4_cache)
add_executable(test_review4_dsd_contract tests/test_review4_dsd_contract.cpp)
target_link_libraries(test_review4_dsd_contract PRIVATE rtadsp)
add_test(NAME review4_dsd_contract COMMAND test_review4_dsd_contract)
get_property(RTA_REVIEW4_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS RTA_REVIEW4_TARGETS)
    if(NOT target STREQUAL "review4_cache_fingerprint_refresh")
        add_dependencies(${target} review4_cache_fingerprint_refresh)
    endif()
endforeach()

# Independently replayed application persistence and asynchronous-state regressions.
find_program(RLPLAYER_NODE_EXECUTABLE node REQUIRED)
add_test(NAME app_lyrics_state COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_lyrics_state.js")
add_test(NAME app_settings_state COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_settings_state.js")
add_test(NAME app_i18n_dynamic COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_i18n_dynamic.js")
# 2026-11-15锛氳瑷€鍖呭畬鏁存€э紙鍏绉嶉敭闆嗗悎涓€鑷?/ 鏃犱笓杈戦瀛楀瀮鍦鹃敭 / 鐢ㄦ埛鎶ヨ繃鐨勬枃妗堥兘鍦級銆?
# 绾?JSON 鍒ゆ嵁锛屼笉鍚姩鐣岄潰锛涙紡涓€鏉￠敭灏辨槸涓€涓绉嶅湪鐣岄潰涓婇湶涓枃銆?
add_test(NAME i18n_packs COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_i18n_packs.js")
add_test(NAME app_queue_persistence COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_queue_persistence.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_settings_persistence COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_settings_persistence.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_prewarm COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_prewarm.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_launcher_quit COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_launcher_quit.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_upnp_token COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_upnp_token.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_http_security COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_http_security.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME cloud_range_playback COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_range_playback.py" $<TARGET_FILE:rtaweb>)
add_test(NAME cloud_library_views COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_library_views.py" $<TARGET_FILE:rtaweb>)
add_test(NAME cloud_artwork COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_artwork.py" $<TARGET_FILE:rtaweb>)
add_test(NAME cloud_online_artwork COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_online_artwork.py" $<TARGET_FILE:rtaweb>)
add_test(NAME cloud_desktop_playback COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_desktop_playback.py" $<TARGET_FILE:rtaweb>)
add_test(NAME cloud_library_large_scan COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_library_large_scan.py" $<TARGET_FILE:rtaweb>)
add_library(test_cloud_tree_bridge SHARED tests/test_cloud_tree_bridge.cpp)
add_test(NAME cloud_tree_scan COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_tree_scan.py"
  $<TARGET_FILE:rtaweb> $<TARGET_FILE:test_cloud_tree_bridge>)
add_test(NAME library_large_scan COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tests/test_library_large_scan.py" $<TARGET_FILE:rtaweb>)
set_tests_properties(library_large_scan PROPERTIES RUN_SERIAL TRUE TIMEOUT 420)
add_executable(test_cloud_auth tests/test_cloud_auth.cpp)
target_link_libraries(test_cloud_auth PRIVATE rtadsp bcrypt crypt32 winhttp ws2_32 iphlpapi)
add_test(NAME cloud_auth COMMAND test_cloud_auth)
add_test(NAME cloud_library_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_cloud_library_ui.js")
add_test(NAME library_browse_position COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_library_browse_position.js")
add_test(NAME queue_drawer_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_queue_drawer_ui.js")
add_test(NAME streaming_page_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_streaming_page.js")
add_test(NAME library_page_transition COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_page_transition.js")
add_test(NAME streaming_page_http COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_streaming_page_http.py" $<TARGET_FILE:rtaweb>)
add_executable(test_cloud_wav_samples tests/test_cloud_wav_samples.cpp)
target_link_libraries(test_cloud_wav_samples PRIVATE rtadsp crypt32 bcrypt winhttp)
add_executable(test_cloud_official_import tests/test_cloud_official_import.cpp)
target_include_directories(test_cloud_official_import PRIVATE src tools third_party/webview2/include)
target_link_libraries(test_cloud_official_import PRIVATE ole32 user32 winhttp advapi32 version)
add_dependencies(test_cloud_official_import rta_launcher)
add_test(NAME cloud_official_import COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tests/test_cloud_official_import.py"
    $<TARGET_FILE:rtaweb> $<TARGET_FILE:test_cloud_official_import>)
add_test(NAME app_design_cancel COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_design_cancel.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_playback_errors COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_playback_errors.js")
add_test(NAME app_playback_error_contract COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_playback_error_contract.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_enrich_lyrics COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_enrich_lyrics.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_credit_roles COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_credit_roles.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_cue_entities COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_cue_entities.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_local_album COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_local_album.js")
add_test(NAME app_feedback_recovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_feedback_recovery.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_feedback_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_feedback_ui.js")
add_test(NAME private_material_gate COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_private_material.py")
add_test(NAME rlplayer_server COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_rlplayer_server.py")
add_test(NAME rlplayer_publish COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_rlplayer_publish.py")
add_test(NAME app_artist_cache COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_artist_cache.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME release_gate_regression COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_SOURCE_DIR}/tools/test_release_gates.ps1")
add_test(NAME asio_probe_fill COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_asio_probe_fill.py" --compiler "${CMAKE_CXX_COMPILER}")
add_test(NAME safe_manifest_controls COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_safe_manifest.py")
add_test(NAME hip_provenance_controls COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_hip_provenance.py")
add_test(NAME cuda_release_controls COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/test_cuda_release_gate.py")
add_executable(test_cache_transactions tests/test_cache_transactions.cpp)
target_link_libraries(test_cache_transactions PRIVATE rtadsp)
target_compile_definitions(test_cache_transactions PRIVATE RTA_FILTER_CACHE_TESTING)
add_test(NAME cache_transactions COMMAND test_cache_transactions)
add_executable(test_phase_memory_contract tests/test_phase_memory_contract.cpp)
target_link_libraries(test_phase_memory_contract PRIVATE rtadsp)
add_test(NAME phase_memory_contract COMMAND test_phase_memory_contract)
add_executable(test_rational_cascade tests/test_rational_cascade.cpp)
target_link_libraries(test_rational_cascade PRIVATE rtadsp)
add_test(NAME rational_cascade COMMAND test_rational_cascade)
add_executable(test_resampler_plan tests/test_resampler_plan.cpp)
target_link_libraries(test_resampler_plan PRIVATE rtadsp)
target_compile_definitions(test_resampler_plan PRIVATE RTA_PLAN_CHECKS)
add_test(NAME resampler_plan COMMAND test_resampler_plan)
add_executable(test_pipeline_downsample tests/test_pipeline_downsample.cpp)
target_link_libraries(test_pipeline_downsample PRIVATE rtadsp)
add_test(NAME pipeline_downsample COMMAND test_pipeline_downsample)
add_executable(test_design_cancel tests/test_design_cancel.cpp)
target_link_libraries(test_design_cancel PRIVATE rtadsp)
add_test(NAME design_cancel COMMAND test_design_cancel)
set_tests_properties(design_cancel PROPERTIES ENVIRONMENT "RLPLAYER_FILTER_CACHE=0")
add_executable(dsp_export_pipeline tools/dsp_export_pipeline.cpp)
target_link_libraries(dsp_export_pipeline PRIVATE rtadsp)
foreach(target test_cache_transactions test_phase_memory_contract test_rational_cascade test_resampler_plan test_pipeline_downsample test_design_cancel dsp_export_pipeline)
    add_dependencies(${target} review4_cache_fingerprint_refresh)
endforeach()

# Independent arbitrary-precision test oracle. This Python dependency is only
# needed to build/test the source tree; playback has no Python or Flint runtime.
set(RTA_CERTIFICATE_PYTHON_PATH "" CACHE PATH "Private directory containing audit Python dependencies")
execute_process(COMMAND "${Python3_EXECUTABLE}" -c
    "import sys; sys.path.insert(0,sys.argv[1]); import flint; print(flint.__version__)"
    "${RTA_CERTIFICATE_PYTHON_PATH}"
    RESULT_VARIABLE RTA_FLINT_EXIT OUTPUT_VARIABLE RTA_FLINT_VERSION ERROR_VARIABLE RTA_FLINT_ERROR)
if(NOT RTA_FLINT_EXIT EQUAL 0)
    message(FATAL_ERROR "Independent certificate dependency missing. Install tools/requirements-audit.txt into a private directory and configure -DRTA_CERTIFICATE_PYTHON_PATH=<directory>. ${RTA_FLINT_ERROR}")
endif()
foreach(kind spectral cascade single_rate)
    add_test(NAME review5_${kind}_certificate COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tests/test_review5_${kind}_certificate.py"
        --flint-path "${RTA_CERTIFICATE_PYTHON_PATH}"
        --evidence "${CMAKE_BINARY_DIR}/review5-tests/${kind}")
endforeach()
add_executable(review5_precision_design tools/review5_precision_design.cpp)
target_link_libraries(review5_precision_design PRIVATE rtadsp)
add_dependencies(review5_precision_design review4_cache_fingerprint_refresh)
add_test(NAME review5_precision_design COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_SOURCE_DIR}/tests/test_review5_precision_design.py"
    --exe $<TARGET_FILE:review5_precision_design>
    --flint-path "${RTA_CERTIFICATE_PYTHON_PATH}"
    --evidence "${CMAKE_BINARY_DIR}/review5-tests/precision")
add_executable(test_multilevel_sdm_paths tests/test_multilevel_sdm_paths.cpp)
target_link_libraries(test_multilevel_sdm_paths PRIVATE rtadsp)
add_dependencies(test_multilevel_sdm_paths review4_cache_fingerprint_refresh)
add_test(NAME multilevel_sdm_paths COMMAND test_multilevel_sdm_paths)
add_executable(test_sdm_config_validation tests/test_sdm_config_validation.cpp)
target_link_libraries(test_sdm_config_validation PRIVATE rtadsp)
add_dependencies(test_sdm_config_validation review4_cache_fingerprint_refresh)
add_test(NAME sdm_config_validation COMMAND test_sdm_config_validation)
add_test(NAME audio_clock_units COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_audio_clock_units.py" "${CMAKE_CXX_COMPILER}")
add_executable(rlmultilevel tools/rlmultilevel.cpp)
target_link_libraries(rlmultilevel PRIVATE rtadsp shell32)
add_dependencies(rlmultilevel review4_cache_fingerprint_refresh)
add_executable(test_multilevel_file tests/test_multilevel_file.cpp)
target_link_libraries(test_multilevel_file PRIVATE rtadsp)
add_dependencies(test_multilevel_file review4_cache_fingerprint_refresh)
add_test(NAME multilevel_format COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_multilevel_format.py" --writer $<TARGET_FILE:test_multilevel_file>)
add_test(NAME multilevel_cli COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_multilevel_cli.py" --exe $<TARGET_FILE:rlmultilevel>)
add_executable(test_multilevel_wav_stream tests/test_multilevel_wav_stream.cpp)
target_include_directories(test_multilevel_wav_stream PRIVATE "${CMAKE_SOURCE_DIR}/src")
add_test(NAME multilevel_wav_stream COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_multilevel_wav_stream.py" --reader $<TARGET_FILE:test_multilevel_wav_stream>)
add_executable(test_gpu_pipeline_real tests/test_gpu_pipeline_real.cpp)
target_link_libraries(test_gpu_pipeline_real PRIVATE rtadsp)
add_dependencies(test_gpu_pipeline_real review4_cache_fingerprint_refresh)
add_test(NAME gpu_pipeline_real COMMAND test_gpu_pipeline_real)
add_executable(test_filter_input_validation tests/test_filter_input_validation.cpp)
target_link_libraries(test_filter_input_validation PRIVATE rtadsp)
target_compile_definitions(test_filter_input_validation PRIVATE RTA_VALIDATION_OVERFLOW_CHECK=1)
add_dependencies(test_filter_input_validation review4_cache_fingerprint_refresh)
add_test(NAME filter_input_validation COMMAND test_filter_input_validation)
add_executable(test_cache_observability tests/test_cache_observability.cpp)
target_link_libraries(test_cache_observability PRIVATE rtadsp)
add_dependencies(test_cache_observability review4_cache_fingerprint_refresh)
add_test(NAME cache_observability COMMAND test_cache_observability)
add_executable(test_resampler_capacity tests/test_resampler_capacity.cpp)
target_link_libraries(test_resampler_capacity PRIVATE rtadsp)
add_dependencies(test_resampler_capacity review4_cache_fingerprint_refresh)
add_test(NAME resampler_capacity COMMAND test_resampler_capacity)
add_test(NAME app_enrich_budget COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_enrich_budget.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_enrich_budget_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_enrich_budget_ui.js")
add_test(NAME app_sdm_status COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_sdm_status.js")
add_test(NAME app_sdm_signal_contract COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_sdm_signal_contract.py" "${CMAKE_CXX_COMPILER}")

add_test(NAME app_writeback_transaction COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_writeback_transaction.py" "${CMAKE_CXX_COMPILER}")

add_test(NAME app_roomcorr_auto COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_roomcorr_auto.py" "${CMAKE_CXX_COMPILER}")

add_test(NAME app_manual_ir COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_manual_ir.py" "${CMAKE_CXX_COMPILER}")

add_test(NAME app_writeback_cover_real COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_writeback_cover_real.py" "${CMAKE_CXX_COMPILER}" "ffmpeg.exe" "ffmpeg-lite/ffmpeg.exe" "ffmpeg-lite/ffprobe.exe")

add_test(NAME update_failure_process COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_update_failure_process.py" "$<TARGET_FILE:update_probe>")
add_test(NAME update_intent_recovery COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_update_intent_recovery.py" --probe "$<TARGET_FILE:update_probe>")
add_test(NAME update_delete_locked COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_update_delete_locked.py" --probe "$<TARGET_FILE:update_probe>" --compiler "${CMAKE_CXX_COMPILER}")

add_test(NAME launcher_startup_exit COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_launcher_startup_exit.py" "${CMAKE_CXX_COMPILER}")

add_test(NAME app_update_recovery COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_update_recovery.js")
add_test(NAME app_update_manual COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_update_manual.js")

add_test(NAME app_playback_caption COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_playback_caption.js")

add_test(NAME app_sdm_corner COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_sdm_corner.js")

add_executable(test_sdm_output_policy tests/test_sdm_output_policy.cpp)
target_link_libraries(test_sdm_output_policy PRIVATE rtadsp)
add_test(NAME sdm_output_policy COMMAND test_sdm_output_policy)

# Cover/album identity contract: all fixtures and caches stay in private test directories.
add_executable(test_album_cover_identity tests/test_album_cover_identity.cpp tests/test_wav_japanese_metadata.cpp)
target_include_directories(test_album_cover_identity PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_album_cover_identity PRIVATE winhttp ws2_32)
add_test(NAME album_cover_identity COMMAND test_album_cover_identity "ffmpeg.exe")
add_test(NAME wav_japanese_metadata COMMAND test_album_cover_identity --japanese)
add_test(NAME track_cover_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_track_cover_ui.js")
add_test(NAME track_cover_resolution COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_track_cover_resolution.py"
  --compiler "${CMAKE_CXX_COMPILER}"
  --exe "$<TARGET_FILE:rtaweb>" --ffmpeg "ffmpeg.exe" --product-ffmpeg "ffmpeg-lite/ffmpeg.exe"
  --ffprobe "ffmpeg-lite/ffprobe.exe" --evidence-dir "track-cover-evidence")

# 3.3 correctness and format acceptance: safe runner stages each executable/profile.
add_executable(test_audio_integrity_round tests/test_audio_integrity_round.cpp)
target_link_libraries(test_audio_integrity_round PRIVATE rtadsp)
add_dependencies(test_audio_integrity_round review4_cache_fingerprint_refresh)
add_test(NAME audio_integrity_round COMMAND test_audio_integrity_round)

add_executable(test_cast_stream_prepare tests/test_cast_stream_prepare.cpp)
target_link_libraries(test_cast_stream_prepare PRIVATE rtadsp winhttp ws2_32)
add_dependencies(test_cast_stream_prepare review4_cache_fingerprint_refresh)
add_test(NAME cast_stream_prepare COMMAND test_cast_stream_prepare)

add_executable(test_sacd_iso tests/test_sacd_iso.cpp)
target_link_libraries(test_sacd_iso PRIVATE rtadsp)
add_test(NAME sacd_iso COMMAND test_sacd_iso)

add_test(NAME app_dsp_alignment COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_dsp_alignment.py" "${CMAKE_CXX_COMPILER}")
add_test(NAME app_upnp_queue COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_upnp_queue.py" "$<TARGET_FILE:rtaweb>")
set_tests_properties(app_upnp_queue PROPERTIES RUN_SERIAL TRUE)
add_test(NAME quick_start COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_quick_start.js")

add_executable(test_recording_cleanup tests/test_recording_cleanup.cpp)
target_link_libraries(test_recording_cleanup PRIVATE rtadsp)
add_dependencies(test_recording_cleanup review4_cache_fingerprint_refresh)
add_test(NAME recording_cleanup COMMAND test_recording_cleanup)
add_test(NAME recording_cleanup_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_recording_cleanup_oracle_run.py" "$<TARGET_FILE:test_recording_cleanup>")

add_executable(test_dst_codec tests/test_dst_codec.cpp)
target_link_libraries(test_dst_codec PRIVATE rtadsp)
add_test(NAME dst_codec COMMAND test_dst_codec)
add_executable(test_udf_navigation tests/test_udf_navigation.cpp)
target_link_libraries(test_udf_navigation PRIVATE rtadsp)
add_test(NAME udf_navigation COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_udf_navigation_fixture.py" "$<TARGET_FILE:test_udf_navigation>")
add_executable(test_dvd_audio tests/test_dvd_audio.cpp)
target_link_libraries(test_dvd_audio PRIVATE rtadsp winhttp ws2_32)
add_executable(test_image_library tests/test_image_library.cpp)
target_link_libraries(test_image_library PRIVATE rtadsp winhttp ws2_32)
add_executable(test_source_depth_migration tests/test_source_depth_migration.cpp)
target_link_libraries(test_source_depth_migration PRIVATE rtadsp winhttp ws2_32)
add_test(NAME source_depth_migration COMMAND test_source_depth_migration)
add_test(NAME iso_end_to_end COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_iso_end_to_end.py"
  --exe "$<TARGET_FILE:rtaweb>" --sacd "$<TARGET_FILE:test_sacd_iso>"
  --dvd "$<TARGET_FILE:test_dvd_audio>" --library "$<TARGET_FILE:test_image_library>"
  --encoder "ffmpeg.exe" --decoder "ffmpeg-lite/ffmpeg.exe" --probe "ffmpeg-lite/ffprobe.exe")
set_tests_properties(iso_end_to_end PROPERTIES RUN_SERIAL TRUE TIMEOUT 240)
add_test(NAME app_preset_processing COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_app_preset_processing.py" "$<TARGET_FILE:rtaweb>")
add_test(NAME ui_processing COMMAND "${RLPLAYER_NODE_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_ui_processing.js" "$<TARGET_FILE:rtaweb>")
set_tests_properties(ui_processing PROPERTIES RUN_SERIAL TRUE TIMEOUT 240)
add_executable(test_cast_iso tests/test_cast_iso.cpp)
target_link_libraries(test_cast_iso PRIVATE rtadsp winhttp ws2_32)
add_test(NAME iso_upnp COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_iso_upnp.py"
  --exe "$<TARGET_FILE:rtaweb>" --sacd "$<TARGET_FILE:test_sacd_iso>" --cast "$<TARGET_FILE:test_cast_iso>"
  --encoder "ffmpeg.exe" --decoder "ffmpeg-lite/ffmpeg.exe" --probe "ffmpeg-lite/ffprobe.exe")
set_tests_properties(iso_upnp PROPERTIES RUN_SERIAL TRUE TIMEOUT 300)
add_test(NAME startup_queue COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_startup_queue.py"
  --exe "$<TARGET_FILE:rtaweb>")
set_tests_properties(startup_queue PROPERTIES RUN_SERIAL TRUE TIMEOUT 180)

# 3.3.1 artwork regression: private profiles, local HTTP and actual decoded pixels.
add_executable(test_profile_artwork_migration tests/test_profile_artwork_migration.cpp)
target_include_directories(test_profile_artwork_migration PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_profile_artwork_migration PRIVATE bcrypt)
add_test(NAME profile_artwork_migration COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_profile_artwork_migration.py"
  --probe "$<TARGET_FILE:test_profile_artwork_migration>" --evidence-dir "profile-artwork-evidence")
set_tests_properties(profile_artwork_migration PROPERTIES TIMEOUT 180)
add_test(NAME cover_local_resolution COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_cover_local_resolution.py"
  --exe "$<TARGET_FILE:rtaweb>" --encoder "ffmpeg.exe"
  --decoder "ffmpeg-lite/ffmpeg.exe" --probe "ffmpeg-lite/ffprobe.exe"
  --compiler "${CMAKE_CXX_COMPILER}" --evidence-dir "cover-local-evidence")
set_tests_properties(cover_local_resolution PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
add_test(NAME cover_refresh_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_cover_refresh_ui.js"
  --source "${CMAKE_SOURCE_DIR}" --work-root "cover-refresh-evidence" --cxx "${CMAKE_CXX_COMPILER}")
set_tests_properties(cover_refresh_ui PROPERTIES TIMEOUT 240)
add_test(NAME queue_covers_and_np_modes COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_queue_covers_and_np_modes.js"
  --source "${CMAKE_SOURCE_DIR}" --work-root "ui-modes-evidence" --cxx "${CMAKE_CXX_COMPILER}")
set_tests_properties(queue_covers_and_np_modes PROPERTIES TIMEOUT 240)

add_executable(test_cover_sources tests/test_cover_sources.cpp)
target_include_directories(test_cover_sources PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_cover_sources PRIVATE winhttp)
add_test(NAME cover_sources COMMAND test_cover_sources)
set_tests_properties(cover_sources PROPERTIES TIMEOUT 120)

add_test(NAME cover_source_controller COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_cover_source_controller.py"
  --exe "$<TARGET_FILE:rtaweb>" --encoder "ffmpeg.exe"
  --decoder "ffmpeg-lite/ffmpeg.exe" --probe "ffmpeg-lite/ffprobe.exe"
  --evidence-dir "cover-source-controller-evidence")
set_tests_properties(cover_source_controller PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)

# 3.3.2 preferences, conservative cleanup learning and failed-check throttling.
add_test(NAME ui_preferences_backend COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_ui_preferences_backend.py")
set_tests_properties(ui_preferences_backend PROPERTIES TIMEOUT 180)
add_test(NAME quickstart_preference COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_quickstart_preference.js"
  --work-root "quickstart-preference-evidence")
set_tests_properties(quickstart_preference PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
add_test(NAME cleanup_auto_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_cleanup_auto_ui.js" --work-root "cleanup-auto-ui-evidence")
set_tests_properties(cleanup_auto_ui PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME listening_modes_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_listening_modes.js" --work-root "listening-modes-evidence")
set_tests_properties(listening_modes_ui PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME transport_usability_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_transport_usability.js" --work-root "transport-usability-evidence")
set_tests_properties(transport_usability_ui PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_executable(test_recording_cleanup_auto tests/test_recording_cleanup_auto.cpp)
target_link_libraries(test_recording_cleanup_auto PRIVATE rtadsp)
add_dependencies(test_recording_cleanup_auto review4_cache_fingerprint_refresh)
add_test(NAME recording_cleanup_auto COMMAND test_recording_cleanup_auto)
set_tests_properties(recording_cleanup_auto PROPERTIES TIMEOUT 180)
add_test(NAME recording_cleanup_auto_oracle COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_recording_cleanup_auto_oracle.py"
  "$<TARGET_FILE:test_recording_cleanup_auto>" --work-dir "cleanup-auto-oracle-evidence")
set_tests_properties(recording_cleanup_auto_oracle PROPERTIES TIMEOUT 180)
add_test(NAME update_check_retry COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_update_check_retry.py" --exe "$<TARGET_FILE:rtaweb>")
set_tests_properties(update_check_retry PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME rlplayer_shared_quota COMMAND "${Python3_EXECUTABLE}" -m unittest discover
  -s "${CMAKE_SOURCE_DIR}/tests" -p test_shared_monthly_quota.py -v)
set_tests_properties(rlplayer_shared_quota PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)

add_executable(test_cloud_path_identity tests/test_cloud_path_identity.cpp)
target_include_directories(test_cloud_path_identity PRIVATE ${CMAKE_SOURCE_DIR}/src)
add_test(NAME cloud_path_identity COMMAND test_cloud_path_identity)
set_tests_properties(cloud_path_identity PROPERTIES TIMEOUT 60)

add_executable(test_cloud_tag_cache tests/test_cloud_tag_cache.cpp)
target_include_directories(test_cloud_tag_cache PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_cloud_tag_cache PRIVATE rtadsp winhttp bcrypt crypt32)
add_test(NAME cloud_tag_cache COMMAND test_cloud_tag_cache)
set_tests_properties(cloud_tag_cache PROPERTIES TIMEOUT 60)

# Unified listening controls and session-preserving digital comparison.
add_test(NAME workbench_switch COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_workbench_switch.py" "$<TARGET_FILE:rtaweb>"
  --make-dsd "$<TARGET_FILE:make_dsd>" --compiler "${CMAKE_CXX_COMPILER}" --evidence "workbench-evidence")
set_tests_properties(workbench_switch PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
add_test(NAME workbench_profiles_ui COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_workbench_profiles_ui.js")
set_tests_properties(workbench_profiles_ui PROPERTIES TIMEOUT 60)
add_test(NAME digital_console335 COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_digital_console335.js" --source "${CMAKE_SOURCE_DIR}"
  --work-root "console-evidence")
set_tests_properties(digital_console335 PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME workspace335_integration COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_workspace335_integration.js" --source "${CMAKE_SOURCE_DIR}"
  --work-root "workspace-evidence")
set_tests_properties(workspace335_integration PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)

# 3.3.6: real production WASAPI packing and pause/resume continuity.
if(WIN32)
  add_executable(test_pause_resume336 tests/test_pause_resume336.cpp)
  target_include_directories(test_pause_resume336 PRIVATE ${CMAKE_SOURCE_DIR}/src)
  target_link_libraries(test_pause_resume336 PRIVATE ole32 uuid mmdevapi)
  add_test(NAME pause_resume336 COMMAND test_pause_resume336)
  set_tests_properties(pause_resume336 PROPERTIES TIMEOUT 120)
  # 3.3.10: physical pace guard (ZiSan 1.536 MHz exclusive: GetCurrentPadding does not throttle)
  add_executable(test_pace_guard tests/test_pace_guard.cpp)
  target_include_directories(test_pace_guard PRIVATE ${CMAKE_SOURCE_DIR}/src)
  target_link_libraries(test_pace_guard PRIVATE ole32 uuid mmdevapi)
  add_test(NAME pace_guard COMMAND test_pace_guard)
  set_tests_properties(pace_guard PROPERTIES TIMEOUT 60)
  add_executable(test_library_sources336 tests/test_library_sources336.cpp)
  target_link_libraries(test_library_sources336 PRIVATE rtadsp winhttp ole32 uuid)
  add_test(NAME library_sources336 COMMAND test_library_sources336)
  set_tests_properties(library_sources336 PROPERTIES TIMEOUT 120)
  add_executable(test_waveform336 tests/test_waveform336.cpp)
  target_link_libraries(test_waveform336 PRIVATE rtadsp)
  add_test(NAME waveform336 COMMAND test_waveform336
    "${CMAKE_CURRENT_BINARY_DIR}/waveform336-evidence"
    "${CMAKE_SOURCE_DIR}/tests/fixtures/waveform336.flac")
  set_tests_properties(waveform336 PROPERTIES TIMEOUT 180)
endif()
add_test(NAME controls336 COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_controls336.js" --source "${CMAKE_SOURCE_DIR}"
  --work-root "controls336-evidence")
set_tests_properties(controls336 PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME workbench_profiles336 COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_profiles336.py" "$<TARGET_FILE:rtaweb>")
set_tests_properties(workbench_profiles336 PROPERTIES TIMEOUT 240 RUN_SERIAL TRUE)
add_test(NAME profiles_migration336 COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_profiles_migration336.py"
  --build "${CMAKE_CURRENT_BINARY_DIR}" --evidence-dir "profiles-migration336-evidence")
set_tests_properties(profiles_migration336 PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)

# 3.4.0: real dither behavior, request scheduling, and pinned release runtime.
add_executable(test_dither340 tests/test_dither340.cpp)
target_link_libraries(test_dither340 PRIVATE rtadsp)
add_test(NAME dither340 COMMAND test_dither340)
set_tests_properties(dither340 PROPERTIES TIMEOUT 120)
add_test(NAME ui_request_scheduling COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_ui_request_scheduling.js")
set_tests_properties(ui_request_scheduling PROPERTIES TIMEOUT 60)
add_test(NAME webview_runtime_pin COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_webview_pin.py")
set_tests_properties(webview_runtime_pin PROPERTIES TIMEOUT 60)
add_executable(test_crossfeed tests/test_crossfeed.cpp)
target_link_libraries(test_crossfeed PRIVATE rtadsp)
add_test(NAME crossfeed COMMAND test_crossfeed)
set_tests_properties(crossfeed PROPERTIES TIMEOUT 120)
add_test(NAME ui_shaper_guidance COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_ui_shaper_guidance.js")
set_tests_properties(ui_shaper_guidance PROPERTIES TIMEOUT 60)
add_test(NAME shaper_api340 COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_shaper_api340.py" "$<TARGET_FILE:rtaweb>"
  --cli "$<TARGET_FILE:rtaplay>" --run-root "shaper-api340-evidence")
set_tests_properties(shaper_api340 PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
add_test(NAME ui_crossfeed_controls COMMAND "${RLPLAYER_NODE_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_ui_crossfeed_controls.js")
set_tests_properties(ui_crossfeed_controls PROPERTIES TIMEOUT 60)

add_executable(test_pcm_valid_bits340 tests/test_pcm_valid_bits340.cpp)
target_link_libraries(test_pcm_valid_bits340 PRIVATE rtadsp)
add_test(NAME pcm_valid_bits340 COMMAND test_pcm_valid_bits340)
set_tests_properties(pcm_valid_bits340 PROPERTIES TIMEOUT 120)

add_executable(test_asio_pcm_precision340 tests/test_asio_pcm_precision340.cpp)
target_link_libraries(test_asio_pcm_precision340 PRIVATE rtadsp ole32 uuid advapi32)
add_test(NAME asio_pcm_precision340 COMMAND test_asio_pcm_precision340)
set_tests_properties(asio_pcm_precision340 PROPERTIES TIMEOUT 120)

add_executable(test_pcm_auto_runtime340 tests/test_pcm_auto_runtime340.cpp)
target_link_libraries(test_pcm_auto_runtime340 PRIVATE rtadsp)
add_test(NAME pcm_auto_runtime340 COMMAND test_pcm_auto_runtime340)
set_tests_properties(pcm_auto_runtime340 PROPERTIES TIMEOUT 120)

add_executable(test_pcm_live_volume340 tests/test_pcm_live_volume340.cpp)
target_link_libraries(test_pcm_live_volume340 PRIVATE rtadsp)
add_test(NAME pcm_live_volume340 COMMAND test_pcm_live_volume340)
set_tests_properties(pcm_live_volume340 PROPERTIES TIMEOUT 120)

add_executable(test_asio_probe_options340 tests/test_asio_probe_options340.cpp)
target_link_libraries(test_asio_probe_options340 PRIVATE rtadsp)
add_test(NAME asio_probe_options340 COMMAND test_asio_probe_options340)
set_tests_properties(asio_probe_options340 PROPERTIES TIMEOUT 120)

add_test(NAME asio_selection340 COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_asio_selection340.py"
  --compiler "${CMAKE_CXX_COMPILER}" --evidence "asio-selection340-evidence")
set_tests_properties(asio_selection340 PROPERTIES TIMEOUT 120)

# 3.4.0: exact renderer EOF race and actual ASIO callback lifetime without a device.
add_executable(test_render_eof340 tests/test_render_eof340.cpp)
target_link_libraries(test_render_eof340 PRIVATE rtadsp ole32 uuid advapi32)
add_test(NAME render_eof340 COMMAND test_render_eof340)
set_tests_properties(render_eof340 PROPERTIES TIMEOUT 120)

add_executable(test_audio_convert tests/test_audio_convert.cpp)
target_link_libraries(test_audio_convert PRIVATE rtadsp rl_flac rl_lame ole32 uuid advapi32)
add_test(NAME audio_convert COMMAND test_audio_convert)
set_tests_properties(audio_convert PROPERTIES TIMEOUT 120)

add_test(NAME offline_preset_and_convert COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_SOURCE_DIR}/tests/test_offline_preset_and_convert.py" "$<TARGET_FILE:rtaweb>")
set_tests_properties(offline_preset_and_convert PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
