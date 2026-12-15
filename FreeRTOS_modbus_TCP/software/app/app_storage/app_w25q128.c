#include "app_w25q128.h"
#include "APP_FLASH.h"
#include "stm32f1xx.h"
#include <string.h>
#include <stdio.h>
#include "main.h"

#define W25Q_PAGE_SIZE 256u
#define W25Q_MEM_SIZE (16u * 1024u * 1024u)
#define W25Q_LOG_MAX (W25Q_SECTOR_SIZE / W25Q_LOG_RECORD)
#if FreeRTOS_W25Q_Bus_Unlock_ONOFF

#define PS_MAGIC 0x50534156u /* "PSAV" */
#define PS_FORMAT_VER 1u

#include "FreeRTOS.h"
#include "semphr.h"
/* 1. 定义全局互斥锁句柄 */
static SemaphoreHandle_t g_spiMutex = NULL;

/**
 * @brief 初始化 SPI 总线互斥锁
 * @note 必须在 main 函数中、FreeRTOS 调度器启动前调用一次
 */
void W25Q_Bus_Init(void)
{
    if (g_spiMutex == NULL)
    {
        /* 创建互斥锁（自带优先级继承，防止高优先级任务饿死） */
        g_spiMutex = xSemaphoreCreateMutex();
    }
}

/**
 * @brief 获取 SPI 总线锁（进入临界区）
 * @note 必须在 W25Q_Bus_Init() 之后调用
 */
void W25Q_Bus_Lock(void)
{
    if (g_spiMutex != NULL)
    {
        /* portMAX_DELAY: 一直等待直到拿到锁，绝不超时 */
        xSemaphoreTake(g_spiMutex, portMAX_DELAY);
    }
}

/**
 * @brief 释放 SPI 总线锁（退出临界区）
 */
void W25Q_Bus_Unlock(void)
{
    if (g_spiMutex != NULL)
    {
        xSemaphoreGive(g_spiMutex);
    }
}

bool W25Q_Bus_EraseSector(uint32_t addr)
{
    bool ok;
    W25Q_Bus_Lock();
    ok = W25Q128_EraseSector(addr); /* 内部含 WIP 忙等，务必有超时上限(见交付说明 #2) */
    W25Q_Bus_Unlock();
    return ok;
}
bool W25Q_Bus_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len)
{
    bool ok;
    W25Q_Bus_Lock();
    ok = W25Q128_WriteBuffer(addr, data, len);
    W25Q_Bus_Unlock();
    return ok;
}
bool W25Q_Bus_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len)
{
    bool ok;
    W25Q_Bus_Lock();
    ok = W25Q128_ReadBuffer(addr, data, len);
    W25Q_Bus_Unlock();
    return ok;
}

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
bool W25Q_Bus_Init(void) { return true; }
void W25Q_Bus_Lock(void) {}
void W25Q_Bus_Unlock(void) {}
bool W25Q_Bus_EraseSector(uint32_t a)
{
    return true;
}
bool W25Q_Bus_WriteBuffer(uint32_t a, const uint8_t *d, uint16_t l)
{
    return true;
}
bool W25Q_Bus_ReadBuffer(uint32_t a, uint8_t *d, uint16_t l)
{
    return true;
}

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
    return (w25q128_read_id() == 0xEF17u); // 检查设备ID是否为W25Q128
}
/**
 * @brief 擦除扇区
 *
 * @param addr 扇区地址
 * @return true 擦除成功
 * @return false 擦除失败
 */
bool W25Q128_EraseSector(uint32_t addr)
{
    u32 err_before = g_w25q_spi_err_cnt;
    if (addr >= W25Q_MEM_SIZE)
    {
        return false;
    }

    w25q128_erase_sector(addr & ~(W25Q_SECTOR_SIZE - 1u));
    // return true;
    return (g_w25q_spi_err_cnt == err_before); /* 擦除期间出现 SPI 错误即判失败 */
}
/**
 * @brief 写入页
 *
 * @param addr 页地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len)
{
    u32 err_before = g_w25q_spi_err_cnt;
    if (len == 0u)
    {
        return true;
    }

    if (len > W25Q_PAGE_SIZE)
    {
        return false;
    }

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    if (((addr & (W25Q_PAGE_SIZE - 1u)) + len) > W25Q_PAGE_SIZE)
    {
        return false;
    }

    w25q128_write_page(addr, (uint8_t *)data, len);
    // return true;
    return (g_w25q_spi_err_cnt == err_before); /* 写入期间出现 SPI 错误即判失败 */
}

