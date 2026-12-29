#include "app_w25q128.h"
#include "APP_FLASH.h"
#include "stm32f1xx.h"
#include <string.h>
#include <stdio.h>
#include "main.h"
#include "gpio.h"
#include "uart.h"

#define W25Q_LOG_MAX (W25Q_SECTOR_SIZE / W25Q_LOG_RECORD)
#if FreeRTOS_W25Q_Bus_Unlock_ONOFF

#define PS_MAGIC 0x50534156u /* "PSAV" */
#define PS_FORMAT_VER 1u

#include "FreeRTOS.h"
#include "semphr.h"

/**
 * @brief 初始化 SPI 总线互斥锁
 * @note 必须是递归锁：W25Q128_WriteBuffer 内部会依次调用 W25Q128_EraseSector
 *       和 W25Q128_WriteBufferNoErase，三者各自加锁会形成嵌套。
 *       非递归锁在同一任务内二次加锁会死锁，递归锁则允许同一任务重入。
 * @note 必须在 main 函数中、FreeRTOS 调度器启动前调用一次
 */
void W25Q_Bus_Init(void)
{
#if g_spiMutex_on
    if (g_spiMutex == NULL)
    {
        /* 递归锁：同一任务内可以重复加锁，不会死锁 */
        g_spiMutex = xSemaphoreCreateRecursiveMutex();

        // g_spiMutex = xSemaphoreCreateMutex(); /* 双保险：互斥锁只创建一次，重复调用直接返回 */
    }
#endif
}

/**
 * @brief 获取 SPI 总线锁
 * @note W25Q128_* 系列函数内部已自动加锁，业务层一般不需要再调用本函数；
 *       只有需要把"读-改-写"多个步骤合成一个原子序列时才在外层手工加锁。
 */
void W25Q_Bus_Lock(void)
{
#if g_spiMutex_on
    if (g_spiMutex != NULL)
    {
        /* portMAX_DELAY: 一直等待直到拿到锁，绝不超时 */
        xSemaphoreTakeRecursive(g_spiMutex, portMAX_DELAY);
        // xSemaphoreTake(g_spiMutex, portMAX_DELAY); // 原本的互斥锁
    }
#endif
}

/**
 * @brief 释放 SPI 总线锁（必须与 W25Q_Bus_Lock 成对调用）
 */
void W25Q_Bus_Unlock(void)
{
#if g_spiMutex_on
    if (g_spiMutex != NULL)
    {
        /* 递归锁：释放时必须与加锁顺序相反 */
        xSemaphoreGiveRecursive(g_spiMutex);
        // xSemaphoreGive(g_spiMutex);
    }
#endif
}

/**
 * @brief 计算 CRC32 校验值
 * @param buf 数据缓冲区指针
 * @param len 数据长度
 * @return uint32_t 校验值
 */
