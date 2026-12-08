#include "porttcp.h" // 把你自己写的头文件包含进来
#include "porttcp.h"
#include "w5500_conf.h"
#include "w5500.h"
// #include "wizchip_conf.h" // W5500 配置头文件
// #include "socket.h"       // W5500 Socket 头文件

// 接收缓冲区
static UCHAR aucTCPBuf[MB_TCP_BUF_SIZE];
// 记录当前接收到的数据长度
static USHORT usTCPBufLen = 0;

/**
 * @brief 初始化 Modbus TCP 端口
 * @param usTCPPort 监听端口（通常是 502）
 */
BOOL xMBTCPPortInit(USHORT usTCPPort)
{
    // 1. 初始化 Socket：模式为 TCP Server，端口为 usTCPPort
    // 参数：Socket号, 模式, 端口号, 标志位
    socket(MB_TCP_SOCKET, Sn_MR_TCP, usTCPPort, 0x00);

    // 2. 开启监听（进入 LISTEN 状态）
    listen(MB_TCP_SOCKET);

    return TRUE;
}

/**
 * @brief 获取接收到的 Modbus 请求帧
 * @param ppucMBTCPFrame 指向数据缓冲区指针的指针
 * @param usTCPLength    指向数据长度变量的指针
 */
BOOL xMBTCPPortGetRequest(UCHAR **ppucMBTCPFrame, USHORT *usTCPLength)
{
    uint8_t status;
    uint16_t rx_len;
    // 1. 获取当前 Socket 状态
    status = getSn_SR(MB_TCP_SOCKET);

    // 2. 如果处于连接状态（ESTABLISHED）
    if (status == SOCK_ESTABLISHED)
    {
        // 3. 获取接收缓冲区中有多少字节数据
        // rx_len = getSn_SR(MB_TCP_SOCKET);
        rx_len = getSn_RX_RSR(MB_TCP_SOCKET); // 对！接收缓冲区剩余字节数
        // printf("SR=0x%02X RSR=%u\r\n", status, rx_len);
        if (rx_len > 0)
        {
            // 4. 防止溢出
            if (rx_len > MB_TCP_BUF_SIZE)
                rx_len = MB_TCP_BUF_SIZE;
            // 5. 从 W5500 读取数据到本地缓冲区
            recv(MB_TCP_SOCKET, aucTCPBuf, rx_len);
            // 6. 更新长度，并将缓冲区地址传给 FreeModbus
            usTCPBufLen = rx_len;
            *ppucMBTCPFrame = aucTCPBuf;
            *usTCPLength = usTCPBufLen;
            return TRUE; // 告诉协议栈：有新数据了
        }
    }
    // 7. 如果 Socket 断开或关闭，尝试重新初始化
    else if (status == SOCK_CLOSED || status == SOCK_CLOSE_WAIT)
    {
        close(MB_TCP_SOCKET);
        socket(MB_TCP_SOCKET, Sn_MR_TCP, 502, 0x00);
        // socket(MB_TCP_SOCKET, Sn_MR_TCP, usTCPPortSaved, 0x00); /* 改这里 */
        listen(MB_TCP_SOCKET);
    }
    return FALSE; // 没有新数据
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
}

BOOL xMBTCPPortPollRequest(void)
{
    // u8 sr = getSn_SR(MB_TCP_SOCKET);
    // static u8 last_sr = 0;
    // if (sr != last_sr)
    // {
    //     // printf("Socket 0 State Change: 0x%02X -> 0x%02X\r\n", last_sr, sr);
    //     last_sr = sr;
    // }
    // if (sr == SOCK_CLOSE_WAIT || sr == SOCK_CLOSED)
    // {
    //     close(MB_TCP_SOCKET);
    //     socket(MB_TCP_SOCKET, Sn_MR_TCP, 502, 0x00);
    //     listen(MB_TCP_SOCKET);
    //     // printf("Socket 0 Re-listen...\r\n");
    // }

    // if (getSn_SR(MB_TCP_SOCKET) == SOCK_ESTABLISHED &&
    //     getSn_RX_RSR(MB_TCP_SOCKET) > 0)
    // {
    //     xMBPortEventPost(EV_FRAME_RECEIVED);
    //     return TRUE;
    // }
    // return FALSE;

    u8 sr = getSn_SR(MB_TCP_SOCKET);

    // 正常状态：监听中、握手中、已连接
    if (sr != SOCK_LISTEN && sr != SOCK_SYNRECV && sr != SOCK_ESTABLISHED)
    {
        static u8 last_bad = 0xFF;
        if (sr != last_bad)
        {
            printf("Socket abnormal SR=0x%02X, re-open\r\n", sr);
            last_bad = sr;
        }
        close(MB_TCP_SOCKET);
        socket(MB_TCP_SOCKET, Sn_MR_TCP, 502, 0x00);
        listen(MB_TCP_SOCKET);
        printf("Socket re-open: SR=0x%02X\r\n", getSn_SR(MB_TCP_SOCKET));
        return FALSE;
    }

    if (sr == SOCK_ESTABLISHED && getSn_RX_RSR(MB_TCP_SOCKET) > 0)
    {
        xMBPortEventPost(EV_FRAME_RECEIVED);
        return TRUE;
    }
    return FALSE;
}
