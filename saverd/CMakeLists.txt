include(FetchContent)
include(GNUInstallDirs)

FetchContent_Declare(Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        v3.7.1
  GIT_SHALLOW    TRUE)
FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG        6b5799bae8a1fe3792691ef4b72ae26434c3e799)
FetchContent_MakeAvailable(Catch2 stb)

list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)

find_package(PkgConfig REQUIRED)
pkg_check_modules(EPOXY REQUIRED IMPORTED_TARGET epoxy)
pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl)
pkg_check_modules(GBM REQUIRED IMPORTED_TARGET gbm)

set(SAVERD_SOURCES
  src/audio.cpp
  src/content.cpp
  src/gpu.cpp
  src/options.cpp
  src/post_process.cpp
  src/protocol.cpp
  src/shader_source.cpp
  src/stream_server.cpp
)

set(SAVERD_LIBS PkgConfig::EPOXY PkgConfig::EGL PkgConfig::GBM)

add_library(saverd_core STATIC ${SAVERD_SOURCES})
target_include_directories(saverd_core PUBLIC src)
target_include_directories(saverd_core SYSTEM PUBLIC ${stb_SOURCE_DIR})
target_compile_definitions(saverd_core PUBLIC
  SAVERD_SHADER_DIR="${CMAKE_INSTALL_FULL_DATADIR}/noctalia-saverd/shaders")
target_link_libraries(saverd_core PUBLIC ${SAVERD_LIBS})

add_executable(noctalia-saverd src/main.cpp)
target_link_libraries(noctalia-saverd PRIVATE saverd_core)

set(SAVERD_TEST_SOURCES
  tests/test_audio.cpp
  tests/test_content.cpp
  tests/test_options.cpp
  tests/test_protocol.cpp
  tests/test_render.cpp
  tests/test_stream_server.cpp
)

add_executable(saverd_tests ${SAVERD_TEST_SOURCES})
target_link_libraries(saverd_tests PRIVATE saverd_core Catch2::Catch2WithMain)
target_compile_definitions(saverd_tests PRIVATE
  SAVERD_SOURCE_SHADER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders")
catch_discover_tests(saverd_tests)

# Warnings apply to our own targets only, never to FetchContent'd ones.
foreach(tgt saverd_core noctalia-saverd saverd_tests)
  target_compile_options(${tgt} PRIVATE -Wall -Wextra -Werror)
endforeach()

install(TARGETS noctalia-saverd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY shaders/ DESTINATION ${CMAKE_INSTALL_DATADIR}/noctalia-saverd/shaders
  FILES_MATCHING PATTERN "*.glsl")