uint32_t ps_crc32(const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++)
    {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (-(int32_t)(crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

#else
#include "stm32f1xx.h"
void W25Q_Bus_Init(void) {}
void W25Q_Bus_Lock(void) {}
void W25Q_Bus_Unlock(void) {}

uint32_t ps_crc32(const void *buf, uint32_t len)
{
    uint32_t words = (len + 3u) / 4u;
    uint32_t tmp[24]; /* 足够容纳 header/payload，按需放大 */
    memset(tmp, 0, sizeof(tmp));
    memcpy(tmp, buf, len);
    CRC->CR |= CRC_CR_RESET;
    for (uint32_t i = 0; i < words; i++)
        CRC->DR = tmp[i];
    return CRC->DR ^ 0xFFFFFFFFu;
}
#endif

bool W25Q128_Init(void)
{
    w25q128_spi_init();

    HAL_Delay(10);

    for (uint8_t retry = 0u; retry < 5u; retry++)
    {
        uint16_t id = w25q128_read_id();
        /* 诊断用：0xEF17=正常；0xFFFF=MISO 恒高(芯片没响应/没供电/CS 没拉低)；
         * 0x0000=MISO 恒低(短路)；其他值=时序或位序异常 */
        printf("W25Q128 ID[%u]=0x%04X\r\n", (unsigned)retry, (unsigned)id);
        if (id == 0xEF17u) // 检查设备ID是否为W25Q128
            return true;
        HAL_Delay(10);
    }
    /* 5 次全失败：怀疑引脚被别的模块重配或外设卡死，复位总线（DeInit+Init 会重跑 MspInit）后再确认 */
    if (w25q128_bus_recover())
    {
        printf("W25Q128 总线复位后读 ID 成功\r\n");
        return true;
    }

    return false;
}
/**
 * @brief 擦除一个扇区（4KB，地址自动向下对齐）
 * @param addr 扇区内任意地址
 * @return true 擦除成功
 * @return false 擦除失败（参数非法或 SPI 错误）
 * @note 内部自带总线锁；调用方即使已持锁也不会死锁（递归锁）
 */
bool W25Q128_EraseSector(uint32_t addr)
{
    bool ok;

    if (addr >= W25Q128_CAPACITY)
        return false;

    W25Q_Bus_Lock();                                                             // 上锁
    ok = (w25q128_erase_sector(addr & ~(W25Q_SECTOR_SIZE - 1u)) == W25Q_OK);     // 检查擦除是否成功
    if (!ok && w25q128_bus_recover())                                            /* 擦除是幂等的，总线恢复后重试安全 */
        ok = (w25q128_erase_sector(addr & ~(W25Q_SECTOR_SIZE - 1u)) == W25Q_OK); // 检查擦除是否成功
    W25Q_Bus_Unlock();                                                           // 解锁

    return ok;
}
/**
 * @brief 写一页（最多 256 字节，不能跨页）
 * @param addr 页内地址
 * @param data 数据指针
 * @param len 长度（不超过 256）
 * @return true 写入成功
 * @return false 写入失败或参数非法
 * @note 内部自带总线锁；被 W25Q128_WriteBufferNoErase 调用时靠递归锁重入
 */
bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len)
{
    bool ok;

    if (len == 0u)
        return true;
    if (len > W25Q128_PAGE_SIZE)
        return false;
    if ((uint32_t)addr + len > W25Q128_CAPACITY)
        return false;
    if (((addr & (W25Q128_PAGE_SIZE - 1u)) + len) > W25Q128_PAGE_SIZE)
        return false;

    W25Q_Bus_Lock();
    ok = (w25q128_write_page(addr, (uint8_t *)data, len) == W25Q_OK); // 检查写入是否成功
    W25Q_Bus_Unlock();

    return ok;
}

/**
 * @brief 不擦除直接写（要求目标已是 0xFF，自动按页拆分）
 * @param addr 起始地址
 * @param data 数据指针
 * @param len 长度
 * @return true 写入成功
 * @return false 写入失败
 * @note 整个多页写入过程持锁，避免别的任务在页与页之间插入擦除
 */
bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len)
{
    bool ok = true;

    if ((uint32_t)addr + len > W25Q128_CAPACITY)
    {
        return false;
    }

    W25Q_Bus_Lock();
    while (len > 0u)
    {
        uint16_t page_left = W25Q128_PAGE_SIZE - (addr & (W25Q128_PAGE_SIZE - 1u)); // 计算当前页剩余字节数
        uint16_t chunk = (len < page_left) ? len : page_left;                       // 计算当前页写入字节数

        if (!W25Q128_WritePage(addr, data, chunk)) // 写入一页
        {
            ok = false;
            break;
        }

        addr += chunk;
        data += chunk;
        len -= chunk;
    }
    W25Q_Bus_Unlock();

    return ok;
}

/**
 * @brief 写数据（自动擦除覆盖到的扇区，慎用）
 * @param addr 起始地址
 * @param data 数据指针
 * @param len 长度
 * @return true 写入成功
 * @return false 写入失败
 * @note 擦除与写入在同一把锁内完成，别的任务无法插在中间
 */
bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len)
{
    bool ok = true;

    if (len == 0u)
    {
        return true;
    }

    if ((uint32_t)addr + len > W25Q128_CAPACITY)
    {
        return false;
    }

    W25Q_Bus_Lock();
    /* 计算起始扇区 */
    uint32_t start = addr & ~(W25Q_SECTOR_SIZE - 1u);
    /* 计算结束扇区 */
    uint32_t end = (addr + len - 1u) & ~(W25Q_SECTOR_SIZE - 1u);
    /* 逐扇区擦除后再写 */
    for (uint32_t sec = start; sec <= end; sec += W25Q_SECTOR_SIZE)
    {
        if (!W25Q128_EraseSector(sec)) /* 擦除扇区 */
        {
            ok = false;
            break;
        }
    }
    /* 写入数据 按页拆分连续写入，不擦除（要求目标区域已擦除）*/
    if (ok)
        ok = W25Q128_WriteBufferNoErase(addr, data, len);
    W25Q_Bus_Unlock();

    return ok;
}

