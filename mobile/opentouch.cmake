# OpenTouch glue for blood2_app: the Clibs JNI bridge and touch layer plus this
# engine's Portable* implementation. The wrapper module passes the OPENTOUCH_* paths.
foreach(var OPENTOUCH_CLIBS_DIR OPENTOUCH_TOUCH_CONTROLS_DIR OPENTOUCH_LIBS_DIR)
    if(NOT ${var})
        message(FATAL_ERROR "BLOOD2_OPENTOUCH needs ${var}")
    endif()
endforeach()

add_library(opentouch_touchcontrols SHARED IMPORTED)
set_target_properties(opentouch_touchcontrols PROPERTIES IMPORTED_LOCATION "${OPENTOUCH_LIBS_DIR}/libtouchcontrols.so")
# SAFFAL exports the libc file calls; linked ahead of libc so SAF storage works.
add_library(opentouch_saffal SHARED IMPORTED)
set_target_properties(opentouch_saffal PROPERTIES IMPORTED_LOCATION "${OPENTOUCH_LIBS_DIR}/libsaffal.so")

# The Clibs/touch sources are not this project's code: keep them out of its warnings.
set(opentouch_glue
    ${OPENTOUCH_CLIBS_DIR}/android_jni_inc.cpp
    ${OPENTOUCH_CLIBS_DIR}/touch_interface_base.cpp
    ${OPENTOUCH_CLIBS_DIR}/LogWritter.c
    ${OPENTOUCH_CLIBS_DIR}/fts.c
    ${OPENTOUCH_CLIBS_DIR}/rand.c
    ${PROJECT_SOURCE_DIR}/mobile/touch_interface_openblood2.cpp)
add_library(opentouch_glue STATIC ${opentouch_glue} ${PROJECT_SOURCE_DIR}/mobile/game_interface.cpp)
# mobile/ first: Clibs must see this engine's touch_interface.h.
target_include_directories(opentouch_glue PRIVATE
    ${PROJECT_SOURCE_DIR}/mobile
    ${PROJECT_SOURCE_DIR}/src
    ${OPENTOUCH_CLIBS_DIR}
    ${OPENTOUCH_TOUCH_CONTROLS_DIR})
target_compile_definitions(opentouch_glue PRIVATE ENGINE_NAME="openblood2" USE_SDL3 NO_SEC)
set_source_files_properties(${opentouch_glue} PROPERTIES COMPILE_OPTIONS "-w")
target_link_libraries(opentouch_glue PUBLIC SDL3::SDL3 opentouch_touchcontrols opentouch_saffal log android GLESv3 EGL)

# --whole-archive: the JNI entry points are only referenced from Java.
target_link_libraries(blood2_app PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,opentouch_glue>")

# Each presented frame drives the touch layer (screen mode, controls), as GL engines get
# from SDL's buffer swap; see __wrap_SDL_WaitAndAcquireGPUSwapchainTexture.
target_link_options(blood2_app PRIVATE "-Wl,--wrap=SDL_WaitAndAcquireGPUSwapchainTexture")
