# RV1103 Rockit MPI 编码器知识库

> **用途**：RV1103/RV1106 平台 VENC 硬件编码速查手册（Rockit MPI 最高层接口）
> **平台**：Luckfox Pico (RV1103), SDK `/home/zth/RockChip/luckfox-pico`
> **头文件**：`${SDK}/media/out/include/`
> **库文件**：`${SDK}/media/out/lib/`（librockit.so + librockchip_mpp.so）

---

## 0. API 层级选择（最重要）

RV1103 SDK 存在两套编码 API，**必须用 Rockit MPI**：

| 层级 | API | 头文件 | 状态 |
|------|-----|--------|------|
| **Rockit MPI（推荐）** | `RK_MPI_VENC_*` | `rk_mpi_venc.h` | 稳定，RV1103/RV1106 首选 |
| MPP 底层 | `mpp_create / mpi->encode` | `rk_mpi.h` | **该 SDK 版本下 sync/async 均返回空 packet** |

---

## 1. 编码器完整初始化流程

```c
#include "rk_mpi_sys.h"
#include "rk_mpi_venc.h"
#include "rk_mpi_mb.h"

/* 1. 系统初始化（所有 RK_MPI_* 之前） */
RK_MPI_SYS_Init();

/* 2. 创建 VENC 通道 */
VENC_CHN_ATTR_S stChnAttr = {0};
stChnAttr.stRcAttr.enRcMode = VENC_RC_MODE_H264CBR;
stChnAttr.stRcAttr.stH264Cbr.u32BitRate = 2048;       /* 2 Mbps */
stChnAttr.stRcAttr.stH264Cbr.u32Gop = 60;              /* IDR 间隔 */
stChnAttr.stRcAttr.stH264Cbr.fr32DstFrameRateNum = 30;
stChnAttr.stRcAttr.stH264Cbr.fr32DstFrameRateDen = 1;
stChnAttr.stRcAttr.stH264Cbr.u32SrcFrameRateNum = 30;
stChnAttr.stRcAttr.stH264Cbr.u32SrcFrameRateDen = 1;

stChnAttr.stVencAttr.enType = RK_VIDEO_ID_AVC;         /* H.264 */
stChnAttr.stVencAttr.enPixelFormat = RK_FMT_YUV420SP;   /* NV12 */
stChnAttr.stVencAttr.u32Profile = H264E_PROFILE_BASELINE;
stChnAttr.stVencAttr.u32PicWidth = 640;
stChnAttr.stVencAttr.u32PicHeight = 480;
stChnAttr.stVencAttr.u32VirWidth = 640;
stChnAttr.stVencAttr.u32VirHeight = 480;
stChnAttr.stVencAttr.u32StreamBufCnt = 2;
stChnAttr.stVencAttr.u32BufSize = 640 * 480 * 3 / 2;

RK_MPI_VENC_CreateChn(0, &stChnAttr);

/* 3. 启动接收帧 */
VENC_RECV_PIC_PARAM_S stRecvParam = {0};
stRecvParam.s32RecvPicNum = -1;  /* -1 = 无限接收 */
RK_MPI_VENC_StartRecvFrame(0, &stRecvParam);

/* 4. 分配 DMA 内存 */
MB_BLK blk = NULL;
RK_MPI_SYS_MmzAlloc(&blk, "venc", NULL, frame_size);
RK_U8 *virAddr = (RK_U8 *)RK_MPI_MB_Handle2VirAddr(blk);
```

---

## 2. 编码循环

```c
VIDEO_FRAME_INFO_S stFrameInfo = {0};
VENC_STREAM_S stStream;
stStream.pstPack = malloc(sizeof(VENC_PACK_S));

/* 构造帧信息 */
stFrameInfo.stVFrame.pMbBlk = blk;           /* DMA 内存句柄 */
stFrameInfo.stVFrame.u32Width = 640;
stFrameInfo.stVFrame.u32Height = 480;
stFrameInfo.stVFrame.u32VirWidth = 640;
stFrameInfo.stVFrame.u32VirHeight = 480;
stFrameInfo.stVFrame.enPixelFormat = RK_FMT_YUV420SP;
stFrameInfo.stVFrame.enCompressMode = COMPRESS_MODE_NONE;
stFrameInfo.stVFrame.enField = VIDEO_FIELD_FRAME;

for (int i = 0; i < 150; i++) {
    stFrameInfo.stVFrame.u64PTS = i * 33333;  /* 30fps */

    /* 送帧（timeout 1000ms） */
    RK_MPI_VENC_SendFrame(0, &stFrameInfo, 1000);

    /* 取码流 */
    if (RK_MPI_VENC_GetStream(0, &stStream, 1000) == RK_SUCCESS) {
        RK_U8 *data = (RK_U8 *)RK_MPI_MB_Handle2VirAddr(stStream.pstPack->pMbBlk);
        fwrite(data + stStream.pstPack->u32Offset,
               1, stStream.pstPack->u32Len, fp);
        RK_MPI_VENC_ReleaseStream(0, &stStream);  /* 必须释放 */
    }
}
```

---