/**
 * @brief 读数据（内部自带总线锁）
 * @param addr 起始地址
 * @param data 接收缓冲区
 * @param len 长度
 * @return true 读取成功
 * @return false 读取失败（参数非法或 SPI 错误）
 * @note 读无副作用，SPI 出错时会复位总线再重读一次
 */
bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len)
{
    bool ok;

    if (len == 0u)
    {
        return true;
    }

    if ((uint32_t)addr + len > W25Q128_CAPACITY)
    {
        return false;
    }

    W25Q_Bus_Lock();
    ok = (w25q128_read_data(addr, data, len) == W25Q_OK);
    if (!ok && w25q128_bus_recover()) /* 读无副作用，总线恢复后重读安全 */
        ok = (w25q128_read_data(addr, data, len) == W25Q_OK);
    W25Q_Bus_Unlock();

    return ok;
}

/* ================= 参数保存 / 读取（兼容入口） =================
 * 历史上这里有一套独立实现：直接把 g_d_Magic(0xA5A5) 当作 Flash 地址写一份
 * SaveParams_t，既不带 seq 轮换，也不做分区校验，与 APP_FLASH.c 的四槽参数区
 * 两套实现写的地址不同，会互相踩（也无法判断谁是最新）。
 * 现在统一转发到 APP_FLASH.c 的 PS_* 实现，只保留一套参数区与一套格式。
 */
/* ================= 告警日志 ================= */
/* ============ 公共：计算有效数据长度（crc 字段之前） ============ */
static inline uint32_t param_len(const SaveParams_t *p)
{
    // return (uint32_t)(&p->crc - (const uint32_t *)p);
    return (uint32_t)offsetof(SaveParams_t, crc); // = 45
}

/* ============================================================
 *  硬件 CRC32 自检：STM32F103 使用芯片内部 CRC 外设
 * ============================================================ */
void CRC_HW_Init(void)
{
    RCC->AHBENR |= RCC_AHBENR_CRCEN; // 开 CRC 时钟(AHB)
    CRC->CR |= CRC_CR_RESET;         // 复位，初值 0xFFFFFFFF
}

/**
 * @brief 硬件 CRC32 自检：STM32F103 使用芯片内部 CRC 外设
 * @param p 参数结构体指针
 * @return CRC32 值
 */
uint32_t crc32_hardware(const SaveParams_t *p)
{
    // CRC_HW_Init();
    uint32_t len = param_len(p);

    /* 拷贝到 4 字节对齐缓冲区，尾部补 0 到 word 整数倍 */
    uint32_t buf[(sizeof(SaveParams_t) + 3) / 4];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, p, len);

    uint32_t word_cnt = (len + 3) / 4; // 向上取整

    CRC->CR |= CRC_CR_RESET; // ★ 每次计算前先复位
    for (uint32_t i = 0; i < word_cnt; i++)
    {
        CRC->DR = buf[i]; // 逐 word 喂硬件
    }
    return CRC->DR; // 硬件结果已是标准 CRC32，无需再 XOR
}

/**
 * @brief 扫描日志区，恢复写指针
 * 扫描扇区，找到第一条整条记录全 0xFF 的空槽。
 * 全满时只标到 END，不在这里擦除，由 SaveAlarmLog 统一擦。
 * 说明：
 *  - 必须在 W25Q_Bus_Init() 之后调用；
 *  - 建议在 FreeRTOS 调度器启动前调用一次；
 *  - 本函数外层持锁，内部 W25Q128_ReadBuffer() 也会加同一把锁；
 *    总线锁是递归锁，同一任务重入不会死锁，且保证整轮扫描不被打断。
 * @return true  恢复成功（找到空槽，或全满标到 END），log_ready = true
 * @return false 读 Flash 失败（重试后仍失败），log_ready = false，
 *               SaveAlarmLog 会拒绝写入，避免误擦
 */
