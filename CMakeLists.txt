cmake_minimum_required(VERSION 3.10)

project(rv1103_mpp_min_encoder C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ================================================================
#  SDK 路径
#  优先使用 cmake -D 传入的值，否则用 toolchain 文件中设置的值。
#  如需修改，改 toolchain-rv1103.cmake 中的 RV1103_SDK_PATH 即可。
# ================================================================
if(NOT DEFINED RV1103_SDK_PATH)
    set(RV1103_SDK_PATH /home/zth/RockChip/luckfox-pico)
endif()

include_directories(
    ${RV1103_SDK_PATH}/media/mpp/out/include
    ${RV1103_SDK_PATH}/media/mpp/out/include/rockchip
)

link_directories(
    ${RV1103_SDK_PATH}/media/mpp/out/lib
)

add_executable(rv1103_mpp_min_encoder
    src/main.c
)

target_link_libraries(rv1103_mpp_min_encoder
    rockchip_mpp
    pthread
    m
    dl
)