/**
 * @brief 写入单字节
 *
 * @param addr 写入地址
 * @param data 数据
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WriteByte(uint32_t addr, uint8_t data)
{
    return W25Q128_WritePage(addr, &data, 1u);
}

/**
 * @brief 按页拆分连续写入，不擦除（要求目标区域已擦除）
 *
 * @param addr 写入地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len)
{
    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    while (len > 0u)
    {
        uint16_t page_left = W25Q_PAGE_SIZE - (addr & (W25Q_PAGE_SIZE - 1u));
        uint16_t chunk = (len < page_left) ? len : page_left;

        if (!W25Q128_WritePage(addr, data, chunk))
        {
            return false;
        }

        addr += chunk;
        data += chunk;
        len -= chunk;
    }

    return true;
}

/**
 * @brief 先擦除覆盖到的扇区再写入
 *
 * @param addr 写入地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len)
{
    if (len == 0u)
    {
        return true;
    }

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }
    /* 计算需要擦除的扇区范围 */
    uint32_t start = addr & ~(W25Q_SECTOR_SIZE - 1u);
    /* 计算需要擦除的扇区范围 */
    uint32_t end = (addr + len - 1u) & ~(W25Q_SECTOR_SIZE - 1u);
    /* 擦除需要擦除的扇区 */
    for (uint32_t sec = start; sec <= end; sec += W25Q_SECTOR_SIZE)
    {
        if (!W25Q128_EraseSector(sec)) /* 擦除扇区 */
        {
            return false;
        }
    }
    /* 写入数据 按页拆分连续写入，不擦除（要求目标区域已擦除）*/
    return W25Q128_WriteBufferNoErase(addr, data, len);
}

/**
 * @brief 连续读取
 *
 * @param addr 读取地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 读取成功
 * @return false 读取失败
 */
bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len)
{
    if (len == 0u)
    {
        return true;
    }

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    u32 err_before = g_w25q_spi_err_cnt;
    w25q128_read_data(addr, data, len); ///* 读取数据 */
    return (g_w25q_spi_err_cnt == err_before); /* 读取期间出现 SPI 错误即判失败，数据不可信 */
}

/* ================= 参数保存 / 读取（兼容入口） =================
 * 历史上这里有一套独立实现：直接把 g_d_Magic(0xA5A5) 当作 Flash 地址写一份
 * SaveParams_t，既不带 seq 轮换，也不做分区校验，与 APP_FLASH.c 的四槽参数区
 * 实现并存，两套实现写的地址不同，会互相踩（也无法判断谁是最新）。
 * 现在统一转发到 APP_FLASH.c 的 PS_* 实现，只保留一套参数区与一套格式。
 */

/**
 * @brief 保存参数
 *
 * @param p 参数指针
 * @return true 保存成功
 * @return false 保存失败
 */
bool W25Q128_SaveParams(const SaveParams_t *p)
{
    return (PS_Save(p) == PS_OK);
}

/**
 * @brief 读取参数
 *
 * @param p 参数指针
 * @return true 读取成功
 * @return false 读取失败（无有效槽 / CRC 错误 / 读失败）
 */
bool W25Q128_LoadParams(SaveParams_t *p)
{
    PS_Result r = PS_Load(p);
    return (r == PS_OK || r == PS_MIGRATED);
}

/* ================= 告警日志 ================= */

/**
 * @brief 检查 [addr, addr+len) 是否全部为 0xFF
 */
static bool W25Q128_IsRangeErased(uint32_t addr, uint16_t len)
{
    uint8_t buf[32];

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    while (len > 0u)
    {
        uint16_t chunk = (len < sizeof(buf)) ? len : (uint16_t)sizeof(buf);

        if (!W25Q128_ReadBuffer(addr, buf, chunk))
        {
            return false;
        }

        for (uint16_t i = 0u; i < chunk; i++)
        {
            if (buf[i] != 0xFFu)
            {
                return false;
            }
        }

        addr += chunk;
        len -= chunk;
    }

    return true;
}

static uint32_t log_addr = W25Q_LOG_START;

/* ============ 公共：计算有效数据长度（crc 字段之前） ============ */
static inline uint32_t param_len(const SaveParams_t *p)
{
    // return (uint32_t)(&p->crc - (const uint32_t *)p);
    return (uint32_t)offsetof(SaveParams_t, crc); // ? 45
}

/* ============================================================
 *  版本二：硬件 CRC32（STM32F103 内置 CRC 外设）
 * ============================================================ */
