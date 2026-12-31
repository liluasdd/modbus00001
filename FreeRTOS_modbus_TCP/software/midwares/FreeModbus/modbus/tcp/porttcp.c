#include "porttcp.h" // Modbus TCP 端口层头文件
#include "w5500_conf.h"
#include "w5500.h"
#include <string.h>
#include "socket.h"
// #include "wizchip_conf.h" // W5500 芯片配置头文件
// #include "socket.h"       // W5500 Socket 接口头文件
/* ----------------------- 新增内容开始 ----------------------------------*/
#include "modbus_diag.h"
#include "gpio.h"

static TickType_t s_last_rx_tick = 0;
#define MB_TCP_FRAME_TIMEOUT_MS 500

/* ---------------- W5500 运行期自愈 / 断链检测参数 ---------------- */
#define MB_HEALTH_PERIOD_MS 500 /* 每 500ms 检查一次芯片状态，周期不宜过小 */
#define MB_HEAL_MIN_GAP_MS 3000 /* 两次硬复位之间至少间隔 3s */
#define MB_PHY_RESTART_MS 3000  /* 链路持续断开 3s 后才重启 PHY，避免来回抖动 */
#define MB_VER_FAIL_MAX 3       /* 连续 3 轮(1.5s)版本号都读错才硬复位，防单次 SPI 误码误判 */
#define MB_LINK_DN_MAX 5        /* 连续 5 次(约45ms)读到链路 DOWN 才认定真断链 */
#define MB_SOCK_FAIL_MAX 3      /* 连续 3 次打开 socket 失败才判定芯片异常并复位 */

static TickType_t s_health_tick = 0;    /* 上次健康检查的时刻 */
static TickType_t s_link_down_tick = 0; /* 链路断开的起始时刻，0 表示链路正常 */
static TickType_t s_last_heal_tick = 0; /* 上次硬复位的时刻，用于限制复位频率 */
static u8 s_ver_fail_cnt = 0;           /* 连续读错版本号的轮数（防误判） */
static u8 s_sock_fail_cnt = 0;          /* 连续打开 socket / listen 失败的次数 */

// 以太网收发缓冲区
static UCHAR aucTCPBuf[MB_TCP_BUF_SIZE];
// W5500 RX 暂存区：一次轮询读到的数据可能不足一帧，先在这里拼包
static UCHAR aucRxStage[MB_TCP_BUF_SIZE];
// 暂存区中已缓存的字节数
static USHORT usStageLen = 0;
// 监听端口号，由 xMBTCPPortInit 传入，未初始化前使用默认值 502
static USHORT usMBTCPPort = 502;

/* 判断暂存区里是否已经凑够一整帧。这里只按 MBAP 头部的长度字段估算，
 * 不做完整协议解析，避免和 GetRequest 的解析逻辑重复。
 * 返回 TRUE = 暂存区已有完整帧，FALSE = 数据还不够一帧 */
static BOOL prvStageHasFullFrame(void)
{
    USHORT fl;
    if (usStageLen < 7)
        return FALSE;
    fl = MB_TCP_FRAME_LEN(aucRxStage);
    if (fl < MB_TCP_MIN_FRAME || fl > MB_TCP_BUF_SIZE)
        return FALSE; /* 长度字段非法，交给 GetRequest 丢弃 */
    return (usStageLen >= fl) ? TRUE : FALSE;
}

/* 暂存区里有半帧数据、但超过 MB_TCP_FRAME_TIMEOUT_MS 没有新数据时清空暂存区，
 * 防止上一轮 poll 残留的残帧被 GetRequest 误判成"正常帧" */
static BOOL prvStageTimeout(void)
{
    if (usStageLen == 0)
        return FALSE;
    if ((xTaskGetTickCount() - s_last_rx_tick) <= pdMS_TO_TICKS(MB_TCP_FRAME_TIMEOUT_MS))
        return FALSE;
    usStageLen = 0;
    diag_inc(DIAG_MALFORMED_PKT); /* 超时清空，并计入"畸形帧"统计 */
    return TRUE;
}

/**
 * @brief 初始化 Modbus TCP 端口
 * @param usTCPPort 监听端口号，一般为 502
 */
