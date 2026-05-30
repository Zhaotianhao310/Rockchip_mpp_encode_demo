# RV1103 MPP Minimal H.264 Encoder

瑞芯微 (Rockchip) MPP 库最小可运行的 H.264 编码 Demo。

基于 Luckfox Pico (RV1103) 平台，使用 MPP 硬件编码 API 将 NV12 原始图像编码为 H.264 码流。

## 功能

- 使用 MPP 同步编码接口 (`mpi->encode`) 逐帧编码
- 输出 8 色彩条 NV12 测试图案（不需要摄像头硬件）
- 自动写入 SPS/PPS 序列头
- 输出标准 H.264 Annex B 码流文件

## 编码参数

| 参数 | 值 |
|------|-----|
| 分辨率 | 640×480 |
| 像素格式 | NV12 (YUV420SP) |
| 编码格式 | H.264 High Profile |
| 帧率 | 30 fps |
| GOP | 60 (每 2 秒一个 IDR) |
| 码率 | 1 Mbps CBR |
| 帧数 | 150 帧 (≈5 秒) |

## 前置条件

- Luckfox Pico SDK（包含 MPP 库和交叉编译工具链）
- CMake ≥ 3.10

## 编译

```bash
# 修改 toolchain-rv1103.cmake 中的 SDK 路径指向你的 Luckfox Pico SDK
# 默认路径：/home/zth/RockChip/luckfox-pico

# 编译
cmake -B build -DCMAKE_TOOLCHAIN_FILE=toolchain-rv1103.cmake
cmake --build build
```

## 运行

将编译产物拷贝到 Luckfox Pico 板子上执行：

```bash
scp build/rv1103_mpp_min_encoder root@<板子IP>:/tmp/
ssh root@<板子IP>
chmod +x /tmp/rv1103_mpp_min_encoder
/tmp/rv1103_mpp_min_encoder
```

输出文件在 `/tmp/out.h264`，可拷贝回电脑播放：

```bash
scp root@<板子IP>:/tmp/out.h264 ./
ffplay out.h264
```

## 项目结构

```
├── CMakeLists.txt              # CMake 构建脚本
├── toolchain-rv1103.cmake      # RV1103 交叉编译工具链配置
├── .gitignore
├── README.md
└── src/
    └── main.c                  # 编码 Demo 源码（带详细中文注释）
```

## MPP 编码流程

```
mpp_create()           →  创建编码器上下文
mpp_init(ENC, AVC)    →  初始化 H.264 编码器
mpp_enc_cfg_init()     →  创建配置对象
mpp_enc_cfg_set_s32()  →  设置参数 (prep/rc/h264)
control(SET_CFG)       →  下发配置给编码器
control(GET_HDR_SYNC)  →  获取 SPS/PPS 头

┌── 编码循环 ──────────────────────────────────┐
│  填充 NV12 → mpp_frame_init → mpi->encode() │
│  → 取出 H.264 packet → fwrite → deinit       │
└──────────────────────────────────────────────┘

mpp_destroy()          →  销毁编码器
```

## 常见问题

**Q: `mpp_frame_set_packet()` 报错？**
A: 这个函数在 MPP API 中不存在。输出 buffer 由编码器内部分配，不需要手动设置。使用同步 `mpi->encode()` 接口即可。

**Q: 编译时找不到 `librockchip_mpp`？**
A: 确认 SDK 路径正确，且使用了交叉编译工具链（不是宿主机 gcc）。

**Q: 输出文件播放花屏？**
A: 检查 stride 是否正确对齐。`hor_stride` 和 `ver_stride` 必须是 16 的倍数。

## 参考

- [Rockchip MPP 官方文档](https://opensource.rock-chips.com/wiki_Mpp)
- [Luckfox Pico SDK](https://github.com/LuckfoxTECH/luckfox-pico)