void CRC_HW_Init(void)
{
    RCC->AHBENR |= RCC_AHBENR_CRCEN; // 开 CRC 时钟(AHB)
    CRC->CR |= CRC_CR_RESET;         // 复位，初值 0xFFFFFFFF
}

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

/* ============================================================
 *  对比测试：在 main 初始化后调用一次
 * ============================================================ */
void CRC_CompareTest(void)
{
    SaveParams_t test;
    memset(&test, 0, sizeof(test));

    /* 填一组固定的假数据，保证两次算的是同一份内容 */
    test.magic = 0xA55A;
    test.version = 1;
    test.temperature = 2500;
    test.rtu_slave_addr = 1;
    test.rtu_parity = 0;
    test.rtu_baudrate = 9600;
    test.tcp_port = 502;
    // 其余字段保持 0 即可，重点是两次算同样的数据

    CRC_HW_Init(); // 用硬件前先初始化一次

    // uint32_t sw = crc32_software(&test);// 软件版最后要取反
    uint32_t hw = crc32_hardware(&test); // 硬件版最后要取反

    // printf("数据长度(不含crc) = %lu 字节\r\n", param_len(&test));
    // printf("软件CRC32 = 0x%08lX\r\n", sw);
    printf("硬件CRC32 = 0x%08lX\r\n", hw);

    // if (sw == hw)
    //     printf("结果: ? 一致，可以放心用硬件CRC\r\n");
    // else
    //     printf("结果: ? 不一致，检查对齐/补0/复位\r\n");
}

// static bool log_ready = false; /* LogRecover 成功后置 true，SaveAlarmLog 依赖它 */
static bool log_ready; /* LogRecover 成功后置 true，SaveAlarmLog 依赖它 */
/**
 * @brief 上电恢复日志写指针
 *
 * 扫描扇区，找到第一条整条记录全 0xFF 的空槽。
 * 全满时只标到 END，不在这里擦除，由 SaveAlarmLog 统一擦。
 *
 * 调用约束：
 *  - 必须在 W25Q_Bus_Init() 之后调用；
 *  - 建议在 FreeRTOS 调度器启动前调用一次；
 *  - 本函数内部调用 W25Q128_ReadBuffer()，后者不应再加同一把锁。
 *
 * @return true  恢复成功（找到空槽，或全满标到 END），log_ready = true
 * @return false 读 Flash 失败（重试后仍失败），log_ready = false，
 *               SaveAlarmLog 会拒绝写入，避免误擦
 */
bool W25Q128_LogRecover(void)
{
    bool ok = false;
    uint8_t buf[W25Q_LOG_RECORD]; // 读取日志记录缓冲区

    log_ready = false;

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
            /* 读取日志记录 */
            if (W25Q128_ReadBuffer(addr, buf, W25Q_LOG_RECORD))
            {
                read_success = true;
                break;
            }
            /* 调度器可能未启动，不要用 vTaskDelay/HAL_Delay；
               如确需延时，用不依赖 SysTick 的短空循环 */
            for (volatile uint32_t d = 0; d < 1000u; d++)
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
            log_addr = addr;
            ok = true;
            log_ready = true;
            goto out;
        }
    }

    /* 全部写满：只标到 END，不在这里擦 */
    log_addr = W25Q_LOG_END;
    ok = true;
    log_ready = true;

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
 * 设计要点（修正自三方案对比）：
 *   1. NOR Flash 只能 1->0，写入前必须确认目标区是 0xFF，
 *      所以用 IsRangeErased 校验"整条"而非仅首字节；
 *   2. 用 LOG_END 显式卡右边界，杜绝跨扇区/越界写；
 *   3. 擦除后二次确认，防"假擦"；
 *   4. 写指针 log_addr 存 RAM，掉电即丢，故上电必须 LogInit 恢复。
 * ------------------------------------------------------------------
 */
// #include "w25q_alarm_log.h"
#include <string.h>

/* ==================== 内部状态（RAM，掉电靠 LogInit 恢复） ==================== */
// static uint32_t log_addr = W25Q_LOG_START; /* 单扇区版：下一条写入地址        */
static uint32_t ws_sector_idx = 0; /* 多扇区版：当前活动扇区号 0..N-1 */
static uint32_t ws_offset = 0;     /* 多扇区版：活动扇区内偏移        */

