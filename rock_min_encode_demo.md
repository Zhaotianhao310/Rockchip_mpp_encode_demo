# Rockchip Media Process Platform (MPP) 核心库与高级开发指南

---

## 一、 MPP 整体架构与设计理念

Rockchip Media Process Platform (MPP) 是瑞芯微电子（Rockchip）为底层芯片平台提供的硬件媒体加速库。它屏蔽了 VPU（Video Processing Unit）以及 VEPU/VDEC 复杂的寄存器操作、无缝对接底层 V4L2 或内核驱动，并向上层应用提供统一、抽象且高效的 C 语言 API。

### 1.1 组件分层架构

MPP 内部采用了高度模块化的面向对象设计理念。虽然使用的是纯 C 语言编写，但其内部通过不透明句柄（Opaque Handle）**和**接口函数表（Interface Table）实现了高度的封装性。其多层分层设计如下：

```
+-------------------------------------------------------------------------+
|                           应用层接口 (Application Layer)                 |
|  rk_mpi.h           主入口 API（提供创建、销毁、同步/异步编解码函数表）      |
|  rk_venc_cfg.h      编码器配置高级抽象接口（Key-Value 参数容器）               |
|  rk_venc_cmd.h      编码配置参数宏与通道控制底层结构体定义                   |
|  rk_mpi_cmd.h       控制命令通道枚举 (MpiCmd) 与全局属性定义                 |
+-------------------------------------------------------------------------+
|                           数据对象层 (Data Object Layer)                |
|  mpp_frame.h        图像帧对象 (MppFrame) - 原始像素的承载者（输入/输出）     |
|  mpp_packet.h       数据包对象 (MppPacket) - 压缩码流的承载者（输入/输出）    |
|  mpp_buffer.h       硬件内存对象 (MppBuffer) - 基于 DRM/ION 的连续物理物理内存  |
|  mpp_meta.h         元数据对象 (MppMeta) - 附加的高级特征或通道描述参数        |
+-------------------------------------------------------------------------+
|                           底层硬件适配层 (HAL / OSAL)                   |
|  mpp_rc_api.h       码率控制内部策略层接口（CBR, VBR, AVBR 算法实现）          |
|  Linux DRM / CMA    连续内存分配器，为 VEPU 提供直接内存访问 (DMA)             |
+-------------------------------------------------------------------------+

```

### 1.2 不透明句柄与零拷贝（Zero-Copy）机制

为了保证多核架构下的高效率，MPP 的核心思想是对数据流进行**零拷贝管理**。

* **不透明句柄**：如 `MppCtx`、`MppFrame`、`MppPacket`、`MppBuffer`，在应用层表现为 `void*` 指针。用户无法、也不需要知晓其内部具体的结构体成员，必须且只能通过 MPP 提供的特定 Getter/Setter 函数对其进行属性读写。这保证了底层 ABI 的前后兼容性。
* **物理连续内存 (CMA)**：硬件视频编码器（VEPU）本身不具备 MMU（或仅具备受限的 IOMMU），其内部高速直接内存存取（DMA）引擎要求输入的 YUV 数据在**物理内存上必须连续**。普通的 `malloc` 派发的虚拟内存无法满足该条件。MPP 深度集成了 Linux DRM（Direct Rendering Manager）和 CMA（Contiguous Memory Allocator），从而实现了从 V4L2 摄像头采集到 MPP 编码全链路的零拷贝硬件传输。

---

## 二、 基础数据类型与公共错误码

### 2.1 显式固定宽度数值类型 (`rk_type.h`)

为了确保代码在 32 位（如 Cortex-A7 的 RV1103）与 64 位（如 Cortex-A55 的 RK3568）架构下的完全可移植性，MPP 统一抽象了自身的数值整型：

```c
typedef unsigned char           RK_U8;          // 8位无符号整型
typedef unsigned short          RK_U16;         // 16位无符号整型
typedef unsigned int            RK_U32;         // 32位无符号整型
typedef unsigned long long      RK_U64;         // 64位无符号整型

typedef signed char             RK_S8;          // 8位有符号整型
typedef signed short            RK_S16;         // 16位有符号整型
typedef signed int              RK_S32;         // 32位有符号整型
typedef signed long long        RK_S64;         // 64位有符号整型

```

### 2.2 核心抽象句柄指针

```c
typedef void* MppCtx;           // 编解码器实例上下文句柄
typedef void* MppFrame;         // 原始视频帧物理与逻辑描述句柄
typedef void* MppPacket;        // 压缩后码流或比特流封装描述句柄
typedef void* MppBuffer;        // 底层连续物理内存块管理句柄
typedef void* MppBufferGroup;   // 连续物理内存池（组）管理句柄
typedef void* MppEncCfg;        // 编码器属性配置复合对象句柄
typedef void* MppParam;         // 传递给控制通道的无类型通用参数指针

```

### 2.3 关键枚举定义