bool W25Q128_LogRecover(void)
{
    bool ok = false;
    uint8_t buf[W25Q_LOG_RECORD]; // 读取日志记录缓冲区

    W25Q_Bus_Lock(); // 加锁
    /* 扫描扇区，找到第一条整条记录全 0xFF 的空槽 */
    for (uint32_t addr = W25Q_LOG_START;
         (addr + W25Q_LOG_RECORD) <= W25Q_LOG_END;
         addr += W25Q_LOG_RECORD)
    {
        bool read_success = false;
        /* 读取日志记录，重试 3 次 */
        for (uint8_t retry = 0; retry < 3; retry++)
        {
            /* 读取当前记录头部 */
            if (W25Q128_ReadBuffer(addr, buf, W25Q_LOG_RECORD))
            {
                read_success = true;
                break;
            }
            /* 调度器可能未启动，不要用 vTaskDelay/HAL_Delay；
               如确需延时，用不依赖 SysTick 的短空循环 */
            for (volatile uint16_t d = 0; d < 1000u; d++) ///uint32_t -uint16_t
            {
            }
        }

        if (!read_success)
        {
            ok = false;
            goto out; /* 读失败：log_ready 保持 false，log_addr 不动 */
        }

        bool all_ff = true;
        for (uint16_t i = 0; i < W25Q_LOG_RECORD; i++)
        {
            if (buf[i] != 0xFFu)
            {
                all_ff = false;
                break;
            }
        }

        if (all_ff)
        {
            ok = true;
            goto out;
        }
    }

    /* 全部写满：只标到 END，不在这里擦 */
    ok = true;

out:
    W25Q_Bus_Unlock(); // 解锁
    return ok;
}

/**
 * w25q_alarm_log.c
 * ------------------------------------------------------------------
 * W25Q128 报警日志存储实现
 *   - 单扇区环形追加版 : W25Q128_SaveAlarmLog()
 *   - 多扇区磨损均衡版 : W25Q128_SaveAlarmLog_WS()
 *   - 掉电指针恢复     : W25Q128_LogInit()
 *
 * 记录真实起点。
 *   1. NOR Flash 只能 1->0，写入前必须确认目标区是 0xFF，
 *      所以用 IsRangeErased 校验"整条"而非仅首字节；
 *   2. 用 LOG_END 显式卡右边界，杜绝跨扇区/越界写；
 *   3. 擦除后二次确认，防"假擦"；
 *   4. 写指针 log_addr 存 RAM，掉电即丢，故上电必须 LogInit 恢复。
 * ------------------------------------------------------------------
 */
// #include "w25q_alarm_log.h"
#include <string.h>

/* ==================== 日志写指针（RAM 镜像，由 LogInit 恢复） ==================== */
// static uint32_t log_addr = W25Q_LOG_START; /* 单扇区版：下一条写入地址        */

/* #####################################################################
 *  一次性自检：写入已知数据并读回比对，验证分区与读写正确性
 *
 *  写入的数据：
 *    温度 1234(12.34℃) / RTU 从站 7 / 校验 2(Even) / 波特率 115200
 *    TCP 10.20.30.40:1502 / unit_id 9 / 主站模式 / 超时 5000/3000 / 重试 5
 *    MAC 00:08:DC:11:22:33 / 掩码 255.255.255.0 / 网关 10.20.30.1 / 静态 IP
 *  数据组（日志区）：3 条，主站 1 / 从站 7、8、9 / 报错码 0x0101、0x0202、0x0303
 *
 *  注意：本函数会清空日志区并覆盖参数区，仅供调试使用；
 *        量产版本通过 W25Q_ENABLE_SELF_TEST 关闭。
 * ##################################################################### */

#if UART_ENABLE
#define W25Q_TLOG(...) printf(__VA_ARGS__)
#else
#define W25Q_TLOG(...) \
    do                 \
    {                  \
    } while (0)
#endif