BOOL xMBTCPPortInit(USHORT usTCPPort)
{
    /*1. 打开 Socket，工作在 TCP Server 模式，监听 usTCPPort
    端口号、模式、缓冲区大小、标志位均按默认配置*/
    usMBTCPPort = usTCPPort; /* 记录端口号，供后续重连时复用 */
    socket(MB_TCP_SOCKET, Sn_MR_TCP, usMBTCPPort, 0x00);

    /* 关闭硬件自动保活 */
    IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 0); /* 关闭自动保活，避免芯片主动断链 */

    /** 进入监听状态，等待客户端连接 LISTEN */
    listen(MB_TCP_SOCKET);

    /* 关闭 socket0 的硬件保活，双保险 */
    IINCHIP_WRITE(Sn_KPALVTR(0), 0);

    return TRUE;
}

/**
 * @brief 从 W5500 读取 Modbus 请求帧
 * @param ppucMBTCPFrame 输出：指向完整帧的缓冲区首地址
 * @param usTCPLength    输出：该帧的字节长度
 */
BOOL xMBTCPPortGetRequest(UCHAR **ppucMBTCPFrame, USHORT *usTCPLength)
{
    uint16_t rx_len, frame_len, room;

    if (usStageLen > 0 &&
        (xTaskGetTickCount() - s_last_rx_tick) > pdMS_TO_TICKS(MB_TCP_FRAME_TIMEOUT_MS))
    {
        usStageLen = 0;
        diag_inc(DIAG_MALFORMED_PKT); /* 超时清空，并计入"畸形帧"统计 */
    }

    for (;;) // 循环接收，直到凑够一帧或没有新数据
    {
        /* 1. 先检查暂存区里是否已有完整帧，按 MBAP 的 Length 字段判断
         *    MBAP 头 = 7 字节 = TID(2) + PID(2) + Length(2) + UID(1)
         *    长度不足 7 字节时 UID 还没收到，无法判断帧长，先继续收
         *    frame_len = Length + 6，因为 Length 不包含 UID 之前的 6 字节头
         *    TID+PID+Length 共 6 字节，再加 1 字节 UID 才是 7 字节 MBAP 头
         *    正常最小帧 = 8 字节 = 7(MBAP头) + 1(最小PDU)
         *    Length 为 0/1 的异常帧直接丢弃
         */
        if (usStageLen >= 7)
        {
            frame_len = MB_TCP_FRAME_LEN(aucRxStage);
            if (frame_len < MB_TCP_MIN_FRAME || frame_len > MB_TCP_BUF_SIZE) /* 最小帧 8 = MBAP头7 + 最小PDU1 */
            {
                usStageLen = 0; // 长度非法，整段丢弃并复位暂存区
                return FALSE;
            }
            if (usStageLen >= frame_len)
            {
                memcpy(aucTCPBuf, aucRxStage, frame_len);
                usStageLen -= frame_len;
                memmove(aucRxStage, aucRxStage + frame_len, usStageLen);
                *ppucMBTCPFrame = aucTCPBuf;
                *usTCPLength = frame_len;
                return TRUE; // 取到完整帧，交给协议栈解析
            }
        }

        // 2. 暂存区还不够一帧，继续从 W5500 接收缓冲区读取，单次最多 512 字节
        if (getSn_SR(MB_TCP_SOCKET) != SOCK_ESTABLISHED)
            return FALSE;
        rx_len = getSn_RX_RSR(MB_TCP_SOCKET);
        if (rx_len == 0)
            return FALSE;

        room = MB_TCP_BUF_SIZE - usStageLen;
        if (room == 0)
        {
            usStageLen = 0; // 暂存区已满仍凑不成帧，丢弃重新开始
            room = MB_TCP_BUF_SIZE;
        }
        if (rx_len > room)
            rx_len = room;
        // 读取数据并追加到暂存区尾部
        if (recv(MB_TCP_SOCKET, aucRxStage + usStageLen, rx_len) != rx_len)
            return FALSE; /* 读取失败直接返回，等下一轮再试 */
        s_last_rx_tick = xTaskGetTickCount();
        usStageLen += rx_len;
    }
}

/**
 * @brief 发送 Modbus 响应帧
 * @param pucMBTCPFrame 待发送的帧数据
 * @param usTCPLength   帧长度
 */
