# argosy-sigil, MPL-2.0 (see VERSION)
project("sigil" C)

# include path for ZLIB
set(ZLIB_INCLUDE_DIRS ../libcheevos/libretro-common/include)

set(SIGIL_DIR ${CMAKE_CURRENT_SOURCE_DIR})
set(LIBCHDR_DIR ${SIGIL_DIR}/third_party/libchdr)
set(ZSTD_DIR ${LIBCHDR_DIR}/deps/zstd/lib)
set(LZMA_DIR ${LIBCHDR_DIR}/deps/lzma)
set(TINY_AES_DIR ${SIGIL_DIR}/third_party/tiny-AES-c)

file(GLOB SIGIL_ZSTD_SOURCES ${ZSTD_DIR}/common/*.c ${ZSTD_DIR}/decompress/*.c)

set(SIGIL_SOURCES
	${SIGIL_DIR}/src/sigil.c
	${SIGIL_DIR}/src/iso9660.c
	${SIGIL_DIR}/src/cnf_parser.c
	${SIGIL_DIR}/src/sfo_parser.c
	${SIGIL_DIR}/src/io_file.c
	${SIGIL_DIR}/src/psp.c
	${SIGIL_DIR}/src/psx.c
	${SIGIL_DIR}/src/ps2.c
	${SIGIL_DIR}/src/ps3.c
	${SIGIL_DIR}/src/psvita.c
	${SIGIL_DIR}/src/wii.c
	${SIGIL_DIR}/src/wii_disc.c
	${SIGIL_DIR}/src/xbox360.c
	${SIGIL_DIR}/src/dreamcast.c
	${SIGIL_DIR}/src/xbox.c
	${SIGIL_DIR}/src/xdvdfs.c
	${SIGIL_DIR}/src/threeds.c
	${SIGIL_DIR}/src/wiiu_wua.c
	${SIGIL_DIR}/src/filename.c
	${SIGIL_DIR}/src/zarchive.c
	${SIGIL_DIR}/src/aes_xts.c
	${SIGIL_DIR}/src/switch_keys.c
	${SIGIL_DIR}/src/switch_nsp.c
	${SIGIL_DIR}/src/switch_nup.c
	${SIGIL_DIR}/src/switch_xci.c
	${SIGIL_DIR}/src/switch_nca.c
	${SIGIL_DIR}/src/switch_cnmt.c
	${SIGIL_DIR}/src/switch_ticket.c
	${SIGIL_DIR}/src/io_chd.c
	${SIGIL_DIR}/src/io_cso.c
	${SIGIL_DIR}/src/io_zip.c
	${SIGIL_DIR}/src/io_zar.c
	${SIGIL_DIR}/src/io_raw_cd.c
	${SIGIL_DIR}/src/disc_sheet.c
	${SIGIL_DIR}/src/gb.c
	${SIGIL_DIR}/src/snes.c
	${SIGIL_DIR}/src/n64.c
	${SIGIL_DIR}/src/gba.c
	${SIGIL_DIR}/src/md5.c
	${SIGIL_DIR}/src/sha1.c
	${SIGIL_DIR}/src/sha256.c
	${SIGIL_DIR}/src/psp_sfo.c
	${SIGIL_DIR}/src/zip_entries.c
	${SIGIL_DIR}/src/save_layout.c
	${SIGIL_DIR}/src/save_unit.c
	${SIGIL_DIR}/src/save_profiles.c
	${SIGIL_DIR}/src/card.c
	${SIGIL_DIR}/src/card_ps1.c
	${SIGIL_DIR}/src/card_ps2.c
	${SIGIL_DIR}/src/card_gamecube.c
	${SIGIL_DIR}/src/card_dreamcast.c
	${SIGIL_DIR}/src/card_saturn.c
	${SIGIL_DIR}/src/card_segacd.c
	${SIGIL_DIR}/src/clock_gb.c
	${SIGIL_DIR}/src/sync.c
	${SIGIL_DIR}/src/sync_state.c
	${SIGIL_DIR}/src/sync_kinds.c
	${SIGIL_DIR}/src/sync_kind_sony.c
	${SIGIL_DIR}/src/sync_kind_sega.c
	${SIGIL_DIR}/src/sync_kind_gamecube.c
	${SIGIL_DIR}/src/sync_units.c
	${SIGIL_DIR}/src/sync_cards.c
	${SIGIL_DIR}/src/sync_folder_cards.c
	${SIGIL_DIR}/src/sync_volumes.c
	${SIGIL_DIR}/src/sync_gci_folder.c
	${SIGIL_DIR}/src/sync_profiles.c
	${SIGIL_DIR}/src/rzip.c
	${SIGIL_DIR}/src/n64_save.c
	${SIGIL_DIR}/src/sync_cart.c
	${SIGIL_DIR}/src/sync_n64.c
	${SIGIL_DIR}/src/sync_gb.c
	${SIGIL_DIR}/src/scratch_gb.c
	${SIGIL_DIR}/src/sync_nds.c
	${SIGIL_DIR}/src/sync_genesis.c
	${SIGIL_DIR}/src/sync_gba.c
	${SIGIL_DIR}/src/sync_xbox360.c
	${SIGIL_DIR}/src/zip_mem.c
	${SIGIL_DIR}/src/save_names.c
	${SIGIL_DIR}/src/disk_image.c
	${SIGIL_DIR}/src/fatx.c
	${SIGIL_DIR}/src/sync_xbox.c)

add_library(sigil STATIC
	${SIGIL_SOURCES}
	${SIGIL_ZSTD_SOURCES}
	${LZMA_DIR}/src/Alloc.c
	${LZMA_DIR}/src/Bra86.c
	${LZMA_DIR}/src/BraIA64.c
	${LZMA_DIR}/src/CpuArch.c
	${LZMA_DIR}/src/Delta.c
	${LZMA_DIR}/src/LzFind.c
	${LZMA_DIR}/src/Lzma86Dec.c
	${LZMA_DIR}/src/LzmaDec.c
	${LZMA_DIR}/src/Sort.c
	${LIBCHDR_DIR}/src/libchdr_bitstream.c
	${LIBCHDR_DIR}/src/libchdr_cdrom.c
	${LIBCHDR_DIR}/src/libchdr_chd.c
	${LIBCHDR_DIR}/src/libchdr_flac.c
	${LIBCHDR_DIR}/src/libchdr_huffman.c
	${TINY_AES_DIR}/aes.c
)

set_target_properties(sigil PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF
	C_VISIBILITY_PRESET hidden)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_compile_definitions(sigil PRIVATE _POSIX_C_SOURCE=200809L _DEFAULT_SOURCE _FILE_OFFSET_BITS=64)
endif()

target_compile_definitions(sigil PRIVATE
	SIGIL_VERSION_STRING="1.0.0"
	ZSTD_DISABLE_ASM=1 _7ZIP_ST FLAC__NO_DLL FLAC__HAS_OGG=0
	AES128=1 CBC=0 CTR=1 ECB=1
	ZSTDLIB_VISIBLE= ZSTDERRORLIB_VISIBLE= ZDICTLIB_VISIBLE=
	# libcheevos links its own tiny-AES
	AES_init_ctx=sigil_AES_init_ctx AES_init_ctx_iv=sigil_AES_init_ctx_iv AES_ctx_set_iv=sigil_AES_ctx_set_iv
	AES_ECB_encrypt=sigil_AES_ECB_encrypt AES_ECB_decrypt=sigil_AES_ECB_decrypt AES_CBC_encrypt_buffer=sigil_AES_CBC_encrypt_buffer
	AES_CBC_decrypt_buffer=sigil_AES_CBC_decrypt_buffer AES_CTR_xcrypt_buffer=sigil_AES_CTR_xcrypt_buffer)

target_include_directories(sigil PUBLIC ${SIGIL_DIR}/include)
target_include_directories(sigil INTERFACE ${ZSTD_DIR})
target_include_directories(sigil PRIVATE ${ZSTD_DIR} ${ZSTD_DIR}/common ${LZMA_DIR}/include ${LIBCHDR_DIR}/include ${TINY_AES_DIR} ${ZLIB_INCLUDE_DIRS})
target_link_libraries(sigil PUBLIC ${ZLIB_LIBRARIES})

if(MSVC)
	target_compile_options(sigil PRIVATE /w /FI${SIGIL_DIR}/src/sigil_compat.h)
else()
	target_compile_options(sigil PRIVATE -w)
endif()