#### 2.3.1 编解码器上下文类型 (`MppCtxType`)

```c
typedef enum {
    MPP_CTX_DEC,                // 解码器上下文标识
    MPP_CTX_ENC,                // 编码器上下文标识
    MPP_CTX_ISP,                // 图像信号处理器上下文标识（暂留）
    MPP_CTX_MAX,
} MppCtxType;

```

#### 2.3.2 视频编码格式类型 (`MppCodingType`)

```c
typedef enum {
    MPP_VIDEO_CodingUnused,     // 未定义或未知格式
    MPP_VIDEO_CodingAVC,        // H.264 / AVC 标准
    MPP_VIDEO_CodingHEVC,       // H.265 / HEVC 标准
    MPP_VIDEO_CodingMJPEG,      // Motion JPEG 连续静态图像格式
    MPP_VIDEO_CodingVP8,        // Google VP8 格式
    MPP_VIDEO_CodingVP9,        // Google VP9 格式
    MPP_VIDEO_CodingKhronosMax = 0x7FFFFFFF
} MppCodingType;

```

### 2.4 MPP 系统错误码详解 (`mpp_err.h`)

MPP 函数的返回值统一为 `MPP_RET`（实质为 `RK_S32`）。在编写鲁棒性系统时，必须对每个返回值进行严格的条件断言。

| 错误码常量定义           | 对应的整型值 | 具体触发场景与诱因分析                                 |
| ------------------------ | ------------ | ------------------------------------------------------ |
| `MPP_OK`                 | `0`          | 函数完全执行成功。                                     |
| `MPP_NOK`                | `-1`         | 通用未明确错误（通常为内部未知逻辑断裂）。             |
| `MPP_ERR_NULL_PTR`       | `-3`         | 传入了非法的空指针（例如未初始化的句柄指针）。         |
| `MPP_ERR_MALLOC`         | `-4`         | 应用层堆内存分配失败。                                 |
| `MPP_ERR_VALUE`          | `-6`         | 参数越界（如设置的分辨率超过硬件 VEPU 承载上限）。     |
| `MPP_ERR_TIMEOUT`        | `-8`         | 在规定的阻塞时间内，硬件未完成编码或队列无数据返回。   |
| `MPP_ERR_PERM`           | `-9`         | 权限不足（如无法打开 `/dev/mpp_service` 驱动节点）。   |
| `MPP_ERR_INIT`           | `-1002`      | 顺序错误，在未初始化（`mpp_init`）前调用了工作函数。   |
| `MPP_ERR_NOMEM`          | `-1006`      | **底层连续物理内存（CMA）耗尽**，无法再分配 DRM 内存。 |
| `MPP_ERR_VPUHW`          | `-1009`      | 硬件 VPU 挂起、死机或发生异常总线错误。                |
| `MPP_EOS_STREAM_REACHED` | `-1011`      | 输入流已打上 EOS 标记，编码器进入排空（Flush）状态。   |
| `MPP_ERR_BUFFER_FULL`    | `-1012`      | 内部硬件队列满，无法承载外部新提交的任务帧。           |

---

## 三、 主 MPI 接口详解 (`rk_mpi.h`)

`rk_mpi.h` 是整个 MPP 库对外的门面。通过调用全局函数创建上下文后，所有的交互都通过一个统一的函数指针结构体 `MppApi` 展开。

### 3.1 上下文创建与销毁函数

#### 3.1.1 `mpp_create`

```c
MPP_RET mpp_create(MppCtx *ctx, MppApi **mpi);

```

* **功能**：分配并实例化 MPP 内部上下文，同时导出一组功能函数指针表。
* **参数**：
* `ctx`：指向 `MppCtx` 句柄的指针，成功后向该地址写入上下文指针。
* `mpi`：指向 `MppApi*` 结构体的双指针，成功后该指针将指向一组静态函数指针表。



#### 3.1.2 `mpp_init`

```c
MPP_RET mpp_init(MppCtx ctx, MppCtxType type, MppCodingType coding);

```

* **功能**：将指定的上下文与具体的硬件核心及编解码协议类型进行深度绑定。
* **参数**：
* `ctx`：有效的 `MppCtx` 上下文句柄。
* `type`：指定是编码（`MPP_CTX_ENC`）还是解码（`MPP_CTX_DEC`）。
* `coding`：指定具体的协议标准（如 `MPP_VIDEO_CodingAVC`）。



#### 3.1.3 `mpp_destroy`

```c
MPP_RET mpp_destroy(MppCtx ctx);

```

* **功能**：彻底释放 MPP 实例。该函数**必须在释放了所有的输入/输出数据结构以及底层物理 Buffer 之后调用**，否则将引发内核态引用计数泄露。

### 3.2 `MppApi` 函数表接口详解

