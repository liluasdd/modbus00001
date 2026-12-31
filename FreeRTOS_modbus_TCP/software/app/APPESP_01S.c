#include "gpio.h"

#if esp8266_01s_ON
#include "APPESP01S.h"
#include "porttcp.h"      /* MBAP 公共宏：MB_TCP_FRAME_LEN / MB_TCP_MIN_FRAME / MB_TCP_OFF_* */
#include "user_mb_app.h"  /* 本地从站寄存器表：usSRegHoldBuf / S_REG_HOLDING_* */
#include "bsp_watchdog.h" /* feed_watchdog：长等待期间必须自己喂狗，否则 IWDG 6.4s 复位 */

/* 本地保持寄存器表，定义在 user_mb_app.c，W5500 从站侧读它应答主站 */
extern USHORT usSRegHoldBuf[S_REG_HOLDING_NREGS];

#define MB_TCP_MAX_FRAME 260        /* MBAP 7 + PDU 最大 253 */
#define MB_TCP_FRAME_TIMEOUT_MS 500 /* 半帧超时：残帧 500ms 没有新字节就丢弃 */

/* 1 = 把每条 AT 命令、ESP 回的每一行、发出的原始字节都打到串口1，排查链路专用
 * 链路通了之后改成 0，只保留 TX/RX 结果打印 */
#define ESP_AT_TRACE 1

/* ----------------- ESP 主站（客户端）轮询参数 ----------------- */
/* 主循环周期必须远小于单次响应超时：以前 500ms，对端响应稍慢就整轮被跳过，
 * 一帧数据要等半秒才轮到解析。20ms 只做"看一眼有没有数据"，CPU 开销可忽略 */
#define ESP_TASK_LOOP_MS 100 /* 任务主循环周期：一轮里先收帧解析，再发下一帧 */
#define ESP_MB_POLL_MS 1000  /* 轮询周期：多久发一次 FC=03 读请求 */
/* 单次等响应超时。实测 PC 上的从站/监听端回包要 1.5~2 秒（500ms 时日志里
 * 每帧都是 TIMEOUT + 3 次重发，而数据其实 2 秒后才到） */
#define ESP_MB_TIMEOUT_MS 2000           /* 单次请求等响应的超时 */
#define ESP_MB_MAX_RETRY 1               /* 超时后同 TID 重发次数，用尽则等下一轮 */
#define ESP_MB_UNIT_ID 0x01              /* 目标从站的 UID（Modbus 从站地址） */
#define ESP_MB_START S_REG_HOLDING_START /* 起始地址：直接映射到本地保持寄存器表 */
/* 首次联调先读 10 个：PC 上的从站模拟器通常只配了十几个寄存器，
 * 一上来就要 125 个会被回异常码 02（非法数据地址），表现为永远收不到正常响应。
 * 链路跑通后改成 S_REG_HOLDING_NREGS(125)，一帧读满整表（响应 259 字节，仍在上限内） */
#define ESP_MB_NREG 10

/* ----------------- 远端主站（PC 上的 Modbus 从站/监听端）地址 ----------------- */
/* 只改这两行就能换目标，别在别处再写死 IP 和端口 */
#define ESP_REMOTE_IP "192.168.137.1" /* PC 的 IP（Windows 热点网关默认就是它） */
#define ESP_REMOTE_PORT 505           /* PC 上监听端使用的端口 */
#define ESP_RECONNECT_MS 3000         /* 断线后每隔多久重试一次 CIPSTART */
/* 连续这么多次重连都失败，就认为模块自己卡住了（AT 都可能不回），改走 AT+RST 硬重启 */
#define ESP_RECONNECT_FAIL_MAX 5
/* 链路健康标志占用本地保持寄存器表的最后一个（当前只同步 1~10，末尾是空的）。
 * 远端断线后表里剩下的还是旧值，W5500 侧主站读到"看着正常其实已过期"的数据，
 * 工业场景下很危险，所以专门留一个寄存器告诉上位机这批数据能不能信：
 *   1 = 链路在线且最近 ESP_MB_HEALTH_MAX_AGE_MS 内收到过合法响应
 *   0 = 链路断开或响应超时，其余寄存器的值是陈旧的
 * 注意：将来把 ESP_MB_NREG 改成读满整表时，要同步改成 S_REG_HOLDING_NREGS - 1 */
#define ESP_MB_HEALTH_IDX (S_REG_HOLDING_NREGS - 1)
#define ESP_MB_HEALTH_MAX_AGE_MS 3000
/* WiFi 账号：只在这里改，别在命令字符串里写死 */
#define ESP_WIFI_SSID "DESKTOP46"
#define ESP_WIFI_PWD "123789456"
#define ESP_JOIN_TIMEOUT_MS 20000u /* 单次 CWJAP 等待：热点开 DHCP 慢的时候 15 秒不够 */
#define ESP_JOIN_MAX_TRY 3         /* CWJAP 最多重试几次 */

esp_ring_t esp_rx_ring;
extern volatile uint32_t g_wdt_last_feed_tick;
extern volatile uint32_t g_esp_uart2_err_count;
extern volatile uint32_t g_esp_uart2_rx_bytes; /* 中断里累计的实收字节数：判断 PA3 到底有没有电平变化 */
extern uint32_t task_heartbeat[3];

/* 当前 +IPD 载荷还剩多少字节没取走（跨调用保持，只有 esp_at_task 一个消费者） */
static int s_ipd_left = 0;

void esp_ring_init(void)
{
    taskENTER_CRITICAL();
    (void)ESP_UART.Instance->SR;
    (void)ESP_UART.Instance->DR;
    esp_rx_ring.head = 0;
    esp_rx_ring.tail = 0;
    taskEXIT_CRITICAL();
    s_ipd_left = 0;
}

/* 中断里调用：单字节入队 */
void esp_ring_push_isr(uint8_t ch)
{
    uint16_t next = (esp_rx_ring.head + 1) % ESP_RX_BUF_SIZE;
    if (next != esp_rx_ring.tail)
    {
        esp_rx_ring.buf[esp_rx_ring.head] = ch;
        esp_rx_ring.head = next;
    }
}

/* 任务里调用：取一行（以 \n 结束） */
int esp_ring_pop_line(char *out, int maxlen)
{
    int i = 0;
    while (esp_rx_ring.tail != esp_rx_ring.head && i < maxlen - 1)
    {
        uint8_t ch = esp_rx_ring.buf[esp_rx_ring.tail];
        esp_rx_ring.tail = (esp_rx_ring.tail + 1) % ESP_RX_BUF_SIZE;
        out[i++] = ch;
        if (ch == '\n')
            break;
    }
    out[i] = '\0';
    return i;
}

/* 只看 ring 头部是不是 "+IPD,"，一个字节都不消费
 * 等 AT 应答期间用它保护数据帧：+IPD 载荷必须留给 esp_recv_ipd，
 * 若被 esp_ring_pop_line 按行读走，二进制载荷会被 0x0A 截断，整帧报废 */
static int esp_ring_peek_is_ipd(void)
{
    static const uint8_t tag[5] = {'+', 'I', 'P', 'D', ','};
    uint16_t t = esp_rx_ring.tail;
    int i;

    for (i = 0; i < 5; i++)
    {
        if (t == esp_rx_ring.head)
            return 0; /* 不足 5 字节，还判断不出，等下一轮 */
        if (esp_rx_ring.buf[t] != tag[i])
            return 0;
        t = (uint16_t)((t + 1) % ESP_RX_BUF_SIZE);
    }
    return 1;
}

