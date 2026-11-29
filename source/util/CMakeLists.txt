cmake_minimum_required (VERSION 3.20)

set(basename "util")

project(${basename} C CXX ASM)

onion_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${CMAKE_CURRENT_SOURCE_DIR}")
onion_output_dirs()
set(D_SRC ${D_CWD}/source)

add_executable(${PROJECT_NAME})
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "util.elf")

target_compile_options(${PROJECT_NAME} PUBLIC
	$<$<COMPILE_LANGUAGE:C>:${C_DEFS} ${C_FLAGS}>
	$<$<COMPILE_LANGUAGE:CXX>:${CXX_DEFS} ${CXX_FLAGS}>
	$<$<COMPILE_LANGUAGE:ASM>:${ASM_FLAGS}>
)

file(GLOB SrcFiles CONFIGURE_DEPENDS
  ${D_SRC}/*.c
  ${D_SRC}/*.cpp
  ${D_SRC}/cheats/*.c
  ${D_SRC}/cheats/*.cpp
  ${D_SRC}/cheats/sync/*.cpp
  ${D_SRC}/payload_center/*.cpp
  ${D_SRC}/connect/*.cpp
  ${D_SRC}/connect/api/*.cpp
  ${D_SRC}/update/*.cpp
  ${D_SRC}/lumen_tools/*.cpp
  ${ONIONHEN_THIRD_PARTY_DIR}/cheat_support/*.c
  ${D_SRC}/../include/*.h
  ${D_SRC}/../include/*.hpp
  ${D_SRC}/*.s
  ${ONIONHEN_THIRD_PARTY_DIR}/cjson/*.cpp
  ${ONIONHEN_THIRD_PARTY_DIR}/cjson/*.hpp
 
)

set(CMAKE_C_FLAGS "${ONION_PS5_TARGET_FLAGS} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-keyword-macro -fPIC -fPIE -march=znver2 -Wall -Werror -fstack-protector-all -Wno-unused-const-variable -Wno-deprecated-declarations -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -gfull -gdwarf-2 -pedantic -pedantic-errors")
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG")

# Memory Debugger (source/memdbg): every part's sources except its tests and the
# standalone app; its headers are seen by those sources and connect/api/memdbg.cpp only.
set(MEMDBG_ROOT "${PROJECT_ROOT}/memdbg")
file(GLOB MemdbgFiles CONFIGURE_DEPENDS
  ${MEMDBG_ROOT}/core/*.cpp ${MEMDBG_ROOT}/table/*.cpp ${MEMDBG_ROOT}/search/*.cpp
  ${MEMDBG_ROOT}/view/*.cpp ${MEMDBG_ROOT}/dump/*.cpp ${MEMDBG_ROOT}/server/*.cpp ${MEMDBG_ROOT}/glue/*.cpp
  ${MEMDBG_ROOT}/access/*.cpp ${MEMDBG_ROOT}/site/*.cpp)
set_source_files_properties(${MemdbgFiles} ${D_SRC}/connect/api/memdbg.cpp PROPERTIES
  INCLUDE_DIRECTORIES "${MEMDBG_ROOT}/include;${MEMDBG_ROOT}")

# Bluetooth headphones (source/bt_audio): the engine ported from HearBridge-PS5
# and its glue. The engine's C sources keep all their writable statics in two
# sections of their own (engine/bta_statics.h, force-included), which the glue
# resets before every run.
set(BT_AUDIO_ROOT "${PROJECT_ROOT}/bt_audio")
file(GLOB BtAudioEngineFiles CONFIGURE_DEPENDS
  ${BT_AUDIO_ROOT}/engine/*.c ${BT_AUDIO_ROOT}/bt/*.c ${BT_AUDIO_ROOT}/a2dp/*.c)
set(BtAudioFiles ${BtAudioEngineFiles} ${BT_AUDIO_ROOT}/glue/service.cpp)
set_source_files_properties(${BtAudioFiles} PROPERTIES INCLUDE_DIRECTORIES
  "${BT_AUDIO_ROOT};${BT_AUDIO_ROOT}/engine;${BT_AUDIO_ROOT}/bt;${BT_AUDIO_ROOT}/a2dp")
set_source_files_properties(${BtAudioEngineFiles} PROPERTIES COMPILE_OPTIONS
  "-include;${BT_AUDIO_ROOT}/engine/bta_statics.h")

# Themes: the shared .ztheme model and store (source/themes), also built into ShellUI.
file(GLOB ThemesSrc CONFIGURE_DEPENDS "${PROJECT_ROOT}/themes/source/*.cpp")
target_sources(${PROJECT_NAME} PRIVATE ${ThemesSrc})
target_sources(${PROJECT_NAME} PRIVATE ${SrcFiles} ${MemdbgFiles} ${BtAudioFiles}
  "${ONIONHEN_COMMON_DIR}/elfldr_remote.c"
  # the daemon's own checks for web uploads (connect/api/payload_upload.cpp)
  "${PROJECT_ROOT}/libonion_plugin_manager/source/plugin_descriptor.cpp"
  "${PROJECT_ROOT}/libonion_sprx/source/plugin_folder.cpp")
onion_target_debug_define(${PROJECT_NAME})
target_include_directories(${PROJECT_NAME} PRIVATE
  "${D_CWD}/include"
  "${ONIONHEN_THIRD_PARTY_DIR}/cjson"
  # miniz / sha256 / mc4 headers live beside their vendored .c files.
  "${ONIONHEN_THIRD_PARTY_DIR}/cheat_support"
  "${ONIONHEN_THIRD_PARTY_DIR}/keystone/include"
  "${PROJECT_ROOT}/libhijacker/include"
  "${PROJECT_ROOT}/libonion_settings/include"
  "${PROJECT_ROOT}/libonion_payload_catalog/include"
  "${PROJECT_ROOT}/libonion_ipc/include"
  "${PROJECT_ROOT}/libonion_proc/include"
  "${PROJECT_ROOT}/libonion_platform/include"
  "${PROJECT_ROOT}/libonion_payload/include"
  "${PROJECT_ROOT}/libonion_elfldr/include"
  "${PROJECT_ROOT}/libonion_fps/include"
  "${PROJECT_ROOT}/libonion_plugin_manager/include"
  "${PROJECT_ROOT}/libonion_sprx/include"
  "${PROJECT_ROOT}/bt_audio/include"
  "${PROJECT_ROOT}/include"
  "${PROJECT_ROOT}/themes/include" # Themes: shared .ztheme model
)
# CBC for MC4 / ShnExt AES
target_compile_definitions(${PROJECT_NAME} PRIVATE CBC=1)
set(ONION_CURL_ROOT "${PS5_PAYLOAD_SDK}/target/user/homebrew")
set(ONION_CURL_CA_BUNDLE "${ONION_CURL_ROOT}/etc/ca-bundle.crt")
if(NOT EXISTS "${ONION_CURL_ROOT}/include/curl/curl.h" OR
   NOT EXISTS "${ONION_CURL_ROOT}/lib/libcurl.a" OR
   NOT EXISTS "${ONION_CURL_CA_BUNDLE}")
	message(FATAL_ERROR
		"PS5 payload SDK libcurl and CA bundle are required for cheat catalog HTTP "
		"(looked in ${ONION_CURL_ROOT}).")
endif()
target_compile_definitions(${PROJECT_NAME} PRIVATE
	CURL_STATICLIB
	ONION_CURL_CA_BUNDLE="${ONION_CURL_CA_BUNDLE}"
)
target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE
	"${ONION_CURL_ROOT}/include")
# The CA bundle is embedded with .incbin, which is invisible to the compiler's
# normal dependency scanner.
set_source_files_properties(
	"${D_SRC}/cheats/sync/http_transport_ps5.cpp"
	PROPERTIES OBJECT_DEPENDS "${ONION_CURL_CA_BUNDLE}"
)
target_link_directories(${PROJECT_NAME} PUBLIC
  "${ONIONHEN_PS5_STUB_DIR}"
  "${ONIONHEN_THIRD_PARTY_DIR}/keystone/lib"
  "${ONION_CURL_ROOT}/lib"
  "${PS5_PAYLOAD_SDK}/target/lib"
)
target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--gc-sections" "-Wl,--icf=safe")
add_dependencies(${PROJECT_NAME} hijacker onion_settings onion_ipc onion_proc onion_platform onion_payload onion_ready onion_elfldr onion_payload_catalog onion_tailnet)
if(TARGET onion_version)
  add_dependencies(${PROJECT_NAME} onion_version)
endif()
# keystone: ShnExt ASM only
target_link_libraries(${PROJECT_NAME} PUBLIC
    onion_ipc
    onion_settings
    onion_payload_catalog
    onion_proc
    onion_platform
    onion_payload
    onion_ready
    onion_elfldr
    onion_tailnet
    keystone
    hijacker
    SceSystemService
    SceUserService
    SceNotification
    SceNetCtl
    SceNet
    kernel_sys
    curl
    psl
    ssl
    crypto
    zstd
    z
)
set_source_files_properties(
  ${ONIONHEN_THIRD_PARTY_DIR}/cheat_support/aes.c
  ${ONIONHEN_THIRD_PARTY_DIR}/cheat_support/base64.c
  ${ONIONHEN_THIRD_PARTY_DIR}/cheat_support/miniz.c
  ${ONIONHEN_THIRD_PARTY_DIR}/cheat_support/sha256.c
  PROPERTIES COMPILE_FLAGS "-Wno-error -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter"
)
# miniz.h ships static-inline helpers that trip PS5's global -Werror in C++.
set_source_files_properties(
  ${D_SRC}/cheats/sync/zip_archive.cpp
  ${D_SRC}/connect/saves_archive.cpp
  PROPERTIES COMPILE_FLAGS "-Wno-error -Wno-unused-function -Wno-sign-compare -Wno-unused-parameter"
)
file(GLOB CHEAT_ENGINE_SRCS CONFIGURE_DEPENDS ${D_SRC}/cheats/*.c)
set_source_files_properties(${CHEAT_ENGINE_SRCS} PROPERTIES
  COMPILE_FLAGS "-Wno-error -Wno-unused-parameter -Wno-sign-compare"
)

# Connect from PC & Phone: every file under assets/connect_site (subfolders
# too) is embedded with a table of paths (connect_site_files.inc:
# CONNECT_SITE_FILE("css/app.css", symbol)); the server looks paths up exactly.
# The Toolbox row icons join them as icons/toolbox/<name>.svg (.png for the
# raster-only ones), the same files the bootstrapper rasterizes for the TV.
set(CONNECT_SITE_ROOT "${D_CWD}/assets/connect_site")
file(GLOB_RECURSE CONNECT_SITE_FILES CONFIGURE_DEPENDS "${CONNECT_SITE_ROOT}/*")
list(FILTER CONNECT_SITE_FILES EXCLUDE REGEX "/\\.[^/]*$")
set(TOOLBOX_ICON_ROOT "${PROJECT_ROOT}/bootstrapper/assets")
file(GLOB TOOLBOX_ICON_FILES CONFIGURE_DEPENDS "${TOOLBOX_ICON_ROOT}/icons/icon_xml_*.svg")
# drakmor (77 KB) is a credits picture, no Toolbox row shows it
list(FILTER TOOLBOX_ICON_FILES EXCLUDE REGEX "/icon_xml_drakmor\\.svg$")
list(APPEND TOOLBOX_ICON_FILES
	"${TOOLBOX_ICON_ROOT}/icon_xml_monitor.png" "${TOOLBOX_ICON_ROOT}/icon_xml_network.png")
list(APPEND CONNECT_SITE_FILES ${TOOLBOX_ICON_FILES})
list(SORT CONNECT_SITE_FILES)
set(CONNECT_SITE_DIR "${CMAKE_CURRENT_BINARY_DIR}/connect_site")
set(connect_site_assembly ".section .rodata\n")
set(connect_site_table "")
set(connect_site_index 0)
foreach(site_file IN LISTS CONNECT_SITE_FILES)
	if(site_file IN_LIST TOOLBOX_ICON_FILES)
		get_filename_component(icon_file "${site_file}" NAME)
		string(REGEX REPLACE "^icon_xml_" "" icon_file "${icon_file}")
		set(site_name "icons/toolbox/${icon_file}")
	else()
		file(RELATIVE_PATH site_name "${CONNECT_SITE_ROOT}" "${site_file}")
	endif()
	set(symbol "connect_site_${connect_site_index}")
	string(APPEND connect_site_assembly
		".p2align 4\n.global ${symbol}_start\n${symbol}_start:\n"
		".incbin \"${site_file}\"\n${symbol}_end:\n"
		".p2align 3\n.global ${symbol}_size\n${symbol}_size:\n"
		".quad ${symbol}_end - ${symbol}_start\n")
	string(APPEND connect_site_table "CONNECT_SITE_FILE(\"${site_name}\", ${symbol})\n")
	math(EXPR connect_site_index "${connect_site_index} + 1")
endforeach()
file(CONFIGURE OUTPUT "${CONNECT_SITE_DIR}/connect_site.s" CONTENT "${connect_site_assembly}")
file(CONFIGURE OUTPUT "${CONNECT_SITE_DIR}/connect_site_files.inc" CONTENT "${connect_site_table}")
target_sources(${PROJECT_NAME} PRIVATE "${CONNECT_SITE_DIR}/connect_site.s")
target_include_directories(${PROJECT_NAME} PRIVATE "${CONNECT_SITE_DIR}")
set_source_files_properties("${CONNECT_SITE_DIR}/connect_site.s" PROPERTIES
	OBJECT_DEPENDS "${CONNECT_SITE_FILES}")

onion_strip_debug(${PROJECT_NAME})