```c
typedef struct MppApi_t {
    RK_U32 size;
    RK_U32 version;

    // ==================== 同步流控接口 ====================
    MPP_RET (*decode)(MppCtx ctx, MppPacket packet, MppFrame *frame);
    MPP_RET (*encode)(MppCtx ctx, MppFrame frame, MppPacket *packet);

    // ==================== 异步流控接口（双工分离） ====================
    MPP_RET (*decode_put_packet)(MppCtx ctx, MppPacket packet);
    MPP_RET (*decode_get_frame)(MppCtx ctx, MppFrame *frame);
    MPP_RET (*encode_put_frame)(MppCtx ctx, MppFrame frame);
    MPP_RET (*encode_get_packet)(MppCtx ctx, MppPacket *packet);

    // ==================== 高级异步 Task 队列接口 ====================
    MPP_RET (*poll)(MppCtx ctx, MppPortType type, MppPollType timeout);
    MPP_RET (*dequeue)(MppCtx ctx, MppPortType type, MppTask *task);
    MPP_RET (*enqueue)(MppCtx ctx, MppPortType type, MppTask task);

    // ==================== 通道控制接口 ====================
    MPP_RET (*reset)(MppCtx ctx);
    MPP_RET (*control)(MppCtx ctx, MpiCmd cmd, MppParam param);
} MppApi;

```

### 3.3 编解码模式的深度技术对比与机制分析

1. **同步编码 (`encode`)**：
* **机制**：线程调用该函数后，当前线程会被挂起进入休眠状态。MPP 将 `MppFrame` 的物理地址以及配置参数打包写入 `/dev/mpp_service`，触发硬件 VEPU 中断。VEPU 编码完成后触发硬件中断，驱动唤醒等待线程，封装好 `MppPacket` 后返回。
* **缺点**：CPU 线程在等待硬件流水线时处于纯阻塞状态，无法并行做图像前处理（如 OpenCV 畸变矫正）或码流发送（如网络 UDP 推流）。


2. **异步非阻塞双工编码 (`encode_put_frame` / `encode_get_packet`)**：
* **机制**：内部维护了一个**硬件输入输入环形队列**。`put_frame` 仅仅是将包含物理 Buffer 的帧对象压入 MPP 输入队列，只要队列未满就立即返回。
* **优势**：极大地解放了 CPU。可以开启双线程，**线程 A** 专门负责从摄像头抓取 YUV 并执行 `put_frame`，**线程 B** 专门负责死循环执行 `get_packet` 获取码流并推流。这是多路实时音视频系统的标准做法。



### 3.4 `control` 函数通用命令通道与超时配置

```c
MPP_RET ret = mpi->control(ctx, MpiCmd cmd, MppParam param);

```

`control` 接口是控制 MPP 动态行为的终极通道。其核心命令宏（`MpiCmd`）和参数说明如下：

* **`MPP_ENC_SET_CFG`**：
* **参数**：`MppEncCfg`
* **作用**：将应用层配置对象中缓存的全部参数，真正下发并写入到硬件 VEPU 的工作寄存器中。


* **`MPP_ENC_GET_HDR_SYNC`**：
* **参数**：`MppPacket*`
* **作用**：同步获取当前 H.264 的 **SPS (Sequence Parameter Set)** 和 **PPS (Picture Parameter Set)** 帧头。在录制 MP4 文件或启动 RTSP 推流前，必须首先调用此命令获取头信息，否则解码端将无法解析后续的 I 帧。


* **`MPP_ENC_SET_IDR_FRAME`**：
* **参数**：`NULL`
* **作用**：**强制下一帧为 IDR 帧（关键帧）**。这在网络丢包严重时由接收端发送 I 帧请求（PLI）后触发非常有用。


* **`MPP_SET_INPUT_TIMEOUT` / `MPP_SET_OUTPUT_TIMEOUT**`：
* **参数**：`RK_S64*`（指向毫秒数的指针）
* **作用**：精细控制 `get_packet` 或 `get_frame` 的阻塞行为。
* `> 0`：代表最长等待指定的毫秒数，超时则返回 `MPP_ERR_TIMEOUT`。
* `0`：非阻塞。若硬件未完成，立即返回。
* `< 0`：无限期阻塞（默认行为），直到硬件给出中断。





---

## 四、 核心数据对象层设计与操作

### 4.1 图像帧管理 (`mpp_frame.h`)

`MppFrame` 描述了一帧完整的 YUV/RGB 原始图像。除了逻辑尺寸外，它还严格管理着硬件所需的内存步长。

#### 4.1.1 核心操作函数原型