/* ==================== 小工具 ==================== */
/* 把绝对地址对齐到所在扇区的首地址 */
static uint32_t sector_base(uint32_t addr)
{
    return (addr / W25Q_SECTOR_SIZE) * W25Q_SECTOR_SIZE;
}

/* 在多扇区日志区内，把 (扇区号, 扇区内偏移) 换算成绝对地址 */
static uint32_t ws_addr(uint32_t sidx, uint32_t off)
{
    return W25Q_LOG_START + sidx * W25Q_SECTOR_SIZE + off;
}

/* 擦除某个扇区并二次确认，防止"假擦" */
static bool erase_and_verify(uint32_t addr)
{
    uint32_t base = sector_base(addr);
    if (!W25Q128_EraseSector(base))
        return false;
    if (!W25Q128_IsRangeErased(base, W25Q_SECTOR_SIZE))
        return false; /* 擦完还不是全 0xFF，判定擦除失败 */
    return true;
}

/* ==================== 上电初始化 / 掉电指针恢复 ==================== */
void W25Q128_LogInit(void)
{
    uint8_t one;

    /* ---- 恢复单扇区版写指针：从扇区头向后扫，找到第一个 0xFF 位置 ---- */
    uint32_t a = W25Q_LOG_START;
    while (a < W25Q_LOG_END)
    {
        if (!W25Q128_ReadBuffer(a, &one, 1))
            break;
        if (one == 0xFF) /* 第一个未写位置就是下一条的落点 */
            break;
        a += W25Q_LOG_RECORD; /* 按整条步进，天然对齐记录边界 */
    }
    if (a >= W25Q_LOG_END) /* 整个扇区已写满 -> 擦掉从头开始 */
    {
        erase_and_verify(W25Q_LOG_START);
        a = W25Q_LOG_START;
    }
    log_addr = a;

    /* ---- 恢复多扇区版：从扇区 0 起逐扇区找活动扇区 ---- */
    ws_sector_idx = 0;
    ws_offset = 0;
    for (uint32_t s = 0; s < W25Q_LOG_SECTOR_COUNT; s++)
    {
        uint32_t sbase = W25Q_LOG_START + s * W25Q_SECTOR_SIZE;
        uint32_t off = 0;
        bool full = true;
        while (off < W25Q_SECTOR_SIZE)
        {
            if (!W25Q128_ReadBuffer(sbase + off, &one, 1))
            {
                full = false;
                break;
            }
            if (one == 0xFF)
            {
                full = false;
                break;
            } /* 找到本扇区第一个空槽 */
            off += W25Q_LOG_RECORD;
        }
        ws_sector_idx = s;
        ws_offset = full ? 0 : off; /* 满则视为要切到下一个扇区 */
        if (!full)
            break; /* 在未满扇区停下 = 活动扇区 */
    }
}

/* ==================== 单扇区环形追加版（原方案三修正版） ==================== */
bool W25Q128_SaveAlarmLog(uint8_t *new_log)
{
    if (new_log == NULL)
        return false;

    /* 1. 写指针非法，或尾部放不下"整条"记录 -> 擦回扇区头 */
    if (log_addr < W25Q_LOG_START ||
        (log_addr + W25Q_LOG_RECORD) > W25Q_LOG_END)
    {
        if (!erase_and_verify(W25Q_LOG_START))
            return false;
        log_addr = W25Q_LOG_START;
    }

    /* 2. 目标整条区域必须全 0xFF；否则指针不可信 -> 回绕重擦 */
    if (!W25Q128_IsRangeErased(log_addr, W25Q_LOG_RECORD))
    {
        if (!erase_and_verify(W25Q_LOG_START))
            return false;
        log_addr = W25Q_LOG_START;
        if (!W25Q128_IsRangeErased(log_addr, W25Q_LOG_RECORD))
            return false; /* 擦后复查仍非空，硬件异常 */
    }

    /* 3. 追加写入 */
    if (!W25Q128_WriteBufferNoErase(log_addr, new_log, W25Q_LOG_RECORD))
        return false;

    log_addr += W25Q_LOG_RECORD;
    return true;
}

