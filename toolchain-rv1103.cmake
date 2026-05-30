# ================================================================
#  RV1103 交叉编译工具链文件
# ================================================================
#
# 使用方式：
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=toolchain-rv1103.cmake
#
# 如果你的 Luckfox Pico SDK 不在默认路径，请修改下面的路径：
#   set(RV1103_SDK_PATH /your/path/to/luckfox-pico)
#

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(RV1103_SDK_PATH /home/zth/RockChip/luckfox-pico)

set(CMAKE_C_COMPILER
    ${RV1103_SDK_PATH}/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc
)

set(CMAKE_FIND_ROOT_PATH
    ${RV1103_SDK_PATH}/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf/arm-rockchip830-linux-uclibcgnueabihf/sysroot
)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