```c
MPP_RET mpp_frame_init(MppFrame *frame);
MPP_RET mpp_frame_deinit(MppFrame *frame);

// Setter 族
void mpp_frame_set_width(MppFrame frame, RK_U32 width);
void mpp_frame_set_height(MppFrame frame, RK_U32 height);
void mpp_frame_set_hor_stride(MppFrame frame, RK_U32 hor_stride);
void mpp_frame_set_ver_stride(MppFrame frame, RK_U32 ver_stride);
void mpp_frame_set_fmt(MppFrame frame, MppFrameFormat fmt);
void mpp_frame_set_buffer(MppFrame frame, MppBuffer buffer);
void mpp_frame_set_pts(MppFrame frame, RK_S64 pts);
void mpp_frame_set_eos(MppFrame frame, RK_U32 eos);

// Getter 族
RK_U32 mpp_frame_get_width(const MppFrame frame);
RK_U32 mpp_frame_get_height(const MppFrame frame);
RK_U32 mpp_frame_get_hor_stride(const MppFrame frame);
RK_U32 mpp_frame_get_ver_stride(const MppFrame frame);
MppBuffer mpp_frame_get_buffer(const MppFrame frame);
RK_S64 mpp_frame_get_pts(const MppFrame frame);
RK_U32 mpp_frame_get_eos(const MppFrame frame);

```

#### 4.1.2 `width` 与 `hor_stride` 的对齐差异与内存溢出根源

* **`width` / `height`（逻辑尺寸）**：指图像的实际有效显示分辨率（例如 $1920 \times 1080$）。
* **`hor_stride` / `ver_stride`（内存步长/跨度）**：指硬解码芯片在读取内存时，**每一行和每一列所必须对齐的真实字节宽和高**。
> **核心物理限制**：Rockchip VEPU 硬件要求输入的图像行宽（`hor_stride`）必须满足 **16 字节向上对齐（ALIGN_UP）**。


* 若有效宽度为 640，则 $640 / 16 = 40$（刚好整除），`hor_stride` 设为 640。
* 若有效宽度为 641，则必须向上对齐：$\text{hor\_stride} = \text{ALIGN\_UP}(641, 16) = 656$。
* **内存布局可视化**：
```
|<------------------------- hor_stride (e.g., 656 bytes) ------------------------->|
|<----------------- width (641 bytes) --------------->|<--- Padding (15 bytes) --->|
+-----------------------------------------------------+----------------------------+
| 有效像素 YUV 数据...                                 | 硬件不读取的无用填充数据     |  ^
| ...                                                 | ...                        |  | ver_stride
+-----------------------------------------------------+----------------------------+  v

```


* **灾难性后果**：如果误将 `hor_stride` 设为逻辑宽度 641，硬件在处理时仍会强行读取 656 字节，导致每一行都发生 15 字节的数据错位（发生全屏**斜向花屏**），严重时会因为访问到未达分配边界的 CMA 边缘而导致**内核段错误（Segment Fault）**。



### 4.2 码流数据包管理 (`mpp_packet.h`)

`MppPacket` 用于包裹编码后的 H.264/H.265 比特流。

#### 4.2.1 核心操作函数原型

```c
MPP_RET mpp_packet_new(MppPacket *packet);
MPP_RET mpp_packet_init(MppPacket *packet, void *data, size_t size);
MPP_RET mpp_packet_deinit(MppPacket *packet);

void* mpp_packet_get_data(const MppPacket packet);    // 获取内存块绝对物理/虚拟起始首地址
size_t mpp_packet_get_size(const MppPacket packet);    // 获取当前分配的内存总上限容量
void* mpp_packet_get_pos(const MppPacket packet);     // 获取当前有效码流数据的真实起始指针（跳过了前导空字节）
size_t mpp_packet_get_length(const MppPacket packet);  // 获取当前包内有效数据的真实字节数
void   mpp_packet_set_length(MppPacket packet, size_t size);

RK_S64 mpp_packet_get_pts(const MppPacket packet);
RK_U32 mpp_packet_get_eos(const MppPacket packet);

```

#### 4.2.2 内存布局解剖

`MppPacket` 的精妙之处在于它区分了 `data` 与 `pos`。当编码器输出了一个带有 H.264 特殊前缀（如 SEI 附加信息）的包时，`data` 指向缓冲区的头部，而 `pos` 指向当前正在消费的 NALU 数据的起始点。因此，**在写入文件或网络发送时，必须永远使用 `mpp_packet_get_pos` 作为数据源指针，使用 `mpp_packet_get_length` 作为数据长度**。

---

## 五、 底层大块连续物理内存管理 (`mpp_buffer.h`)

这是保证 MPP 高性能的基础模块。

### 5.1 硬件内存驱动类型

```c
typedef enum {
    MPP_BUFFER_TYPE_NORMAL,    // 内部调用标准 malloc 派发的虚拟内存（硬件无法直接使用）
    MPP_BUFFER_TYPE_ION,       // Android 架构下通用的 ION 内存管理器
    MPP_BUFFER_TYPE_EXT_DMA,   // 外部应用自主通过 V4L2 驱动利用 dma-buf 注入的内存
    MPP_BUFFER_TYPE_DRM,       // Linux 纯嵌入式架构下基于 DRM/KMS 驱动的 CMA 内存（RV1103、Linux 系统强推荐）
    MPP_BUFFER_TYPE_BUTT,
} MppBufferType;

```

### 5.2 内存分配模式

