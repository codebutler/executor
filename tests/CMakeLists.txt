cmake_minimum_required(VERSION 3.10)

function(add_compilefail_tests filename)
    configure_file(${filename} ${CMAKE_BINARY_DIR}/${filename}.junk)
    file(READ ${filename} text)
    string(REGEX MATCHALL "#ifdef COMPILEFAIL_[a-zA-Z0-9_]+" ifdefs ${text})
    get_filename_component(base ${filename} NAME)
    string(REGEX REPLACE "\\.[^.]*$" "" base ${base})

    foreach(ifdef ${ifdefs})
        string(REPLACE "#ifdef COMPILEFAIL_" "" testcase ${ifdef})

        set(target compilefail_${base}_${testcase})
        add_library(${target} EXCLUDE_FROM_ALL ${filename})
        target_compile_definitions(${target} PRIVATE -DCOMPILEFAIL -DCOMPILEFAIL_${testcase})

        target_link_libraries(${target} gtest romlib)
        target_compile_definitions(${target} PRIVATE -DEXECUTOR)
    
        add_test(NAME ${base}.${testcase}
            COMMAND ${CMAKE_COMMAND} --build . --target ${target} --config $<CONFIGURATION>
                WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
        set_tests_properties(${base}.${testcase} PROPERTIES WILL_FAIL TRUE)
    endforeach()

    set(target compilefail_${base}_preamble)
    add_library(${target} EXCLUDE_FROM_ALL ${filename})
    target_compile_definitions(${target} PRIVATE -DCOMPILEFAIL)

    target_link_libraries(${target} gtest romlib)
    target_compile_definitions(${target} PRIVATE -DEXECUTOR)

    add_test(NAME ${base}_preamble
        COMMAND ${CMAKE_COMMAND} --build . --target ${target} --config $<CONFIGURATION>
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR})

endfunction()

set(NATIVE_TEST_SOURCES
        files_internal.cpp guestvalues.cpp cpu.cpp windowgrow.cpp windowfar.cpp
        platinum.cpp sane.cpp
    )

set(TEST_SOURCES
        files.cpp quickdraw.cpp listmgr.cpp resources.cpp events.cpp
    )
if(CMAKE_SYSTEM_NAME STREQUAL Retro68)
    list(APPEND TEST_SOURCES
            sane.cpp
        )
endif()


if(CMAKE_SYSTEM_NAME MATCHES Retro.*)
    #add_subdirectory(googletest)
    #target_link_libraries(tests gtest)

    include_directories("googletest/googletest/include")
    include_directories("googletest/googletest/")
    add_definitions( -DGTEST_HAS_STREAM_REDIRECTION=0 -DGTEST_HAS_POSIX_RE=0 -DPATH_MAX=256)

    add_application(tests
        ${TEST_SOURCES} 
        main.cpp googletest/googletest/src/gtest-all.cc size.r)
    set_target_properties(tests PROPERTIES LINK_FLAGS "-Wl,-gc-sections")
else()
    set(INSTALL_GTEST FALSE CACHE BOOL "" FORCE)
	set( gtest_force_shared_crt ON CACHE BOOL "Always use msvcrt.dll" FORCE)
    include(GoogleTest)

    add_executable(tests
        ${TEST_SOURCES}
        ${NATIVE_TEST_SOURCES}
        main_executor.cpp)

    
    set(GOOGLETEST_VERSION 1.9.0)
    add_subdirectory(googletest/googletest)
    
    target_link_libraries(tests gtest romlib)
    target_compile_definitions(tests PRIVATE -DEXECUTOR)
    if(CMAKE_COMPILER_IS_GNUCXX)
        target_compile_options(tests PRIVATE -Wno-multichar)
    endif()

    if(EMSCRIPTEN)
        # Match the engine memory/thread model; keep names for test failures
        # and use a cheaper optimization pass than the shipped engine.
        target_link_options(tests PRIVATE
            -O1 -g2 -pthread -fwasm-exceptions
            -sALLOW_MEMORY_GROWTH=1
            -sINITIAL_MEMORY=268435456
            -sSTACK_SIZE=1048576
            -sPTHREAD_POOL_SIZE=2
            -sENVIRONMENT=node
            --pre-js ${CMAKE_CURRENT_SOURCE_DIR}/wasm-env.js)
    endif()

    gtest_discover_tests(tests)

    if(TARGET front-end-wayland-windows)
        # What the front end's folder found does not reach this one.
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(WaylandClient REQUIRED IMPORTED_TARGET wayland-client)
        pkg_check_modules(WaylandServer IMPORTED_TARGET wayland-server)
        if(WaylandServer_FOUND)
            add_executable(clipboard-tests clipboard.cpp)
            target_link_libraries(clipboard-tests
                gtest_main front-end-wayland-windows PkgConfig::WaylandClient PkgConfig::WaylandServer)
            gtest_discover_tests(clipboard-tests)
        endif()
    endif()

    add_compilefail_tests(guestvalues.compfail.cpp)

    set_property(DIRECTORY
        APPEND PROPERTY TEST_INCLUDE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/test-properties.cmake"
    )
endif()

target_compile_features(tests PRIVATE cxx_std_17)