/* ==================== 多扇区磨损均衡版（推荐量产） ==================== */
bool W25Q128_SaveAlarmLog_WS(uint8_t *new_log)
{
    if (new_log == NULL)
        return false;

    /* 当前扇区内偏移逼近末尾（放不下整条）-> 切到下一个扇区 */
    if (ws_offset + W25Q_LOG_RECORD > W25Q_SECTOR_SIZE)
    {
        ws_sector_idx++;
        ws_offset = 0;
    }
    /* 扇区号越界 -> 回到 0，形成环形 */
    if (ws_sector_idx >= W25Q_LOG_SECTOR_COUNT)
        ws_sector_idx = 0;

    uint32_t addr = ws_addr(ws_sector_idx, ws_offset);

    /* 新扇区（offset==0）必须先擦除，保证整条区是 0xFF */
    if (ws_offset == 0)
    {
        if (!erase_and_verify(addr))
            return false;
    }

    /* 整条区必须全 0xFF，否则说明指针漂移 -> 擦当前扇区重来 */
    if (!W25Q128_IsRangeErased(addr, W25Q_LOG_RECORD))
    {
        if (!erase_and_verify(addr))
            return false;
        if (!W25Q128_IsRangeErased(addr, W25Q_LOG_RECORD))
            return false;
    }
    // 写入新记录
    if (!W25Q128_WriteBufferNoErase(addr, new_log, W25Q_LOG_RECORD))
        return false;

    ws_offset += W25Q_LOG_RECORD;
    return true;
}

/* ==================== 读取最近 n 条（倒序） ==================== */
uint32_t W25Q128_ReadRecentLogs(uint8_t *buf, uint32_t n)
{
    if (buf == NULL || n == 0)
        return 0;
    if (n > W25Q_LOG_CAP)
        n = W25Q_LOG_CAP; /* 单扇区最多回溯这么多条 */

    /* 当前写指针的前一条是最新一条 */
    uint32_t cur = log_addr;
    uint32_t cnt = 0;

    while (cnt < n)
    {
        /* 往前退一条 */
        if (cur <= W25Q_LOG_START)
            cur = W25Q_LOG_END; /* 回绕到扇区尾（环形） */
        cur -= W25Q_LOG_RECORD;

        uint8_t probe;
        if (!W25Q128_ReadBuffer(cur, &probe, 1))
            break;
        if (probe == 0xFF) /* 空槽 -> 没有更早的记录了 */
            break;
        // 读取整条记录
        if (!W25Q128_ReadBuffer(cur, buf + cnt * W25Q_LOG_RECORD, W25Q_LOG_RECORD))
            break;
        cnt++;
    }
    return cnt;
}

/* #####################################################################
 *  二、参数区（#7 #8）—— 统一为一套 CRC
 * ##################################################################### */

// // static uint32_t g_ps_write_slot = 0;
// static uint32_t slot_addr(uint32_t s) { return PS_START + s * W25Q_SECTOR_SIZE; }

// /* 扫描 4 槽取最大有效 seq（header 自校验通过才算有效） */
// static uint32_t ps_scan_max_seq(void)
// {
//     uint32_t best = 0;
//     PS_Header_t h;
//     for (uint32_t s = 0; s < PS_SLOT_COUNT; s++)
//     {
//         if (!W25Q_Bus_ReadBuffer(slot_addr(s), (uint8_t *)&h, sizeof(h)))
//             continue;
//         if (h.magic != PS_MAGIC)
//             continue;
//         if (ps_crc32(&h, offsetof(PS_Header_t, header_crc)) != h.header_crc)
//             continue;
//         if (h.seq > best)
//             best = h.seq;
//     }
//     return best;
// }

// static bool ps_write_slot(uint32_t s, const SaveParams_t *p)
//{
//     PS_Header_t h;
//     memset(&h, 0, sizeof(h));
//     h.magic = PS_MAGIC;
//     h.version = PS_FORMAT_VER;
//     h.payload_len = (uint16_t)sizeof(SaveParams_t);
//     h.seq = ps_scan_max_seq() + 1u;
//     h.payload_crc = ps_crc32(p, sizeof(SaveParams_t));
//     h.header_crc = ps_crc32(&h, offsetof(PS_Header_t, header_crc));

//    uint32_t a = slot_addr(s);
//    /* 一次完整"擦 + 写头 + 写载荷"必须持有同一把总线锁 */
//    W25Q_Bus_Lock();
//    bool ok = W25Q128_EraseSector(a);
//    if (ok)
//        ok = W25Q128_WriteBuffer(a, (const uint8_t *)&h, sizeof(h));
//    if (ok)
//        ok = W25Q128_WriteBuffer(a + sizeof(h), (const uint8_t *)p, sizeof(SaveParams_t));
//    W25Q_Bus_Unlock();
//    return ok;
//}

// static void ps_defaults(SaveParams_t *p)
//{
//     memset(p, 0, sizeof(*p));
//     p->version = 1;
//     p->rtu_baudrate = 9600;
//     p->rtu_slave_addr = 1;
//     p->tcp_port = 502;
// }

