/*
 * ================================================================
 *  RV1103 瑞芯微 MPP 最小 H.264 编码 Demo
 * ================================================================
 *
 *  本程序演示如何使用瑞芯微 MPP (Media Process Platform) 库
 *  将一帧帧的 NV12 原始图像数据编码成 H.264 压缩码流。
 *
 *  什么是 MPP？
 *    MPP 是 Rockchip 芯片内置的硬件编解码加速库。
 *    它封装了底层的 VEPU（视频编码处理单元）硬件，
 *    让你不需要直接操作寄存器，只需要调用几个 API 就能完成编解码。
 *
 *  什么是 NV12？
 *    NV12 是一种 YUV 图像格式，摄像头和显示器都认识它。
 *    它把图像分成两部分存储在内存中：
 *      [Y 平面]   每个像素 1 字节亮度，总共 width × height 字节
 *      [UV 平面]  每 2×2 像素共享 1 对 UV 色度，总共 width × height/2 字节
 *    总大小 = width × height × 3/2 字节
 *
 *  什么是 H.264？
 *    H.264 (又叫 AVC) 是目前最通用的视频压缩标准。
 *    它能把原始图像压缩到原来大小的 1/50 ~ 1/100，
 *    同时人眼看不出明显画质下降。
 *    监控摄像头、手机视频、网络直播都在用它。
 *
 *  程序流程概览：
 *    1. 创建 MPP 编码器
 *    2. 配置编码参数（分辨率、帧率、码率、编码格式等）
 *    3. 分配硬件 buffer
 *    4. 循环：生成 NV12 测试图案 → 送入编码器 → 取出 H.264 码流 → 写文件
 *    5. 释放资源
 *
 *  输出文件：/tmp/out.h264
 *  可以用 ffplay /tmp/out.h264 或 VLC 播放验证。
 *
 * ================================================================
 */

/* ----------------------------------------------------------------
 *  第一部分：标准 C 库头文件
 * ----------------------------------------------------------------
 *  这些是 C 语言标准库的头文件，提供基本的输入输出、内存操作等功能。
 */
#include <stdio.h>      /* printf, fopen, fwrite, fclose 等文件/控制台 I/O */
#include <stdlib.h>     /* malloc, free, atoi 等通用工具函数 */
#include <string.h>     /* memset, memcpy 等内存操作函数 */
#include <unistd.h>     /* usleep (微秒级休眠) 等 POSIX 系统调用 */

/* ----------------------------------------------------------------
 *  第二部分：MPP 头文件
 * ----------------------------------------------------------------
 *  MPP 库的头文件，每个文件负责一个功能模块：
 *
 *  rk_mpi.h       - 主 API 入口。提供 mpp_create/mpp_init/mpp_destroy 等
 *                    核心函数，以及 MppApi 函数表（encode/decode/control）。
 *                    这是必须包含的第一个 MPP 头文件。
 *
 *  mpp_frame.h    - MppFrame 对象的操作函数。
 *                    MppFrame 代表"一帧图像"，是编码器的输入。
 *                    提供 mpp_frame_init/set_width/set_buffer 等函数。
 *
 *  mpp_packet.h   - MppPacket 对象的操作函数。
 *                    MppPacket 代表"一包码流数据"，是编码器的输出。
 *                    提供 mpp_packet_get_pos/get_length 等函数。
 *
 *  mpp_buffer.h   - 硬件可访问的内存管理函数。
 *                    编码器硬件通过 DMA 直接读写内存，
 *                    所以不能用普通的 malloc，必须用 MPP 提供的 buffer。
 *                    RV1103 使用 DRM (Direct Rendering Manager) 类型的 buffer。
 *
 *  mpp_err.h      - 错误码定义。比如 MPP_OK=0 表示成功，负数表示失败。
 */
#include "rk_mpi.h"
#include "mpp_frame.h"
#include "mpp_packet.h"
#include "mpp_buffer.h"
#include "mpp_err.h"

/* ================================================================
 *  第三部分：编码参数宏定义
 * ================================================================
 *
 *  这些参数控制编码器的行为。在真实项目中，
 *  通常从配置文件或命令行参数读取，这里为了简单直接用宏。
 */

/*
 * WIDTH / HEIGHT — 编码分辨率
 *
 * 摄像头采集的图像通常是 640×480、1280×720、1920×1080 等。
 * 这里用 640×480 (VGA) 做演示，文件小、编码快。
 * 如果你要做高清编码，改成 1920×1080 即可。
 */
#define WIDTH        640
#define HEIGHT       480

/*
 * FPS — 帧率 (Frames Per Second)
 *
 * 每秒编码多少帧图像。人眼觉得 24fps 以上就算流畅。
 * 常用值：25（PAL 制式）、30（NTSC 制式）、60（高帧率）。
 * 帧率会影响码率控制：fps 越高，每帧分配的 bits 越少。
 */
#define FPS          30

/*
 * GOP — Group of Pictures (图像组)
 *
 * 每隔多少帧插入一个 IDR 帧（关键帧）。
 * IDR 帧是独立可解码的帧（I 帧），不依赖其他帧。
 * GOP 越大，压缩率越高（更多帧可以参考前面的帧），
 * 但 GOP 越大，seek/拖动时定位越慢，错误恢复也越慢。
 *
 * 经验值：
 *   监控摄像头：GOP = FPS × 2（即 2 秒一个 IDR）
 *   视频会议：  GOP = FPS × 2 ~ 4
 *   直播推流：  GOP = FPS × 1 ~ 2
 */
#define GOP          60