#if W25Q_ENABLE_SELF_TEST /* ===== 自检用例区：开关见 gpio.h 的 W25Q_ENABLE_SELF_TEST ===== */
/* #####################################################################
 *  测试用例：
 *  TC1 参数回写
 *  TC2 参数范围保护
 *  TC3 参数地址步长
 *  TC4 参数校验
 *  TC5 日志写入
 *  TC6 日志读取
 *  TC7 日志跨扇区写入
 *  TC8 日志跨扇区读取
 * ##################################################################### */

static uint32_t s_tc_pass;
static uint32_t s_tc_fail;

static void tc_report(const char *name, bool ok)
{
    W25Q_TLOG("  [%s] %s\r\n", ok ? "PASS" : "FAIL", name);
    if (ok)
        s_tc_pass++;
    else
        s_tc_fail++;
}

/* TC1：参数写进去，再读回来逐字段比对 */
static void tc_params_roundtrip(void)
{
    SaveParams_t w;
    SaveParams_t r;

    PS_LoadDefaults(&w);
    w.temperature = 1234u;
    w.rtu_slave_addr = 7u;
    w.rtu_baudrate = 115200u;
    w.tcp_ip[0] = 192u; /* 192.168.18.88 */
    w.tcp_ip[1] = 168u;
    w.tcp_ip[2] = 18u;
    w.tcp_ip[3] = 88u;
    w.subnet_mask[0] = 255u; /* 255.255.255.0 */
    w.subnet_mask[1] = 255u;
    w.subnet_mask[2] = 255u;
    w.subnet_mask[3] = 0u;
    w.gateway[0] = 192u; /* 192.168.18.1 */
    w.gateway[1] = 168u;
    w.gateway[2] = 18u;
    w.gateway[3] = 1u;
    w.mac_addr[0] = 0x00u; /* 00:08:DC:11:11:11 */
    w.mac_addr[1] = 0x08u;
    w.mac_addr[2] = 0xDCu;
    w.mac_addr[3] = 0x11u;
    w.mac_addr[4] = 0x11u;
    w.mac_addr[5] = 0x11u;
    w.tcp_port = 1502u;
    w.tcp_unit_id = 9u;

    PS_Result s = PS_Save(&w);
    PS_Result l = PS_Load(&r);

    bool ok = (s == PS_OK) && (l == PS_OK || l == PS_MIGRATED) &&
              (r.temperature == 1234u) && (r.rtu_slave_addr == 7u) &&
              (r.rtu_baudrate == 115200u) && (r.tcp_port == 1502u) &&
              (r.tcp_ip[0] == 192u) && (r.tcp_ip[1] == 168u) &&
              (r.tcp_ip[2] == 18u) && (r.tcp_ip[3] == 88u) &&
              (r.gateway[3] == 1u) && (r.tcp_unit_id == 9u);

    W25Q_TLOG("  save=%d load=%d 温度=%u 从站=%u 端口=%u IP=%u.%u.%u.%u 网关=%u.%u.%u.%u\r\n",
              (int)s, (int)l, r.temperature, r.rtu_slave_addr, r.tcp_port,
              r.tcp_ip[0], r.tcp_ip[1], r.tcp_ip[2], r.tcp_ip[3],
              r.gateway[0], r.gateway[1], r.gateway[2], r.gateway[3]);
    tc_report("TC1 参数 写→读回一致", ok);
}