/* #####################################################################
 *  三、写入一组已知数据并读回自检（上板验证分区隔离用）
 *
 *  数据组（参数区）：
 *    温度 1234(12.34℃) / RTU 从站 7 / 校验 2(Even) / 波特率 115200
 *    TCP 10.20.30.40:1502 / unit_id 9 / 主站模式 / 超时 5000/3000 / 重试 5
 *    MAC 00:08:DC:11:22:33 / 掩码 255.255.255.0 / 网关 10.20.30.1 / 静态 IP
 *  数据组（日志区）：3 条，主站 1 / 从站 7、8、9 / 报错码 0x0101、0x0202、0x0303
 *
 *  注意：这是破坏性测试，会把参数区最新槽改成上面这组值，
 *        验证完记得用正常流程把现场参数写回去。
 * ##################################################################### */

#if UART_ENABLE
#define W25Q_TLOG(...) printf(__VA_ARGS__)
#else
#define W25Q_TLOG(...) \
    do                 \
    {                  \
    } while (0)
#endif

/* 按行打印一段 Flash 内容，便于和编程器 / hex 视图对照 */
static void w25q_dump(const char *tag, uint32_t addr, uint16_t len)
{
    uint8_t buf[32];

    if (len > (uint16_t)sizeof(buf))
        len = (uint16_t)sizeof(buf);

    if (!W25Q128_ReadBuffer(addr, buf, len))
    {
        W25Q_TLOG("%s @0x%06lX 读失败\r\n", tag, (unsigned long)addr);
        return;
    }

    W25Q_TLOG("%s @0x%06lX:", tag, (unsigned long)addr);
    for (uint16_t i = 0; i < len; i++)
        W25Q_TLOG(" %02X", buf[i]);
    W25Q_TLOG("\r\n");
}

