# Uses the installed package the way other projects will. CI: cmake --install, then build and run this.
cmake_minimum_required(VERSION 3.24)
project(utf8proc_cpp_consumer LANGUAGES CXX)

find_package(utf8proc_cpp CONFIG REQUIRED)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE utf8proc_cpp::utf8proc_cpp)

enable_testing()
add_test(NAME consumer COMMAND consumer)