## 3. 资源释放顺序

```c
free(stStream.pstPack);
RK_MPI_VENC_StopRecvFrame(0);
RK_MPI_VENC_DestroyChn(0);
RK_MPI_SYS_MmzFree(blk);
RK_MPI_SYS_Exit();
```

---

## 4. 核心 API 速查表

### 系统层 (rk_mpi_sys.h)

| 函数 | 作用 |
|------|------|
| `RK_MPI_SYS_Init()` | 系统初始化（必须最先调用） |
| `RK_MPI_SYS_Exit()` | 系统退出（最后调用） |
| `RK_MPI_SYS_MmzAlloc(&blk, name, NULL, size)` | 分配 DMA 物理连续内存 |
| `RK_MPI_SYS_MmzFree(blk)` | 释放 DMA 内存 |

### VENC 编码层 (rk_mpi_venc.h)

| 函数 | 作用 |
|------|------|
| `RK_MPI_VENC_CreateChn(chn, &attr)` | 创建编码通道 |
| `RK_MPI_VENC_DestroyChn(chn)` | 销毁编码通道 |
| `RK_MPI_VENC_StartRecvFrame(chn, &param)` | 启动接收帧 |
| `RK_MPI_VENC_StopRecvFrame(chn)` | 停止接收帧 |
| `RK_MPI_VENC_SendFrame(chn, &frame, timeout)` | 送帧编码 |
| `RK_MPI_VENC_GetStream(chn, &stream, timeout)` | 取编码码流 |
| `RK_MPI_VENC_ReleaseStream(chn, &stream)` | 释放码流 buffer |
| `RK_MPI_VENC_RequestIDR(chn, instant)` | 强制请求 IDR 帧 |

### Media Buffer 层 (rk_mpi_mb.h)

| 函数 | 作用 |
|------|------|
| `RK_MPI_MB_Handle2VirAddr(blk)` | MB 句柄 → 用户态虚拟地址 |
| `RK_MPI_MB_Handle2PhysAddr(blk)` | MB 句柄 → 物理地址 |
| `RK_MPI_MB_Handle2Fd(blk)` | MB 句柄 → DMA fd |

---

## 5. 关键数据结构

### VENC_CHN_ATTR_S

```c
VENC_CHN_ATTR_S
├── stRcAttr (码率控制)
│   ├── enRcMode          // VENC_RC_MODE_H264CBR / H264VBR / H264FIXQP
│   └── stH264Cbr
│       ├── u32BitRate    // 目标码率 (Kbps)
│       ├── u32Gop        // IDR 间隔帧数
│       ├── fr32DstFrameRateNum / Den  // 输出帧率
│       └── u32SrcFrameRateNum / Den   // 输入帧率
└── stVencAttr (编码器属性)
    ├── enType            // RK_VIDEO_ID_AVC(H.264) / HEVC(H.265) / MJPEG
    ├── enPixelFormat     // RK_FMT_YUV420SP(NV12) / YUV420P(I420)
    ├── u32Profile        // H264E_PROFILE_BASELINE(0) / MAIN(1) / HIGH(2)
    ├── u32PicWidth/Height    // 逻辑分辨率
    ├── u32VirWidth/Height    // 虚拟分辨率（通常等于 Pic）
    ├── u32StreamBufCnt       // 码流 buffer 数量（推荐 2）
    └── u32BufSize            // 单个码流 buffer 大小
```

### VENC_STREAM_S / VENC_PACK_S

```c
VENC_STREAM_S
└── pstPack → VENC_PACK_S
    ├── pMbBlk      // 码流数据所在的 DMA 内存句柄
    ├── u32Offset   // 有效数据起始偏移
    ├── u32Len      // 有效数据字节数
    └── u64PTS      // 时间戳
```

---

## 6. NV12 内存布局

```
NV12 (YUV420SP):
Y 平面  (width × height 字节)
UV 平面 (width × height/2 字节，UV 交错)

总大小 = width × height × 3 / 2
```

---

## 7. 避坑指南

### 优先用 Rockit MPI，不用 MPP 底层
RV1103 SDK 的 MPP `mpi->encode()` / `mpi->encode_get_packet()` 在该版本下返回空 packet。**必须用 `RK_MPI_VENC_*` 接口**。

### rkipc 抢占 VPU
板子上 `rkipc` 服务会独占全部 VPU 编码通道和 CMA 内存。
调试前先 `killall rkipc`，永久禁用：`mv /etc/init.d/S50rkipc /etc/init.d/S50rkipc.bak`

### ReleaseStream 必须调用
`RK_MPI_VENC_GetStream` 成功后**必须**调用 `RK_MPI_VENC_ReleaseStream`，否则码流 buffer 泄漏。

### CMake 链接配置
```cmake
include_directories(${SDK}/media/out/include)
link_directories(${SDK}/media/out/lib)
add_definitions(-DRKAIQ)
target_link_libraries(app rockit rockchip_mpp rga pthread m stdc++)
target_link_options(app PRIVATE -Wl,-rpath-link,${SDK}/media/out/lib)
```

---

**最后更新**：2026-06-03