void W25Q128_Params_Test(void)
{
    uint32_t pass = 0u;
    uint32_t fail = 0u;

    W25Q_TLOG("\r\n===== W25Q128 分区自检 =====\r\n");
    W25Q_TLOG("参数区: 0x%06lX ~ 0x%06lX, %lu 条 x %luB\r\n",
              (unsigned long)d_BASE_ADDR, (unsigned long)PS_END_ADDR,
              (unsigned long)PS_TOTAL_RECORDS, (unsigned long)PS_RECORD_SIZE);
    W25Q_TLOG("日志区: 0x%06lX ~ 0x%06lX, %lu 扇区\r\n",
              (unsigned long)LOG_START, (unsigned long)LOG_END, (unsigned long)LOG_SECTOR_COUNT);

    /* ==================== 1. 参数区：写已知值 → 读回比对 ==================== */
    SaveParams_t w;
    SaveParams_t r;

    PS_LoadDefaults(&w);
    w.temperature = 1234u;   /* 12.34 ℃ */
    w.rtu_slave_addr = 7u;   /* 从站地址 */
    w.rtu_parity = 2u;       /* 偶校验 */
    w.rtu_baudrate = 115200u;
    w.tcp_ip[0] = 10u;       /* 10.20.30.40 */
    w.tcp_ip[1] = 20u;
    w.tcp_ip[2] = 30u;
    w.tcp_ip[3] = 40u;
    w.tcp_port = 1502u;
    w.tcp_unit_id = 9u;
    w.tcp_mode = 1u;         /* 主站 */
    w.tcp_connect_timeout = 5000u;
    w.tcp_read_timeout = 3000u;
    w.tcp_retry_times = 5u;
    w.tcp_enabled = 1u;
    w.mac_addr[0] = 0x00u;   /* 00:08:DC:11:22:33 */
    w.mac_addr[1] = 0x08u;
    w.mac_addr[2] = 0xDCu;
    w.mac_addr[3] = 0x11u;
    w.mac_addr[4] = 0x22u;
    w.mac_addr[5] = 0x33u;
    w.subnet_mask[0] = 255u; /* 255.255.255.0 */
    w.subnet_mask[1] = 255u;
    w.subnet_mask[2] = 255u;
    w.subnet_mask[3] = 0u;
    w.gateway[0] = 10u;      /* 10.20.30.1 */
    w.gateway[1] = 20u;
    w.gateway[2] = 30u;
    w.gateway[3] = 1u;
    w.dhcp_enabled = 0u;     /* 静态 IP */

    PS_Result save_ret = PS_Save(&w);
    PS_Result load_ret = PS_Load(&r);

    bool ps_ok = (save_ret == PS_OK) &&
                 (load_ret == PS_OK || load_ret == PS_MIGRATED) &&
                 (r.temperature == w.temperature) &&
                 (r.rtu_slave_addr == w.rtu_slave_addr) &&
                 (r.rtu_parity == w.rtu_parity) &&
                 (r.rtu_baudrate == w.rtu_baudrate) &&
                 (r.tcp_ip[0] == w.tcp_ip[0]) && (r.tcp_ip[1] == w.tcp_ip[1]) &&
                 (r.tcp_ip[2] == w.tcp_ip[2]) && (r.tcp_ip[3] == w.tcp_ip[3]) &&
                 (r.tcp_port == w.tcp_port) &&
                 (r.tcp_unit_id == w.tcp_unit_id) &&
                 (r.tcp_mode == w.tcp_mode) &&
                 (r.tcp_retry_times == w.tcp_retry_times) &&
                 (r.mac_addr[5] == w.mac_addr[5]) &&
                 (r.gateway[3] == w.gateway[3]) &&
                 (r.dhcp_enabled == w.dhcp_enabled);

    W25Q_TLOG("save=%d load=%d\r\n", (int)save_ret, (int)load_ret);
    W25Q_TLOG("读回: 温度=%u 从站=%u 校验=%u 波特率=%lu IP=%u.%u.%u.%u:%u unit=%u\r\n",
              r.temperature, r.rtu_slave_addr, r.rtu_parity, (unsigned long)r.rtu_baudrate,
              r.tcp_ip[0], r.tcp_ip[1], r.tcp_ip[2], r.tcp_ip[3],
              r.tcp_port, r.tcp_unit_id);
    W25Q_TLOG("读回: MAC=%02X:%02X:%02X:%02X:%02X:%02X 网关=%u.%u.%u.%u 静态=%u\r\n",
              r.mac_addr[0], r.mac_addr[1], r.mac_addr[2], r.mac_addr[3], r.mac_addr[4], r.mac_addr[5],
              r.gateway[0], r.gateway[1], r.gateway[2], r.gateway[3], (unsigned)r.dhcp_enabled);
    W25Q_TLOG("[%s] 参数区写入/读回\r\n", ps_ok ? "PASS" : "FAIL");
    if (ps_ok)
        pass++;
    else
        fail++;

    /* 打印前 4 条记录的 16 字节头部：magic(2) version(2) size(4) crc(4) seq(4) */
    for (uint32_t i = 0u; i < 4u; i++)
        w25q_dump("PS 记录头", d_BASE_ADDR + i * PS_RECORD_SIZE, 16u);

    /* 找 seq 最大的记录（就是刚写进去的最新一条），dump 它的载荷供逐字节核对 */
    uint32_t best_idx = 0u;
    uint32_t best_seq = 0u;
    uint8_t hdr[16];
    for (uint32_t i = 0u; i < PS_RECORDS_PER_SECTOR; i++)
    {
        if (!W25Q128_ReadBuffer(d_BASE_ADDR + i * PS_RECORD_SIZE, hdr, sizeof(hdr)))
            continue;
        uint32_t seq = (uint32_t)hdr[12] | ((uint32_t)hdr[13] << 8) |
                       ((uint32_t)hdr[14] << 16) | ((uint32_t)hdr[15] << 24);
        if (seq >= best_seq && seq != 0xFFFFFFFFu)
        {
            best_seq = seq;
            best_idx = i;
        }
    }
    W25Q_TLOG("最新记录=%lu seq=%lu\r\n", (unsigned long)best_idx, (unsigned long)best_seq);
    w25q_dump("PS 载荷", d_BASE_ADDR + best_idx * PS_RECORD_SIZE + 16u, 16u);

    /* ==================== 2. 日志区：追加 3 条 → 倒序读回 ==================== */
    AlarmLogRec_t in;
    static const uint16_t errs[3] = {0x0101u, 0x0202u, 0x0303u};
    static const uint8_t slaves[3] = {7u, 8u, 9u};

    bool log_wr_ok = true;
    for (uint8_t i = 0u; i < 3u; i++)
    {
        memset(&in, 0, sizeof(in));
        in.master = 1u; /* 主站 */
        in.slave = slaves[i];
        in.err = errs[i];
        if (!AL_LogAppend(&in)) /* seq 与 crc16 由内部填写 */
            log_wr_ok = false;
    }

    AlarmLogRec_t back[3];
    memset(back, 0, sizeof(back));
    uint16_t got = AL_LogReadRecent(back, 3u);

    W25Q_TLOG("日志写入=%s 读回 %u 条\r\n", log_wr_ok ? "OK" : "ERR", got);
    for (uint16_t i = 0u; i < got; i++)
    {
        W25Q_TLOG("  [%u] seq=%lu master=%u slave=%u err=0x%04X crc16=0x%04X\r\n",
                  i, (unsigned long)back[i].seq, back[i].master, back[i].slave,
                  back[i].err, back[i].crc16);
    }

    /* 倒序：back[0] 应为最后写的 0x0303 / 从站 9 */
    bool log_ok = log_wr_ok && (got == 3u) &&
                  (back[0].err == 0x0303u) && (back[0].slave == 9u) &&
                  (back[1].err == 0x0202u) && (back[1].slave == 8u) &&
                  (back[2].err == 0x0101u) && (back[2].slave == 7u);
    W25Q_TLOG("[%s] 日志区追加/倒序读回\r\n", log_ok ? "PASS" : "FAIL");
    if (log_ok)
        pass++;
    else
        fail++;

    w25q_dump("LOG 首条", LOG_START, (uint16_t)LOG_RECORD_SIZE);

    W25Q_TLOG("===== 结果: %lu 项通过, %lu 项失败 =====\r\n\r\n",
              (unsigned long)pass, (unsigned long)fail);
}

