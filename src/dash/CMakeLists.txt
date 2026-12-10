cmake_minimum_required(VERSION 3.25)
project(dash C)

add_executable(stub stub.c logging.c)
set_target_properties(stub PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_compile_options(stub PRIVATE -Os -mno-altivec -fno-tree-vectorize -Wall -Wextra -Werror)
xsdk_add_xex(stub NAME "Metrodash")
set_source_files_properties(stub_data.c PROPERTIES
        COMPILE_DEFINITIONS "STUB_XEX_PATH=\"${CMAKE_CURRENT_BINARY_DIR}/stub.xex\""
        OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/stub")

add_executable(updater updater.c logging.c)
set_target_properties(updater PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_compile_options(updater PRIVATE -Os -mno-altivec -fno-tree-vectorize -Wall -Wextra -Werror)
xsdk_add_xex(updater NAME "Metro720Updater")

file(GLOB_RECURSE BEARSSL_SOURCES "/workspaces/Metro720/third_party/bearssl/src/*.c")

add_executable(dash main.c ftp.c sfx.c font.c icons_data.c stb_impl.c iso2god.c zipiso.c fsx.c torrent.c tweb.c fileops.c qr.c
        zlib/adler32.c zlib/crc32.c zlib/inflate.c zlib/inftrees.c zlib/inffast.c zlib/zutil.c
        ${BEARSSL_SOURCES}
        video_stub.c stub_data.c logging.c)
add_dependencies(dash stub)
set_target_properties(dash PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_include_directories(dash PRIVATE
        "/workspaces/Metro720/third_party/bearssl/inc"
        "/workspaces/Metro720/third_party/bearssl/src")
target_compile_options(dash PRIVATE -Wall -Wextra -Werror -Wno-unused-const-variable)

foreach(program dash stub updater)
        target_link_options(${program} PRIVATE
                -Wl,--wrap=xsdk_log_open,--wrap=xsdk_log_write,--wrap=xsdk_log_write_bytes,--wrap=xsdk_log_close)
endforeach()

set_source_files_properties(stb_impl.c ${BEARSSL_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wno-error;-w")
set_source_files_properties(zlib/adler32.c zlib/crc32.c zlib/inflate.c zlib/inftrees.c zlib/inffast.c zlib/zutil.c
        PROPERTIES COMPILE_OPTIONS "-Wno-error;-w")
xsdk_add_shaders(dash quad.vert quad.frag font.vert font.frag)
xsdk_add_xex(dash NAME "Metro720")
