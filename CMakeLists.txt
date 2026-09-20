cmake_minimum_required(VERSION 3.24)

# No vcpkg dependencies: if a vcpkg toolchain is injected anyway (for example
# by CMAKE_TOOLCHAIN_FILE in the environment), keep it from adding the
# app-local DLL copy step, which needs a bootstrapped vcpkg.exe.
set(VCPKG_APPLOCAL_DEPS OFF CACHE BOOL "Windows Privileged Shells has no vcpkg dependencies." FORCE)

project(WindowsPrivilegedShells VERSION 1.0.0 LANGUAGES CXX RC)

if(NOT WIN32)
    message(FATAL_ERROR "Windows Privileged Shells targets Windows only.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PRIVSHELL_STATIC_RUNTIME "Link the MSVC runtime statically." ON)
option(PRIVSHELL_ENABLE_IPO "Enable interprocedural optimization for Release builds." ON)

add_library(PrivilegedShellCommon STATIC
    src/LauncherCommon.cpp
    src/TrustedInstallerRelay.cpp
)
target_include_directories(PrivilegedShellCommon PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_definitions(PrivilegedShellCommon PRIVATE UNICODE _UNICODE)
target_link_libraries(PrivilegedShellCommon PUBLIC
    advapi32
    shell32
    user32
    userenv
)

function(add_privileged_shell target source description)
    set(PRIVSHELL_PRODUCT_NAME "${target}")
    set(PRIVSHELL_FILE_DESCRIPTION "${description}")
    set(PRIVSHELL_ORIGINAL_FILENAME "${target}.exe")
    set(resource_file "${CMAKE_CURRENT_BINARY_DIR}/${target}.rc")
    set(manifest_file "${CMAKE_CURRENT_BINARY_DIR}/${target}.manifest")

    configure_file(resources/PrivilegedShell.rc.in "${resource_file}" @ONLY)
    configure_file(resources/PrivilegedShell.manifest.in "${manifest_file}" @ONLY)

    add_executable(${target}
        "${source}"
        "${resource_file}"
    )
    target_compile_definitions(${target} PRIVATE UNICODE _UNICODE)
    target_link_libraries(${target} PRIVATE PrivilegedShellCommon)

    if(MSVC)
        target_link_options(${target} PRIVATE
            /DYNAMICBASE
            /NXCOMPAT
            /CETCOMPAT
            /guard:cf
            /SUBSYSTEM:CONSOLE
            /MANIFEST:EMBED
            /MANIFESTUAC:NO
            "/MANIFESTINPUT:${manifest_file}"
        )
        if(CMAKE_SIZEOF_VOID_P EQUAL 8)
            target_link_options(${target} PRIVATE /HIGHENTROPYVA)
        endif()
    endif()
endfunction()

add_privileged_shell(
    SystemShell
    src/SystemShell.cpp
    "Launch a command with an interactive LocalSystem token"
)
add_privileged_shell(
    TrustedInstallerShell
    src/TrustedInstallerShell.cpp
    "Launch a command with the Windows Modules Installer service token"
)

if(MSVC)
    foreach(target PrivilegedShellCommon SystemShell TrustedInstallerShell)
        target_compile_options(${target} PRIVATE
            /W4
            /permissive-
            /EHsc
            /utf-8
            /Zc:__cplusplus
            /guard:cf
        )
        if(PRIVSHELL_STATIC_RUNTIME)
            set_property(TARGET ${target} PROPERTY
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
            )
        endif()
    endforeach()
endif()

if(PRIVSHELL_ENABLE_IPO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)
    if(ipo_supported)
        foreach(target PrivilegedShellCommon SystemShell TrustedInstallerShell)
            set_property(TARGET ${target} PROPERTY
                INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
            )
        endforeach()
    else()
        message(WARNING "IPO requested but unavailable: ${ipo_error}")
    endif()
endif()

install(TARGETS SystemShell TrustedInstallerShell RUNTIME DESTINATION .)
install(FILES
    systemshell.cmd
    ti.cmd
    README.md
    DESTINATION .
)

include(CTest)
if(BUILD_TESTING)
    add_executable(PrivilegedShellCommandLineTests
        tests/CommandLineTests.cpp
    )
    add_executable(PrivilegedShellBatchLaunchTests
        tests/BatchLaunchTests.cpp
    )
    add_executable(PrivilegedShellRelayTests tests/RelayTests.cpp)
    add_dependencies(PrivilegedShellRelayTests TrustedInstallerShell)
    foreach(target IN ITEMS
        PrivilegedShellCommandLineTests
        PrivilegedShellBatchLaunchTests
        PrivilegedShellRelayTests)
        target_link_libraries(${target} PRIVATE PrivilegedShellCommon)
        if(MSVC)
            target_compile_options(${target} PRIVATE
                /W4
                /permissive-
                /EHsc
                /utf-8
                /Zc:__cplusplus
            )
            if(PRIVSHELL_STATIC_RUNTIME)
                set_property(TARGET ${target} PROPERTY
                    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
                )
            endif()
        endif()
    endforeach()
    add_test(
        NAME PrivilegedShellCommandLineTests
        COMMAND PrivilegedShellCommandLineTests
    )
    add_test(
        NAME PrivilegedShellBatchLaunchTests
        COMMAND PrivilegedShellBatchLaunchTests "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/capture-batch-arguments.cmd"
    )
    set_tests_properties(PrivilegedShellBatchLaunchTests PROPERTIES TIMEOUT 30)
    add_test(NAME PrivilegedShellRelayTests COMMAND PrivilegedShellRelayTests)
    set_tests_properties(PrivilegedShellRelayTests PROPERTIES TIMEOUT 30)
endif()