/* #####################################################################
 *  四、存储层读写测试用例集（上电后调用一次即可）
 *  TC1 参数 写→读回逐字段一致
 *  TC2 参数 连续写 5 次，槽轮换且读回最新值
 *  TC3 参数 槽号越界必须被拒绝（分区隔离）
 *  TC4 日志 单条 写→读回
 *  TC5 日志 连续 5 条，倒序读回顺序/内容正确
 *  TC6 日志 跨扇区：写满扇区 0 再写 2 条，首条仍在（证明没整块擦）
 *  TC7 日志 重扫恢复（模拟掉电重启）后能继续正确追加
 *  注意：会覆盖参数区和日志区，属破坏性测试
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

/* TC2：连写 5 次，每次温度不同，最后读回必须是最新那次；4 个槽 seq 各不相同 */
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
        ok = false; /* 必须读到第 5 次写入的值 */

    /* 追加式存储：连续写入必须落在不同记录上，seq 各不相同 */
    uint32_t seq[5];
    for (uint32_t i = 0u; i < 5u; i++)
    {
        uint8_t h[16];
        seq[i] = 0u;
        if (!W25Q128_ReadBuffer(d_BASE_ADDR + i * PS_RECORD_SIZE, h, sizeof(h)))
        {
            ok = false;
            continue;
        }
        seq[i] = (uint32_t)h[12] | ((uint32_t)h[13] << 8) |
                 ((uint32_t)h[14] << 16) | ((uint32_t)h[15] << 24);
        if (seq[i] == 0u || seq[i] == 0xFFFFFFFFu)
            ok = false; /* 前 5 条都应是已写入的记录 */
    }
    for (uint32_t i = 0u; i < 5u; i++)
        for (uint32_t j = i + 1u; j < 5u; j++)
            if (seq[i] == seq[j])
                ok = false; /* 两条记录 seq 相同 = 写到了同一块地址 */

    W25Q_TLOG("  读回温度=%u, 记录 seq=%lu/%lu/%lu/%lu/%lu\r\n", r.temperature,
              (unsigned long)seq[0], (unsigned long)seq[1], (unsigned long)seq[2],
              (unsigned long)seq[3], (unsigned long)seq[4]);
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

    uint32_t total = (uint32_t)LOG_RECORDS_PER_SEC + 2u; /* 409 + 2 */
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

    /* 最后两条应已落到下一扇区，且内容正确 */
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
    tc_report("TC6 日志 跨扇区 只擦当前扇区", ok);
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

/* 统一入口：上电后调用一次 */
void W25Q128_Test_Run(void)
{
    uint32_t t0 = HAL_GetTick();// 记录开始时间，用于计算耗时。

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
    tc_params_range_guard();
    tc_log_single();
    tc_log_sequence();
    tc_log_cross_sector();// 跨扇区 只擦当前扇区
    tc_log_powercycle();

    /* 测试过程会改掉 IP / 温度等参数，跑完必须写回出厂默认，
     * 否则 Flash 里会一直留着 10.20.30.40、温度 2005 这类测试值。 */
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
