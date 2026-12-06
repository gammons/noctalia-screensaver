include(FetchContent)
include(GNUInstallDirs)

FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        v3.7.1
  GIT_SHALLOW    TRUE)
FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG        6b5799bae8a1fe3792691ef4b72ae26434c3e799)
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_MakeAvailable(Catch2 stb nlohmann_json)

# Treat nlohmann_json headers as system headers so -Werror never applies to them.
get_target_property(_nlohmann_inc nlohmann_json INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(nlohmann_json PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_nlohmann_inc}")

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)

find_package(PkgConfig REQUIRED)
pkg_check_modules(EPOXY REQUIRED IMPORTED_TARGET epoxy)
pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl)
pkg_check_modules(GBM REQUIRED IMPORTED_TARGET gbm)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)

set(SAVERD_SOURCES
  src/audio.cpp
  src/content.cpp
  src/frame_ring.cpp
  src/gpu.cpp
  src/library.cpp
  src/options.cpp
  src/pipewire_capture.cpp
  src/post_process.cpp
  src/protocol.cpp
  src/saver.cpp
  src/shader_source.cpp
  src/status.cpp
  src/stream_server.cpp
)

set(SAVERD_LIBS PkgConfig::EPOXY PkgConfig::EGL PkgConfig::GBM PkgConfig::PIPEWIRE)

# Optional MilkDrop support. Disable with -DSAVERD_WITH_PROJECTM=OFF or
# -DCMAKE_DISABLE_FIND_PACKAGE_projectM4=ON.
option(SAVERD_WITH_PROJECTM "Build the libprojectM (MilkDrop) source when the library is found" ON)
set(SAVERD_PROJECTM_TARGET "")
if(SAVERD_WITH_PROJECTM AND NOT CMAKE_DISABLE_FIND_PACKAGE_projectM4)
  find_package(projectM4 CONFIG QUIET)
  if(projectM4_FOUND AND TARGET libprojectM::projectM)
    set(SAVERD_PROJECTM_TARGET libprojectM::projectM)
    message(STATUS "projectM: found ${projectM4_VERSION} (CMake config) - MilkDrop source enabled")
  else()
    pkg_check_modules(PROJECTM IMPORTED_TARGET projectM-4)
    if(PROJECTM_FOUND)
      set(SAVERD_PROJECTM_TARGET PkgConfig::PROJECTM)
      message(STATUS "projectM: found ${PROJECTM_VERSION} (pkg-config) - MilkDrop source enabled")
    endif()
  endif()
endif()
if(NOT SAVERD_PROJECTM_TARGET)
  message(STATUS "projectM: not used (disabled or libprojectM 4 not found) - MilkDrop source disabled")
endif()

add_library(saverd_core STATIC ${SAVERD_SOURCES})
target_include_directories(saverd_core PUBLIC src)
target_include_directories(saverd_core SYSTEM PUBLIC ${stb_SOURCE_DIR})
target_compile_definitions(saverd_core PUBLIC
  SAVERD_SHADER_DIR="${CMAKE_INSTALL_FULL_DATADIR}/noctalia-saverd/shaders")
target_link_libraries(saverd_core PUBLIC ${SAVERD_LIBS})
target_link_libraries(saverd_core PRIVATE nlohmann_json::nlohmann_json)
if(SAVERD_PROJECTM_TARGET)
  target_sources(saverd_core PRIVATE src/projectm_source.cpp)
  target_link_libraries(saverd_core PUBLIC ${SAVERD_PROJECTM_TARGET})
  target_compile_definitions(saverd_core PUBLIC SAVERD_WITH_PROJECTM=1)
endif()

add_executable(noctalia-saverd src/main.cpp)
target_link_libraries(noctalia-saverd PRIVATE saverd_core)

set(SAVERD_TEST_SOURCES
  tests/test_audio.cpp
  tests/test_capture_gate.cpp
  tests/test_content.cpp
  tests/test_frame_ring.cpp
  tests/test_library.cpp
  tests/test_options.cpp
  tests/test_protocol.cpp
  tests/test_render.cpp
  tests/test_saver.cpp
  tests/test_session_gap.cpp
  tests/test_stream_server.cpp
)

if(SAVERD_PROJECTM_TARGET)
  list(APPEND SAVERD_TEST_SOURCES tests/test_projectm.cpp)
endif()

add_executable(saverd_tests ${SAVERD_TEST_SOURCES})
target_link_libraries(saverd_tests PRIVATE saverd_core Catch2::Catch2WithMain)
target_compile_definitions(saverd_tests PRIVATE
  SAVERD_SOURCE_SHADER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
  SAVERD_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
catch_discover_tests(saverd_tests)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME integration_stream
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/stream_client.py
            $<TARGET_FILE:noctalia-saverd> ${CMAKE_CURRENT_SOURCE_DIR}/shaders/plasma.glsl)
  set_tests_properties(integration_stream PROPERTIES TIMEOUT 90)
else()
  message(STATUS "Python3 not found - integration_stream test disabled")
endif()

# Manual probes (not registered with ctest).
option(SAVERD_BUILD_PROBES "Build manual probe executables such as pw_probe" ON)
set(SAVERD_TARGETS saverd_core noctalia-saverd saverd_tests)
if(SAVERD_BUILD_PROBES)
  add_executable(pw_probe tests/pw_probe.cpp)
  target_link_libraries(pw_probe PRIVATE saverd_core)
  list(APPEND SAVERD_TARGETS pw_probe)
endif()

# Warnings apply to our own targets only, never to FetchContent'd ones.
foreach(tgt ${SAVERD_TARGETS})
  target_compile_options(${tgt} PRIVATE -Wall -Wextra -Werror)
endforeach()

install(TARGETS noctalia-saverd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY shaders/ DESTINATION ${CMAKE_INSTALL_DATADIR}/noctalia-saverd/shaders
  FILES_MATCHING PATTERN "*.glsl")
