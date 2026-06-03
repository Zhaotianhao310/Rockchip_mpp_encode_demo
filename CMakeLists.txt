cmake_minimum_required(VERSION 3.10)

set(CMAKE_C_COMPILER /home/zth/RockChip/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc)
set(CMAKE_CXX_COMPILER /home/zth/RockChip/luckfox-pico/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/bin/arm-rockchip830-linux-uclibcgnueabihf-g++)

project(rv1103_mpp_min_encoder C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(RV1103_SDK_PATH /home/zth/RockChip/luckfox-pico)

include_directories(${RV1103_SDK_PATH}/media/out/include)
link_directories(${RV1103_SDK_PATH}/media/out/lib)

add_definitions(-DRKAIQ)

add_executable(rv1103_mpp_min_encoder src/main.c)

target_link_libraries(rv1103_mpp_min_encoder
    rockit rockchip_mpp rga pthread m stdc++
)
target_link_options(rv1103_mpp_min_encoder PRIVATE
    -Wl,-rpath-link,${RV1103_SDK_PATH}/media/out/lib
)
