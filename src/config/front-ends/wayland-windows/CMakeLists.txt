find_package(PkgConfig)
find_program(WAYLAND_SCANNER wayland-scanner)
if(PKG_CONFIG_FOUND AND WAYLAND_SCANNER)
    pkg_check_modules(WaylandClient IMPORTED_TARGET wayland-client)
    pkg_get_variable(WAYLAND_PROTOCOLS wayland-protocols pkgdatadir)

    if(WaylandClient_FOUND AND WAYLAND_PROTOCOLS)
        set(protocols
            ${WAYLAND_PROTOCOLS}/stable/xdg-shell/xdg-shell.xml
            ${WAYLAND_PROTOCOLS}/staging/xdg-activation/xdg-activation-v1.xml
            ${WAYLAND_PROTOCOLS}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml
            ${CMAKE_CURRENT_SOURCE_DIR}/xx-zones-v1.xml)
        set(generated)
        foreach(protocol ${protocols})
            get_filename_component(name ${protocol} NAME_WE)
            add_custom_command(
                OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}.c
                COMMAND ${WAYLAND_SCANNER} private-code ${protocol} ${name}.c
                DEPENDS ${protocol} VERBATIM)
            add_custom_command(
                OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}.h
                COMMAND ${WAYLAND_SCANNER} client-header ${protocol} ${name}.h
                DEPENDS ${protocol} VERBATIM)
            list(APPEND generated
                ${CMAKE_CURRENT_BINARY_DIR}/${name}.c
                ${CMAKE_CURRENT_BINARY_DIR}/${name}.h)
        endforeach()

        add_library(front-end-wayland-windows
            default_vdriver.h
            wayland_windows.h
            wayland_windows.cpp
            surface.h
            surface.cpp
            clipboard.h
            clipboard.cpp
            keys.h
            keys.cpp
            ${generated}
        )
        target_include_directories(front-end-wayland-windows
            PUBLIC . PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
        target_link_libraries(front-end-wayland-windows syn68k romlib PkgConfig::WaylandClient)
    endif()
endif()
