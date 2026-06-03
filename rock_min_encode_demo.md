# RV1103 最小 H.264 硬件编码 Demo

## 概述

使用 Rockit MPI（`RK_MPI_VENC_*`）在 RV1103 上实现纯软件喂数据的 H.264 硬件编码 demo。无需摄像头，手动填充 NV12 彩条测试图案，编码输出 `.h264` 码流文件。

**不使用底层 MPP API**（`mpp_create/mpp_init/encode`），因为该 SDK 版本下 MPP 编码接口存在兼容性问题。

## 环境要求

- **硬件**：Luckfox Pico (RV1103) 开发板
- **SDK**：`/home/zth/RockChip/luckfox-pico`
- **工具链**：`arm-rockchip830-linux-uclibcgnueabihf-gcc`
- **连接**：USB ADB 连接到板子

## 编译

```bash
cd rv1103_mpp_min_encoder
mkdir -p build && cd build
cmake ..
make
```

编译产物：`build/rv1103_mpp_min_encoder`（ARM 32-bit ELF）

## 运行

```bash
# 推送到板子
adb push build/rv1103_mpp_min_encoder /tmp/

# 运行（如果 rkipc 抢占 VPU，先 killall rkipc）
adb shell "killall rkipc 2>/dev/null; chmod +x /tmp/rv1103_mpp_min_encoder; /tmp/rv1103_mpp_min_encoder"

# 拉回码流文件
adb pull /tmp/out.h264 .
```

## 预期输出

```
=== RV1103 Rockit VENC Demo ===
Resolution: 640x480, frames: 150
Encoding...
  encoded 30 frames
  encoded 60 frames
  encoded 90 frames
  encoded 120 frames
  encoded 150 frames
Done. 150 frames -> /tmp/out.h264
```

输出文件约 6KB（简单灰度彩条，压缩率极高）。

## 验证码流

```bash
# 本地播放
ffplay out.h264

# 或用 VLC 打开 out.h264
```

应能看到 8 条从暗到亮的灰度竖条画面。

## 程序流程

```
RK_MPI_SYS_Init()
    │
    ▼
RK_MPI_VENC_CreateChn()     ← 配置 CBR 2Mbps, H.264 Baseline, 640x480
    │
    ▼
RK_MPI_VENC_StartRecvFrame()
    │
    ▼
RK_MPI_SYS_MmzAlloc()       ← 分配 DMA 物理连续内存
    │
    ▼
fill_color_bar()             ← 填充 NV12 彩条
    │
    ▼
┌─→ RK_MPI_VENC_SendFrame()  ← 送帧
│   RK_MPI_VENC_GetStream()  ← 取 H.264 码流
│   fwrite()                 ← 写文件
│   RK_MPI_VENC_ReleaseStream()
└── (循环 150 次)
    │
    ▼
RK_MPI_VENC_StopRecvFrame()
RK_MPI_VENC_DestroyChn()
RK_MPI_SYS_MmzFree()
RK_MPI_SYS_Exit()
```

## 编码参数说明

| 参数 | 值 | 说明 |
|------|-----|------|
| 分辨率 | 640×480 | VGA，文件小、编码快 |
| 帧率 | 30fps | |
| 码率 | 2Mbps | CBR 恒定码率 |
| GOP | 60 | 每 2 秒一个 IDR 关键帧 |
| Profile | Baseline | 兼容性最好 |
| 像素格式 | NV12 | VEPU 硬件原生格式，零转换开销 |
| 编码帧数 | 150 | 5 秒视频 |

## 改为摄像头输入

将 `fill_color_bar()` 替换为 V4L2 采集的 YUV 数据即可：

```c
/* V4L2 采集 → 填充到 virAddr */
v4l2_dequeue_buffer(fd, &buf);
memcpy(virAddr, buf.m.userptr, frame_size);
v4l2_queue_buffer(fd, &buf);

/* 然后正常 SendFrame / GetStream */
```

## 常见问题

### 输出 0 字节
`rkipc` 服务抢占了 VPU。先 `killall rkipc`。

### CreateChn 失败
- 检查是否已有其他进程占用 VENC 通道
- 检查 CMA 内存是否充足：`cat /proc/meminfo | grep Cma`

### GetStream 超时
- 确认 SendFrame 返回成功
- 增大 timeout 参数
- 检查 DMA 内存是否正确填充了 NV12 数据
