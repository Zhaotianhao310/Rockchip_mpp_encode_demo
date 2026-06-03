/*
 * ================================================================
 *  RV1103 Rockit VENC 最小 H.264 硬件编码 Demo
 * ================================================================
 *
 *  使用 Rockit MPI（最高层接口）驱动 VENC 硬件编码器。
 *  不直接调用底层 MPP（mpp_create/mpp_init/encode），
 *  因为 RV1103 SDK 的 MPP 版本存在同步/异步编码接口
 *  返回空 packet 的兼容性问题。
 *
 *  API 层级关系：
 *    应用层 → RK_MPI_VENC_* (Rockit MPI)  ← 本 demo 使用
 *           → mpi->encode (MPP 底层)      ← 不推荐，有坑
 *           → /dev/mpp_service ioctl       ← 内核态
 *
 *  输出：/tmp/out.h264
 *
 * ================================================================
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "rk_debug.h"
#include "rk_defines.h"
#include "rk_comm_video.h"    /* VIDEO_FRAME_INFO_S, RK_FMT_YUV420SP 等 */
#include "rk_comm_venc.h"     /* VENC_CHN_ATTR_S, VENC_STREAM_S 等 */
#include "rk_mpi_sys.h"       /* RK_MPI_SYS_Init / MmzAlloc / Exit */
#include "rk_mpi_venc.h"      /* RK_MPI_VENC_CreateChn / SendFrame / GetStream */
#include "rk_mpi_mb.h"        /* RK_MPI_MB_Handle2VirAddr（MB = Media Buffer） */

#define WIDTH         640
#define HEIGHT        480
#define ENCODE_FRAMES 150
#define OUTPUT_PATH   "/tmp/out.h264"

/* NV12 彩条测试图案：8 条从暗到亮的灰度条，UV 填 128（中性灰） */
static void fill_color_bar(RK_U8 *virAddr, int w, int h)
{
    int y_size = w * h;
    int stripes = 8;
    int stripe_h = h / stripes;

    /* Y 平面：每条 stripe_h 行，灰度值 32~252 */
    for (int i = 0; i < stripes; i++) {
        RK_U8 val = 32 + i * 28;
        memset(virAddr + i * stripe_h * w, val, stripe_h * w);
    }

    /* UV 平面：紧跟 Y 平面之后，大小 = y_size / 2 */
    memset(virAddr + y_size, 128, y_size / 2);
}