BOOL xMBTCPPortSendResponse(const UCHAR *pucMBTCPFrame, USHORT usTCPLength)
{
    // 直接通过 W5500 发送
    // // 旧的 send_tcp_socket_data 封装已不再使用
    // send(MB_TCP_SOCKET, (UCHAR *)pucMBTCPFrame, usTCPLength);
    // return TRUE;

    /** 3. 调用 socket 发送接口 */
    if (send(MB_TCP_SOCKET, (UCHAR *)pucMBTCPFrame, usTCPLength) != usTCPLength)
        return FALSE;
    return TRUE;
}

/**
 * @brief 关闭 TCP 连接并释放 Socket
 */
void vMBTCPPortDisable(void)
{
    close(MB_TCP_SOCKET);
    usStageLen = 0; /* 同时清空暂存区，避免残帧影响下一次连接 */
}

extern uint8_t remote_mubiao_ip;

/**
 * @brief W5500 运行期自愈检查
 * @return TRUE = 本轮已做过复位/重连处理，调用方应跳过本周期其余逻辑；FALSE = 无需处理
 *
 * 自愈动作覆盖以下三类异常：
 *  - 网络侧异常：网线被拔、对端交换机断电、PHY 自协商失败；
 *    链路持续断开 3s 就重启 PHY，让芯片重新自协商；
 *  - SPI 通信异常：SPI 误码导致读回 0xFF，socket 状态机随之错乱；
 *    以 VERSIONR 是否读到 0x04 作为芯片在线的判据；
 *  - socket()/listen() 异常：OPEN 失败或状态机卡死；
 *    检查 Sn_SR 是否停在 SOCK_INIT，必要时整芯片复位重来。
 */
static BOOL prvW5500HealthCheck(void)
{
  TickType_t now = xTaskGetTickCount();
  u8 ver;
  u8 i;
  u8 ok;

  if ((now - s_health_tick) < pdMS_TO_TICKS(MB_HEALTH_PERIOD_MS))
    return FALSE;
  s_health_tick = now;

  /* 第一步：检查 SPI 通信是否正常 */
  /* 连读 3 次，任意一次读到 0x04 就认为芯片在线。
   * 单次 SPI 误码不能当成芯片失联，否则会误触发硬复位、把正在工作的连接打断，
   * 表现就是“连上一会就断、断一会又连上”的死循环。 */
  ok = 0;
  for (i = 0; i < 3; i++)
  {
    ver = IINCHIP_READ(VERSIONR);
    if (ver == 0x04)
    {
      ok = 1;
      break;
    }
  }

  if (ok)
  {
    s_ver_fail_cnt = 0;
  }
  else if (++s_ver_fail_cnt >= MB_VER_FAIL_MAX)
  {
    s_ver_fail_cnt = 0;
    if ((now - s_last_heal_tick) >= pdMS_TO_TICKS(MB_HEAL_MIN_GAP_MS))
    {
      s_last_heal_tick = now;
#if UART_ENABLE
      printf("!! [W5500] VERSIONR=0x%02X 连续读错，执行硬复位 (SPIerr=%lu)\r\n",
             ver, (unsigned long)g_wiz_spi_err);
#endif
      diag_inc(DIAG_CONN_DISCONNECT);
      w5500_reinit_fast(); /* 硬复位芯片，重新配置 MAC/IP，重新打开 socket 并 listen */
      usStageLen = 0;
      s_sock_fail_cnt = 0;
      s_link_down_tick = 0;
    }
    return TRUE;
  }

  /* 第二步：检查 PHY 链路，持续断开 3s 才重启 PHY 自协商 */
  if (!w5500_link_up())
  {
    if (s_link_down_tick == 0)
    {
      s_link_down_tick = now; /* 记录链路断开的起始时刻，等待 3s 观察窗口 */
    }
    else if ((now - s_link_down_tick) >= pdMS_TO_TICKS(MB_PHY_RESTART_MS))
    {
      s_link_down_tick = now; /* 重启后重新计时，避免连续重启 PHY */
#if UART_ENABLE
      printf("!! [W5500] 链路持续断开，重启 PHY 自协商 (PHYCFGR=0x%02X)\r\n",
             IINCHIP_READ(PHYCFGR));
#endif
      w5500_phy_restart();
    }
  }
  else
  {
    s_link_down_tick = 0;
  }

  return FALSE;
}

