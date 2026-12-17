# libchdr, BSD-3-Clause (see VERSION)
project("chdr" C)

# include path for ZLIB
set(ZLIB_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/../libcheevos/libretro-common/include)

set(CHDR_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(CHDR_LZMA_INCLUDE_DIR ${CHDR_DIR}/deps/lzma-26.02/include PARENT_SCOPE)

add_library(chdr STATIC
	${CHDR_DIR}/src/libchdr_bitstream.c
	${CHDR_DIR}/src/libchdr_cdrom.c
	${CHDR_DIR}/src/libchdr_chd.c
	${CHDR_DIR}/src/libchdr_codec_avhuff.c
	${CHDR_DIR}/src/libchdr_codec_cdfl.c
	${CHDR_DIR}/src/libchdr_codec_cdlz.c
	${CHDR_DIR}/src/libchdr_codec_cdzl.c
	${CHDR_DIR}/src/libchdr_codec_cdzs.c
	${CHDR_DIR}/src/libchdr_codec_flac.c
	${CHDR_DIR}/src/libchdr_codec_huff.c
	${CHDR_DIR}/src/libchdr_codec_lzma.c
	${CHDR_DIR}/src/libchdr_codec_zlib.c
	${CHDR_DIR}/src/libchdr_codec_zstd.c
	${CHDR_DIR}/src/libchdr_flac.c
	${CHDR_DIR}/src/libchdr_huffman.c
	${CHDR_DIR}/deps/lzma-26.02/src/LzmaDec.c
	${CHDR_DIR}/deps/zstd-1.6.0/zstddeclib.c
)

set_target_properties(chdr PROPERTIES C_VISIBILITY_PRESET hidden)

target_compile_definitions(chdr PRIVATE CHDR_SYSTEM_ZLIB)
target_compile_definitions(chdr PUBLIC ZSTDLIB_VISIBLE= ZSTDERRORLIB_VISIBLE= ZDICTLIB_VISIBLE=)

target_include_directories(chdr PUBLIC ${CHDR_DIR}/include ${CHDR_DIR}/deps/zstd-1.6.0)
target_include_directories(chdr PRIVATE ${CHDR_DIR}/deps/lzma-26.02/include ${ZLIB_INCLUDE_DIRS})

if(MSVC)
	target_compile_options(chdr PRIVATE /w)
else()
	target_compile_options(chdr PRIVATE -w)
endif()