int main(void)
{
    int ret;
    FILE *fp;
    VENC_STREAM_S stStream;          /* 编码输出码流描述 */
    VENC_CHN_ATTR_S stChnAttr;       /* VENC 通道属性配置 */
    VENC_RECV_PIC_PARAM_S stRecvParam;
    VIDEO_FRAME_INFO_S stFrameInfo;  /* 输入帧信息（含 MB_BLK 句柄） */
    MB_BLK blk = NULL;               /* Media Buffer 逻辑句柄 */
    RK_U8 *virAddr = NULL;           /* DMA 内存的用户态虚拟地址 */
    int frame_size = WIDTH * HEIGHT * 3 / 2;  /* NV12 = Y + UV */

    printf("=== RV1103 Rockit VENC Demo ===\n");
    printf("Resolution: %dx%d, frames: %d\n", WIDTH, HEIGHT, ENCODE_FRAMES);

    fp = fopen(OUTPUT_PATH, "wb");
    if (!fp) {
        printf("ERR: fopen %s\n", OUTPUT_PATH);
        return -1;
    }

    /*
     * Step 1: Rockit 系统初始化
     * 内部会打开 /dev/mpp_service、初始化 MB 内存管理器等。
     * 所有 RK_MPI_* 调用之前必须先执行。
     */
    ret = RK_MPI_SYS_Init();
    if (ret != RK_SUCCESS) {
        printf("ERR: SYS_Init %x\n", ret);
        goto EXIT;
    }

    /*
     * Step 2: 创建 VENC 编码通道
     *
     * VENC_CHN_ATTR_S 由两部分组成：
     *   stRcAttr  — 码率控制（CBR/VBR/FIXQP 等）
     *   stVencAttr — 编码器属性（格式、分辨率、profile 等）
     *
     * u32StreamBufCnt = 2：输出码流环形 buffer 数量，双缓冲够用。
     * u32BufSize = frame_size：单个码流 buffer 大小，通常等于一帧原始大小。
     */
    memset(&stChnAttr, 0, sizeof(stChnAttr));
    stChnAttr.stRcAttr.enRcMode = VENC_RC_MODE_H264CBR;
    stChnAttr.stRcAttr.stH264Cbr.u32BitRate     = 2048;  /* 2 Mbps */
    stChnAttr.stRcAttr.stH264Cbr.u32Gop          = 60;    /* 2秒一个 IDR */
    stChnAttr.stRcAttr.stH264Cbr.fr32DstFrameRateDen = 1;
    stChnAttr.stRcAttr.stH264Cbr.fr32DstFrameRateNum = 30;
    stChnAttr.stRcAttr.stH264Cbr.u32SrcFrameRateDen = 1;
    stChnAttr.stRcAttr.stH264Cbr.u32SrcFrameRateNum = 30;

    stChnAttr.stVencAttr.enType        = RK_VIDEO_ID_AVC;   /* H.264 */
    stChnAttr.stVencAttr.enPixelFormat = RK_FMT_YUV420SP;   /* NV12 */
    stChnAttr.stVencAttr.u32Profile    = H264E_PROFILE_BASELINE;
    stChnAttr.stVencAttr.u32PicWidth   = WIDTH;
    stChnAttr.stVencAttr.u32PicHeight  = HEIGHT;
    stChnAttr.stVencAttr.u32VirWidth   = WIDTH;
    stChnAttr.stVencAttr.u32VirHeight  = HEIGHT;
    stChnAttr.stVencAttr.u32StreamBufCnt = 2;
    stChnAttr.stVencAttr.u32BufSize    = frame_size;
    stChnAttr.stVencAttr.enMirror      = MIRROR_NONE;

    ret = RK_MPI_VENC_CreateChn(0, &stChnAttr);
    if (ret != RK_SUCCESS) {
        printf("ERR: CreateChn %x\n", ret);
        goto EXIT;
    }

    /*
     * Step 3: 启动接收帧
     * s32RecvPicNum = -1 表示无限接收（直到主动停止）。
     */
    memset(&stRecvParam, 0, sizeof(stRecvParam));
    stRecvParam.s32RecvPicNum = -1;
    ret = RK_MPI_VENC_StartRecvFrame(0, &stRecvParam);
    if (ret != RK_SUCCESS) {
        printf("ERR: StartRecvFrame %x\n", ret);
        goto EXIT;
    }

    /*
     * Step 4: 分配 DMA 物理连续内存
     * RK_MPI_SYS_MmzAlloc 内部调用 DRM/CMA 分配器，
     * 返回 MB_BLK 逻辑句柄，硬件可通过 DMA 直接访问。
     */
    ret = RK_MPI_SYS_MmzAlloc(&blk, "venc_test", NULL, frame_size);
    if (ret != RK_SUCCESS || !blk) {
        printf("ERR: MmzAlloc %x\n", ret);
        goto EXIT;
    }
    virAddr = (RK_U8 *)RK_MPI_MB_Handle2VirAddr(blk);
    if (!virAddr) {
        printf("ERR: Handle2VirAddr\n");
        goto EXIT;
    }

    /* Step 5: 填充 NV12 测试数据 */
    fill_color_bar(virAddr, WIDTH, HEIGHT);

    /*
     * Step 6: 构造 VIDEO_FRAME_INFO_S
     * pMbBlk        — 绑定 DMA 内存句柄（零拷贝，不需要 memcpy）
     * enCompressMode — 无压缩（原始 NV12）
     * enField        — 逐行扫描（非隔行）
     */
    memset(&stFrameInfo, 0, sizeof(stFrameInfo));
    stFrameInfo.stVFrame.pMbBlk        = blk;
    stFrameInfo.stVFrame.u32Width      = WIDTH;
    stFrameInfo.stVFrame.u32Height     = HEIGHT;
    stFrameInfo.stVFrame.u32VirWidth   = WIDTH;
    stFrameInfo.stVFrame.u32VirHeight  = HEIGHT;
    stFrameInfo.stVFrame.enPixelFormat = RK_FMT_YUV420SP;
    stFrameInfo.stVFrame.enCompressMode = COMPRESS_MODE_NONE;
    stFrameInfo.stVFrame.enField       = VIDEO_FIELD_FRAME;

    /*
     * Step 7: 编码主循环
     *
     * RK_MPI_VENC_SendFrame(chn, frame, timeout_ms)
     *   — 送帧到编码器，timeout_ms 内等待队列有空位
     *
     * RK_MPI_VENC_GetStream(chn, stream, timeout_ms)
     *   — 取编码后的 H.264 码流包，timeout_ms 内等待编码完成
     *
     * pstPack->pMbBlk   — 码流所在的 DMA 内存句柄
     * pstPack->u32Offset — 有效数据起始偏移（跳过 SPS/PPS 头等前导数据）
     * pstPack->u32Len    — 有效数据字节数
     *
     * RK_MPI_VENC_ReleaseStream — 必须调用，释放码流 buffer 回环形队列
     */
    stStream.pstPack = malloc(sizeof(VENC_PACK_S));
    RK_U64 pts = 0;
    int count = 0;

    printf("Encoding...\n");
    while (count < ENCODE_FRAMES) {
        stFrameInfo.stVFrame.u64PTS = pts;
        pts += 33333;  /* 30fps → 每帧 33333 us */

        ret = RK_MPI_VENC_SendFrame(0, &stFrameInfo, 1000);
        if (ret != RK_SUCCESS) {
            printf("ERR: SendFrame[%d] %x\n", count, ret);
            break;
        }

        ret = RK_MPI_VENC_GetStream(0, &stStream, 1000);
        if (ret == RK_SUCCESS) {
            RK_U8 *pData = (RK_U8 *)RK_MPI_MB_Handle2VirAddr(stStream.pstPack->pMbBlk);
            fwrite(pData + stStream.pstPack->u32Offset,
                   1, stStream.pstPack->u32Len, fp);
            fflush(fp);
            RK_MPI_VENC_ReleaseStream(0, &stStream);
            count++;
        } else {
            printf("ERR: GetStream[%d] %x\n", count, ret);
        }

        if (count % 30 == 0 && count > 0)
            printf("  encoded %d frames\n", count);
    }

    printf("Done. %d frames -> %s\n", count, OUTPUT_PATH);

    /*
     * Step 8: 清理资源
     * 顺序：停止接收 → 销毁通道 → 释放 DMA 内存 → 系统退出
     */
    free(stStream.pstPack);
    RK_MPI_VENC_StopRecvFrame(0);
    RK_MPI_VENC_DestroyChn(0);
    RK_MPI_SYS_MmzFree(blk);

EXIT:
    if (fp) fclose(fp);
    RK_MPI_SYS_Exit();
    return 0;
}