/**
 * @brief 重新打开 socket 并进入监听状态，失败计数达到上限后整芯片复位
 * @return TRUE = 成功进入 LISTEN
 */
static BOOL prvReopenListen(void)
{
  usStageLen = 0;

  if (w5500_open_listen(usMBTCPPort))
  {
    s_sock_fail_cnt = 0;
    return TRUE;
  }

  if (++s_sock_fail_cnt >= MB_SOCK_FAIL_MAX)
  {
    s_sock_fail_cnt = 0;
#if UART_ENABLE
    printf("!! [W5500] socket/listen 连续失败，执行硬复位 (SR=0x%02X)\r\n",
           getSn_SR(MB_TCP_SOCKET));
#endif
    w5500_reinit_fast();
  }
  return FALSE;
}
/**
 * @brief 轮询 Modbus TCP 连接状态与接收事件
 * @return TRUE 表示有待处理事件，FALSE 表示暂无
 */
BOOL xMBTCPPortPollRequest(void)
{
    /* 0. 每 500ms 做一次自愈检查：芯片是否在线、PHY 链路是否正常、socket 是否卡死
     *    出现异常时本轮直接返回，不继续执行后面的 socket 处理逻辑 */
    if (prvW5500HealthCheck())
        return FALSE;

    // 1. 读取 Socket 状态
    u8 link_up = 0;
    u8 sr = getSn_SR(MB_TCP_SOCKET);
    static u8 last_status = 0xFF;
    // 记录上一次连接状态，避免同一状态反复打印日志
    static TickType_t last_reconnect_tick = 0;
    // 重连最小间隔：socket 停在 CLOSED 时每 2 秒最多重开一次
    const TickType_t reconnect_interval = pdMS_TO_TICKS(2000);

    static u8 last_link = 1;        /* 初始假定链路正常，避免上电首帧误报断开 */
    static u8 link_dn_cnt = 0;      /* 连续读到 DOWN 的计数，用于防抖 */
    link_up = w5500_link_up();
    if (!link_up)
    {
        if (link_dn_cnt < MB_LINK_DN_MAX)
            link_dn_cnt++;
    }
    else
    {
        link_dn_cnt = 0;
    }
    if ((link_up && !last_link) || (!link_up && link_dn_cnt >= MB_LINK_DN_MAX))
    {
#if UART_ENABLE
        printf("== [PHY] 链路%s (LINK=%d)\r\n",
               link_up ? "恢复" : "断开(需连续确认)", link_up);
#endif
        if (link_up || link_dn_cnt >= MB_LINK_DN_MAX)
            last_link = link_up;
        if (!link_up && link_dn_cnt >= MB_LINK_DN_MAX)
        {
            diag_inc(DIAG_CONN_DISCONNECT); // 新增：记录一次断链
            close(MB_TCP_SOCKET);           // 关闭 Socket
            usStageLen = 0;                 /* 清空暂存区 */
            // 等待芯片把 socket 真正关掉，否则紧接着调 socket() 会失败
            uint32_t t0 = xTaskGetTickCount();
            while (getSn_SR(MB_TCP_SOCKET) != SOCK_CLOSED &&
                   (xTaskGetTickCount() - t0) < pdMS_TO_TICKS(50))
            {
                vTaskDelay(pdMS_TO_TICKS(1));
            }

            prvReopenListen();                          /* 重开 socket + 配置 + LISTEN，内部带校验 */
            last_reconnect_tick = xTaskGetTickCount();  // 记录本次重连时刻
            last_status = 0xFF;
            return FALSE;
        }
    }

    // --- 2. 状态变化时打印日志 ---
    if (sr != last_status)
    {
        switch (sr)
        {
        case SOCK_LISTEN:
#if UART_ENABLE
            printf(">> [W5500] 状态: 进入监听 (LISTEN) 0x%02X, 等待客户端连接...\r\n", sr);
#endif
            break;
        case SOCK_ESTABLISHED:
        { /* 连接建立后，读取 Socket MB_TCP_SOCKET 的对端 IP */
            // 旧实现：把对端 IP 存到局部数组
            //             uint8_t peer_ip[4];
            //             getSn_DIPR(MB_TCP_SOCKET, peer_ip); // 读取对端 IP 地址
            // #if UART_ENABLE
            //             printf(">> [W5500] 状态: 连接建立 (ESTABLISHED)! 对端IP: %d.%d.%d.%d\r\n",
            //                    peer_ip[0], peer_ip[1], peer_ip[2], peer_ip[3]);
            // #endif
            usStageLen = 0; /* 新连接建立，清空暂存区，避免上一次连接的残帧混进来 */
            uint8_t remote_ip[4];
            remote_mubiao_ip = 0;
            getSn_DIPR(MB_TCP_SOCKET, remote_ip); // 读取对端 IP
            remote_mubiao_ip = remote_ip[3];
#if UART_ENABLE
            printf(">> [W5500] 状态: 连接建立 (ESTABLISHED) 0x%02X! 对端IP: %d.%d.%d.%d\r\n",
                   sr, remote_ip[0], remote_ip[1], remote_ip[2], remote_ip[3]);
#endif
            break;
        }
        case SOCK_CLOSE_WAIT:
#if UART_ENABLE
            printf("!! [W5500] 状态: 对端已断开 (CLOSE_WAIT) 0x%02X, 准备重连...\r\n", sr);
#endif
            break;
        case SOCK_CLOSED:
        {
            usStageLen = 0;                              /* 清空暂存区 */
            prvReopenListen();                           /* 重开 socket + 配置 + LISTEN，内部带校验 */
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
        last_status = sr;
    }

    /* socket 停在 CLOSED 时每 2 秒重开一次 LISTEN。
     * 不能每个轮询周期(9ms)都重开，高频 socket() 命令会把芯片内部状态搞乱，
     * 表现就是“连上一会就断、断一会又连上”的死循环。 */
    if (sr == SOCK_CLOSED)
    {
        if ((xTaskGetTickCount() - last_reconnect_tick) >= reconnect_interval)
        {
            prvReopenListen();
            last_reconnect_tick = xTaskGetTickCount();
        }
        return FALSE;
    }

    // 3. 连接已建立：检查是否有待处理的数据帧
    if (sr == SOCK_ESTABLISHED)
    {
        /* 每个轮询周期(约9ms)检查一次暂存区是否超时，防止残帧一直堆着 */
        (void)prvStageTimeout();

        /* 收到数据、或暂存区已凑够整帧，就投递事件交给协议栈解析；
         * 这样即使 TCP 分包到达，也能在凑齐整帧后一次性处理 */
        if (getSn_RX_RSR(MB_TCP_SOCKET) > 0 || prvStageHasFullFrame())
        {
            xMBPortEventPost(EV_FRAME_RECEIVED);
            return TRUE;
        }
        return FALSE; // 暂无待处理帧
    }
    // if (sr == SOCK_ESTABLISHED)
    // {
    //     if (getSn_RX_RSR(MB_TCP_SOCKET) > 0)
    //     {
    //         xMBPortEventPost(EV_FRAME_RECEIVED);
    //         return TRUE;
    //     }
    //     return FALSE; // 暂无待处理帧
    // }

    // 4. 处于监听/半连接阶段，属于正常过渡状态，无需处理
    if (sr == SOCK_LISTEN || sr == SOCK_SYNRECV)
    {
        return FALSE;
    }

    // 5. 其余状态（如 CLOSE_WAIT 等）按异常处理，限频重连
    // 重连动作有最小间隔限制，避免高频操作打乱芯片内部状态
    TickType_t now = xTaskGetTickCount();

    // 距上次重连超过 2 秒才允许再次重连，避免空转把 CPU 占满
    if ((now - last_reconnect_tick) > reconnect_interval)
    {

#if UART_ENABLE // 调试时可打开下面的日志
                // printf("Socket Error (SR=0x%02X), Reconnecting...\r\n", sr);
#endif

        // 先关闭 Socket，让 W5500 回到干净状态
        close(MB_TCP_SOCKET);
        usStageLen = 0; /* 同时清空暂存区，丢弃不完整的旧数据 */
        /* 直接调用 w5500_open_listen，其内部会完成 OPEN 与 LISTEN；
         * 若 Sn_SR 一直停在 SOCK_INIT，说明芯片状态机异常，
         * 连续失败 3 次后 prvReopenListen 内部会触发整芯片复位 */
        prvReopenListen();

        // 记录本次重连时刻
        last_reconnect_tick = now;
    }

    return FALSE;
}
