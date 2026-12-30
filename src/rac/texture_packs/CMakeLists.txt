include(FetchContent)
# Only populate the source trees. Keep third-party targets and install rules out of the game.
function(pack_source name repo ref hash)
    FetchContent_Declare(${name} URL https://codeload.github.com/${repo}/tar.gz/${ref}
        URL_HASH SHA256=${hash} SOURCE_SUBDIR rac-unused)
    FetchContent_MakeAvailable(${name})
    set(${name}_SOURCE_DIR ${${name}_SOURCE_DIR} PARENT_SCOPE)
endfunction()
pack_source(pack_xxh Cyan4973/xxHash v0.8.3 aae608dfe8213dfd05d909a57718ef82f30722c392344583d3f39050c7f29a80)
pack_source(pack_zip richgel999/miniz 3.0.2 c4b4c25a4eb81883448ff8924e6dba95c800094a198dc9ce66a292ac2ef8e018)
pack_source(pack_bc iOrange/bcdec 80859ed3b7afb1c527a2a99d70c61457bea72d0c c54b589fd1db768994c8bb4bbe9dbd658fb9401ce56cb7a1c544cb1ca2c0a033)
pack_source(pack_png lvandeve/lodepng 0578571cf6c37ac59df9a8a3796d7bdb4eeeaa0e cb1025df75d9931072144c9c83cb667519d1a45f4aaa54ef562cf4e9d8a46fcb)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/miniz_export.h "#pragma once\n#define MINIZ_EXPORT\n")
add_library(rac_pack_codecs STATIC ${pack_png_SOURCE_DIR}/lodepng.cpp ${pack_zip_SOURCE_DIR}/miniz.c
    ${pack_zip_SOURCE_DIR}/miniz_zip.c ${pack_zip_SOURCE_DIR}/miniz_tinfl.c)
target_compile_definitions(rac_pack_codecs PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES MINIZ_NO_DEFLATE_APIS
    LODEPNG_NO_COMPILE_ENCODER LODEPNG_NO_COMPILE_DISK
    LODEPNG_NO_COMPILE_ANCILLARY_CHUNKS LODEPNG_MAX_ALLOC=134217728)
target_include_directories(rac_pack_codecs SYSTEM PUBLIC ${pack_png_SOURCE_DIR} ${pack_zip_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR} ${pack_xxh_SOURCE_DIR} ${pack_bc_SOURCE_DIR})
rac_engine_add_module(texture_packs SOURCES packs.cpp memory.cpp decode.cpp PRIVATE_DEPS rac_pack_codecs)
