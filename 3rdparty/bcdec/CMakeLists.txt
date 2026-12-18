# BC1-BC7 block decompression library
# Source: https://github.com/iOrange/bcdec
add_library(bcdec STATIC src/bcdec.cpp)

target_include_directories(bcdec PUBLIC include)

add_library(bcdec::bcdec ALIAS bcdec)
