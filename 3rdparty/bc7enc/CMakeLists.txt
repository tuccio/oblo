# BC1-BC5 (rgbcx) and BC7 (bc7enc) block compression library
# Source: https://github.com/richgel999/bc7enc_rdo
add_library(bc7enc STATIC src/bc7enc.cpp src/rgbcx.cpp)

target_include_directories(bc7enc PUBLIC include)

add_library(bc7enc::bc7enc ALIAS bc7enc)