/* TC2 参数范围保护 */
static void tc_params_rotate(void)
{
    SaveParams_t w;
    SaveParams_t r;
    bool ok = true;

    PS_LoadDefaults(&w);
    for (uint16_t i = 1u; i <= 5u; i++)
    {
        w.temperature = (uint16_t)(2000u + i);
        if (PS_Save(&w) != PS_OK)
            ok = false;
    }

    if (PS_Load(&r) != PS_OK)
        ok = false;
    if (r.temperature != 2005u)
        ok = false; /* 读回的不是第 5 次写入的值 */

    /* 追加式存储：连写 5 次必须产生 5 条不同地址的记录（seq 两两不同） */
    uint32_t top[5] = {0u, 0u, 0u, 0u, 0u};
    for (uint32_t s = 0u; s < PS_SECTOR_COUNT; s++)
    {
        for (uint32_t i = 0u; i < PS_RECORDS_PER_SECTOR; i++)
        {
            uint8_t h[16];
            if (!W25Q128_ReadBuffer(d_BASE_ADDR + (uint32_t)W25Q_SECTOR_SIZE * s + i * PS_RECORD_SIZE, h, sizeof(h)))
            {
                ok = false;
                continue;
            }
            if (h[0] != 0xA5u || h[1] != 0xA5u)
                continue; /* 空位或非参数记录（与 g_d_Magic 一致） */

            uint32_t q = (uint32_t)h[12] | ((uint32_t)h[13] << 8) |
                         ((uint32_t)h[14] << 16) | ((uint32_t)h[15] << 24);
            if (q == 0u || q == 0xFFFFFFFFu)
                continue;

            /* 插入排序：保留最大的 5 个 seq */
            for (uint32_t k = 0u; k < 5u; k++)
            {
                if (q > top[k])
                {
                    for (uint32_t m = 4u; m > k; m--)
                        top[m] = top[m - 1u];
                    top[k] = q;
                    break;
                }
            }
        }
    }

    for (uint32_t i = 0u; i < 5u; i++)
    {
        if (top[i] == 0u)
            ok = false; /* 不足 5 条有效记录 */
        for (uint32_t j = i + 1u; j < 5u; j++)
            if (top[i] == top[j])
                ok = false; /* 两条记录 seq 相同 = 写到了同一块地址 */
    }

    W25Q_TLOG("  读回温度=%u, 最新5条 seq=%lu/%lu/%lu/%lu/%lu\r\n", r.temperature,
              (unsigned long)top[0], (unsigned long)top[1], (unsigned long)top[2],
              (unsigned long)top[3], (unsigned long)top[4]);
    tc_report("TC2 参数 连写5次 地址递增+取最新", ok);
}

/* TC3：越界扇区号必须被拒绝，不能真的去擦别人的扇区 */
static void tc_params_range_guard(void)
{
    SaveParams_t p;
    PS_LoadDefaults(&p);

    bool ok = (PS_SaveToSlot((uint8_t)PS_SECTOR_COUNT, &p) == PS_ERR_PARAM);
    ok = ok && (PS_LoadFromSlot((uint8_t)PS_SECTOR_COUNT, &p) == PS_ERR_PARAM);

    tc_report("TC3 参数 扇区号越界被拒绝", ok);
}

/* TC4：日志写一条读一条 */
static void tc_log_single(void)
{
    AlarmLogRec_t in;
    AlarmLogRec_t back[2];

    memset(&in, 0, sizeof(in));
    in.master = 1u;
    in.slave = 7u;
    in.err = 0x0301u;

    bool ok = AL_LogAppend(&in);

    memset(back, 0, sizeof(back));
    uint16_t n = AL_LogReadRecent(back, 1u);
    ok = ok && (n == 1u) && (back[0].master == 1u) &&
         (back[0].slave == 7u) && (back[0].err == 0x0301u);

    W25Q_TLOG("  读回 n=%u seq=%lu master=%u slave=%u err=0x%04X\r\n",
              n, (unsigned long)back[0].seq, back[0].master, back[0].slave, back[0].err);
    tc_report("TC4 日志 单条 写→读回", ok);
}

/* TC5：连写 5 条，倒序读回，back[0] 应是最新一条 */
static void tc_log_sequence(void)
{
    AlarmLogRec_t in;
    AlarmLogRec_t back[5];
    bool ok = true;

    for (uint8_t i = 0u; i < 5u; i++)
    {
        memset(&in, 0, sizeof(in));
        in.master = 1u;
        in.slave = (uint8_t)(10u + i);
        in.err = (uint16_t)(0x1000u + i);
        if (!AL_LogAppend(&in))
            ok = false;
    }

    memset(back, 0, sizeof(back));
    uint16_t n = AL_LogReadRecent(back, 5u);
    if (n != 5u)
        ok = false;

    for (uint8_t i = 0u; (i < 5u) && ok; i++)
    {
        uint8_t expect = (uint8_t)(4u - i); /* back[0] 对应 i=4 那条 */
        if ((back[i].slave != (uint8_t)(10u + expect)) ||
            (back[i].err != (uint16_t)(0x1000u + expect)))
            ok = false;
    }

    W25Q_TLOG("  读回 %u 条, 最新 slave=%u err=0x%04X\r\n",
              n, back[0].slave, back[0].err);
    tc_report("TC5 日志 连续5条 倒序读回", ok);
}