/*
 * BPS — 码率 (Bits Per Second)
 *
 * 编码器每秒输出的目标比特数。码率越高画质越好，文件也越大。
 * 这里设为 1Mbps = 1024×1024 bps，对 640×480 够用。
 *
 * 常用参考值：
 *   640×480@30fps  : 0.5 ~ 2 Mbps
 *   1280×720@30fps : 2 ~ 4 Mbps
 *   1920×1080@30fps: 4 ~ 8 Mbps
 */
#define BPS          (1024 * 1024)   /* 1 Mbps */

/*
 * FRAME_COUNT — 编码帧数
 *
 * 程序编码多少帧后停止。30fps 下 150 帧 = 5 秒视频。
 * 设为 -1 可以无限编码（在真实监控场景中常用）。
 */
#define FRAME_COUNT  150

/* ----------------------------------------------------------------
 *  对齐宏
 * ----------------------------------------------------------------
 *
 * ALIGN_UP(x, a) 把 x 向上取整到 a 的倍数。
 *
 * 为什么需要对齐？
 *   RV1103 的 VEPU 硬件按 16 字节粒度读取像素行。
 *   如果每行只有 641 字节，硬件会多读 15 字节到下一行的开头，
 *   导致图像花屏或崩溃。所以内存每行宽度必须是 16 的倍数。
 *
 *   这个"每行实际占用的内存字节数"叫做 stride（步长）。
 *   通常 stride >= width，多出来的部分是 padding（填充），不用管它。
 *
 * 示例：
 *   ALIGN_UP(640, 16) = 640  （640 正好是 16 的倍数，不变）
 *   ALIGN_UP(641, 16) = 656  （641 向上取到 656 = 41×16）
 *
 * 位运算原理：
 *   (641 + 16 - 1) & ~(16 - 1)
 *   = 656 & ~15
 *   = 656 & 0xFFFFFFF0
 *   = 656
 */
#define ALIGN_UP(x, a)  (((x) + (a) - 1) & ~((a) - 1))


/* ================================================================
 *  第四部分：测试图案生成函数
 * ================================================================ */

/*
 * fill_nv12_bars — 在 NV12 buffer 中填充 8 色彩条测试图案
 *
 * @buf         NV12 buffer 的起始地址（由 mpp_buffer_get_ptr 获取）
 * @width       图像逻辑宽度（像素）
 * @height      图像逻辑高度（像素）
 * @hor_stride  内存中每行实际字节数（>= width，16 对齐）
 * @ver_stride  内存中实际行数（>= height，16 对齐）
 *
 * ────────────────────────────────────────────────
 * NV12 内存布局详解：
 *
 * 整块内存 = Y 平面 + UV 平面，连续存放：
 *
 * ┌───────────────────────────────────────────────┐
 * │  Y 平面                                       │
 * │  每个像素 1 字节，表示亮度 (0=全黑, 255=全白)   │
 * │  共有 ver_stride 行，每行 hor_stride 字节       │
 * │  有效数据只占前 height 行、每行前 width 字节     │
 * │  剩下的是 padding，编码器会忽略                  │
 * ├───────────────────────────────────────────────┤
 * │  UV 平面                                      │
 * │  起始地址 = buf + hor_stride × ver_stride      │
 * │  U 和 V 交替存放: [U0 V0] [U1 V1] [U2 V2] ... │
 * │  每 2×2 像素共享 1 对 UV（因为 4:2:0 下采样）   │
 * │  所以 UV 平面只有 Y 平面的一半高度               │
 * └───────────────────────────────────────────────┘
 *
 * 8 色彩条（标准 SMPTE 彩条）：
 *
 *  颜色    Y (亮度)  U (蓝色色度)  V (红色色度)
 *  白       76        128           128         ← 无色度 = 白/灰/黑
 *  黄      225         16           146
 *  青      149        166            16
 *  绿      107         54            34
 *  紫       29        202           222
 *  红       63         90           240
 *  蓝       41        240           110
 *  黑       16        128           128         ← 无色度 = 黑
 *
 * 小知识：Y=128, U=128, V=128 是中灰色（因为 128 是色度的中间值）。
 *         Y=0 是纯黑，Y=255 是纯白。
 *         U/V 偏离 128 越多，颜色越鲜艳。
 */
