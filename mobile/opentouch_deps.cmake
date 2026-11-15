# Included early (from Dependencies.cmake) so it applies to every target.

# Engine-side touch hooks (mobile/opentouch_input.h) are compiled in with this define.
add_compile_definitions(BLOOD2_OPENTOUCH=1)
include_directories("${PROJECT_SOURCE_DIR}")

# Floating-point std::from_chars for NDK 27's libc++.
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include ${PROJECT_SOURCE_DIR}/mobile/ndk_compat.h>")

# SDL3::SDL3 from the OpenTouch app's prebuilt libSDL3.so (SDL2_OpenTouch/SDL-3.x).
# The wrapper module passes OPENTOUCH_SDL3_LIBRARY and OPENTOUCH_SDL3_SOURCE_DIR.
foreach(var OPENTOUCH_SDL3_LIBRARY OPENTOUCH_SDL3_SOURCE_DIR)
    if(NOT ${var})
        message(FATAL_ERROR "BLOOD2_OPENTOUCH needs ${var}")
    endif()
endforeach()
add_library(SDL3::SDL3 SHARED IMPORTED GLOBAL)
set_target_properties(SDL3::SDL3 PROPERTIES
    IMPORTED_LOCATION "${OPENTOUCH_SDL3_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${OPENTOUCH_SDL3_SOURCE_DIR}/include")
# License notices and the XR include path read this, as with the fetched SDL.
set(sdl3_SOURCE_DIR "${OPENTOUCH_SDL3_SOURCE_DIR}")