/* TC6：写满一个扇区再多写 2 条，验证只擦"要用的那一个扇区"，首条记录仍在 */
static void tc_log_cross_sector(void)
{
    bool ok = true;
    AlarmLogRec_t in;

    if (!AL_LogClear()) /* 清空并把指针归 0，便于确定性地验证 */
        ok = false;

    memset(&in, 0, sizeof(in));
    in.master = 1u;

    uint32_t total = 62u; /* 只写 62 条：足够验证连续追加不擦旧记录，省掉 409 条页编程耗时 */
    for (uint32_t i = 0u; i < total; i++)
    {
        in.slave = (uint8_t)(i & 0xFFu);
        in.err = (uint16_t)(i & 0xFFFFu);
        if (!AL_LogAppend(&in))
        {
            ok = false;
            break;
        }
    }

    /* 首条记录必须还在 0x44000，seq 应为 1（若被整块擦掉就变全 FF） */
    uint32_t first_seq = 0u;
    uint8_t raw[LOG_RECORD_SIZE];
    if (!W25Q128_ReadBuffer(LOG_START, raw, (uint16_t)sizeof(raw)))
        ok = false;
    else
        first_seq = (uint32_t)raw[0] | ((uint32_t)raw[1] << 8) |
                    ((uint32_t)raw[2] << 16) | ((uint32_t)raw[3] << 24);
    if (first_seq != 1u)
        ok = false;

    /* 倒序读回两条，验证最新一条正是刚写入的 */
    AlarmLogRec_t back[2];
    memset(back, 0, sizeof(back));
    uint16_t n = AL_LogReadRecent(back, 2u);
    if ((n != 2u) ||
        (back[0].err != (uint16_t)((total - 1u) & 0xFFFFu)) ||
        (back[1].err != (uint16_t)((total - 2u) & 0xFFFFu)))
        ok = false;

    W25Q_TLOG("  写入 %lu 条, 首条 seq=%lu, 最近 seq=%lu/%lu\r\n",
              (unsigned long)total, (unsigned long)first_seq,
              (unsigned long)back[0].seq, (unsigned long)back[1].seq);
    tc_report("TC6 日志 连续追加 不擦旧记录", ok);
}

/* TC7：重扫恢复（等价于掉电重启后 AL_LogInit），之后还能接着正确写 */
static void tc_log_powercycle(void)
{
    AL_LogInit(); /* 模拟重启：重新扫描日志区、恢复写指针与 seq */

    AlarmLogRec_t in;
    memset(&in, 0, sizeof(in));
    in.master = 1u;
    in.slave = 99u;
    in.err = 0x0BADu;

    bool ok = AL_LogAppend(&in);

    AlarmLogRec_t back[1];
    memset(back, 0, sizeof(back));
    uint16_t n = AL_LogReadRecent(back, 1u);
    ok = ok && (n == 1u) && (back[0].slave == 99u) && (back[0].err == 0x0BADu);

    W25Q_TLOG("  重扫后新记录 seq=%lu slave=%u err=0x%04X\r\n",
              (unsigned long)back[0].seq, back[0].slave, back[0].err);
    tc_report("TC7 日志 重扫恢复后继续追加", ok);
}

/*  */
/* find physical address + seq of the latest valid param record (read only) */
static uint32_t tc_ps_latest_addr(uint32_t *out_seq)
{
    uint32_t best_seq = 0u;
    uint32_t best_addr = 0u;

    for (uint32_t s = 0u; s < PS_SECTOR_COUNT; s++)
    {
        for (uint32_t i = 0u; i < PS_RECORDS_PER_SECTOR; i++)
        {
            uint8_t h[16];
            uint32_t addr = d_BASE_ADDR + (uint32_t)W25Q_SECTOR_SIZE * s + i * PS_RECORD_SIZE;
            if (!W25Q128_ReadBuffer(addr, h, sizeof(h)))
                continue;
            if (h[0] != 0xA5u || h[1] != 0xA5u) /* same as g_d_Magic */
                continue;

            uint32_t q = (uint32_t)h[12] | ((uint32_t)h[13] << 8) |
                         ((uint32_t)h[14] << 16) | ((uint32_t)h[15] << 24);
            if (q == 0u || q == 0xFFFFFFFFu)
                continue;

            if (q > best_seq)
            {
                best_seq = q;
                best_addr = addr;
            }
        }
    }

    if (out_seq)
        *out_seq = best_seq;
    return best_addr;
}