/* 生成建链命令，端口改宏就行，不用在字符串里数位 */
static const char *esp_cipstart_cmd(void)
{
    static char cmd[64];
    snprintf(cmd, sizeof(cmd), "AT+CIPSTART=\"TCP\",\"%s\",%d\r\n",
             ESP_REMOTE_IP, (int)ESP_REMOTE_PORT);
    return cmd;
}

static void esp_uart_send(const char *s)
{
#if ESP_AT_TRACE
    printf("[AT>] %s", s); /* s 自带 \r\n，不再补换行 */
#endif
    HAL_StatusTypeDef esp_tx_rc = HAL_UART_Transmit(&ESP_UART, (uint8_t *)s, strlen(s), 1000);
#if ESP_AT_TRACE
    printf("[AT>] tx_done rc=%d len=%u\r\n", (int)esp_tx_rc, (unsigned)strlen(s));
#else
    (void)esp_tx_rc;
#endif
}

/* 发送原始数据 */
static void esp_uart_send_raw(uint8_t *d, uint16_t len)
{
#if ESP_AT_TRACE
    int k;
    printf("[RAW>] %u bytes:", (unsigned)len);
    for (k = 0; k < (int)len; k++)
        printf(" %02X", d[k]);
    printf("\r\n");
#endif
    HAL_UART_Transmit(&ESP_UART, d, len, 1000);
}

/* 只等 expect 关键词，不发命令、不清缓冲
 * 供“数据已经自己发出去了”的场景复用（例如 CIPSEND 发完原始数据后等 SEND OK） */
