cmake_minimum_required(VERSION 3.24)
project(utf8proc_cpp LANGUAGES C CXX)

include(FetchContent)
# Only the static library: no DLL, no tests (they download files), no install rules of its own.
set(UTF8PROC_INSTALL OFF CACHE BOOL "" FORCE)
set(UTF8PROC_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF) # a plain variable: a parent project keeps its own value
FetchContent_Declare(utf8proc
    GIT_REPOSITORY https://github.com/JuliaStrings/utf8proc.git
    GIT_TAG        v2.12.0 # .github/upstream-check.sh reads and bumps this line
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(utf8proc)

# C++17 stand-ins for std::expected and std::span (header-only; the header picks std:: when it can).
# SOURCE_SUBDIR points nowhere on purpose: we only need their headers, not their CMake projects.
FetchContent_Declare(tl_expected
    GIT_REPOSITORY https://github.com/TartanLlama/expected.git
    GIT_TAG        v1.3.1
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none)
FetchContent_Declare(span_lite
    GIT_REPOSITORY https://github.com/martinmoene/span-lite.git
    GIT_TAG        v0.11.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none)
FetchContent_MakeAvailable(tl_expected span_lite)

include(GNUInstallDirs)
add_library(utf8proc_cpp INTERFACE)
add_library(utf8proc_cpp::utf8proc_cpp ALIAS utf8proc_cpp) # same name as after find_package
target_include_directories(utf8proc_cpp INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${tl_expected_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${span_lite_SOURCE_DIR}/include>
    # utf8proc_cpp/ first: our utf8proc.h and stand-ins win over other copies in the same prefix
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/utf8proc_cpp>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(utf8proc_cpp INTERFACE utf8proc)
target_compile_features(utf8proc_cpp INTERFACE cxx_std_17)

# cmake --install, then find_package(utf8proc_cpp CONFIG) + utf8proc_cpp::utf8proc_cpp.
install(FILES include/utf8proc.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
# utf8proc.h, the library and the stand-ins in subdirectories, so they never overwrite another
# package's copy of the same files (a system utf8proc installs utf8proc.h and libutf8proc.a too).
install(FILES ${utf8proc_SOURCE_DIR}/utf8proc.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/utf8proc_cpp)
install(FILES ${tl_expected_SOURCE_DIR}/include/tl/expected.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/utf8proc_cpp/tl)
install(FILES ${span_lite_SOURCE_DIR}/include/nonstd/span.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/utf8proc_cpp/nonstd)
# Upstream writes "include" into the exported target; our own target knows the real place.
set_target_properties(utf8proc PROPERTIES INTERFACE_INCLUDE_DIRECTORIES $<BUILD_INTERFACE:${utf8proc_SOURCE_DIR}>)
install(TARGETS utf8proc_cpp utf8proc EXPORT utf8proc_cpp-targets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/utf8proc_cpp)
install(EXPORT utf8proc_cpp-targets NAMESPACE utf8proc_cpp:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/utf8proc_cpp)
install(FILES cmake/utf8proc_cpp-config.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/utf8proc_cpp)

enable_testing()
add_executable(utf8proc_test test/utf8proc_test.cpp)
target_link_libraries(utf8proc_test PRIVATE utf8proc_cpp)
add_test(NAME utf8proc_test COMMAND utf8proc_test)