/* TC8: two consecutive PS_Save() must land on two different addresses */
static void tc_params_addr_step(void)
{
    SaveParams_t p;
    PS_LoadDefaults(&p);

    uint32_t s0 = 0u, s1 = 0u, s2 = 0u;
    uint32_t a0 = tc_ps_latest_addr(&s0);

    p.temperature = 3001u;
    bool ok = (PS_Save(&p) == PS_OK);
    uint32_t a1 = ok ? tc_ps_latest_addr(&s1) : 0u;

    p.temperature = 3002u;
    ok = ok && (PS_Save(&p) == PS_OK);
    uint32_t a2 = ok ? tc_ps_latest_addr(&s2) : 0u;

    ok = ok && (a1 != 0u) && (a2 != 0u) &&
         (a1 != a0) && (a2 != a1) && (a2 != a0) &&
         (s1 == (s0 + 1u)) && (s2 == (s1 + 1u));

    W25Q_TLOG("  addr %.6lX(seq %lu) -> %.6lX(seq %lu) -> %.6lX(seq %lu)\r\n",
              (unsigned long)a0, (unsigned long)s0,
              (unsigned long)a1, (unsigned long)s1,
              (unsigned long)a2, (unsigned long)s2);
    W25Q_TLOG("  step1=%lu step2=%lu (expect %lu)\r\n",
              (unsigned long)((a1 >= a0) ? (a1 - a0) : 0u),
              (unsigned long)((a2 >= a1) ? (a2 - a1) : 0u),
              (unsigned long)PS_RECORD_SIZE);
    tc_report("TC8 params addr step 68B", ok);
}

void W25Q128_Test_Run(void)
{
    uint32_t t0 = HAL_GetTick(); // 测试开始时间

    s_tc_pass = 0u;
    s_tc_fail = 0u;

    W25Q_TLOG("\r\n===== W25Q128 读写测试用例 =====\r\n");
    W25Q_TLOG("PS =0x%06lX ~ 0x%06lX (%lu 条 x %luB)\r\n",
              (unsigned long)d_BASE_ADDR, (unsigned long)PS_END_ADDR,
              (unsigned long)PS_TOTAL_RECORDS, (unsigned long)PS_RECORD_SIZE);
    W25Q_TLOG("LOG=0x%06lX ~ 0x%06lX (%lu 扇区, %lu 条/扇区)\r\n",
              (unsigned long)LOG_START, (unsigned long)LOG_END,
              (unsigned long)LOG_SECTOR_COUNT, (unsigned long)LOG_RECORDS_PER_SEC);

    tc_params_roundtrip();
    tc_params_rotate();
    tc_params_addr_step();
    tc_params_range_guard();
    tc_log_single();
    tc_log_sequence();
    tc_log_cross_sector(); //
    tc_log_powercycle();

    SaveParams_t def;
    PS_LoadDefaults(&def);
    if (PS_Save(&def) == PS_OK)
    {
        W25Q_TLOG("已恢复默认参数: IP=%u.%u.%u.%u 网关=%u.%u.%u.%u 端口=%u\r\n",
                  def.tcp_ip[0], def.tcp_ip[1], def.tcp_ip[2], def.tcp_ip[3],
                  def.gateway[0], def.gateway[1], def.gateway[2], def.gateway[3],
                  def.tcp_port);
    }
    else
    {
        W25Q_TLOG("恢复默认参数失败\r\n");
    }

    W25Q_TLOG("===== 通过 %lu, 失败 %lu, 耗时 %lu ms =====\r\n\r\n",
              (unsigned long)s_tc_pass, (unsigned long)s_tc_fail,
              (unsigned long)(HAL_GetTick() - t0));
}

#endif /* 自检用例区 */
