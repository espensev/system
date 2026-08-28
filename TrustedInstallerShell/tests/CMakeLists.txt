cmake_minimum_required(VERSION 3.24)

project(TiShellCommandLineTests LANGUAGES CXX)

add_executable(TiShellCommandLineTests
    TiShellCommandLineTests.cpp
)

target_compile_features(TiShellCommandLineTests PRIVATE cxx_std_20)
target_include_directories(TiShellCommandLineTests PRIVATE
    ../TrustedInstallerShell
)
target_link_libraries(TiShellCommandLineTests PRIVATE shell32)

if(MSVC)
    target_compile_options(TiShellCommandLineTests PRIVATE /W4 /permissive- /utf-8)
endif()

enable_testing()
add_test(NAME TiShellCommandLineTests COMMAND TiShellCommandLineTests)