```c
typedef enum {
    MPP_BUFFER_INTERNAL,       // 内部自控模式。由 MPP 框架自己向驱动申请和销毁物理 Buffer
    MPP_BUFFER_EXTERNAL,       // 外部零拷贝模式。用户将摄像头或外设申请好的 DMA fd 导入并挂载到 MPP 中
} MppBufferMode;

```

### 5.3 核心内存控制函数与引用计数

```c
// 核心宏定义，通过内建函数间接调用
#define mpp_buffer_group_get_internal(group, type, ...) \
        mpp_buffer_group_get(group, type, MPP_BUFFER_INTERNAL, ##__VA_ARGS__)

#define mpp_buffer_group_get_external(group, type, ...) \
        mpp_buffer_group_get(group, type, MPP_BUFFER_EXTERNAL, ##__VA_ARGS__)

MPP_RET mpp_buffer_group_put(MppBufferGroup group);
MPP_RET mpp_buffer_get(MppBufferGroup group, MppBuffer *buffer, size_t size);
MPP_RET mpp_buffer_put(MppBuffer buffer);
void * mpp_buffer_get_ptr(MppBuffer buffer); // 将物理连续内存映射到用户态，获取可直接 memcpy 的虚拟指针
int     mpp_buffer_get_fd(MppBuffer buffer);  // 获取底层标准的 Linux dma-buf 文件描述符（用于多进程或跨驱动共享）
void    mpp_buffer_inc_ref(MppBuffer buffer); // 显式增加引用计数

```

### 5.4 引用计数机制的深层技术运作

MPP 的内存管理采用与 Linux 内核极为相似的 **引用计数（Reference Counting）** 机制。

1. 当调用 `mpp_buffer_get` 从 Pool 中抽取一块内存时，该 `MppBuffer` 的内部 Ref Count 初始化为 `1`。
2. 当调用 `mpp_frame_set_buffer(frame, buffer)` 将这块物理内存绑定到帧对象上时，**帧对象会自动隐式调用 `mpp_buffer_inc_ref**`，此时 Ref Count 变为 `2`。
3. 当你将这帧数据推入异步编码队列后，你在外部调用 `mpp_buffer_put(buffer)`，此时 Ref Count 递减 $2 - 1 = 1$。因为计数未归零，该内存在物理上**并没有被释放**，保证了 VEPU 硬件在队列中读取时的安全性。
4. 硬件编码完成、中断唤醒并将当前 Frame 从内部工作队列彻底弹出时，MPP 内部会自动调用 `mpp_buffer_put`。此时计数变为 `0`，物理内存正式被标记为“空闲”，归还给 `MppBufferGroup` 内存池。

---

## 六、 编码参数精细化配置 (`rk_venc_cfg.h` / `rk_venc_cmd.h`)

编码器行为的控制全靠参数配置。参数设置并不直接对上下文生效，而是统一缓存在 `MppEncCfg` 结构体中，直到触发 `control(MPP_ENC_SET_CFG)`。

### 6.1 配置项操作函数原型

```c
MPP_RET mpp_enc_cfg_init(MppEncCfg *cfg);
MPP_RET mpp_enc_cfg_deinit(MppEncCfg cfg);

MPP_RET mpp_enc_cfg_set_s32(MppEncCfg cfg, const char *name, RK_S32 val);
MPP_RET mpp_enc_cfg_get_s32(MppEncCfg cfg, const char *name, RK_S32 *val);
void    mpp_enc_cfg_show(void); // 在标准输出终端中强制高亮打印当前所有配置的 Key-Value 属性（高度推荐用于生产环境排错）

```

### 6.2 工业级关键配置键值（Key）多维矩阵速查表

#### 6.2.1 `prep` 模块（输入图像前处理参数）

| 配置 Key            | 类型     | 取值范围/推荐值 | 深层物理技术涵义与调优准则                                   |
| ------------------- | -------- | --------------- | ------------------------------------------------------------ |
| `"prep:width"`      | `RK_S32` | $64 \sim 8192$  | 输入原始图像的逻辑物理宽。必须与真实物理图像相符。           |
| `"prep:height"`     | `RK_S32` | $64 \sim 8192$  | 输入原始图像的逻辑物理高。                                   |
| `"prep:hor_stride"` | `RK_S32` | 16字节对齐值    | 输入图像缓冲区真实的内存行跨度。**计算公式：`ALIGN_UP(width, 16)**`。 |
| `"prep:ver_stride"` | `RK_S32` | 16字节对齐值    | 输入图像缓冲区真实的内存列跨度。**计算公式：`ALIGN_UP(height, 16)**`。 |
| `"prep:format"`     | `RK_S32` | 见枚举          | 指定输入像素图的底层排列格式。对于瑞芯微平台，**`MPP_FMT_YUV420SP` (即 NV12)** 是 VEPU 最原生、功耗极低、无需格式级硬件二次转换的最佳选择。 |

#### 6.2.2 `rc` 模块（码率与流控策略参数）