static void fill_nv12_bars(unsigned char *buf,
                           int width, int height,
                           int hor_stride, int ver_stride)
{
    /*
     * bar_w = 每条彩条的宽度（像素）
     * 640 / 8 = 80 像素/条
     */
    int bar_w = width / 8;

    /*
     * ── 填充 Y 平面 ──
     *
     * Y 平面紧跟在 buf 的最开头。
     * 第 y 行的起始地址 = buf + y × hor_stride
     * 注意：这里用 hor_stride 而不是 width，因为内存中每行占 hor_stride 字节。
     *
     * x / bar_w 算出当前像素属于第几条彩条（0~7），
     * 然后用 switch 给出对应的 Y 亮度值。
     */
    for (int y = 0; y < height; y++) {
        unsigned char *row = buf + y * hor_stride;  /* 第 y 行的起始地址 */
        for (int x = 0; x < width; x++) {
            switch (x / bar_w) {
            case 0: row[x] = 76;  break;  /* 白色：Y=76  (H.264 标准里白色 Y 不是 255) */
            case 1: row[x] = 225; break;  /* 黄色：Y=225 */
            case 2: row[x] = 149; break;  /* 青色：Y=149 */
            case 3: row[x] = 107; break;  /* 绿色：Y=107 */
            case 4: row[x] = 29;  break;  /* 紫色：Y=29  */
            case 5: row[x] = 63;  break;  /* 红色：Y=63  */
            case 6: row[x] = 41;  break;  /* 蓝色：Y=41  */
            case 7: row[x] = 16;  break;  /* 黑色：Y=16  */
            default: break;               /* 不会走到这里 */
            }
        }
    }

    /*
     * ── 填充 UV 平面 ──
     *
     * UV 平面紧跟在 Y 平面后面。
     * Y 平面大小 = hor_stride × ver_stride 字节
     * 所以 UV 平面的起始地址 = buf + hor_stride × ver_stride
     *
     * UV 平面只有 height/2 行（因为 4:2:0 下采样，色度只有亮度的一半高度）。
     * 每行仍然是 hor_stride 字节宽。
     *
     * 每次处理 2 个字节 (U 和 V 交替存放)：
     *   row[x]     = U 值（蓝色色度分量）
     *   row[x + 1] = V 值（红色色度分量）
     *
     * x += 2 是因为每次处理一对 UV。
     */
    unsigned char *uv = buf + hor_stride * ver_stride;  /* UV 平面起始地址 */

    for (int y = 0; y < height / 2; y++) {
        unsigned char *row = uv + y * hor_stride;  /* UV 平面的第 y 行 */
        for (int x = 0; x < width; x += 2) {       /* 每次处理一对 [U, V] */
            switch (x / bar_w) {
            case 0: row[x] = 128; row[x+1] = 128; break;  /* 白：U=128 V=128 (无彩色) */
            case 1: row[x] = 16;  row[x+1] = 146; break;  /* 黄：U=16  V=146 */
            case 2: row[x] = 166; row[x+1] = 16;  break;  /* 青：U=166 V=16  */
            case 3: row[x] = 54;  row[x+1] = 34;  break;  /* 绿：U=54  V=34  */
            case 4: row[x] = 202; row[x+1] = 222; break;  /* 紫：U=202 V=222 */
            case 5: row[x] = 90;  row[x+1] = 240; break;  /* 红：U=90  V=240 */
            case 6: row[x] = 240; row[x+1] = 110; break;  /* 蓝：U=240 V=110 */
            case 7: row[x] = 128; row[x+1] = 128; break;  /* 黑：U=128 V=128 (无彩色) */
            default: break;
            }
        }
    }
}


/* ================================================================
 *  第五部分：SPS/PPS 序列头写入函数
 * ================================================================ */

/*
 * write_header — 从编码器提取 SPS/PPS 并写入 H.264 文件开头
 *
 * @mpi  MppApi 函数表指针
 * @ctx  MppCtx 编码器上下文
 * @fp   输出文件指针
 *
 * ────────────────────────────────────────────────
 * 什么是 SPS/PPS？
 *
 * H.264 码流是由一个个 NAL (Network Abstraction Layer) 单元组成的：
 *
 *  [SPS] [PPS] [IDR帧] [P帧] [P帧] ... [IDR帧] [P帧] [P帧] ...
 *   ↑     ↑
 *   这两个必须写在文件最开头！
 *
 *  SPS (Sequence Parameter Set) = 序列参数集
 *    告诉解码器：视频宽高、profile、level、帧率等全局信息。
 *    整个视频流只需要一个 SPS（除非中途改变了分辨率）。
 *
 *  PPS (Picture Parameter Set) = 图像参数集
 *    告诉解码器：熵编码方式、量化参数、去块滤波等每帧共用的参数。
 *
 *  IDR (Instantaneous Decoder Refresh) = 即时解码刷新帧
 *    是一种特殊的 I 帧（关键帧），解码器收到 IDR 后会清空所有参考帧缓存，
 *    从 IDR 帧开始可以独立解码。后面的 P 帧都依赖于前面的帧。
 *
 *  播放器（如 ffplay/VLC）读到文件后，第一个看到的就是 SPS/PPS，
 *  它靠这个来初始化解码器。如果没有 SPS/PPS，播放器会报"无法识别格式"。
 * ────────────────────────────────────────────────
 *
 * MPP_ENC_GET_HDR_SYNC 命令：
 *   让编码器根据当前配置（profile/level/分辨率等）生成 SPS/PPS，
 *   打包成一个 MppPacket 返回。
 *   "SYNC" 表示同步调用，立刻返回结果。
 */
static int write_header(MppApi *mpi, MppCtx ctx, FILE *fp)
{
    MppPacket pkt = NULL;

    /*
     * mpi->control() 是 MPP 的"万能遥控器"，通过不同的命令码控制编码器行为。
     * MPP_ENC_GET_HDR_SYNC 命令：请求编码器生成 SPS/PPS 头。
     * 编码器会把 SPS/PPS 打包成一个 MppPacket，通过 &pkt 返回给我们。
     *
     * control() 的函数原型：
     *   MPP_RET control(MppCtx ctx, MpiCmd cmd, MppParam param);
     *   ctx   — 编码器上下文
     *   cmd   — 命令码（MPP_ENC_GET_HDR_SYNC 等）
     *   param — 参数（这里传 MppPacket* 的地址）
     */
    MPP_RET ret = mpi->control(ctx, MPP_ENC_GET_HDR_SYNC, &pkt);

    /*
     * 如果获取失败（编码器还没准备好或出错），跳过即可。
     * 这是非致命错误——没有 SPS/PPS 的话，有些播放器可能无法播放，
     * 但 H.264 数据本身还是有效的（每个 IDR 帧自带 SPS/PPS）。
     */
    if (ret != MPP_OK || pkt == NULL) {
        printf("WARN: MPP_ENC_GET_HDR_SYNC failed ret=%d, skip header\n", ret);
        return 0;  /* 返回 0 表示非致命，程序继续 */
    }

    /*
     * 从 MppPacket 中取出 SPS/PPS 数据。
     *
     * mpp_packet_get_pos()    — 数据起始地址
     * mpp_packet_get_length() — 数据字节数
     *
     * SPS/PPS 数据通常很小，只有几十个字节。
     * 内容类似：00 00 00 01 67 42 00 1e ...（SPS）
     *           00 00 00 01 68 ce 38 80 ...（PPS）
     * 其中 00 00 00 01 是 NAL 起始码，67=SPS，68=PPS。
     */
    void   *data = mpp_packet_get_pos(pkt);
    size_t  len  = mpp_packet_get_length(pkt);

    if (data && len > 0) {
        fwrite(data, 1, len, fp);  /* 写入文件 */
        fflush(fp);                /* 刷到磁盘，确保数据落盘 */
        printf("SPS/PPS header written: %zu bytes\n", len);
    }

    /*
     * 用完必须释放 MppPacket。
     * mpp_packet_deinit 会减少内部引用计数，计数归零时释放内存。
     * 注意传入的是指针的地址（&pkt），函数会把 pkt 置为 NULL。
     */
    mpp_packet_deinit(&pkt);
    return 0;
}


