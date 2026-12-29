#include "porttcp.h" // 把你自己写的头文件包含进来
#include "w5500_conf.h"
#include "w5500.h"
#include <string.h>
#include "socket.h"
// #include "wizchip_conf.h" // W5500 配置头文件
// #include "socket.h"       // W5500 Socket 头文件
/* ----------------------- added content 新加 ----------------------------------*/
#include "modbus_diag.h"
#include "gpio.h"

static TickType_t s_last_rx_tick = 0;
#define MB_TCP_FRAME_TIMEOUT_MS 500

// 交给协议栈的单帧缓冲区
static UCHAR aucTCPBuf[MB_TCP_BUF_SIZE];
// W5500 RX 数据暂存区（一次可能读到多帧，需要在这里切开）
static UCHAR aucRxStage[MB_TCP_BUF_SIZE];
// 暂存区里当前剩余的字节数
static USHORT usStageLen = 0;
// 当前监听端口：由 xMBTCPPortInit 传入并缓存，重连时复用，避免端口写死
static USHORT usMBTCPPort = 502;

/* 判断暂存区里是否已经攒够一帧（与 GetRequest 内部同一套算法）
 * 返回 TRUE = 可以立刻交给协议栈；FALSE = 还需要更多字节 */
static BOOL prvStageHasFullFrame(void)
{
    USHORT fl;
    if (usStageLen < 7)
        return FALSE;
    fl = (USHORT)((((USHORT)aucRxStage[4] << 8) | aucRxStage[5]) + 6);
    if (fl < 8 || fl > MB_TCP_BUF_SIZE)
        return FALSE; /* 非法帧，交给 GetRequest 去清 */
    return (usStageLen >= fl) ? TRUE : FALSE;
}

/* 半帧超时：暂存区有残留、且超过 MB_TCP_FRAME_TIMEOUT_MS 没有新字节 → 丢弃
 * 注意：本函数必须由 poll 每轮调用，因为 GetRequest 只在"有新数据"时才执行 */
static BOOL prvStageTimeout(void)
{
    if (usStageLen == 0)
        return FALSE;
    if ((xTaskGetTickCount() - s_last_rx_tick) <= pdMS_TO_TICKS(MB_TCP_FRAME_TIMEOUT_MS))
        return FALSE;
    usStageLen = 0;
    diag_inc(DIAG_MALFORMED_PKT); /* 半帧超时计入"报文错误" */
    return TRUE;
}

/**
 * @brief 初始化 Modbus TCP 端口
 * @param usTCPPort 监听端口（通常是 502）
 */
BOOL xMBTCPPortInit(USHORT usTCPPort)
{
    /*1. 初始化 Socket：模式为 TCP Server，端口为 usTCPPort
    参数：Socket号, 模式, 端口号, 标志位*/
    usMBTCPPort = usTCPPort; /* 缓存端口，供后续重连使用 */
    socket(MB_TCP_SOCKET, Sn_MR_TCP, usMBTCPPort, 0x00);

    /* 配心跳 */
    IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 2);

    /** 开启监听（进入 LISTEN 状态） */
    listen(MB_TCP_SOCKET);

    /* 开启心跳包 */
    IINCHIP_WRITE(Sn_KPALVTR(0), 2);

    return TRUE;
}

/**
 * @brief 获取接收到的 Modbus 请求帧
 * @param ppucMBTCPFrame 指向数据缓冲区指针的指针
 * @param usTCPLength    指向数据长度变量的指针
 */
BOOL xMBTCPPortGetRequest(UCHAR **ppucMBTCPFrame, USHORT *usTCPLength)
{
    uint16_t rx_len, frame_len, room;

    if (usStageLen > 0 &&
        (xTaskGetTickCount() - s_last_rx_tick) > pdMS_TO_TICKS(MB_TCP_FRAME_TIMEOUT_MS))
    {
        usStageLen = 0;
        diag_inc(DIAG_MALFORMED_PKT); /* 半帧超时计入"报文错误" */
    }

    for (;;) // 切帧、算长度、防非法。
    {
        /* 1. 暂存区里已经有完整帧，按 MBAP 的 Length 字段只取一帧
         *    MBAP 头 = 7 字节 = TID(2) + PID(2) + Length(2) + UID(1)
         *    门槛 7：拿到 UID 才算"头齐了"，才有资格去读 [4][5] 的 Length 字段
         *    frame_len = Length + 6：Length 从 UID 起算(已含 UID)，而它前面的
         *    TID+PID+Length 这 6 字节它不统计，所以补 6（补 7 会把 UID 数两遍）
         *    门槛 8 = 7(MBAP头) + 1(最小PDU=功能码)：Length 为 0/1 的帧没有功能码，
         *    属非法帧，整块丢弃，避免读到缓冲区残留字节
         */
        if (usStageLen >= 7)
        {
            frame_len = (((USHORT)aucRxStage[4] << 8) | aucRxStage[5]) + 6;
            if (frame_len < 8 || frame_len > MB_TCP_BUF_SIZE) /* ← 新增：7变成8；8 = MBAP头7 + 最小PDU1 */
            {
                usStageLen = 0; // 非法帧，整块丢弃，避免永久错位
                return FALSE;
            }
            if (usStageLen >= frame_len)
            {
                memcpy(aucTCPBuf, aucRxStage, frame_len);
                usStageLen -= frame_len;
                memmove(aucRxStage, aucRxStage + frame_len, usStageLen);
                *ppucMBTCPFrame = aucTCPBuf;
                *usTCPLength = frame_len;
                return TRUE; // 只交给协议栈一帧
            }
        }

        // 2. 数据不够一帧，继续从 W5500 读，不再做 512 截断
        if (getSn_SR(MB_TCP_SOCKET) != SOCK_ESTABLISHED)
            return FALSE;
        rx_len = getSn_RX_RSR(MB_TCP_SOCKET);
        if (rx_len == 0)
            return FALSE;

        room = MB_TCP_BUF_SIZE - usStageLen;
        if (room == 0)
        {
            usStageLen = 0; // 防止死循环
            room = MB_TCP_BUF_SIZE;
        }
        if (rx_len > room)
            rx_len = room;
        // 新增：判断是否读取到完整数据 原：recv(MB_TCP_SOCKET, aucRxStage + usStageLen, rx_len);
        if (recv(MB_TCP_SOCKET, aucRxStage + usStageLen, rx_len) != rx_len)
            return FALSE; /* 必须 return，不能只是跳过累加 */
        s_last_rx_tick = xTaskGetTickCount();
        usStageLen += rx_len;
    }
}

