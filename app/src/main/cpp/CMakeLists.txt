cmake_minimum_required(VERSION 3.18)
project(nagibrowser C)
file(GLOB_RECURSE WEBP engine/webp/src/dec/*.c engine/webp/src/dsp/*.c engine/webp/src/utils/*.c)
set(ENGINE engine/web_css.c engine/web_layout.c engine/html.c engine/textenc.c engine/jis_data.c
    engine/js.c engine/softfp.c engine/jsmath.c engine/png.c engine/gif.c engine/jpg.c engine/webpimg.c
    engine/fonts.c engine/ttf.c platform/gfx.c platform/runtime.c platform/http.c platform/engine.c)
add_library(nagi SHARED ${ENGINE} ${WEBP} platform/jni.c)
# platform/ first: its nagi.h and gfx.h replace the OS headers
target_include_directories(nagi PRIVATE platform engine engine/webp)
set_source_files_properties(${WEBP} engine/webpimg.c PROPERTIES INCLUDE_DIRECTORIES ${CMAKE_CURRENT_SOURCE_DIR}/engine/webp/shim)
target_compile_definitions(nagi PRIVATE _GNU_SOURCE)
target_compile_options(nagi PRIVATE -O2 -fvisibility=hidden -fsigned-char -fwrapv -fno-strict-aliasing -fno-builtin-memcpy_chk -w -ffunction-sections -fdata-sections)
target_link_options(nagi PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384)
target_link_libraries(nagi jnigraphics android)
