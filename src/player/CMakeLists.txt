cmake_minimum_required(VERSION 3.25)
project(playtest C)

set(FFMPEG /root/ffmpeg-x360)
add_executable(playtest main.c player.c subs.c fsx.c)
set_target_properties(playtest PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
# No vector instructions of the compiler's own choosing: the console lacks some it would use.
target_compile_options(playtest PRIVATE -O2 -mno-altivec -fno-tree-vectorize -Wall -Wextra -Werror)
target_include_directories(playtest PRIVATE ${FFMPEG}/include)
# New threads are spread over the console's hardware threads (main.c).
target_link_options(playtest PRIVATE -Wl,--wrap=pthread_create)
target_link_libraries(playtest ${FFMPEG}/lib/libavformat.a ${FFMPEG}/lib/libavcodec.a ${FFMPEG}/lib/libswresample.a
	${FFMPEG}/lib/libavutil.a)
xsdk_add_shaders(playtest screen.vert yuv.frag)
xsdk_add_xex(playtest NAME "Metrodash player test")