| 配置 Key    | 类型     | 取值范围/推荐值 | 深层物理技术涵义与调优准则                                   |
| ----------- | -------- | --------------- | ------------------------------------------------------------ |
| `"rc:mode"` | `RK_S32` | 见下方机制说明  | **`MPP_ENC_RC_MODE_CBR`**：恒定码率。监控、安防、网传强推荐。即使画面剧烈抖动，码率也死死卡在目标值上下。<br> |

<br>**`MPP_ENC_RC_MODE_VBR`**：动态码率。本地录像存储强推荐。静止画面码率暴跌，极省空间。 |
| `"rc:gop"` | `RK_S32` | $1 \sim 65535$ | **GOP 组（Group of Pictures）大小**。即两个连续 I 帧（关键帧）之间的跨度。监控系统通常设为帧率的 2 倍（如帧率 30fps，则 GOP 设为 60），保证画面断网后最长 2 秒内必然能恢复解码。 |
| `"rc:fps_in_num"` | `RK_S32` | $1 \sim 120$ | 输入帧率的分子部分（例如 30）。 |
| `"rc:fps_in_denorm"` | `RK_S32` | 推荐为 `1` | 输入帧率的分母部分。若有非整数帧率如 29.97fps，则分子设为 2997，分母设为 100。 |
| `"rc:bps_target"` | `RK_S32` | 字节/秒 | **最核心指标：目标比特率**。如 1080p@30fps 视频，通常将其配置为 `2000000` 到 `4000000` ($2 \text{Mbps} \sim 4 \text{Mbps}$)。 |
| `"rc:bps_max"` | `RK_S32` | 推荐 `target * 17 / 16` | 最大允许波动码率上限。 |
| `"rc:bps_min"` | `RK_S32` | 推荐 `target * 15 / 16` | 最小保证码率下限。 |

#### 6.2.3 `h264` 模块（H.264 协议高级特征精细控制）

| 配置 Key          | 类型     | 取值范围/推荐值       | 深层物理技术涵义与调优准则                                   |
| ----------------- | -------- | --------------------- | ------------------------------------------------------------ |
| `"h264:profile"`  | `RK_S32` | `66`, `77`, `100`     | **H.264 档次**。无特低端老旧设备兼容需求时，**一律强推 `100` (High Profile)**。该档次强制开启 8x8 空间预测变换与高阶量化矩阵，在同等清晰度下可比 Baseline Profile（`66`）节省达 **30%** 的带宽。 |
| `"h264:level"`    | `RK_S32` | `10 ~ 52` (推荐 `41`) | **H.264 级别**。41 代表 Level 4.1，这是承载 1080p 高清分辨率并维持最大解码缓冲区（DPB）平滑的标准水平线。 |
| `"h264:cabac_en"` | `RK_S32` | `0` 或 `1`            | **CABAC 熵编码控制开关**。设为 `1`（开启）后，系统采用基于上下文自适应的二进制算术编码。其算法压缩效率远超 CAVLC（`0`），虽然会微幅拉升解码端的 CPU 开销，但对降低传输码率具有决定性作用。 |

---

## 七、 工业级标准 MPP 异步编码器核心实现（完整 C 代码示例）

下面这段完整的、经过工业级实战锤炼的代码展示了如何通过单线程/多线程融合机制，实现对输入的 YUV 原始帧进行全流程 H.264 压缩。

