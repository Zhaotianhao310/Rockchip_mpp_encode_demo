# RV1103 最小 H.264 硬件编码 Demo

基于 Luckfox Pico (RV1103) 平台，使用 Rockit MPI VENC 硬件编码接口将 NV12 原始图像编码为 H.264 码流。无需摄像头，手动填充测试图案。

## 功能

- 使用 Rockit MPI 编码接口（`RK_MPI_VENC_*`）逐帧编码
- 输出 8 级灰度条 NV12 测试图案
- 自动写入 SPS/PPS 序列头
- 输出标准 H.264 Annex B 码流文件

## 编码参数

| 参数 | 值 |
|------|-----|
| 分辨率 | 640×480 |
| 像素格式 | NV12 (YUV420SP) |
| 编码格式 | H.264 Baseline Profile |
| 帧率 | 30 fps |
| GOP | 60 (每 2 秒一个 IDR) |
| 码率 | 2 Mbps CBR |
| 帧数 | 150 帧 (≈5 秒) |

## 前置条件

- Luckfox Pico SDK（包含 Rockit 库、MPP 库和交叉编译工具链）
- CMake ≥ 3.10
- ADB 连接到板子

## 编译

```bash
cd rv1103_mpp_min_encoder
mkdir -p build && cd build
cmake ..
make
```

## 运行

```bash
# 推送到板子
adb push build/rv1103_mpp_min_encoder /tmp/

# 运行（rkipc 可能抢占 VPU，先 kill）
adb shell "killall rkipc 2>/dev/null; chmod +x /tmp/rv1103_mpp_min_encoder; /tmp/rv1103_mpp_min_encoder"

# 拉回码流文件
adb pull /tmp/out.h264 .

# 播放验证
ffplay out.h264
```

## 编码流程

```
RK_MPI_SYS_Init()                →  系统初始化
RK_MPI_VENC_CreateChn()          →  创建编码通道 (CBR, H.264, 640x480)
RK_MPI_VENC_StartRecvFrame()     →  启动接收
RK_MPI_SYS_MmzAlloc()            →  分配 DMA 物理连续内存

┌── 编码循环 (150 帧) ──────────────────────────────────┐
│  填充 NV12 → RK_MPI_VENC_SendFrame()                 │
│  → RK_MPI_VENC_GetStream() → fwrite → ReleaseStream  │
└───────────────────────────────────────────────────────┘

RK_MPI_VENC_DestroyChn()         →  销毁编码通道
RK_MPI_SYS_Exit()                →  系统退出
```

## 项目结构

```
├── CMakeLists.txt              # CMake 构建脚本
├── CLAUDE.md                   # Rockit MPI 编码器知识库
├── rock_min_encode_demo.md     # Demo 详细文档
├── README.md                   # 本文件
├── src/
│   └── main.c                  # 编码 Demo 源码
└── test_output.h264            # 输出样例
```

## 常见问题

**Q: 输出 0 字节？**
A: `rkipc` 服务抢占了 VPU 编码通道。先 `killall rkipc`。

**Q: CreateChn 失败？**
A: 检查是否有其他进程占用 VENC 通道，检查 CMA 内存：`cat /proc/meminfo | grep Cma`。

**Q: 为什么不用 MPP 底层 API？**
A: 该 SDK 版本下 MPP 的 `mpi->encode()` 和 `mpi->encode_get_packet()` 均返回空 packet。Rockit MPI（`RK_MPI_VENC_*`）是官方推荐的上层接口，稳定可用。

## 参考

- [Luckfox Pico SDK](https://github.com/LuckfoxTECH/luckfox-pico)
- [Rockchip MPP 官方文档](https://opensource.rock-chips.com/wiki_Mpp)