/* ================================================================
 *  第六部分：主函数 — 编码完整流程
 * ================================================================ */

int main(int argc, char **argv)
{
    /*
     * (void)argc; (void)argv;
     * 这行代码的意思是"我不使用命令行参数"。
     * 加上 (void) 是为了消除编译器的"unused variable"警告。
     */
    (void)argc;
    (void)argv;

    /*
     * ── 变量声明 ──
     *
     * MPP_RET     — 函数返回值类型。0 (MPP_OK) 成功，负数失败。
     * MppCtx      — 编码器上下文（不透明句柄，不能直接访问内部）。
     * MppApi*     — 函数表指针，通过它调用 encode/decode/control 等函数。
     * MppEncCfg   — 编码配置对象，用字符串 key-value 方式设置参数。
     * MppBufferGroup — buffer 池，管理一组硬件 buffer。
     * MppBuffer      — 一块硬件可访问的内存。
     * FILE*       — 输出文件句柄。
     */
    MPP_RET ret;             /* 每个 API 的返回值，用于检查是否成功 */
    MppCtx  ctx   = NULL;    /* 编码器上下文，NULL 表示还没创建 */
    MppApi  *mpi  = NULL;    /* 函数表指针，NULL 表示还没获取 */
    MppEncCfg cfg = NULL;    /* 编码配置对象，NULL 表示还没创建 */

    MppBufferGroup frm_grp = NULL;  /* 帧 buffer 池 */
    MppBuffer      frm_buf = NULL;  /* 一块 NV12 帧 buffer */

    FILE *fp = NULL;                /* 输出 H.264 文件句柄 */

    /*
     * ── 计算内存布局参数 ──
     *
     * width/height    — 图像逻辑尺寸（用户看到的分辨率）
     * hor_stride      — 内存中每行实际字节数（必须 16 对齐）
     * ver_stride      — 内存中实际行数（必须 16 对齐）
     * frame_size      — 一帧 NV12 的总字节数
     *
     * 为什么要 × 3/2？
     *   NV12 = Y 平面 (w×h) + UV 平面 (w×h/2)
     *        = w×h × (1 + 0.5)
     *        = w×h × 3/2
     */
    int width      = WIDTH;
    int height     = HEIGHT;
    int hor_stride = ALIGN_UP(width,  16);  /* 640 → 640（恰好 16 对齐） */
    int ver_stride = ALIGN_UP(height, 16);  /* 480 → 480（恰好 16 对齐） */
    int frame_size = hor_stride * ver_stride * 3 / 2;  /* 640×480×1.5 = 460,800 字节 */

    /*
     * 打印编码参数，方便调试确认。
     * \n 是换行符。
     */
    printf("========================================\n");
    printf("  RV1103 MPP Minimal H.264 Encoder\n");
    printf("========================================\n");
    printf("  Resolution  : %d x %d\n", width, height);
    printf("  Stride      : %d x %d\n", hor_stride, ver_stride);
    printf("  Frame size  : %d bytes\n", frame_size);
    printf("  FPS / GOP   : %d / %d\n", FPS, GOP);
    printf("  Bitrate     : %d bps\n", BPS);
    printf("  Frame count : %d\n", FRAME_COUNT);
    printf("========================================\n");

    /*
     * ── 打开输出文件 ──
     *
     * "wb" = write binary（二进制写模式）。
     * H.264 码流是二进制数据，必须用二进制模式打开。
     * 如果用文本模式，在 Windows 上会把 0x0A 自动转成 0x0D 0x0A（换行转换），
     * 导致码流损坏。Linux 上没这个区别，但养成好习惯。
     *
     * /tmp/ 目录是临时目录，重启后文件会消失。
     * 真实项目中应该用可配置的路径。
     */
    fp = fopen("/tmp/out.h264", "wb");
    if (!fp) {
        printf("ERROR: open /tmp/out.h264 failed\n");
        return -1;  /* 打不开文件，直接退出 */
    }

    /* ============================================================
     *  Step 1: 创建 MPP 编码器上下文
     * ============================================================
     *
     * mpp_create() 做两件事：
     *   1. 分配 MppCtx 内部结构体（编码器上下文）
     *   2. 分配 MppApi 函数表（里面全是函数指针）
     *
     * 调用成功后：
     *   ctx 指向编码器上下文（后续所有操作都需要它）
     *   mpi 指向函数表（通过 mpi->encode() 等方式调用编码器）
     *
     * 类比：mpp_create 就像"买了一台新电视机"，
     *       ctx 是电视机本身，mpi 是遥控器。
     *
     * 返回值：MPP_OK (0) 成功，负数失败。
     */
    ret = mpp_create(&ctx, &mpi);
    if (ret != MPP_OK) {
        printf("ERROR: mpp_create failed, ret=%d\n", ret);
        goto ERR;  /* 跳到清理代码，释放已分配的资源 */
    }

    /* ============================================================
     *  Step 2: 初始化编码器，指定编码类型
     * ============================================================
     *
     * mpp_init() 告诉 MPP 我们要做什么：
     *   ctx                — 哪个编码器实例
     *   MPP_CTX_ENC        — 编码模式（不是解码 MPP_CTX_DEC）
     *   MPP_VIDEO_CodingAVC — H.264 格式（还有 HEVC/MJPEG 等）
     *
     * 这一步之后，编码器内部会初始化硬件、分配内部缓冲区等。
     *
     * 常用编码格式：
     *   MPP_VIDEO_CodingAVC  — H.264（最通用）
     *   MPP_VIDEO_CodingHEVC — H.265（压缩率更高，但计算量更大）
     *   MPP_VIDEO_CodingMJPEG — Motion JPEG（每帧独立压缩，无帧间预测）
     */
    ret = mpp_init(ctx, MPP_CTX_ENC, MPP_VIDEO_CodingAVC);
    if (ret != MPP_OK) {
        printf("ERROR: mpp_init failed, ret=%d\n", ret);
        goto ERR;
    }

    /* ============================================================
     *  Step 3: 创建编码配置对象
     * ============================================================
     *
     * MppEncCfg 是一个"参数收集器"，你先把各种参数往里面塞，
     * 最后一次性通过 mpi->control(MPP_ENC_SET_CFG) 下发给编码器。
     *
     * 这样设计的好处：
     *   1. 参数可以分批设置，不需要一次性全设好
     *   2. 可以创建多个 cfg，切换不同配置
     *   3. cfg 是独立于编码器存在的，可以复用
     *
     * 用完后必须 mpp_enc_cfg_deinit(cfg) 释放。
     */
    ret = mpp_enc_cfg_init(&cfg);
    if (ret != MPP_OK) {
        printf("ERROR: mpp_enc_cfg_init failed, ret=%d\n", ret);
        goto ERR;
    }

    /* ============================================================
     *  Step 4: 设置 prep 参数 — 告诉编码器输入图像的信息
     * ============================================================
     *
     * prep = preprocessor（预处理器），负责处理输入的原始图像数据。
     *
     * 设置方式是 key-value 字符串对：
     *   mpp_enc_cfg_set_s32(cfg, "模块:参数名", 值);
     *
     * "prep:width"      — 图像逻辑宽度
     * "prep:height"     — 图像逻辑高度
     * "prep:hor_stride" — 内存行宽（≥ width，16 对齐）
     * "prep:ver_stride" — 内存行数（≥ height，16 对齐）
     * "prep:format"     — 像素格式
     *
     * MPP_FMT_YUV420SP 就是 NV12 格式。
     * 420 = 4:2:0 色度下采样，SP = Semi-Planar（UV 交替存放）。
     *
     * 其他常用格式：
     *   MPP_FMT_YUV420SP_VU  — NV21（和 NV12 类似，但 V 在 U 前面）
     *   MPP_FMT_YUV420P      — I420（Y/U/V 三个平面完全分开）
     *   MPP_FMT_RGB888       — 24 位 RGB（编码器内部会自动转 YUV）
     */
    mpp_enc_cfg_set_s32(cfg, "prep:width",      width);
    mpp_enc_cfg_set_s32(cfg, "prep:height",     height);
    mpp_enc_cfg_set_s32(cfg, "prep:hor_stride", hor_stride);
    mpp_enc_cfg_set_s32(cfg, "prep:ver_stride", ver_stride);
    mpp_enc_cfg_set_s32(cfg, "prep:format",     MPP_FMT_YUV420SP);

    /* ============================================================
     *  Step 5: 设置 RC (Rate Control) 码率控制参数
     * ============================================================
     *
     * 码率控制决定了"每帧分配多少比特"。
     * 这是编码质量的核心——给太多比特浪费带宽，给太少画质差。
     *
     * rc:mode = CBR (Constant Bit Rate) 恒定码率
     *   编码器会动态调整量化参数 QP 来逼近目标码率。
     *   适合网络带宽固定的场景（如监控、视频会议）。
     *
     *   其他模式：
     *   VBR (Variable Bit Rate) — 可变码率，复杂场景给更多比特
     *   AVBR (Adaptive VBR)     — 自适应可变码率，根据场景变化自动调整
     *   FIXQP                   — 固定 QP，不做码率控制（仅测试用）
     *
     * fps_in  — 输入帧率（你给编码器送帧的速率）
     * fps_out — 输出帧率（编码器声称的输出帧率）
     *   通常两者相同。
     *   fps_in_flex = 0 表示固定帧率，1 表示可变帧率。
     *   fps_in_num / fps_in_denorm = 帧率的分子/分母。
     *   比如 30fps 就是 num=30, denorm=1。
     *
     * gop = 60
     *   每 60 帧一个 IDR 关键帧。
     *   30fps 下意味着每 2 秒一个 IDR。
     *
     * bps_target — 目标码率
     * bps_max    — 最大码率（不能超过这个值太多）
     * bps_min    — 最小码率（不能低于这个值太多）
     *   max/min 的差距控制了码率波动范围。
     *   这里设为目标值的 ±6.25%（17/16 和 15/16），
     *   也就是说码率基本锁死在 1Mbps 附近，很稳定。
     */
    mpp_enc_cfg_set_s32(cfg, "rc:mode",          MPP_ENC_RC_MODE_CBR);
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_flex",   0);       /* 0 = 固定帧率 */
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_num",    FPS);     /* 输入帧率分子：30 */
    mpp_enc_cfg_set_s32(cfg, "rc:fps_in_denorm", 1);       /* 输入帧率分母：1 → 30/1 = 30fps */
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_flex",  0);       /* 0 = 固定帧率 */
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_num",   FPS);     /* 输出帧率：30 */
    mpp_enc_cfg_set_s32(cfg, "rc:fps_out_denorm", 1);      /* 输出帧率分母：1 */
    mpp_enc_cfg_set_s32(cfg, "rc:gop",           GOP);     /* IDR 间隔：60 帧 */
    mpp_enc_cfg_set_s32(cfg, "rc:bps_target",    BPS);     /* 目标码率：1Mbps */
    mpp_enc_cfg_set_s32(cfg, "rc:bps_max",       BPS * 17 / 16);  /* 最大码率：1.0625 Mbps */
    mpp_enc_cfg_set_s32(cfg, "rc:bps_min",       BPS * 15 / 16);  /* 最小码率：0.9375 Mbps */

    /* ============================================================
     *  Step 6: 设置 H.264 编码器专属参数
     * ============================================================
     *
     * codec:type — 编码格式类型（和 mpp_init 里的一致）
     *
     * h264:profile — H.264 Profile（档次）
     *   66  = Baseline Profile
     *         - 不支持 B 帧、CABAC
     *         - 延迟最低，适合视频通话
     *   77  = Main Profile
     *         - 支持 B 帧、CABAC
     *         - 广播级，HDTV 用
     *   100 = High Profile ← 我们用这个
     *         - 支持 8×8 变换、自适应量化矩阵
     *         - 压缩率最高，监控/存储首选
     *
     * h264:level — H.264 Level（级别）
     *   限制了最大分辨率、帧率、码率等。
     *   常用值：
     *     30 = Level 3.0 → 最大 720p@30fps
     *     31 = Level 3.1 → 最大 720p@60fps
     *     40 = Level 4.0 → 最大 1080p@30fps  ← 我们用这个
     *     41 = Level 4.1 → 最大 1080p@30fps（更高码率）
     *     51 = Level 5.1 → 最大 4K@30fps
     *   Level 设高了不会出错（硬件会自动限制），设低了可能某些配置被拒绝。
     *
     * h264:cabac_en — 是否启用 CABAC 熵编码
     *   0 = CAVLC（简单，解码快，压缩率低）
     *   1 = CABAC（复杂，解码慢约 10%，压缩率高约 10~15%）← 推荐
     *   CABAC 在 High Profile 下才有意义。
     *
     * h264:cabac_idc — CABAC 初始化表索引
     *   0 = 主要用于大多数场景
     *   1 = 偏向运动场景
     *   2 = 偏向静止场景
     *   通常设 0 即可，编码器会自适应。
     */
    mpp_enc_cfg_set_s32(cfg, "codec:type",       MPP_VIDEO_CodingAVC);
    mpp_enc_cfg_set_s32(cfg, "h264:profile",     100);  /* High Profile */
    mpp_enc_cfg_set_s32(cfg, "h264:level",       40);   /* Level 4.0 */
    mpp_enc_cfg_set_s32(cfg, "h264:cabac_en",    1);    /* 启用 CABAC */
    mpp_enc_cfg_set_s32(cfg, "h264:cabac_idc",   0);    /* 默认初始化表 */

    /* ============================================================
     *  Step 7: 将配置一次性下发给编码器
     * ============================================================
     *
     * 之前所有 mpp_enc_cfg_set_s32() 只是把参数存到 cfg 对象里，
     * 编码器还不知道这些参数。这一步通过 control() 把 cfg 下发。
     *
     * 编码器收到后会：
     *   1. 验证参数是否合法
     *   2. 初始化内部编码引擎
     *   3. 分配编码所需的硬件资源
     *   4. 生成 SPS/PPS 序列头
     *
     * 之后就不能再改 prep/codec 参数了（除非 reset 编码器）。
     * 但 rc 参数（码率、帧率等）可以在运行时动态修改。
     */
    ret = mpi->control(ctx, MPP_ENC_SET_CFG, cfg);
    if (ret != MPP_OK) {
        printf("ERROR: MPP_ENC_SET_CFG failed, ret=%d\n", ret);
        goto ERR;
    }

    /* ============================================================
     *  Step 8: 分配硬件 buffer（存放 NV12 帧数据）
     * ============================================================
     *
     * ── 为什么不能用 malloc？ ──
     *
     * 编码器硬件 (VEPU) 通过 DMA (Direct Memory Access) 直接读取内存，
     * 它需要的是物理地址连续的内存页。
     *
     * 普通 malloc 分配的内存：
     *   虚拟地址连续，但物理地址可能分散在不同页帧上。
     *   DMA 读到这种内存会"跳页"，导致数据错误或硬件崩溃。
     *
     * MPP 的 DRM buffer：
     *   通过 Linux DRM (Direct Rendering Manager) 子系统分配。
     *   物理地址连续，适合 DMA 访问。
     *   同时有虚拟地址映射，CPU 也能读写。
     *
     * ── Buffer Group 和 Buffer 的关系 ──
     *
     * Buffer Group 是一个"buffer 池"，管理一组同类 buffer。
     * INTERNAL 模式 = MPP 自己分配 buffer（简单场景用这个）。
     * EXTERNAL 模式 = 用户自己分配 buffer，commit 给 MPP（摄像头 DMA 场景用）。
     *
     * 这里用 INTERNAL 模式：
     *   1. 创建 buffer group
     *   2. 从 group 里分配一块 buffer
     *   3. 用完后 mpp_buffer_put 释放 buffer（回到 pool）
     *   4. 最后 mpp_buffer_group_put 释放整个 pool
     *
     * 我们只需要一块 buffer，因为编码是同步的——
     * 每次填满 buffer → 送编码器 → 等编码完成 → 再填新数据。
     * 这块 buffer 可以反复使用。
     */
    ret = mpp_buffer_group_get_internal(&frm_grp, MPP_BUFFER_TYPE_DRM);
    if (ret != MPP_OK) {
        printf("ERROR: create frm buffer group failed, ret=%d\n", ret);
        goto ERR;
    }

    /*
     * 从 buffer group 分配一块 frame_size 大小的 buffer。
     * 分配成功后 frm_buf 指向这块 buffer（ref count = 1）。
     *
     * 用完后必须 mpp_buffer_put(frm_buf) 释放（ref count - 1）。
     * 当 ref count 归零时，内存被回收。
     */
    ret = mpp_buffer_get(frm_grp, &frm_buf, frame_size);
    if (ret != MPP_OK) {
        printf("ERROR: mpp_buffer_get frm failed, ret=%d\n", ret);
        goto ERR;
    }

    printf("MPP init OK.\n");

    /* ============================================================
     *  Step 9: 获取 SPS/PPS 头并写入文件
     * ============================================================
     *
     * 这一步在真正开始编码之前做，把 SPS/PPS 写到文件最开头。
     * 详细说明见 write_header() 函数。
     */
    write_header(mpi, ctx, fp);

    /* ============================================================
     *  Step 10: 编码主循环 — 逐帧编码
     * ============================================================
     *
     * 这是程序的核心循环。对每一帧，做以下事情：
     *
     *   ① 往 buffer 里填充 NV12 图像数据（测试图案）
     *   ② 创建 MppFrame 对象，描述这一帧的属性
     *   ③ 调用 mpi->encode() 同步编码
     *   ④ 从返回的 MppPacket 中取出 H.264 码流，写入文件
     *   ⑤ 释放 MppFrame 和 MppPacket
     *
     * ── 同步编码 vs 异步编码 ──
     *
     * MPP 提供两种编码方式：
     *
     *   方式 1：同步 mpi->encode(ctx, frame, &packet)   ← 本 demo 使用
     *     送一帧 → 阻塞等待硬件编码完成 → 拿到码流。
     *     简单可靠，适合低帧率或不要求极致性能的场景。
     *
     *   方式 2：异步 mpi->encode_put_frame + mpi->encode_get_packet
     *     送帧和取流分开，可以边送边取，并行处理。
     *     延迟更低，但实现更复杂，需要处理超时和队列。
     *     适合高帧率、实时视频流场景。
     *
     * ── EOS (End Of Stream) ──
     *
     * 最后一帧必须设置 EOS 标志，告诉编码器：
     * "这是最后一帧了，编码完请冲刷所有内部缓冲帧。"
     * 不设 EOS 的话，编码器可能还在内部缓冲了几帧没输出，
     * 这些帧就会丢失，视频末尾会少几帧。
     */
    printf("Encoding %d frames...\n", FRAME_COUNT);

    for (int i = 0; i < FRAME_COUNT; i++) {
        MppFrame  frame  = NULL;   /* 输入帧（NV12 图像） */
        MppPacket packet = NULL;   /* 输出包（H.264 码流） */

        /*
         * ── ① 填充 NV12 图像数据 ──
         *
         * mpp_buffer_get_ptr() 获取 buffer 的用户态虚拟地址。
         * 只有拿到这个地址，CPU 才能读写 buffer 的内容。
         *
         * 在真实项目中，这个 buffer 通常由摄像头模块 (ISP) 直接写入，
         * CPU 不需要（也不应该）去 memcpy，实现零拷贝。
         * 但我们的 demo 没有摄像头，所以手动填充测试图案。
         */
        void *yuv = mpp_buffer_get_ptr(frm_buf);
        if (yuv == NULL) {
            printf("ERROR: mpp_buffer_get_ptr returned NULL\n");
            goto ERR;
        }

        /*
         * 在 buffer 里填入 NV12 彩条图案。
         * 每一帧填相同的图案（在真实应用中，每帧图像不同）。
         */
        fill_nv12_bars((unsigned char *)yuv, width, height,
                       hor_stride, ver_stride);

        /*
         * ── ② 创建 MppFrame 并设置属性 ──
         *
         * MppFrame 是"一帧图像"的描述对象。
         * 它本身不存储像素数据，而是引用 MppBuffer 里的数据。
         *
         * mpp_frame_init() 创建对象，必须配对 mpp_frame_deinit() 释放。
         *
         * 需要设置的属性：
         *   width/height       — 逻辑尺寸（编码器只编码这个范围内的像素）
         *   hor_stride/ver_stride — 内存布局（告诉编码器怎么找到下一行数据）
         *   format             — 像素格式（NV12）
         *   buffer             — 绑定数据源（哪块内存存着像素数据）
         *   pts                — 时间戳（Presentation Time Stamp）
         *                        编码器用它来计算帧间时间间隔。
         *                        单位是微秒：第 i 帧的 pts = i × 1000/30 ms
         *
         * 注意：一个 MppBuffer 可以被多个 MppFrame 引用（引用计数机制）。
         *       但因为编码是同步的，我们每次只用一个 frame，所以没问题。
         */
        ret = mpp_frame_init(&frame);
        if (ret != MPP_OK) {
            printf("ERROR: mpp_frame_init failed, ret=%d\n", ret);
            goto ERR;
        }

        mpp_frame_set_width(frame, width);         /* 逻辑宽度：640 */
        mpp_frame_set_height(frame, height);        /* 逻辑高度：480 */
        mpp_frame_set_hor_stride(frame, hor_stride); /* 内存行宽：640 */
        mpp_frame_set_ver_stride(frame, ver_stride); /* 内存行数：480 */
        mpp_frame_set_fmt(frame, MPP_FMT_YUV420SP); /* 像素格式：NV12 */
        mpp_frame_set_buffer(frame, frm_buf);        /* 数据来源：frm_buf */
        mpp_frame_set_pts(frame, i * 1000 / FPS);    /* 时间戳：第 i 帧 */

        /*
         * 最后一帧：设置 EOS 标志。
         *
         * mpp_frame_set_eos(frame, 1) 告诉编码器：
         * "这是最后一帧了，编码完请把内部缓冲的帧全部输出。"
         *
         * 如果不设 EOS，编码器可能因为延迟（lookahead/buffering）
         * 丢失最后几帧数据。
         */
        if (i == FRAME_COUNT - 1) {
            mpp_frame_set_eos(frame, 1);
        }

        /*
         * ── ③ 同步编码 ──
         *
         * mpi->encode(ctx, frame, &packet) 是一个阻塞调用：
         *   1. 把 frame 送入 VEPU 硬件编码队列
         *   2. 等待硬件编码完成（通常 1~5ms 一帧）
         *   3. 从输出队列取出编码后的 H.264 码流
         *   4. 把码流封装成 MppPacket，通过 &packet 返回
         *
         * encode() 内部会自动分配输出 MppPacket 的内存，
         * 我们不需要自己分配——这是同步 API 的便利之处。
         *
         * 调用完成后：
         *   ret == MPP_OK  — 编码成功
         *   ret < 0        — 编码失败（硬件错误、参数错误等）
         *   packet != NULL — 成功拿到码流
         *
         * 注意：frame 在 encode() 之后就可以释放了，
         *       因为 encode() 已经把帧数据拷贝到硬件队列或直接编码完成。
         */
        ret = mpi->encode(ctx, frame, &packet);

        /*
         * frame 用完即释放。
         * mpp_frame_deinit(&frame) 会把 frame 指针置为 NULL。
         * 此时 frm_buf 的引用计数减 1，但因为 frm_buf 本身还持有 1 个引用，
         * 所以 buffer 不会被释放，下一轮循环可以继续用。
         */
        mpp_frame_deinit(&frame);

        if (ret != MPP_OK) {
            printf("ERROR: encode[%d] failed, ret=%d\n", i, ret);
            goto ERR;
        }

        /*
         * ── ④ 从 MppPacket 中取出码流数据并写入文件 ──
         *
         * MppPacket 内部有一块内存存放编码后的 H.264 码流。
         *
         * mpp_packet_get_pos(packet)    — 数据起始地址
         * mpp_packet_get_length(packet) — 数据字节数
         *
         * 一帧 640×480 的 H.264 码流通常只有几百到几千字节
         * （取决于画面复杂度和量化参数 QP）。
         *
         * fwrite(data, 1, len, fp) 把码流写入文件。
         * fflush(fp) 确保立刻刷到磁盘，避免程序崩溃时丢数据。
         *
         * 注意：编码器在 IDR 帧时会自动在码流里带上 SPS/PPS，
         *       所以即使没有 Step 9 写 header，文件也能播放。
         *       但有些播放器需要文件开头就有 SPS/PPS 才能开始解码，
         *       所以 Step 9 还是有必要做的。
         */
        if (packet) {
            void   *data = mpp_packet_get_pos(packet);
            size_t  len  = mpp_packet_get_length(packet);

            if (len > 0) {
                fwrite(data, 1, len, fp);
                fflush(fp);
            }

            /*
             * 每 30 帧打印一次进度（也打印第一帧和最后一帧）。
             * 方便观察编码是否正常进行。
             *
             * mpp_packet_get_eos(packet) 检查这是否是 EOS 包。
             * EOS 包可能不包含实际数据（len=0），只是标志流结束。
             */
            if ((i == 0) || (i == FRAME_COUNT - 1) || ((i + 1) % 30 == 0)) {
                printf("  frame %3d: packet %5zu bytes%s\n",
                       i, len,
                       mpp_packet_get_eos(packet) ? " (EOS)" : "");
            }

            /*
             * 释放 MppPacket。
             * encode() 内部分配了 packet 的内存，我们必须负责释放它。
             * 不释放会造成内存泄漏。
             */
            mpp_packet_deinit(&packet);
        }
    }

    printf("Done. %d frames encoded.\n", FRAME_COUNT);
    printf("Output: /tmp/out.h264\n");

    /* ============================================================
     *  Step 11: 清理资源（统一在 ERR 标签处执行）
     * ============================================================
     *
     * 无论正常结束还是中途出错，都会跳到这里释放资源。
     *
     * 释放顺序非常重要（由内到外，先小后大）：
     *   1. fclose(fp)              — 关闭文件
     *   2. mpp_buffer_put(frm_buf) — 释放帧 buffer（ref count -1）
     *   3. mpp_buffer_group_put    — 释放 buffer 池
     *   4. mpp_enc_cfg_deinit      — 释放编码配置对象
     *   5. mpp_destroy(ctx)        — 销毁编码器上下文（必须最后）
     *
     * 如果顺序反了（比如先 destroy 再 put buffer），
     * 编码器内部结构已经被销毁，再去释放 buffer 会触发 use-after-free。
     *
     * 每个资源释放前都检查是否为 NULL：
     *   - 如果中途出错跳到 ERR，有些资源可能还没分配
     *   - 释放 NULL 是安全的（mpp 系列函数内部会检查）
     *   - 但 fclose(NULL) 是未定义行为，所以要先检查 fp
     */
ERR:
    if (fp)      fclose(fp);              /* 关闭输出文件 */
    if (frm_buf) mpp_buffer_put(frm_buf); /* 释放 NV12 帧 buffer */
    if (frm_grp) mpp_buffer_group_put(frm_grp); /* 释放 buffer 池 */
    if (cfg)     mpp_enc_cfg_deinit(cfg);       /* 释放编码配置对象 */
    if (ctx)     mpp_destroy(ctx);              /* 销毁编码器上下文 */

    /*
     * 返回 0 表示成功，-1 表示失败。
     * ret 在正常流程中是 MPP_OK (0)，
     * 在出错流程中是某个负数错误码。
     */
    return (ret == MPP_OK) ? 0 : -1;
}