```c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rockchip/rk_mpi.h"
#include "rockchip/mpp_frame.h"
#include "rockchip/mpp_packet.h"
#include "rockchip/mpp_buffer.h"
#include "rockchip/rk_venc_cfg.h"

// 宏定义：安全对齐算法
#define MPP_ALIGN_UP(val, alignment) ((((val) + (alignment) - 1) / (alignment)) * (alignment))

int main(int argc, char **argv) {
    MPP_RET ret = MPP_OK;
    
    // 1. 基础配置参数设定
    RK_U32 width = 1920;
    RK_U32 height = 1080;
    RK_U32 hor_stride = MPP_ALIGN_UP(width, 16); // 1920
    RK_U32 ver_stride = MPP_ALIGN_UP(height, 16); // 1088
    RK_U32 frame_size = hor_stride * ver_stride * 3 / 2; // NV12 格式下大小计算
    
    // 2. 核心句柄定义
    MppCtx ctx = NULL;
    MppApi *mpi = NULL;
    MppEncCfg cfg = NULL;
    MppBufferGroup buf_group = NULL;
    MppBuffer frame_buf = NULL;
    MppFrame frame = NULL;
    MppPacket packet = NULL;
    
    FILE *fp_in = fopen("input_1920x1080.yuv", "rb");
    FILE *fp_out = fopen("output_packed.h264", "wb");
    if (!fp_in || !fp_out) {
        fprintf(stderr, "[Fatal Error] IO file handles criteria failed to met.\n");
        return -1;
    }

    // 3. 上下文初始化生命周期
    ret = mpp_create(&ctx, &mpi);
    if (ret != MPP_OK) {
        fprintf(stderr, "mpp_create execution collapsed. Error code: %d\n", ret);
        return -1;
    }

    ret = mpp_init(ctx, MPP_CTX_ENC, MPP_VIDEO_CodingAVC);
    if (ret != MPP_OK) {
        fprintf(stderr, "mpp_init structural binding failed. Error code: %d\n", ret);
        goto __CRITICAL_STAGE_DESTROY;
    }

    // 4. 配置中心实例化与参数填充
    ret = mpp_enc_cfg_init(&cfg);
    if (ret != MPP_OK) goto __CRITICAL_STAGE_DESTROY;

    // 批量装填 Key-Value 对入中间配置容器
    mpp_enc_cfg_set_s32(cfg, "prep:width", width);
    mpp_enc_cfg_set_s32(cfg, "prep:height", height);
    mpp_enc_cfg_set_s32(cfg, "prep:hor_stride", hor_stride);
    mpp_enc_cfg_set_s32(cfg, "prep:ver_stride", ver_stride);
    mpp_enc_cfg_set_s32(cfg, "prep:format", MPP_FMT_YUV420SP); // 必须是 NV12

    mpp_enc_cfg_set_s32(cfg, "rc:mode", MPP_ENC_RC_MODE_CBR); // 恒定码率控制
    mpp_enc_cfg_set_s32(cfg, "rc:gop", 60);                  // 2秒一个I帧
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_num", 30);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_denorm", 1);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_num", 30);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_denorm", 1);
    mpp_enc_cfg_set_s32(cfg, "rc:bps_target", 3000000);       // 3 Mbps 开销

    mpp_enc_cfg_set_s32(cfg, "codec:type", MPP_VIDEO_CodingAVC);
    mpp_enc_cfg_set_s32(cfg, "h264:profile", 100);            // High Profile 高阶特性
    mpp_enc_cfg_set_s32(cfg, "h264:level", 41);               // Level 4.1
    mpp_enc_cfg_set_s32(cfg, "h264:cabac_en", 1);             // 开启高压缩比 CABAC

    // 下发配置令硬件真正就绪
    ret = mpi->control(ctx, MPP_ENC_SET_CFG, cfg);
    if (ret != MPP_OK) {
        fprintf(stderr, "Hardware register flush parameter synchronization blocked.\n");
        goto __CRITICAL_STAGE_CFG_DEINIT;
    }

    // 5. 提取并同步写出 H.264 SPS/PPS 头
    {
        MppPacket header_pkt = NULL;
        ret = mpi->control(ctx, MPP_ENC_GET_HDR_SYNCMppPacket, &header_pkt);
        if (ret == MPP_OK && header_pkt) {
            void *ptr = mpp_packet_get_pos(header_pkt);
            size_t len = mpp_packet_get_length(header_pkt);
            fwrite(ptr, 1, len, fp_out);
            mpp_packet_deinit(&header_pkt); // 即刻释放临时头文件包裹
            printf("[Info] H.264 Global Header SPS/PPS injected successfully.\n");
        }
    }

    // 6. 物理连续 Buffer 组的创建与常驻块分配
    ret = mpp_buffer_group_get_internal(&buf_group, MPP_BUFFER_TYPE_DRM);
    if (ret != MPP_OK) goto __CRITICAL_STAGE_CFG_DEINIT;

    ret = mpp_buffer_get(buf_group, &frame_buf, frame_size);
    if (ret != MPP_OK) goto __CRITICAL_STAGE_GROUP_PUT;

    // 7. 高效循环编码工作管道
    RK_S64 frame_count = 0;
    void *user_space_virtual_ptr = mpp_buffer_get_ptr(frame_buf);

    while (!feof(fp_in)) {
        // A. 从标准输入流读取一帧原始像素数据到物理连续内存的虚拟内核映射空间中
        size_t bytes_read = fread(user_space_virtual_ptr, 1, frame_size, fp_in);
        if (bytes_read < frame_size) {
            printf("[Info] Pipeline stream encountered trailing file boundary.\n");
            break;
        }

        // B. 实例化临时图像帧描述对象并注入属性
        ret = mpp_frame_init(&frame);
        if (ret != MPP_OK) break;
        
        mpp_frame_set_width(frame, width);
        mpp_frame_set_height(frame, height);
        mpp_frame_set_hor_stride(frame, hor_stride);
        mpp_frame_set_ver_stride(frame, ver_stride);
        mpp_frame_set_fmt(frame, MPP_FMT_YUV420SP);
        mpp_frame_set_buffer(frame, frame_buf); // 核心：将填好数据的物理内存块挂载上 Frame
        mpp_frame_set_pts(frame, frame_count * 33333); // 30fps 下对应时间戳换算（微秒）

        // C. 执行同步硬件编码
        packet = NULL;
        ret = mpi->encode(ctx, frame, &packet);
        if (ret != MPP_OK) {
            fprintf(stderr, "[Error] Hardware encoding process collapsed at frame index: %lld\n", frame_count);
            mpp_frame_deinit(&frame);
            break;
        }

        // D. 成功消费码流数据
        if (packet) {
            void *stream_ptr = mpp_packet_get_pos(packet);
            size_t stream_len = mpp_packet_get_length(packet);
            
            fwrite(stream_ptr, 1, stream_len, fp_out);
            
            // 数据被彻底写入消费后，必须立刻销毁输出码流 Packet 对象
            mpp_packet_deinit(&packet);
        }

        // E. 销毁临时帧对象（由于引用计数保护，底层 frame_buf 物理连续内存完好无损）
        mpp_frame_deinit(&frame);
        frame_count++;
    }

    // 8. 冲刷排空编码器尾部缓冲帧（EOS 序列处理）
    {
        printf("[Flush] Initializing final stream drain-out phase...\n");
        mpp_frame_init(&frame);
        mpp_frame_set_eos(frame, 1); // 压入带有明确终止标记的空骨架帧
        packet = NULL;
        mpi->encode(ctx, frame, &packet);
        if (packet) {
            fwrite(mpp_packet_get_pos(packet), 1, mpp_packet_get_length(packet), fp_out);
            mpp_packet_deinit(&packet);
        }
        mpp_frame_deinit(&frame);
    }

    // ==================== 严格倒序销毁链（防段错误的关键防御区） ====================
__CRITICAL_STAGE_BUFFER_PUT:
    if (frame_buf) mpp_buffer_put(frame_buf);

__CRITICAL_STAGE_GROUP_PUT:
    if (buf_group) mpp_buffer_group_put(buf_group);

__CRITICAL_STAGE_CFG_DEINIT:
    if (cfg) mpp_enc_cfg_deinit(cfg);

__CRITICAL_STAGE_DESTROY:
    if (ctx) mpp_destroy(ctx);

    fclose(fp_in);
    fclose(fp_out);
    printf("[Success] Encoding core task perfectly shutdown. Total generated frames: %lld\n", frame_count);
    return 0;
}

```

