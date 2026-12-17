cmake_minimum_required(VERSION 3.20)
project(aac_a2dp C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
# Static CRT: tools and the service run on test machines without the VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
endif()

# --- SBC encoder (AOSP system/embdrv/sbc/encoder, Apache-2.0) ---------------
set(SBC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sbc_encoder)
add_library(sbc_enc STATIC
    ${SBC_DIR}/srce/sbc_analysis.c
    ${SBC_DIR}/srce/sbc_dct.c
    ${SBC_DIR}/srce/sbc_dct_coeffs.c
    ${SBC_DIR}/srce/sbc_enc_bit_alloc_mono.c
    ${SBC_DIR}/srce/sbc_enc_bit_alloc_ste.c
    ${SBC_DIR}/srce/sbc_enc_coeffs.c
    ${SBC_DIR}/srce/sbc_encoder.c
    ${SBC_DIR}/srce/sbc_packing.c)
target_include_directories(sbc_enc PUBLIC ${SBC_DIR}/include)
if(MSVC)
    target_compile_options(sbc_enc PRIVATE /W1
        /FI${CMAKE_CURRENT_SOURCE_DIR}/third_party/compat/sbc_msvc_compat.h)
endif()

# --- FDK AAC encoder (Fraunhofer FDK AAC Codec Library for Android) --------
# Used for AAC-LC with live bit rate / VBR control. See third_party/fdk-aac/NOTICE.
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(FDK_AAC_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(FDK_AAC_INSTALL_PKGCONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/fdk-aac EXCLUDE_FROM_ALL)

# --- AVDTP / A2DP protocol core --------------------------------------------
# Plain C, no heap, no CRT beyond memcpy/memset: the same sources are meant
# to be compiled into the KMDF driver later (stage 4).
add_library(avdtp STATIC
    avdtp/src/avdtp_msg.c
    avdtp/src/a2dp_codec.c
    avdtp/src/avdtp_source.c
    avdtp/src/avdtp_media.c
    avdtp/src/avrcp.c)
target_include_directories(avdtp PUBLIC avdtp/include)
if(MSVC)
    target_compile_options(avdtp PRIVATE /W4 /WX)
else()
    target_compile_options(avdtp PRIVATE -Wall -Wextra -Werror)
endif()

# --- encoder service (user mode) --------------------------------------------
add_library(aacsvc_core STATIC
    service/settings.cpp service/capture.cpp service/resampler.cpp
    service/aac.cpp service/sbc.cpp service/sinks.cpp service/session.cpp
    service/winsvc.cpp tools/wav/wav.c)
target_compile_features(aacsvc_core PUBLIC cxx_std_17)
target_compile_definitions(aacsvc_core PUBLIC UNICODE _UNICODE NOMINMAX)
target_link_libraries(aacsvc_core PUBLIC sbc_enc fdk-aac avdtp ole32 cfgmgr32 advapi32 bthprops avrt)
if(MSVC)
    target_compile_options(aacsvc_core PUBLIC /W4 /utf-8)
endif()

add_executable(aacsvc service/main.cpp)
target_link_libraries(aacsvc PRIVATE aacsvc_core)

# --- tests ------------------------------------------------------------------
enable_testing()
add_executable(avdtp_tests
    avdtp/tests/test_main.c
    avdtp/tests/test_msg.c
    avdtp/tests/test_codec.c
    avdtp/tests/test_loopback.c
    avdtp/tests/test_replay.c
    avdtp/tests/test_avrcp.c
    avdtp/tests/sim_sink.c)
target_link_libraries(avdtp_tests PRIVATE avdtp)
add_test(NAME avdtp_tests COMMAND avdtp_tests)

add_executable(service_tests service/tests/service_tests.cpp)
target_link_libraries(service_tests PRIVATE aacsvc_core)
add_test(NAME service_tests COMMAND service_tests)