static int at_wait_expect(const char *expect, uint32_t timeout_ms)
{
    char line[256];
    /* 累计缓冲：串口字节是边收边取的，esp_ring_pop_line 在环空时会返回“半行”。
     * 实测 CWJAP 的 "WIFI GOT IP" 被拆成 "WIFI G" 和 "OT IP" 两次返回，
     * 逐行 strstr 永远匹配不到 → 必须把片段拼起来再找。
     * 用 static 放 .bss，不额外吃本任务已经很紧张的栈 */
    static char acc[256];
    int acc_len = 0;
    int n = 0;
    TickType_t start = xTaskGetTickCount();
    /* 兜底计数：即使 tick 因为调度器异常不再递增，循环也会退出，不会死等 */
    uint32_t guard = timeout_ms * 200u;

    acc[0] = '\0';

    /* 等待期间自己喂狗：CWJAP 最长要等 15 秒，这期间不补喂就会被 IWDG 6.4 秒拉复位 */
    feed_watchdog();

    while (((xTaskGetTickCount() - start) < pdMS_TO_TICKS(timeout_ms)) && (guard > 0u))
    {
        guard--;
        feed_watchdog();

        if (esp_ring_peek_is_ipd())
        {
            // printf("[ESP1-2]\r\n");
            return 0;
        }

        n = esp_ring_pop_line(line, sizeof(line));
        if (n > 0)
        {
            // #if ESP_AT_TRACE
            //             printf("[ESP1-3] %s", line);
            //             if (line[n - 1] != '\n')
            //                 printf("\r\n"); /* 半行也要换行，否则日志全挤在一行 */
            // #endif
            /* 拼接片段，超长时只保留最新的一半（关键词都很短，够用） */
            if (acc_len + n > (int)sizeof(acc) - 1)
            {
                int keep = (int)sizeof(acc) / 2;
                if (n >= keep)
                {
                    memmove(acc, line + (n - keep), (size_t)keep);
                    acc_len = keep;
                }
                else
                {
                    memmove(acc, acc + acc_len - (keep - n), (size_t)(keep - n));
                    acc_len = keep - n;
                }
                acc[acc_len] = '\0';
            }
            memcpy(acc + acc_len, line, (size_t)n);
            acc_len += n;
            acc[acc_len] = '\0';

            if (expect && strstr(acc, expect))
                return 0;
            /* 模块还在执行上一条命令时会回 "busy p..."（典型是 CWJAP 还没跑完又来新命令），
             * 这不是失败，交给 at_send_expect 等它闲下来把同一条命令重发 */
            if (strstr(acc, "busy p"))
                return -3;
            /* 模块明确拒绝发送时必须立刻返回，否则会白等满 2 秒才超时：
             * SEND FAIL       = socket 发送缓冲满 / 对端接收窗口为 0
             * link is not valid = 连接已被对端关闭，模块还没来得及报 CLOSED */
            if (strstr(acc, "SEND FAIL") || strstr(acc, "link is not valid"))
                return -1;
            if (strstr(acc, "ERROR") || strstr(acc, "CLOSED"))
                return -1;
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }

    // printf("[ESP1-4] timeout %lu ms expect=\"%s\" rx=%lu err=%lu ring=%u task2_age=%lu\r\n",
    //        (unsigned long)timeout_ms,
    //        (expect != NULL) ? expect : "",
    //        (unsigned long)g_esp_uart2_rx_bytes,
    //        (unsigned long)g_esp_uart2_err_count,
    //        (unsigned)((esp_rx_ring.head + ESP_RX_BUF_SIZE - esp_rx_ring.tail) % ESP_RX_BUF_SIZE),
    //        (unsigned long)(HAL_GetTick() - task_heartbeat[1]));
    return -2;
}

/* 发命令并等待 expect 关键词，带超时
 * 返回 0=成功  -1=ERROR/CLOSED  -2=超时  -3=模块一直 busy */
int at_send_expect(const char *cmd, const char *expect, uint32_t timeout_ms)
{
    int rc = -2;
    int i;

    /* "busy p..." 说明模块还没跑完上一条命令（CWJAP 可能要十几秒），
     * 这时重发同一条命令，不能直接当失败继续往下走 */
    for (i = 0; i < 4; i++)
    {
        esp_ring_init(); // 清接收缓冲
        esp_uart_send(cmd);
        rc = at_wait_expect(expect, timeout_ms);
        if (rc != -3)
            return rc;
#if UART_ENABLE
        printf("[ESP] module busy, resend (%d)\r\n", i + 1);
#endif
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    return rc;
}

/* 累积缓冲：+IPD 载荷攒到这里，够一帧才切。放在 esp_tcp_send 之前是因为
 * 等 '>' 期间也要能把挡在前面的残留载荷搬进来（否则提示符永远被埋住） */
static uint8_t mb_rx[MB_TCP_MAX_FRAME];
static uint16_t mb_rx_len = 0;
static TickType_t s_last_rx_tick = 0;

/* 发送 TCP 数据
 * @param data 数据指针
 * @param len 数据长度
 * @return 0 成功  -1 失败(ERROR/CLOSED)  -2 超时(没等到 SEND OK)
 *         -3 模块忙(busy p...)，数据没发，调用方稍后重试
 * 注意：没等到 '>' 提示符时仍然会把数据发出去，因为模块收到 AT+CIPSEND
 *       就已经进入等数据状态，' >' 只是通知。此时成败由 SEND OK 决定
 */
int esp_tcp_send(uint8_t *data, uint16_t len)
{
    int got_gt = 0;
    char cmd[32];
    uint16_t need;
    // 等 '>' 提示
    char line[64];
    if (data == NULL)
        return -1;

    /* 下限 8 = MBAP 7 + 最小 PDU 1，上限 260 = MBAP 7 + PDU 253
     * 异常响应只有 9 字节（MBAP 7 + 功能码 0x80|FC + 异常码），
     * 写单个线圈的正常响应也只有 12 字节，用 12 当下限会把异常响应挡死 */
    if (len < MB_TCP_MIN_FRAME || len > MB_TCP_MAX_FRAME)
        return -1;

    /* 传进来的 len 必须与 MBAP Length 字段自洽：Length 已含 UID，整帧 = Length + 6
     * 不自洽说明调用方算错了长度，发出去就是畸形帧，主站只能等到超时才报错 */
    need = MB_TCP_FRAME_LEN(data);
    if (need != len)
        return -1;

    // 发 CIPSEND 命令
    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%d\r\n", len);
    esp_uart_send(cmd);

    TickType_t start = xTaskGetTickCount();

    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(1000))
    {
        /* ring 头部是 "+IPD," 时不能 pop_line：那会把二进制载荷当行读走，
         * 整帧被 0x0A 截断报废。但也不能光等着：'>' 提示符排在载荷后面，
         * 载荷不搬走就永远看不到它，白白等满 1 秒然后误判成链路故障。
         * 这里直接把已到齐的载荷搬进 mb_rx，主循环后面会统一切帧 */
        if (esp_ring_peek_is_ipd())
        {
            uint16_t got = 0;
            int r;

            if (mb_rx_len >= MB_TCP_MAX_FRAME)
                break; /* 累积缓冲满了搬不动，不再等 '>'，直接发数据（见下方说明） */
            r = esp_recv_ipd(mb_rx + mb_rx_len,
                             (int)(MB_TCP_MAX_FRAME - mb_rx_len), &got);
            if (r == 1 && got > 0)
            {
                mb_rx_len = (uint16_t)(mb_rx_len + got);
                s_last_rx_tick = xTaskGetTickCount(); /* 有新字节，重置半帧超时 */
#if ESP_AT_TRACE
                printf("[ESP] hold +IPD %u bytes while waiting '>' (total=%u)\r\n",
                       (unsigned)got, (unsigned)mb_rx_len);
#endif
                continue; /* 搬走了，接着等 '>' */
            }
            vTaskDelay(pdMS_TO_TICKS(2)); /* 载荷还没到齐，稍等再搬 */
            continue;
        }
        if (esp_ring_pop_line(line, sizeof(line)) > 0)
        {
            if (strchr(line, '>'))
            {
                got_gt = 1;
                break;
            }
            /* busy p...：上一条命令还没跑完 / socket 发送缓冲满，模块拒收。
             * 这时数据一个字节都没发出去，绝不能当成链路故障去重连 */
            if (strstr(line, "busy p"))
                return -3;
            if (strstr(line, "ERROR") || strstr(line, "CLOSED"))
                return -1;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    if (!got_gt)
    {
#if ESP_AT_TRACE
        /* 没等到 '>'。注意：ESP8266 收到 AT+CIPSEND 后立刻进入"等数据"状态，
         * '>' 只是通知，丢了它不代表数据发不出去。所以这里不放弃，照常发，
         * 由后面的 SEND OK 决定成败。若模块其实不在等数据状态，它会回 ERROR，
         * at_wait_expect 会返回 -1，上层照样能识别 */
        printf("[ESP] no '>' in 1000ms (pending_ipd=%u mb_rx_len=%u), send anyway\r\n",
               (unsigned)esp_ring_peek_is_ipd(), (unsigned)mb_rx_len);
#endif
    }

    // 发原始二进制
    esp_uart_send_raw(data, len);

    // 等 SEND OK（数据已经自己发出去了，不能再清缓冲，否则会漏掉刚回来的应答）
    return at_wait_expect("SEND OK", 2000);
}

/* 从环形缓冲里找 +IPD,len: 并取出 len 字节
 * 返回值： 1 = 取到一帧数据
 *         0 = 数据还没到齐，本轮不消费，等下一轮
 *        -1 = 头部格式非法（已丢弃该头部）
 *        -3 = 不是 +IPD（普通 AT 行，例如 CLOSED / WIFI DISCONNECT），未消费
 * 注意：+IPD,len: 后面紧跟二进制载荷，没有 \n，所以不能复用 esp_ring_pop_line */
int esp_recv_ipd(uint8_t *out, int out_max, uint16_t *out_len)
{
    uint16_t t;
    uint16_t avail;
    uint8_t ch;
    char hdr[16];
    int n = 0;
    int len = 0;
    int copy = 0;
    int i = 0;

    *out_len = 0;
    if (out_max <= 0)
        return -1;

    /* 先算“已收到但未消费”的字节数，tail/head 都 < BUF_SIZE，取模后即为有效长度 */
    avail = (uint16_t)((esp_rx_ring.head + ESP_RX_BUF_SIZE - esp_rx_ring.tail) % ESP_RX_BUF_SIZE);
    if (avail == 0)
        return 0;

    /* 上一段 +IPD 载荷还没取完（单段载荷比 out_max 长）：接着取，不再扫头部 */
    if (s_ipd_left > 0)
    {
        copy = (s_ipd_left < out_max) ? s_ipd_left : out_max;
        if ((int)avail < copy)
            return 0;
        t = esp_rx_ring.tail;
        for (i = 0; i < copy; i++)
        {
            out[i] = esp_rx_ring.buf[t];
            t = (uint16_t)((t + 1) % ESP_RX_BUF_SIZE);
        }
        esp_rx_ring.tail = t;
        s_ipd_left -= copy;
        *out_len = (uint16_t)copy;
        return 1;
    }

    /* 第 1 步：只“探视”，不动 tail，扫到 ':' 或 '\n' 为止 */
    t = esp_rx_ring.tail;
    while (n < (int)avail)
    {
        ch = esp_rx_ring.buf[t];
        if (ch == ':' || ch == '\n')
            break;
        if (n < (int)(sizeof(hdr) - 1))
            hdr[n] = (char)ch;
        n++;
        t = (uint16_t)((t + 1) % ESP_RX_BUF_SIZE);
    }
    if (n >= (int)avail)
        return 0; /* 行头还没结束，等下一轮，一个字节都不消费 */
    hdr[(n < (int)(sizeof(hdr) - 1)) ? n : (int)(sizeof(hdr) - 1)] = '\0';

    /* 遇到 '\n' 说明这是普通 AT 行，不是 +IPD，交给上层处理 */
    if (ch == '\n')
        return -3;

    /* 第 2 步：确认是 +IPD, 前缀 */
    if (strncmp(hdr, "+IPD,", 5) != 0)
        return -3;

    len = atoi(hdr + 5);
    if (len <= 0)
    {
        esp_rx_ring.tail = (uint16_t)((t + 1) % ESP_RX_BUF_SIZE); /* 跳过 ':' 丢弃坏头 */
        return -1;
    }

    /* 第 3 步：本段要取走的字节数（单段载荷可能比 out_max 长，分多次取完） */
    copy = (len < out_max) ? len : out_max;

    /* 载荷必须已到齐才消费，否则不动 tail，等下一轮 */
    if ((int)avail - n - 1 < copy)
        return 0;

    t = (uint16_t)((t + 1) % ESP_RX_BUF_SIZE); /* 跳过 ':' */
    for (i = 0; i < copy; i++)
    {
        out[i] = esp_rx_ring.buf[t];
        t = (uint16_t)((t + 1) % ESP_RX_BUF_SIZE);
    }
    esp_rx_ring.tail = t;
    s_ipd_left = len - copy; /* 超出 out_max 的部分留到下一轮接着取，不丢字节 */
    *out_len = (uint16_t)copy;
    return 1;
}

/* 检查累积缓冲里是否已攒够一整帧
 *   1 = 够一帧，*frame_len 为帧长
 *   0 = 还不够，继续等
 *  -1 = MBAP 头非法（Length/PID 不对），已清空累积缓冲 */
static int mb_tcp_frame_ready(uint16_t *frame_len)
{
    uint16_t need;
    uint16_t pid;

    /* 半帧超时：只攒了半截、且 500ms 内没有新字节 → 整块丢弃。
     * 否则残帧一直占着 mb_rx[0..3]，后续合法帧接在它屁股上，永远解不出帧
     * s_ipd_left 也要一起清：否则下一轮会把普通 AT 行当成载荷吞掉 */
    if ((mb_rx_len > 0 || s_ipd_left > 0) &&
        (xTaskGetTickCount() - s_last_rx_tick) > pdMS_TO_TICKS(MB_TCP_FRAME_TIMEOUT_MS))
    {
#if ESP_AT_TRACE
        /* 收了半截就没了下文，必须打出来：否则日志里只有 "+IPD N bytes"，
         * 却永远等不到 RX 行，根本看不出是丢包还是帧头写错 */
        printf("[ESP] half frame timeout, drop %u bytes, head: %02X %02X %02X %02X %02X %02X\r\n",
               (unsigned)mb_rx_len, mb_rx[0], mb_rx[1], mb_rx[2], mb_rx[3], mb_rx[4], mb_rx[5]);
#endif
        mb_rx_len = 0;
        s_ipd_left = 0;
        return 0;
    }

    if (mb_rx_len < MB_TCP_MBAP_SIZE)
        return 0; /* MBAP 头没齐，还读不到 Length 字段 */

    /* 整帧长度 = Length 字段 + 6（Length 已含 UID，它前面的 6 字节不计入） */
    need = MB_TCP_FRAME_LEN(mb_rx);
    if (need < MB_TCP_MIN_FRAME || need > MB_TCP_MAX_FRAME)
    {
#if ESP_AT_TRACE
        /* 把 MBAP 四个字段一起解出来：只打 Length 看不出是谁发的。
         * 下面这行能直接判断对端到底在回哪一帧、是不是真正的 Modbus 从站：
         *   TID 应该等于本机最近发出的 TID，对不上说明是迟到的旧帧；
         *   PID 必须为 0，不是 0 就说明对端发的根本不是 Modbus TCP；
         *   FC 应该是 0x03，若不是则对端回的别的功能码 */
        printf("[ESP] bad MBAP: TID=%04X PID=%04X Len=%u UID=%02X FC=%02X -> frame %u, drop\r\n",
               (unsigned)((mb_rx[0] << 8) | mb_rx[1]),
               (unsigned)((mb_rx[2] << 8) | mb_rx[3]),
               (unsigned)(need - 6u), (unsigned)mb_rx[6],
               (mb_rx_len > MB_TCP_OFF_FUNC) ? (unsigned)mb_rx[7] : 0xFFu,
               (unsigned)need);
#endif
        mb_rx_len = 0; /* Length 字段非法，整块丢弃，避免永久错位 */
        return -1;
    }

    if (mb_rx_len < need)
    {
#if ESP_AT_TRACE
        /* 只在字节数变化时打一次，否则 20ms 一轮会刷屏。
         * 这行是本次问题的关键证据：对端声明的 Length 比实际收到的还多，
         * 帧永远凑不齐，日志里就只剩 "+IPD N bytes" 而没有 RX 行 */
        static uint16_t s_dbg_len = 0;
        if (mb_rx_len != s_dbg_len)
        {
            s_dbg_len = mb_rx_len;
            if (mb_rx_len > 0u)
                printf("[ESP] frame incomplete: need=%u got=%u (Length=%u)\r\n",
                       (unsigned)need, (unsigned)mb_rx_len, (unsigned)(need - 6u));
        }
#endif
        return 0; /* 数据还不够一帧 */
    }

    /* PID 必须为 0，否则不是 Modbus 流量（502 端口也可能跑别的协议） */
    pid = (uint16_t)(((uint16_t)mb_rx[MB_TCP_OFF_PID] << 8) | (uint16_t)mb_rx[MB_TCP_OFF_PID + 1]);
    if (pid != MB_TCP_PID_MODBUS)
    {
#if ESP_AT_TRACE
        printf("[ESP] bad MBAP PID=%04X (expect 0000), drop\r\n", (unsigned)pid);
#endif
        mb_rx_len = 0;
        return -1;
    }

    *frame_len = need;
    return 1;
}

/* ------------------- ESP 主站：请求构造 / 响应处理 ------------------- */

static uint16_t s_tid = 0;         /* 递增交易号：响应必须带同一个 TID 才算自己的 */
static uint16_t s_wait_reply = 0;  /* 1 = 请求已发出，正在等响应 */
static uint8_t s_retry = 0;        /* 当前请求已重发次数 */
static TickType_t s_poll_tick = 0; /* 上次发出请求的时刻 */
static TickType_t s_send_tick = 0; /* 本次（或重发）发出请求的时刻 */
static uint8_t s_link_up = 0;      /* 1 = TCP 已建链；0 = 断了，需要重连 */
static TickType_t s_link_tick = 0; /* 上次尝试 CIPSTART 的时刻 */
static uint8_t s_tx_fail = 0;      /* 连续发送失败次数：偶发一次就重连太武断 */
/* WiFi 层在线标志。必须和 TCP 层分开判断：WIFI DISCONNECT 之后发 CIPSTART
 * 一定失败（没有网络），只会每 3 秒空转一次，永远回不来，必须先 CWJAP 重连 AP */
static uint8_t s_wifi_up = 0;
/* 连续重连失败次数。攒够 ESP_RECONNECT_FAIL_MAX 次就认为模块自己卡住了
 * （AT 都不一定回），这时只有 AT+RST 硬重启才能救回来 */
static uint8_t s_reconnect_fail = 0;
/* 最近一次"成功解析出一帧合法响应"的时刻，用来判断同步数据是否还新鲜 */
static TickType_t s_last_ok_tick = 0;

/* 按 MBAP 规范填一帧 FC=03 读保持寄存器请求，返回整帧长度
 * Length 字段 = UID(1) + PDU(5) = 6，整帧 = 6 + 6 = 12 = MB_TCP_OFF_FUNC + 5 */
static uint16_t esp_mb_build_read(uint8_t *f, uint16_t start, uint16_t cnt, uint16_t tid)
{
    f[MB_TCP_OFF_TID] = (uint8_t)(tid >> 8);
    f[MB_TCP_OFF_TID + 1] = (uint8_t)(tid & 0xFF);
    f[MB_TCP_OFF_PID] = 0x00;
    f[MB_TCP_OFF_PID + 1] = 0x00;
    f[MB_TCP_OFF_LEN] = 0x00;
    f[MB_TCP_OFF_LEN + 1] = 0x06;
    f[MB_TCP_OFF_UID] = (uint8_t)ESP_MB_UNIT_ID;
    f[MB_TCP_OFF_FUNC] = 0x03;
    f[MB_TCP_OFF_FUNC + 1] = (uint8_t)(start >> 8); /* 起始地址高字节 */
    f[MB_TCP_OFF_FUNC + 2] = (uint8_t)(start & 0xFF);
    f[MB_TCP_OFF_FUNC + 3] = (uint8_t)(cnt >> 8); /* 寄存器数量高字节 */
    f[MB_TCP_OFF_FUNC + 4] = (uint8_t)(cnt & 0xFF);
    return (uint16_t)(MB_TCP_OFF_FUNC + 5);
}

/* 处理一帧响应：校验 TID/PID/FC，把数据搬进本地保持寄存器表
 *  0 = 已写入，-1 = 帧非法或异常响应，-2 = TID 不匹配（迟到的旧响应） */
static int esp_mb_on_response(const uint8_t *f, uint16_t len)
{
    uint16_t tid;
    uint16_t pid;
    uint16_t idx;
    uint16_t n;
    uint16_t i;
    uint8_t fc;
    uint8_t bc;

    if (len < MB_TCP_MIN_FRAME)
        return -1;

    tid = (uint16_t)(((uint16_t)f[MB_TCP_OFF_TID] << 8) | (uint16_t)f[MB_TCP_OFF_TID + 1]);
    pid = (uint16_t)(((uint16_t)f[MB_TCP_OFF_PID] << 8) | (uint16_t)f[MB_TCP_OFF_PID + 1]);
    if (pid != MB_TCP_PID_MODBUS)
        return -1;
    if (tid != s_tid)
    {
#if ESP_AT_TRACE
        printf("[ESP] TID mismatch: rx=%u expect=%u (late reply)\r\n", (unsigned)tid, (unsigned)s_tid);
#endif
        return -2;
    }

    fc = f[MB_TCP_OFF_FUNC];
    if (fc & 0x80) /* 异常响应：FC 最高位置 1，后面跟 1 字节异常码 */
    {
#if ESP_AT_TRACE
        /* 异常码是联调最有用的信息，以前直接丢掉什么都看不到：
         * 01=功能码不支持 02=数据地址非法(起始地址/数量超范围) 03=数据值非法 04=从站故障 */
        printf("[ESP] EXCEPTION fc=%02X code=%02X (01=FC不支持 02=地址非法 03=值非法 04=从站故障)\r\n",
               (unsigned)fc, (unsigned)f[MB_TCP_OFF_FUNC + 1]);
#endif
        return -1;
    }
    if (fc != 0x03)
    {
#if ESP_AT_TRACE
        printf("[ESP] unexpected fc=%02X (expect 03)\r\n", (unsigned)fc);
#endif
        return -1;
    }

    bc = f[MB_TCP_OFF_FUNC + 1]; /* 字节数 = 2 * 寄存器个数 */
    if (len != (uint16_t)(MB_TCP_OFF_FUNC + 2 + bc))
    {
#if ESP_AT_TRACE
        printf("[ESP] byte count mismatch: len=%u bc=%u (expect len=%u)\r\n",
               (unsigned)len, (unsigned)bc, (unsigned)(MB_TCP_OFF_FUNC + 2 + bc));
#endif
        return -1;
    }
    n = (uint16_t)(bc >> 1);

    idx = (uint16_t)(ESP_MB_START - S_REG_HOLDING_START);
    if (((uint32_t)idx + n) > S_REG_HOLDING_NREGS)
    {
#if ESP_AT_TRACE
        printf("[ESP] reg range overflow: idx=%u n=%u max=%u\r\n",
               (unsigned)idx, (unsigned)n, (unsigned)S_REG_HOLDING_NREGS);
#endif
        return -1;
    }

    /* task1 里的 eMBPoll 正在读这张表给 W5500 侧主站应答，写侧必须进临界区 */
    taskENTER_CRITICAL();
    for (i = 0; i < n; i++)
    {
        usSRegHoldBuf[idx + i] =
            (USHORT)(((USHORT)f[MB_TCP_OFF_FUNC + 2 + i * 2] << 8) |
                     (USHORT)f[MB_TCP_OFF_FUNC + 3 + i * 2]);
    }
    taskEXIT_CRITICAL();
    return 0;
}

/* 模块出厂是 115200。如果以前执行过 AT+UART_DEF=230400，模块波特率会被永久改成 230400，
 * 之后 MCU 用 115200 发 AT 只会得到一片静默：rx=0 err=0，一条 AT< 都打不出来。
 * 开机先探测两个常见波特率，谁能回 OK 就用谁，省得手动改代码 */
#define ESP_BAUD_TRY_0 115200u
#define ESP_BAUD_TRY_1 230400u

static uint32_t esp_probe_baud(void)
{
    uint32_t baud;
    int i;
    int rc;

    for (i = 0; i < 2; i++)
    {
        baud = (i == 0) ? ESP_BAUD_TRY_0 : ESP_BAUD_TRY_1;
        uart2_init(baud);
        vTaskDelay(pdMS_TO_TICKS(30));
        rc = at_send_expect("AT\r\n", "OK", 1000);
#if UART_ENABLE
        printf("[ESP] probe %lu bps -> rc=%d\r\n", (unsigned long)baud, rc);
#endif
        /* -3(busy) 也说明这个波特率是对的：模块收得到、也回了话，只是还在忙别的 */
        if ((rc == 0) || (rc == -3))
            return baud;
    }
    return 0u;
}

/* 等模块空闲：ESP 开机默认 AT+CWAUTOCONN=1，会自己去连上次的 AP，
 * 这期间发什么命令都回 "busy p..."。必须等它忙完再往下发，否则 CWJAP 直接 ERROR */
static int esp_wait_idle(uint32_t max_ms)
{
    TickType_t start = xTaskGetTickCount();
    int rc = -2;

    while ((xTaskGetTickCount() - start) < pdMS_TO_TICKS(max_ms))
    {
        feed_watchdog();
        rc = at_send_expect("AT\r\n", "OK", 500);
        if (rc == 0)
            return 0;
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    return rc;
}

/* 连路由器：CWJAP 是耗时命令，热点刚开、DHCP 慢的时候 15 秒回不来，
 * 一次超时就判失败太武断，这里重试 ESP_JOIN_MAX_TRY 次 */
static int esp_join_ap(void)
{
    char cmd[64];
    int rc = -2;
    int i;

    snprintf(cmd, sizeof(cmd), "AT+CWJAP=\"%s\",\"%s\"\r\n", ESP_WIFI_SSID, ESP_WIFI_PWD);
    for (i = 0; i < ESP_JOIN_MAX_TRY; i++)
    {
        rc = at_send_expect(cmd, "GOT IP", ESP_JOIN_TIMEOUT_MS);
        if (rc == 0)
            return 0;
#if UART_ENABLE
        printf("[ESP] CWJAP try %d/%d rc=%d, retry\r\n", i + 1, (int)ESP_JOIN_MAX_TRY, rc);
#endif
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return rc;
}

/* 退出透传模式：模块被以前的操作设成透传后（AT+CIPMODE=1，或 AT+SAVETRANSLINK 存进了
 * 闪存，每次上电自动进透传），UART 收到的任何字节都会直接灌进 TCP socket，
 * AT 命令根本不执行。现象就是 PC 端能看到 "AT+CIPSEND=..." 这样的命令原文，
 * 而本机一条 AT 应答都等不到。唯一退出的办法是发 "+++"：
 * 前后各留 1 秒静默，且不能带 \r\n，否则模块会把它当成普通数据 */
static void esp_exit_transparent(void)
{
    vTaskDelay(pdMS_TO_TICKS(1100));
    HAL_UART_Transmit(&ESP_UART, (uint8_t *)"+++", 3, 100);
    vTaskDelay(pdMS_TO_TICKS(1100));
    esp_ring_init();
}

/* 硬重启模块。连续 ESP_RECONNECT_FAIL_MAX 次重连失败后调用。
 * 只发 AT+RST 是不够的：模块重启后 CWMODE / CWAUTOCONN 会回到出厂值，
 * 而且它自己会去连上次的 AP，这段时间又全是 "busy p..."，
 * 所以重启后必须重新走一遍"等空闲 → 设模式 → 连 AP"，
 * 否则后面的 CIPSTART 会因为模式不对或没网络继续失败 */
static void esp_module_reset(void)
{
#if UART_ENABLE
    printf("[ESP] too many reconnect fails, hard reset module (AT+RST)\r\n");
#endif
    (void)at_send_expect("AT+RST\r\n", "ready", 5000);
    vTaskDelay(pdMS_TO_TICKS(2500)); /* 模块重启 + 自动连 AP 要 1~2 秒 */
    esp_ring_init();
    (void)esp_probe_baud();
    (void)esp_wait_idle(20000);
    (void)at_send_expect("ATE0\r\n", "OK", 1000);
    (void)at_send_expect("AT+CWMODE=1\r\n", "OK", 1000);
    /* 关掉上电自动连 AP：不关的话它会在后台抢着连，之后我们发的 CWJAP 全变 busy p... */
    (void)at_send_expect("AT+CWAUTOCONN=0\r\n", "OK", 1000);
    if (esp_join_ap() == 0)
        s_wifi_up = 1;
#if UART_ENABLE
    printf("[ESP] module reset done, wifi=%u\r\n", (unsigned)s_wifi_up);
#endif
}

/**
 * @brief ESP01S AT任务
 * @param argument 任务参数
 */
void esp_at_task(void *argument)
{
    uint8_t mb_req[12];            /* 主站请求帧，内容由 esp_mb_build_read 每次重填 */
    uint8_t tmp[MB_TCP_MAX_FRAME]; // +IPD 载荷暂存（一次最多取一帧的量）
    char line[64];
    uint16_t got = 0;
    uint16_t frame_len = 0;
    uint16_t req_len = 0;
    int rc = 0;
    int r1 = 0, r2 = 0, r3 = 0, r4 = 0, r5 = 0;
    TickType_t t_now = 0;
    uint32_t baud = 0u;
    printf("[ESP] link: init\r\n");
    (void)argument;

    esp_ring_init();
    vTaskDelay(pdMS_TO_TICKS(1000));

    /* 0. 先确认模块能不能应答。一条 AT 都等不到就不要再往下发 CWJAP 了，
     * 那是硬件问题，多发命令只会白等 15 秒，日志也看不出重点 */
    baud = esp_probe_baud();
    if (baud == 0u)
    {
        /* 探不到应答先怀疑模块卡在透传模式：发 +++ 退出后再探一次 */
#if UART_ENABLE
        printf("[ESP] no AT reply, try exit transparent mode (+++)\r\n");
#endif
        esp_exit_transparent();
        baud = esp_probe_baud();
    }
    if (baud == 0u)
    {
#if UART_ENABLE
        printf("[ESP] NO AT RESPONSE on 115200/230400, rx=%lu err=%lu\r\n",
               (unsigned long)g_esp_uart2_rx_bytes,
               (unsigned long)g_esp_uart2_err_count);
        printf("[ESP] check: 1)ESP 3.3V 供电够不够(峰值 300mA) 2)CH_PD/EN 必须接高\n");
        printf("[ESP] check: 3)ESP-TX 要接 PA3, ESP-RX 接 PA2, GND 必须共地 4)模块是否已烧 AT 固件\n");
#endif
        /* 模块没应答：每 3 秒重新探测一次，探测通了才继续建链，避免刷屏和无效等待 */
        for (;;)
        {
            feed_watchdog();
            vTaskDelay(pdMS_TO_TICKS(ESP_RECONNECT_MS));
            esp_exit_transparent();
            baud = esp_probe_baud();
            if (baud != 0u)
                break;
        }
    }
#if UART_ENABLE
    printf("[ESP] module online at %lu bps\r\n", (unsigned long)baud);
#endif
    /* 模块刚上电可能还在自动连上次的 AP，等它闲下来再发配置命令，
     * 否则后面每条命令都只能收到 "busy p..." */
    rc = esp_wait_idle(20000);
#if UART_ENABLE
    printf("[ESP] wait idle rc=%d\r\n", rc);
#endif

    // 发送数据 AT+UART_DEF=230400,8,1,0,0  改波特率 230400  改后要重新改自己的波特率
    // at_send_expect("AT+UART_DEF=230400,8,1,0,0\r\n", "OK", 1000);
    // uart2_init(230400); // 重新初始化串口2
    // 1. 关回显
    // printf("[ESP] pre ATE0 heap=%u hwm=%u wdt_age=%lu err=%lu\r\n",
    //        (unsigned)xPortGetFreeHeapSize(),
    //        (unsigned)uxTaskGetStackHighWaterMark(NULL),
    //        (unsigned long)(HAL_GetTick() - g_wdt_last_feed_tick),
    //        (unsigned long)g_esp_uart2_err_count);
    r1 = at_send_expect("ATE0\r\n", "OK", 1000);
    // printf("[ESP] ATE0 rc=%d heap=%u hwm=%u\r\n", r1,
    //        (unsigned)xPortGetFreeHeapSize(), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    // 2. STA模式

    r2 = at_send_expect("AT+CWMODE=1\r\n", "OK", 1000);
    /* 关掉开机自动连 AP，避免它和我们自己的 CWJAP 抢着连 */
    at_send_expect("AT+CWAUTOCONN=0\r\n", "OK", 1000);
    // 3. 连路由器（CWJAP 耗时长，内部带重试）
    r3 = esp_join_ap();
    // 4. 单连接
    r4 = at_send_expect("AT+CIPMUX=0\r\n", "OK", 2000);
    /* 明确关掉透传：CIPMODE=1 时 AT+CIPSEND 不再按声明的字节数发，
     * 而是把所有 UART 数据（连 AT 命令本身）都灌进 socket，
     * 现象就是 PC 端收到 "AT+CIPSEND=12" 这样的文本 */
    rc = at_send_expect("AT+CIPMODE=0\r\n", "OK", 1000);
#if UART_ENABLE
    printf("[ESP] CIPMODE=0 rc=%d\r\n", rc);
#endif
    // 5. 建TCP（对端已连着时模块回 "ALREADY CONNECTED"，同样含 CONNECT，按成功处理）
    r5 = at_send_expect(esp_cipstart_cmd(), "CONNECT", 5000);

#if UART_ENABLE
    printf("[ESP] link: ATE0=%d CWMODE=%d CWJAP=%d CIPMUX=%d CIPSTART=%d (0=OK -1=ERROR -2=TIMEOUT -3=BUSY)\r\n",
           r1, r2, r3, r4, r5);
#endif
    if (r3 != 0 || r5 != 0)
    {
#if UART_ENABLE
        printf("[ESP] link FAILED: %s%s, task will keep polling but no data\r\n",
               (r3 != 0) ? "WiFi(SSID/PWD wrong?) " : "",
               (r5 != 0) ? "TCP(IP/port/firewall?)" : "");
#endif
    }

    mb_rx_len = 0;
    s_tid = 0;
    s_wait_reply = 0;
    s_retry = 0;
    s_tx_fail = 0;
    s_reconnect_fail = 0;
    s_last_ok_tick = xTaskGetTickCount();
    /* WiFi 是否在线要单独记：CWJAP 成功才算有网络，CIPSTART 失败可能只是对端没开 */
    s_wifi_up = (r3 == 0) ? 1 : 0;
    s_link_up = (r5 == 0) ? 1 : 0; /* 建链失败就交给主循环按 ESP_RECONNECT_MS 重试 */
    s_link_tick = xTaskGetTickCount();
    s_poll_tick = xTaskGetTickCount() - pdMS_TO_TICKS(ESP_MB_POLL_MS); /* 进循环立刻发第一帧 */
    for (;;)
    {
        /* 0. 链路没建起来就只干一件事：每隔 ESP_RECONNECT_MS 重试一次
         *    以前只在任务开头建一次链，PC 上的监听端要是后开的，板子就永远连不上。
         *    现在分两层：WiFi 断了先 CWJAP 回网，网络在才谈得上 CIPSTART */
        if (s_link_up == 0)
        {
            if ((xTaskGetTickCount() - s_link_tick) >= pdMS_TO_TICKS(ESP_RECONNECT_MS))
            {
                s_link_tick = xTaskGetTickCount();

                /* 重连一直失败说明模块自己可能已经卡死（AT 都不回），
                 * 这时再发 CIPSTART 只是白等，直接 AT+RST 硬重启模块 */
                if (s_reconnect_fail >= ESP_RECONNECT_FAIL_MAX)
                {
                    s_reconnect_fail = 0;
                    esp_module_reset();
                }

                if (!s_wifi_up)
                {
                    /* 没有网络时 CIPSTART 必然失败，先连 AP 再说 */
#if UART_ENABLE
                    printf("[ESP] wifi down, rejoin AP\r\n");
#endif
                    rc = esp_join_ap();
                    if (rc == 0)
                    {
                        s_wifi_up = 1;
#if UART_ENABLE
                        printf("[ESP] wifi back, now connect TCP\r\n");
#endif
                    }
                    else
                    {
                        s_reconnect_fail++;
#if UART_ENABLE
                        printf("[ESP] CWJAP failed rc=%d (%u/%u), retry in %u ms\r\n",
                               rc, (unsigned)s_reconnect_fail,
                               (unsigned)ESP_RECONNECT_FAIL_MAX, (unsigned)ESP_RECONNECT_MS);
#endif
                    }
                }
                else
                {
                    rc = at_send_expect(esp_cipstart_cmd(), "CONNECT", 5000);
                    if (rc == 0)
                    {
                        s_link_up = 1;
                        s_reconnect_fail = 0;
                        mb_rx_len = 0;
                        s_tid = 0;
                        s_wait_reply = 0;
                        s_retry = 0;
                        s_tx_fail = 0;
                        s_last_ok_tick = xTaskGetTickCount();
                        s_poll_tick = xTaskGetTickCount() - pdMS_TO_TICKS(ESP_MB_POLL_MS);
#if UART_ENABLE
                        printf("[ESP] reconnect OK, start polling\r\n");
#endif
                    }
                    else
                    {
                        s_reconnect_fail++;
#if UART_ENABLE
                        printf("[ESP] reconnect failed rc=%d (%u/%u), retry in %u ms\r\n",
                               rc, (unsigned)s_reconnect_fail,
                               (unsigned)ESP_RECONNECT_FAIL_MAX, (unsigned)ESP_RECONNECT_MS);
#endif
                    }
                }
            }
            vTaskDelay(pdMS_TO_TICKS(ESP_TASK_LOOP_MS));
            continue; /* 没链路就不发请求，省得白等超时 */
        }

        /* 1. 把 ring 里所有 +IPD 载荷搬进累积缓冲（可能多段） */
        while (mb_rx_len < MB_TCP_MAX_FRAME)
        {
            /* 只申请剩余空间，保证 got <= 剩余空间，累积缓冲不会溢出 */
            rc = esp_recv_ipd(tmp, (int)(MB_TCP_MAX_FRAME - mb_rx_len), &got);
            if (rc != 1)
                break; /* 0=没到齐 / -3=普通AT行 / -1=坏头 */
            memcpy(mb_rx + mb_rx_len, tmp, got);
            mb_rx_len = (uint16_t)(mb_rx_len + got);
            s_last_rx_tick = xTaskGetTickCount(); /* 有新字节，重置半帧超时 */
#if ESP_AT_TRACE
            {
                /* 把载荷按 HEX 打出来：只看"收到 N 字节"没法判断对端回的
                 * 到底是不是 Modbus 帧、Length 字段写的多少 */
                uint16_t k;
                printf("[ESP] +IPD %u bytes, total=%u:",
                       (unsigned)got, (unsigned)mb_rx_len);
                for (k = 0; k < got && k < 32u; k++)
                    printf(" %02X", tmp[k]);
                if (got > 32u)
                    printf(" ...");
                printf("\r\n");
            }
#endif
        }

        /* 2. 按 MBAP Length 切帧，一次可能切出多帧；每帧交给响应处理 */
        while (mb_tcp_frame_ready(&frame_len) == 1)
        {
            int r = esp_mb_on_response(mb_rx, frame_len); /* 校验并写入本地寄存器表 */
            if (r == 0)
            {
                s_wait_reply = 0; /* TID 对上了，本帧结束，停止重发 */
                s_last_ok_tick = xTaskGetTickCount(); /* 记下"数据最后一次新鲜"的时刻 */
            }
#if UART_ENABLE
            /* 打印本次收帧结果和寄存器表前 8 个值（对应地址 1~8），一眼看出数据有没有同步 */
            printf("[ESP] RX %s tid=%u len=%u rc=%d | R1-R4=%u,%u,%u,%u R5-R8=%u,%u,%u,%u\r\n",
                   (r == 0) ? "OK  " : "DROP", s_tid, frame_len, r,
                   usSRegHoldBuf[0], usSRegHoldBuf[1], usSRegHoldBuf[2], usSRegHoldBuf[3],
                   usSRegHoldBuf[4], usSRegHoldBuf[5], usSRegHoldBuf[6], usSRegHoldBuf[7]);
#endif
            memmove(mb_rx, mb_rx + frame_len, (size_t)(mb_rx_len - frame_len));
            mb_rx_len = (uint16_t)(mb_rx_len - frame_len); // 更新剩余数据长度
        }

        /* 3. 处理普通 AT 行（CLOSED / WIFI DISCONNECT / busy p...） */
        if (rc == -3)
        {
            if (esp_ring_pop_line(line, (int)sizeof(line)) > 0)
            {
#if UART_ENABLE
                // printf("[ESP] AT line: %s", line); /* line 自带 \r\n，不再补换行 */
#endif
                /* WiFi 层单独记：WIFI DISCONNECT 之后网络已经没了，重连时
                 * 必须先 CWJAP 回网，发 CIPSTART 只会一直失败 */
                if (strstr(line, "WIFI DISCONNECT") != NULL)
                {
                    s_wifi_up = 0;
#if UART_ENABLE
                    printf("[ESP] wifi lost\r\n");
#endif
                }
                /* 模块自己重连上了 AP（GOT IP 说明拿到地址，网络可用） */
                else if (strstr(line, "GOT IP") != NULL)
                {
                    s_wifi_up = 1;
#if UART_ENABLE
                    printf("[ESP] wifi got ip again\r\n");
#endif
                }

                /* CLOSED = TCP 被对端关掉（WiFi 可能还在）；WIFI DISCONNECT = 整条网络断了。
                 * 两种情况都要让链路状态归零，但恢复路径不同，由上面的 s_wifi_up 区分 */
                if (strstr(line, "CLOSED") != NULL || strstr(line, "WIFI DISCONNECT") != NULL)
                {
                    mb_rx_len = 0;
                    s_wait_reply = 0; /* 断线时在途请求作废，别在重连后还等它的响应 */
                    s_retry = 0;
                    s_link_up = 0;                                                       /* 交给主循环开头那段按 ESP_RECONNECT_MS 重连 */
                    s_link_tick = xTaskGetTickCount() - pdMS_TO_TICKS(ESP_RECONNECT_MS); /* 立刻重连 */
#if UART_ENABLE
                    printf("[ESP] link down (wifi=%u), will reconnect\r\n", (unsigned)s_wifi_up);
#endif
                }
            }
        }

        /* 4. 主站轮询：到点发新请求；响应超时则同 TID 重发，重试用尽就放弃等下一轮 */
        t_now = xTaskGetTickCount();
        if (s_wait_reply == 0)
        {
            if ((t_now - s_poll_tick) >= pdMS_TO_TICKS(ESP_MB_POLL_MS))
            {
                s_tid++;
                if (s_tid == 0)
                    s_tid = 1; /* 0 保留给"还没发过请求" */
                req_len = esp_mb_build_read(mb_req, ESP_MB_START, ESP_MB_NREG, s_tid);
                rc = esp_tcp_send(mb_req, req_len);
                if (rc == 0)
                {
                    s_wait_reply = 1;
                    s_retry = 0;
                    s_tx_fail = 0;
                    s_send_tick = t_now;
                    s_poll_tick = t_now;
#if UART_ENABLE
                    printf("[ESP] TX tid=%u len=%u uid=%u addr=%u n=%u\r\n",
                           s_tid, req_len, (unsigned)ESP_MB_UNIT_ID,
                           (unsigned)ESP_MB_START, (unsigned)ESP_MB_NREG);
#endif
                }
                else if (rc == -3)
                {
                    /* busy p...：模块还在跑上一条命令 / socket 缓冲满，数据一个字节都没发出去。
                     * 这是时序问题不是链路问题，绝不能去重连（重连反而丢更多帧）。
                     * 把轮询时刻往前挪，200ms 后立刻重发，不等满 1 秒轮询周期 */
                    s_poll_tick = t_now - pdMS_TO_TICKS(ESP_MB_POLL_MS) + pdMS_TO_TICKS(200);
#if UART_ENABLE
                    printf("[ESP] TX deferred rc=%d tid=%u (busy p), retry shortly\r\n",
                           rc, s_tid);
#endif
                }
                else
                {
                    s_poll_tick = t_now; /* 发送失败：等下一个轮询周期再试 */
                    /* 偶发一次失败（模块忙、socket 缓冲满）不该立刻重连，
                     * 连续 3 次发不出去才认定链路已死（对端关闭/ESP 掉线） */
                    s_tx_fail++;
                    if (s_tx_fail < 3u)
                    {
#if UART_ENABLE
                        printf("[ESP] TX FAIL rc=%d tid=%u, fail %u/3, keep link\r\n",
                               rc, s_tid, (unsigned)s_tx_fail);
#endif
                    }
                    else
                    {
                        s_tx_fail = 0;
                        s_link_up = 0;
                        s_link_tick = t_now;
#if UART_ENABLE
                        printf("[ESP] TX FAIL rc=%d tid=%u, 3 fails in a row, mark link down\r\n",
                               rc, s_tid);
#endif
                    }
                }
            }
        }
        else if ((t_now - s_send_tick) >= pdMS_TO_TICKS(ESP_MB_TIMEOUT_MS))
        {
            if (s_retry >= ESP_MB_MAX_RETRY)
            {
                s_wait_reply = 0; /* 放弃本帧，下一轮重新发 */
                mb_rx_len = 0;    /* 迟到的半帧丢掉，避免和下一帧拼错 */
#if UART_ENABLE
                printf("[ESP] TIMEOUT tid=%u, %u retries used up, give up\r\n",
                       s_tid, (unsigned)ESP_MB_MAX_RETRY);
#endif
            }
            else
            {
                s_retry++;
                /* 同 TID 重发。这里必须看返回值：以前写成 (void) 忽略返回值，
                 * 重发时若 esp_tcp_send 在等 '>' 阶段失败就直接返回，而
                 * AT+CIPSEND 已经发给了模块 —— 模块会一直停在"等 12 字节数据"
                 * 状态，把下一条 AT 命令的前 12 个字符当载荷灌进 socket，
                 * 电脑端就会看到 "AT+CIPSTART=" 这种文本（41 54 2B 43 ...）。
                 * 现在 esp_tcp_send 保证只要 CIPSEND 发出去了就一定把载荷补上，
                 * 这里再按返回值分类处理，避免把偶发忙当成失败 */
                rc = esp_tcp_send(mb_req, req_len);
                s_send_tick = t_now;
#if UART_ENABLE
                printf("[ESP] TIMEOUT tid=%u, retry %u/%u -> rc=%d\r\n",
                       s_tid, (unsigned)s_retry, (unsigned)ESP_MB_MAX_RETRY, rc);
#endif
                if (rc != 0 && rc != -2)
                {
                    /* 重发都发不出去（忙 / 链路已断），别耗第二次重试名额，
                     * 直接放弃本帧等下一轮，由下一轮的成功发送来恢复计数 */
                    s_wait_reply = 0;
                    mb_rx_len = 0;
                }
            }
        }

#if ESP_AT_TRACE
        /* 心跳：只在状态真的变了才打一行。
         * 以前按 500ms 定时打，而单次响应超时是 2000ms、主循环 20ms，
         * 等一个响应期间会在 500/1000/1500ms 各打一行，三行内容完全相同，
         * 纯刷屏。改成"变化才打"：一个请求从发出到超时只会出一行
         * link=0 或 wait 变化/rxlen 变化时立刻打，正好能看出卡在哪一步 */
        {
            static uint8_t s_hb_link = 0xFFu;
            static uint16_t s_hb_wait = 0xFFFFu;
            static uint8_t s_hb_retry = 0xFFu;
            static uint16_t s_hb_rxlen = 0xFFFFu;
            static uint16_t s_hb_tid = 0xFFFFu;

            if ((uint8_t)s_link_up != s_hb_link || s_wait_reply != s_hb_wait ||
                s_retry != s_hb_retry || mb_rx_len != s_hb_rxlen || s_tid != s_hb_tid)
            {
                s_hb_link = (uint8_t)s_link_up;
                s_hb_wait = s_wait_reply;
                s_hb_retry = s_retry;
                s_hb_rxlen = mb_rx_len;
                s_hb_tid = s_tid;
                // printf("[ESP] loop link=%u wait=%u retry=%u rxlen=%u tid=%u\r\n",
                //        (unsigned)s_link_up, (unsigned)s_wait_reply, (unsigned)s_retry,
                //        (unsigned)mb_rx_len, s_tid);
            }
        }
#endif

        /* 5. 刷新链路健康标志（占用本地保持寄存器表最后一个，见 ESP_MB_HEALTH_IDX）。
         *    远端断线/超时后表里剩下的还是最后一次成功的旧值，W5500 侧主站读到的是
         *    "看着正常其实已经过期"的数据，必须有一个寄存器能告诉上位机这批值能不能信。
         *    写之前进临界区：task1 那边的 Modbus 从站在随时读这张表 */
        {
            uint8_t fresh = 0;

            if (s_link_up != 0)
            {
                /* 有符号比较：tick 溢出时 xTaskGetTickCount() - s_last_ok_tick 仍然正确 */
                if ((xTaskGetTickCount() - s_last_ok_tick) <= pdMS_TO_TICKS(ESP_MB_HEALTH_MAX_AGE_MS))
                    fresh = 1;
            }
            taskENTER_CRITICAL();
            usSRegHoldBuf[ESP_MB_HEALTH_IDX] = fresh ? 1u : 0u;
            taskEXIT_CRITICAL();
        }

        vTaskDelay(pdMS_TO_TICKS(ESP_TASK_LOOP_MS));
    }
}

#endif