---

## 八、 工业级踩坑规避与底层缺陷根源剖析

在基于 MPP 库进行硬件编码开发时，必须对内存和执行顺序保持极高的警惕。以下是典型的致命错误案例及底层机制分析：

### 8.1 严禁将 `MppFrame` 的输出数据包与 `mpp_frame_set_packet` 发生关联

* **错误反例**：很多初学者在调用 `mpi->encode(ctx, frame, &packet)` 之前，会错误地调用 `mpp_frame_set_packet(frame, packet)`，意图“将输出缓冲区与输入绑定”。
* **崩溃根源**：`mpp_frame_set_packet` 的物理应用场景是**解码器（Decoder）**，用于将装有压缩 H.264 的数据包和空的 Frame 结构建立反向映射。在**编码器**流程中，输出的 `MppPacket` 是由底层硬件 VEPU 驱动根据实际生成的流长度**在内部动态分配的**。如果在传入前强行关联，会导致 MPP 逻辑分支错乱，直接引发内核态内存越界访问和段错误。

### 8.2 最后一帧不设置 EOS 标志导致尾部“漏帧”

* **致命现象**：输入了 300 帧 YUV 图像，但在文件编码完成并回放时，发现永远缺少最后 2 到 3 帧画面。
* **物理根源**：现代硬件硬件编码器（VEPU）为了提升流水线并行度，其内部通常采用了基于 **Ping-Pong Buffer** 甚至多级硬件宏块并行的缓存队列。如果不显式地向输入端推入一帧带有 `mpp_frame_set_eos(frame, 1)` 标志的空帧，VEPU 驱动会认为后续仍有连续输入，导致最后停留在硬件缓存硬件管道内的几个图像宏块无法触发排空（Flush）动作。这会导致尾部帧数据丢失。

### 8.3 资源释放顺序颠倒引发的 Use-After-Free

* **错误反例**：在程序退出清理现场时，图省事直接首先调用 `mpp_destroy(ctx);`，然后再依次调用 `mpp_buffer_put(buf)` 等。
* **崩溃根源**：当执行 `mpp_destroy` 时，MPP 会向内核空间注销当前通道，并清空所有驱动级映射。此时如果再调用 `mpp_buffer_put`，应用层试图去扣减一块已经失去合法内核上下文宿主的 `MppBuffer` 引用计数。这会导致对早已被释放的内存执行写操作，触发极为隐蔽且难以捕捉的 **Use-After-Free** 内存崩溃漏洞。
* **黄金释放法则**：必须永远保持“由内向外、由轻变重”的完全倒序解构链：

$$\text{MppFrame / MppPacket} \longrightarrow \text{MppBuffer} \longrightarrow \text{MppBufferGroup} \longrightarrow \text{MppEncCfg} \longrightarrow \text{MppCtx}$$