/**
 * @brief 发送 Modbus 响应帧
 * @param pucMBTCPFrame 数据缓冲区
 * @param usTCPLength   数据长度
 */
BOOL xMBTCPPortSendResponse(const UCHAR *pucMBTCPFrame, USHORT usTCPLength)
{
    // 调用 W5500 发送函数
    // // 注意：send_tcp_socket_data 内部通常会处理发送缓冲区满的情况
    // send(MB_TCP_SOCKET, (UCHAR *)pucMBTCPFrame, usTCPLength);
    // return TRUE;

    /** 3. 发送响应帧 */
    if (send(MB_TCP_SOCKET, (UCHAR *)pucMBTCPFrame, usTCPLength) != usTCPLength)
        return FALSE;
    return TRUE;
}

/**
 * @brief 禁用 TCP 端口（关闭 Socket）
 */
void vMBTCPPortDisable(void)
{
    close(MB_TCP_SOCKET);
    usStageLen = 0; /* 关闭端口即丢残留半帧 */
}

extern uint8_t remote_mubiao_ip;
/**
 * @brief 轮询 Modbus TCP 端口，检查是否有新的请求
 * @return TRUE 如果有新的请求，FALSE 否则
 */
BOOL xMBTCPPortPollRequest(void)
{
    // 1. 检查 Socket 状态
    u8 sr = getSn_SR(MB_TCP_SOCKET);
    static u8 last_status = 0xFF;
    // 【新增】静态变量，记录上次尝试重连的时间
    static TickType_t last_reconnect_tick = 0;
    // 【新增】定义重连的最小间隔（例如 2000ms，即 2 秒）
    const TickType_t reconnect_interval = pdMS_TO_TICKS(2000);

    static u8 last_link = 0xFF;
    u8 link_up = (IINCHIP_READ(PHYCFGR) & 0x01) ? 1 : 0;
    if (link_up != last_link)
    {
#if UART_ENABLE
        printf("== [PHY] 链路%s (LINK=%d)\r\n",
               link_up ? "接通" : "断开(网线拔出?)", link_up);
#endif
        last_link = link_up;
        if (!link_up)
        {
            diag_inc(DIAG_CONN_DISCONNECT); // added content 断线一次
            close(MB_TCP_SOCKET);           // 关闭 Socket
            usStageLen = 0;                 /* 拔网线：丢残留半帧 */
            // 等待芯片真正关闭完成，否则下面 socket() 会被忽略
            uint32_t t0 = xTaskGetTickCount();
            while (getSn_SR(MB_TCP_SOCKET) != SOCK_CLOSED &&
                   (xTaskGetTickCount() - t0) < pdMS_TO_TICKS(50))
            {
                vTaskDelay(pdMS_TO_TICKS(1));
            }

            socket(MB_TCP_SOCKET, Sn_MR_TCP, usMBTCPPort, 0x00);
            IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 2); // 2. 配心跳
            listen(MB_TCP_SOCKET);
            last_reconnect_tick = xTaskGetTickCount(); // 记录上次重连时间
            last_status = 0xFF;
            return FALSE;
        }
    }

    // --- 1. 状态跳变检测与打印 ---
    if (sr != last_status)
    {
        switch (sr)
        {
        case SOCK_LISTEN:
#if UART_ENABLE
            printf(">> [W5500] 状态: 监听中 (LISTEN) 0x%02X, 等待客户端连接...\r\n", sr);
#endif
            break;
        case SOCK_ESTABLISHED:
        { /*调用函数获取 Socket MB_TCP_SOCKET 的本端和远端IP*/
            // 定义一个数组来存储 IP
            //             uint8_t peer_ip[4];
            //             getSn_DIPR(MB_TCP_SOCKET, peer_ip); // 获取本端 IP 地址
            // #if UART_ENABLE
            //             printf(">> [W5500] 状态: 连接成功 (ESTABLISHED)! 本端IP: %d.%d.%d.%d\r\n",
            //                    peer_ip[0], peer_ip[1], peer_ip[2], peer_ip[3]);
            // #endif
            usStageLen = 0; /* 新连接建立：清掉上一条连接的残留半帧 */
            uint8_t remote_ip[4];
            remote_mubiao_ip = 0;
            getSn_DIPR(MB_TCP_SOCKET, remote_ip); // 获取远端 IP 地址
            remote_mubiao_ip = remote_ip[3];
#if UART_ENABLE
            printf(">> [W5500] 状态: 连接成功 (ESTABLISHED) 0x%02X! 远端IP: %d.%d.%d.%d\r\n",
                   sr, remote_ip[0], remote_ip[1], remote_ip[2], remote_ip[3]);
#endif
            break;
        }
        case SOCK_CLOSE_WAIT:
#if UART_ENABLE
            printf("!! [W5500] 状态: 对方请求关闭 (CLOSE_WAIT) 0x%02X, 准备断开...\r\n", sr);
#endif
            break;
        case SOCK_CLOSED:
        {
            usStageLen = 0;                                      /* 重开前丢残留半帧 */
            socket(MB_TCP_SOCKET, Sn_MR_TCP, usMBTCPPort, 0x00); // 1. 开 Socket
            IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 2);         // 2. 配心跳
            listen(MB_TCP_SOCKET);                               // 3. 进 LISTEN
#if UART_ENABLE
            printf("!! [W5500] 状态: 连接已关闭 (CLOSED) 0x%02X\r\n", sr);
#endif
            last_reconnect_tick = xTaskGetTickCount();
            // last_reconnect_tick = now;
        }
        break;
        default:
#if UART_ENABLE
            printf("-- [W5500] 状态: SR=0x%02X MR=0x%02X IR=0x%02X PHY=0x%02X VER=0x%02X\r\n",
                   sr,
                   IINCHIP_READ(Sn_MR(MB_TCP_SOCKET)),
                   IINCHIP_READ(Sn_IR(MB_TCP_SOCKET)),
                   IINCHIP_READ(PHYCFGR),
                   IINCHIP_READ(VERSIONR));
            // printf("-- [W5500] 状态: 0x%02X\r\n", sr);
#endif
            break;
        }
        last_status = sr; // 更新记录
    }

    // 1. 正常连接状态：检查是否有数据
    if (sr == SOCK_ESTABLISHED)
    {
        /* ① 半帧超时：每 9ms 无条件检查一次，无新数据也能清掉残留 */
        (void)prvStageTimeout();

        /* ② 硬件缓冲够一个最小帧，或暂存区里已有完整帧 → 立刻通知协议栈
         *    后者解决"一个 TCP 段装两帧，第二帧被卡在暂存区"的丢帧问题 */
        if (getSn_RX_RSR(MB_TCP_SOCKET) > 0 || prvStageHasFullFrame())
        {
            xMBPortEventPost(EV_FRAME_RECEIVED);
            return TRUE;
        }
        return FALSE; // 连接正常但无数据
    }
    // if (sr == SOCK_ESTABLISHED)
    // {
    //     if (getSn_RX_RSR(MB_TCP_SOCKET) > 0)
    //     {
    //         xMBPortEventPost(EV_FRAME_RECEIVED);
    //         return TRUE;
    //     }
    //     return FALSE; // 连接正常但无数据
    // }

    // 2. 正常过渡状态：监听中、握手中，直接返回，不做处理
    if (sr == SOCK_LISTEN || sr == SOCK_SYNRECV)
    {
        return FALSE;
    }

    // 3. 【核心】异常状态处理（半开连接、拔网线、CLOSE_WAIT 等）
    // 只要不是上述正常状态，都视为异常，准备重连
    TickType_t now = xTaskGetTickCount();

    // 防抖机制：距离上次重连必须超过 2 秒，防止网络故障时 CPU 100% 空转
    if ((now - last_reconnect_tick) > reconnect_interval)
    {

#if UART_ENABLE // 打印日志（可选，方便调试）
                // printf("Socket Error (SR=0x%02X), Reconnecting...\r\n", sr);
#endif

        // 彻底关闭旧 Socket，释放 W5500 内部资源
        close(MB_TCP_SOCKET);
        usStageLen = 0; /* 断连即丢残留半帧，避免跨连接污染 */
        // 重新创建并监听
        socket(MB_TCP_SOCKET, Sn_MR_TCP, usMBTCPPort, 0x00); // 1. 开 Socket
        IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 2);         // 2. 配心跳
        listen(MB_TCP_SOCKET);                               // 3. 进 LISTEN

        // 【关键】重新开启 Keep-Alive（因为 close 会清空寄存器配置）
        // setSn_KPALVTR(MB_TCP_SOCKET, 1);
        IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 2);

        // 更新上次重连时间
        last_reconnect_tick = now;
    }

    return FALSE;
}
