#if 1 /*w25q128 外部Flash*/

#include "APP_FLASH.h"
#include "app_w25q128.h"
#include "w25q128.h"
#include "main.h"
#include "usertype.h"   /* g_b_factory_reset_req */
#include "w5500_conf.h" /* w5500_apply_params */
/* FreeModbus TCP 端口重开：运行时切换监听端口后立即生效 */
extern BOOL xMBTCPPortInit(USHORT usTCPPort);

/* 全局参数变量，平时业务代码只操作这个 RAM 变量 */
SaveParams_t g_save_params;
u16 R_Flash_i;

u8 R_Flash_WB;

/* ---------- 存储区配置 ---------- */
#define PS_VERSION d_VERSION /* 与 d_VERSION 同值，16 位，能装进 PS_Header.version */

#define PS_BASE_ADDR d_BASE_ADDR /* 参数区起点：唯一来源在 APP_FLASH.h 的分区表 */
#define PS_SECTOR_SIZE 4096u

/* 当前操作的区基址：主区或备份区，由 PS_Save / PS_Load 在两个区之间切换 */
static uint32_t s_ps_base = PS_BASE_ADDR;

/* 当前生效参数的物理位置（PS_Load 成功后记录；addr=0 表示用的是默认值） */
static uint32_t s_act_addr = 0u;
static uint32_t s_act_seq = 0u;
static uint8_t s_act_zone = 0u; /* 0=主区, 1=备份区 */
// #define PS_SECTOR_SIZE d_SECTOR_SIZE /* 每个槽独占一个 4KB 扇区 */

/* ---------- 16 字节头部 ---------- */
typedef struct __attribute__((packed))
{
    uint16_t magic;
    uint16_t version; // 版本号，0x00010000u
    uint32_t size;    /* 写入时 sizeof(SaveParams_t)，自适应核心 */
    uint32_t crc;     /* 对 PAYLOAD(size 字节) 的 CRC32 */
    uint32_t seq;     /* 写入序号，越大越新。0 表示旧版数据/无序号 */
} PS_Header;

typedef char _sa_hdr[(sizeof(PS_Header) == 16u) ? 1 : -1];         /* 编译期断言 */
typedef char _sa_size[(sizeof(SaveParams_t) <= 0xFFFFu) ? 1 : -1]; // 新增，替代原断言

// 计算第 sec 个扇区、第 slot 条记录的地址
static inline uint32_t ps_rec_addr(uint32_t sec, uint32_t slot)
{
    return s_ps_base + sec * PS_SECTOR_SIZE + slot * PS_RECORD_SIZE;
}

/* ---------- 地址是否落在参数区（防止误写别处） ---------- */
static inline bool ps_range_ok(uint32_t addr, uint32_t len)
{
    uint32_t base = s_ps_base;
    return (addr >= base) && (addr <= (base + PS_TOTAL_SIZE)) && (len <= ((base + PS_TOTAL_SIZE) - addr));
}

static inline bool log_range_ok(uint32_t addr, uint32_t len)
{
    return (addr >= LOG_START) && (addr <= LOG_END) && (len <= (LOG_END - addr));
}

/* ---------- 硬件 CRC32：数据按字对齐后喂给 CRC 外设 ---------- */
static uint32_t ps_hw_crc32(const uint8_t *data, uint32_t len)
{
    RCC->AHBENR |= RCC_AHBENR_CRCEN; /* 首次使用前由 PS_Init 打开时钟 */

    CRC->CR |= CRC_CR_RESET;
    while (len >= 4u)
    {
        uint32_t w;
        memcpy(&w, data, 4u);
        CRC->DR = w;
        data += 4u;
        len -= 4u;
    }
    if (len > 0u)
    {
        uint32_t w = 0u;
        memcpy(&w, data, len); /* 末尾不足 4 字节补 0 */
        CRC->DR = w;
    }
    return CRC->DR;
}

/* ---------- 默认参数（首次上电或 Flash 无效时使用） ---------- */
void PS_LoadDefaults(SaveParams_t *p)
{
    memset(p, 0, sizeof(*p));      // 初始化所有字段为0
    p->magic = g_d_Magic;          // 魔数 0xA5A5u
    p->version = d_VERSION;        // 版本号，0x00010000u
    p->temperature = 2500;         // 温度：2500(25.00度)
    p->rtu_slave_addr = 1;         // RTU 从站地址：1-254
    p->rtu_parity = 0;             // RTU 校验：0-无 1-奇 2-偶
    p->rtu_baudrate = 9600;        // RTU 波特率，9600-115200
    p->tcp_port = 502;             // TCP 端口号，502-65535
    p->tcp_unit_id = 1;            // TCP 单元 ID：1-254
    p->tcp_mode = 1;               // TCP 模式：0-客户端，1-服务端
    p->tcp_connect_timeout = 3000; // TCP 连接超时：3000ms
    p->tcp_read_timeout = 2000;    // TCP 读取超时：2000ms
    p->tcp_retry_times = 3;        // TCP 重试次数：3
    p->tcp_enabled = 1;            // TCP 是否启用：0-否，1-是
    {
        static const uint8_t ip[4] = {192, 168, 18, 88}; // TCP IP 地址：192.168.18.88
        // MAC 地址：00:08:DC:11:22:33
        static const uint8_t mac[6] = {0x00, 0x08, 0xDC, 0x11, 0x11, 0x11};
        static const uint8_t mask[4] = {255, 255, 255, 0}; // 子网掩码：255.255.255.0
        static const uint8_t gw[4] = {192, 168, 18, 1};    // 网关 IP 地址：192.168.18.1
        for (int i = 0; i < 4; i++)
        {
            p->tcp_ip[i] = ip[i];
            p->subnet_mask[i] = mask[i];
            p->gateway[i] = gw[i];
        }
        for (int i = 0; i < 6; i++)
        {
            p->mac_addr[i] = mac[i];
        }
    }
    p->dhcp_enabled = 0;
}

/* ---------- 读一条记录的 header ---------- */
static bool ps_rec_read(uint32_t sec, uint32_t slot, PS_Header *hdr)
{
    return W25Q128_ReadBuffer(ps_rec_addr(sec, slot), (uint8_t *)hdr, sizeof(PS_Header));
}

/* ---------- 扫描两个区，找 seq 最大的有效记录 ---------- */
static bool ps_scan_best(uint32_t *out_sec, uint32_t *out_slot, uint32_t *out_seq)
{
    bool found = false;
    uint32_t best_seq = 0u;

    for (uint32_t s = 0u; s < PS_SECTOR_COUNT; s++)
    {
        for (uint32_t i = 0u; i < PS_RECORDS_PER_SECTOR; i++)
        {
            PS_Header h;
            if (!ps_rec_read(s, i, &h))
                continue;
            if (h.magic != g_d_Magic)
                continue; /* 空位 / 未写过或不合法 */
            if (h.seq == 0u || h.seq == 0xFFFFFFFFu)
                continue;
            if (!found || h.seq > best_seq)
            {
                best_seq = h.seq;
                *out_sec = s;
                *out_slot = i;
                found = true;
            }
        }
    }

    if (out_seq)
        *out_seq = found ? best_seq : 0u;
    return found;
}

/* ---------- 判断记录槽是否可写：首字节 1 表示尚未写过 ---------- */
static bool ps_slot_blank(uint32_t sec, uint32_t slot)
{
    uint8_t first = 0u;
    if (!W25Q128_ReadBuffer(ps_rec_addr(sec, slot), &first, 1u))
        return false; /* 读失败时按"已占用"处理，绝不冒险写 */
    return (first == 0xFFu);
}

/* ---------- 找下一个可写位置，并给出应使用的 seq（旧记录序号+1） ---------- */
static void ps_find_write_pos(uint32_t *out_sec, uint32_t *out_slot, uint32_t *out_seq)
{
    uint32_t bs = 0u, bi = 0u, mseq = 0u;

    if (!ps_scan_best(&bs, &bi, &mseq)) // 没有任何有效记录
    {
        *out_sec = 0u;
        *out_slot = 0u;
        *out_seq = 0u;
        return;
    }
    uint32_t slot = bi + 1u;
    while (slot < PS_RECORDS_PER_SECTOR && !ps_slot_blank(bs, slot)) // 跳过 seq 更大的旧记录
        slot++;

    if (slot < PS_RECORDS_PER_SECTOR) // 扇区还有空位
    {
        *out_sec = bs;
        *out_slot = slot;
    }
    else
    {
        /* 本扇区写满 -> 换下一个扇区，从 0 开始写（旧记录会被擦掉） */
        *out_sec = (bs + 1u) % PS_SECTOR_COUNT;
        *out_slot = 0u;
    }

    *out_seq = (mseq >= 0xFFFFFFFEu) ? 0u : mseq; /* 溢出保护：留给下一次 +1 再写 */
}

/* ---------- 写一条记录 (头部, 数据)，必要时整扇区擦除 ---------- */
static PS_Result ps_write_rec(uint32_t sec, uint32_t slot, const SaveParams_t *params, uint32_t new_seq)
{
    uint32_t payload_size = sizeof(SaveParams_t);

    if (sizeof(PS_Header) + payload_size > PS_RECORD_SIZE)
        return PS_ERR_PARAM;
    if (sec >= PS_SECTOR_COUNT || slot >= PS_RECORDS_PER_SECTOR)
        return PS_ERR_PARAM;

    uint32_t sec_base = s_ps_base + sec * PS_SECTOR_SIZE; /* 当前区扇区基址 */
    uint32_t addr = ps_rec_addr(sec, slot);               // 本条记录地址

    /* 地址必须在当前区范围内，防止写飞 */
    if (!ps_range_ok(addr, PS_RECORD_SIZE) || !ps_range_ok(sec_base, PS_SECTOR_SIZE))
        return PS_ERR_PARAM;

    if (new_seq == 0u)
        new_seq = 1u; /* 禁止写 0 */

    PS_Header hdr = {
        .magic = g_d_Magic,
        .version = PS_VERSION,
        .size = payload_size,
        .crc = ps_hw_crc32((const uint8_t *)params, payload_size),
        .seq = new_seq,
    };

    /* 先擦后写：同一条记录先写 header 再写 payload，两步之间不可被其他任务插空
     * 否则读到 header 有效、payload 残缺的中间态会判 CRC 错
     * W25Q128_* 内部自带总线锁，这里整段持锁保证两笔写不被打断 */
    PS_Result ret = PS_OK;

    W25Q_Bus_Lock();
    /* 目标槽已被占用：先擦除扇区（同时清空本扇区旧记录） */
    if (!ps_slot_blank(sec, slot))
    {
        if (W25Q128_EraseSector(sec_base))
        {
            slot = 0u; /* 擦完后本扇区从 0 开始写 */
            addr = ps_rec_addr(sec, slot);
        }
        else
        {
            ret = PS_ERR_ERASE;
        }
    }

    if (ret == PS_OK && !W25Q128_WriteBufferNoErase(addr, (const uint8_t *)&hdr, sizeof(hdr)))
        ret = PS_ERR_WRITE;
    if (ret == PS_OK && !W25Q128_WriteBufferNoErase(addr + sizeof(PS_Header),
                                                    (const uint8_t *)params, (uint16_t)payload_size))
        ret = PS_ERR_WRITE;
    W25Q_Bus_Unlock();

    return ret;
}

/* ---------- 追加写入新参数记录 ---------- */
PS_Result PS_SaveToSlot(uint8_t slot, const SaveParams_t *params)
{
    if (params == NULL || slot >= PS_SECTOR_COUNT)
        return PS_ERR_PARAM;

    uint32_t sec, sl, max_seq;
    PS_Result r;

    /* s_ps_base 是全局共享的，这里持锁防止别处切换分区 */
    W25Q_Bus_Lock();
    ps_find_write_pos(&sec, &sl, &max_seq);
    r = ps_write_rec((uint32_t)slot, 0u, params, max_seq + 1u);
    W25Q_Bus_Unlock();

    return r;
}

/* ---------- 双区写入：主区成功后再写备份区，带同一 seq 递增 ---------- */
PS_Result PS_Save(const SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    uint32_t sec, slot, max_seq;
    PS_Result r;

    /* 整个保存过程锁定 s_ps_base：两次写入之间不能有别的任务改分区
     * 否则第二次写会落到错误的区，主备区数据不再一致
     * 底层 W25Q128_* 自带总线锁，这里靠递归锁透明嵌套 */
    W25Q_Bus_Lock();

    /* 先写主区：主区必须成功 */
    s_ps_base = PS_BASE_ADDR;
    ps_find_write_pos(&sec, &slot, &max_seq);
    r = ps_write_rec(sec, slot, params, max_seq + 1u);

    if (r == PS_OK)
    {
        /* 再写备份区：失败也不影响主区有效性 */
        s_ps_base = PS_BACKUP_ADDR;
        ps_find_write_pos(&sec, &slot, &max_seq);
        (void)ps_write_rec(sec, slot, params, max_seq + 1u);
    }

    s_ps_base = PS_BASE_ADDR;
    W25Q_Bus_Unlock();

    return r;
}

/* ---------- 读取一条记录并校验，成功才回填 ---------- */
static PS_Result ps_load_rec(uint32_t sec, uint32_t slot, SaveParams_t *out, uint32_t *out_seq)
{
    PS_Header hdr;
    if (!ps_rec_read(sec, slot, &hdr)) // 读 header 失败
        return PS_ERR_READ;
    if (hdr.magic != g_d_Magic)
        return PS_ERR_MAGIC;

    /* 版本过新：当前固件读不懂 */
    if (hdr.version > PS_VERSION)
        return PS_ERR_VERSION;

    /* 长度校验：不能超过结构体，也不能越过扇区 */
    if (hdr.size > sizeof(SaveParams_t))
        return PS_ERR_VERSION;
    if (hdr.size > (PS_SECTOR_SIZE - sizeof(PS_Header)))
        return PS_ERR_PARAM;

    uint8_t raw[sizeof(SaveParams_t)];
    memset(raw, 0, sizeof(raw));
    if (!W25Q128_ReadBuffer(ps_rec_addr(sec, slot) + sizeof(PS_Header),
                            raw, (uint16_t)hdr.size))
        return PS_ERR_READ;

    if (ps_hw_crc32(raw, hdr.size) != hdr.crc)
        return PS_ERR_CRC;

    if (out)
    {
        /* 先填默认值，再用记录内容覆盖；缺失字段保持 0 */
        PS_LoadDefaults(out);
        memcpy(out, raw, hdr.size);
        out->magic = g_d_Magic;
        out->version = d_VERSION;
    }
    if (out_seq)
        *out_seq = hdr.seq;

    return (hdr.size == sizeof(SaveParams_t)) ? PS_OK : PS_MIGRATED;
}

/* ---------- 指定分区内取 seq 最大的有效记录 ---------- */
PS_Result PS_LoadFromSlot(uint8_t slot, SaveParams_t *params)
{
    if (params == NULL || slot >= PS_SECTOR_COUNT)
        return PS_ERR_PARAM;

    uint32_t best_i = 0u;
    uint32_t best_seq = 0u;
    bool found = false;

    for (uint32_t i = 0u; i < PS_RECORDS_PER_SECTOR; i++)
    {
        PS_Header h;
        if (!ps_rec_read((uint32_t)slot, i, &h))
            continue;
        if (h.magic != g_d_Magic)
            continue;
        if (h.seq == 0u || h.seq == 0xFFFFFFFFu)
            continue;
        if (!found || h.seq > best_seq)
        {
            best_seq = h.seq;
            best_i = i;
            found = true;
        }
    }

    if (!found)
        return PS_ERR_MAGIC;

    return ps_load_rec((uint32_t)slot, best_i, params, NULL);
}

/*
 * 典型用法：
 * PS_LoadDefaults(&g_save_params);
 * PS_Result ret = PS_Load(&g_save_params);
 */
static PS_Result ps_load_zone(SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    /* 取 seq 最大的有效记录；CRC 不过就换下一条，最多试 3 次 */
    uint32_t tried_sec[3];
    uint32_t tried_slot[3];
    uint32_t n_tried = 0u;
    PS_Result last_err = PS_ERR_MAGIC;

    for (uint32_t attempt = 0u; attempt < 3u; attempt++)
    {
        bool found = false;
        uint32_t best_seq = 0u;
        uint32_t bs = 0u;
        uint32_t bi = 0u;

        for (uint32_t s = 0u; s < PS_SECTOR_COUNT; s++)
        {
            for (uint32_t i = 0u; i < PS_RECORDS_PER_SECTOR; i++)
            {
                bool skip = false;
                for (uint32_t k = 0u; k < n_tried; k++)
                {
                    if ((tried_sec[k] == s) && (tried_slot[k] == i))
                    {
                        skip = true;
                        break;
                    }
                }
                if (skip)
                    continue;

                PS_Header h;
                if (!ps_rec_read(s, i, &h))
                    continue;
                if (h.magic != g_d_Magic)
                    continue;
                if (h.version > PS_VERSION)
                    continue;
                if (h.size > sizeof(SaveParams_t))
                    continue;
                if (h.seq == 0u || h.seq == 0xFFFFFFFFu)
                    continue;

                if (!found || h.seq > best_seq)
                {
                    best_seq = h.seq;
                    bs = s;
                    bi = i;
                    found = true;
                }
            }
        }

        if (!found)
            break;

        tried_sec[n_tried] = bs;
        tried_slot[n_tried] = bi;
        n_tried++;

        uint32_t rec_seq = 0u;
        PS_Result res = ps_load_rec(bs, bi, params, &rec_seq);
        if (res == PS_OK || res == PS_MIGRATED)
        {
            /* 记录位置有效，记下地址/序号/区 */
            s_act_addr = ps_rec_addr(bs, bi);
            s_act_seq = rec_seq;
            s_act_zone = (s_ps_base == PS_BACKUP_ADDR) ? 1u : 0u;
            return res;
        }

        last_err = res;
    }

    return last_err;
}

/* ---------- 双区读取：主区优先，失败再读备份区 ---------- */
PS_Result PS_Load(SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    PS_Result r;
    PS_Result rb;

    /* 整段锁定 s_ps_base，避免与 PS_Save 并发时分区被切换 */
    W25Q_Bus_Lock();

    s_ps_base = PS_BASE_ADDR;
    r = ps_load_zone(params);

    /* 主区没有记录/CRC 坏/版本不符，再试备份区 */
    if (!(r == PS_OK || r == PS_MIGRATED))
    {
        s_ps_base = PS_BACKUP_ADDR;
        rb = ps_load_zone(params);
        if (rb == PS_OK || rb == PS_MIGRATED)
            r = rb;
    }

    s_ps_base = PS_BASE_ADDR;
    W25Q_Bus_Unlock();

    return r;
}

/* 查询当前生效记录的位置；addr=0 表示没从 Flash 读到有效参数 */
void PS_GetActiveInfo(uint32_t *addr, uint32_t *seq, uint8_t *zone)
{
    if (addr != NULL)
        *addr = s_act_addr;
    if (seq != NULL)
        *seq = s_act_seq;
    if (zone != NULL)
        *zone = s_act_zone;
}

/* ---------- 清空参数区：两区全擦，seq 归零，重新开始 ---------- */

/* ---------- 恢复出厂：擦除参数区并写回默认参数 ---------- */
PS_Result PS_EraseAll(void)
{
    PS_Result ret = PS_OK;

    /* 整区擦除全程持锁，避免与保存/读取并发 */
    W25Q_Bus_Lock();

    for (uint32_t zone = 0u; (zone < 2u) && (ret == PS_OK); zone++)
    {
        uint32_t zbase = (zone == 0u) ? PS_BASE_ADDR : PS_BACKUP_ADDR;
        s_ps_base = zbase;
        for (uint32_t s = 0u; s < PS_SECTOR_COUNT; s++)
        {
            uint32_t base = zbase + s * PS_SECTOR_SIZE;
            if (!ps_range_ok(base, W25Q_SECTOR_SIZE))
            {
                ret = PS_ERR_PARAM;
                break;
            }
            if (!W25Q128_EraseSector(base))
            {
                ret = PS_ERR_ERASE;
                break;
            }
        }
    }

    s_ps_base = PS_BASE_ADDR;
    W25Q_Bus_Unlock();

    return ret;
}

/* ============================================================
 *  参数出厂设置
 *  - Params_FactoryReset()     : 擦除参数区并写回默认参数
 *  - Params_PollFactoryReset() : 轮询检查 g_b_factory_reset_req，
 *                                为 1 时执行一次复位并清除标志
 * ============================================================ */
bool Params_FactoryReset(void)
{
    if (PS_EraseAll() != PS_OK)
        return false;

    PS_LoadDefaults(&g_save_params);

    /* 写回默认参数，保证上电读到的是有效记录 */
    (void)PS_Save(&g_save_params);

    /* 把新参数下发给 W5500，立即生效 */
    w5500_apply_params(g_save_params.tcp_ip, g_save_params.subnet_mask,
                       g_save_params.gateway, g_save_params.mac_addr,
                       g_save_params.tcp_port);

    /* 重新打开 Modbus TCP 监听端口 */
    (void)xMBTCPPortInit(g_save_params.tcp_port);
    return true;
}

void Params_PollFactoryReset(void)
{
    if (!g_b_factory_reset_req)
        return;

    g_b_factory_reset_req = 0; /* 先清标志，避免重复执行 */

    if (Params_FactoryReset())
    {
#if UART_ENABLE
        printf("factory reset done: IP=%d.%d.%d.%d port=%d\r\n",
               (int)g_save_params.tcp_ip[0], (int)g_save_params.tcp_ip[1],
               (int)g_save_params.tcp_ip[2], (int)g_save_params.tcp_ip[3],
               (int)g_save_params.tcp_port);
#endif
    }
    else
    {
#if UART_ENABLE
        printf("factory reset failed\r\n");
#endif
    }
}

void Params_LoadAtPowerOn(void)
{
    PS_Result ret;

    // 先填默认值，Flash 里有有效记录再覆盖
    PS_LoadDefaults(&g_save_params);

    // 从 Flash 加载参数
    ret = PS_Load(&g_save_params);

    switch (ret)
    {
    case PS_OK:
        // Flash 中有有效参数，直接使用
        break;

    case PS_MIGRATED:
        // 版本迁移：PS_MIGRATED 说明结构体变长/变短，需要回写
        // 保证上电后记录被更新
        // 把 g_save_params 的当前值写回
        PS_Save(&g_save_params);
        break;
        // case PS_ERR_MAGIC:
        // case PS_ERR_CRC:
        // case PS_ERR_VERSION:
        // case PS_ERR_PARAM:
        // case PS_ERR_READ:
        // case PS_ERR_ERASE:
        // case PS_ERR_WRITE:
        //     // Flash 没记录 / 校验失败 / 版本不符，就用默认值
        //     // 可选：打印日志 "param load failed, use default"
        //    break;

    default:
        if (ret == PS_ERR_READ)
        {
            PS_Result retry = PS_Load(&g_save_params);
            if (retry == PS_OK || retry == PS_MIGRATED)
                break;
        }
        break;
    }
}

/* #####################################################################
 *  报警日志（需求 #3 #4 #6）
 * ##################################################################### */
/* CRC16-CCITT：日志记录的校验，比 CRC32 快 */
static uint16_t crc16_ccitt(const uint8_t *p, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= (uint16_t)p[i] << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

#define REC_CRC_FIELD_LEN ((uint16_t)offsetof(AlarmLogRec_t, crc16)) /* 8 */

/* 日志写入位置的 RAM 缓存，由 AL_LogInit 初始化 */
static uint32_t g_sec_idx = 0;  /* 当前扇区 0..N-1 */
static uint32_t g_slot_idx = 0; /* 当前扇区内的槽位 */
static uint32_t g_next_seq = 1; /* 下一条记录的 seq */

static uint32_t sec_base(uint32_t s) { return LOG_START + s * W25Q_SECTOR_SIZE; }
static uint32_t rec_addr(uint32_t s, uint32_t slot) { return sec_base(s) + slot * LOG_RECORD_SIZE; }

static bool rec_read(uint32_t s, uint32_t slot, AlarmLogRec_t *r)
{
    return W25Q128_ReadBuffer(rec_addr(s, slot), (uint8_t *)r, sizeof(*r));
}
static bool rec_valid(const AlarmLogRec_t *r)
{
    if (r->seq == 0u || r->seq == 0xFFFFFFFFu)
        return false;
    return crc16_ccitt((const uint8_t *)r, REC_CRC_FIELD_LEN) == r->crc16;
}

/* 返回扇区内第一个"空槽/坏槽"的位置 = 可写点 */
static uint32_t sec_first_free(uint32_t s)
{
    AlarmLogRec_t r;
    for (uint32_t i = 0; i < LOG_RECORDS_PER_SEC; i++)
    {
        if (!rec_read(s, i, &r))
            return i;
        if (r.seq == 0xFFFFFFFFu)
            return i; /* 首字节 0xFF = 空槽 */
        if (!rec_valid(&r))
            return i; /* 坏记录 = 覆盖掉重写 */
    }
    return LOG_RECORDS_PER_SEC; /* 写满 */
}

/**
 * @brief 上电初始化日志写指针
 */
void AL_LogInit(void)
{
    W25Q_Bus_Init();
    uint32_t best_seq = 0;
    int best_sec = -1;
    bool bus_ok = true;
    AlarmLogRec_t r;
    for (uint32_t s = 0; s < LOG_SECTOR_COUNT; s++)
    {
        for (uint32_t i = 0; i < LOG_RECORDS_PER_SEC; i++)
        {
            if (!rec_read(s, i, &r))
                break;
            if (!rec_valid(&r))
                break;
            if (r.seq > best_seq)
            {
                best_seq = r.seq;
                best_sec = (int)s;
            }
        }
    }
    if (!bus_ok)
        return; /* 读失败：保持 s_log_ready=false，不写任何日志 */
    if (best_sec < 0)
    {
        g_sec_idx = 0;
        g_slot_idx = 0;
        g_next_seq = 1;
    }
    else
    {
        g_sec_idx = (uint32_t)best_sec;
        g_slot_idx = sec_first_free(g_sec_idx);
        if (g_slot_idx >= LOG_RECORDS_PER_SEC)
        {
            g_sec_idx = (g_sec_idx + 1u) % LOG_SECTOR_COUNT;
            g_slot_idx = 0;
        }
        g_next_seq = best_seq + 1u;
    }
}

/* 判断槽位是否全 0xFF（空白，可直接写） */
static bool log_slot_blank(uint32_t addr)
{
    uint8_t buf[LOG_RECORD_SIZE];

    if (!W25Q128_ReadBuffer(addr, buf, (uint16_t)sizeof(buf)))
        return false; /* 读失败按不可写处理 */

    for (uint16_t i = 0u; i < LOG_RECORD_SIZE; i++)
        if (buf[i] != 0xFFu)
            return false;

    return true;
}

bool AL_LogAppend(const AlarmLogRec_t *in)
{
    if (in == NULL)
        return false;
    AlarmLogRec_t r = *in;
    r.seq = g_next_seq;
    r.crc16 = crc16_ccitt((const uint8_t *)&r, REC_CRC_FIELD_LEN);

    /* 越界保护：写指针非法就直接拒绝，防止写到参数区或 OTA 区去 */
    if (g_sec_idx >= LOG_SECTOR_COUNT || g_slot_idx > LOG_RECORDS_PER_SEC)
        return false;

    /* 当前扇区写满 -> 切到下一个扇区，环形轮转 */
    if (g_slot_idx >= LOG_RECORDS_PER_SEC)
    {
        g_sec_idx = (g_sec_idx + 1u) % LOG_SECTOR_COUNT;
        g_slot_idx = 0;
    }

    uint32_t a = rec_addr(g_sec_idx, g_slot_idx);
    if (!log_range_ok(a, sizeof(r)) || !log_range_ok(sec_base(g_sec_idx), W25Q_SECTOR_SIZE))
        return false;

    /* 目标槽位不是空白时，先擦除它所在的整个扇区再写
     * 擦除是 4KB 为单位的，会连带清掉同扇区里其他记录，这是既有的覆盖式策略 */
    /* 写入流程：擦除 -> 写 -> 失败重试一次 -> 复位总线后再重试
     * 一条记录只有 10 字节，远小于 256 字节页，不用处理跨页
     * W25Q128_* 系列内部已自带总线锁，外层持锁靠递归锁重入 */
    W25Q_Bus_Lock();
    bool ok = true;
    if (!log_slot_blank(a))
        ok = W25Q128_EraseSector(sec_base(g_sec_idx));
    if (ok)
        ok = W25Q128_WriteBufferNoErase(a, (const uint8_t *)&r, sizeof(r)); /* 写入 10 字节记录 */
    if (!ok)                                                                // 第一次写失败
        ok = W25Q128_WriteBufferNoErase(a, (const uint8_t *)&r, sizeof(r)); /* 原样重试一次 */
    if (!ok && w25q128_bus_recover())                                       // 仍然失败：先复位 SPI 总线
        ok = W25Q128_WriteBufferNoErase(a, (const uint8_t *)&r, sizeof(r)); /* 恢复后再重试 */
    W25Q_Bus_Unlock();
    if (!ok)
        return false;

    g_slot_idx++;
    g_next_seq++;
    return true;
}

uint16_t AL_LogReadRecent(AlarmLogRec_t *out, uint16_t n)
{
    if (out == NULL || n == 0u)
        return 0u;
    uint32_t s = g_sec_idx, slot = g_slot_idx;
    /* 写指针停在本扇区开头时，倒回到上一个扇区的末尾，从最后一条记录开始 */
    if (slot == 0u)
    {
        s = (s + LOG_SECTOR_COUNT - 1u) % LOG_SECTOR_COUNT;
        slot = LOG_RECORDS_PER_SEC;
    }
    slot--;
    uint16_t got = 0;
    AlarmLogRec_t r;
    uint32_t guard = 0, total = LOG_SECTOR_COUNT * LOG_RECORDS_PER_SEC;
    while (got < n && guard < total)
    {
        if (rec_read(s, slot, &r) && rec_valid(&r))
            out[got++] = r;
        if (slot == 0u)
        {
            s = (s + LOG_SECTOR_COUNT - 1u) % LOG_SECTOR_COUNT;
            slot = LOG_RECORDS_PER_SEC - 1u;
        }
        else
            slot--;
        guard++;
    }
    return got;
}

bool AL_LogClear(void)
{
    bool ok = true;

    /* 清空全部日志：整段持锁，避免擦除过程中别的任务往日志区写
     * 每个扇区都先做越界检查，确认落在日志区内再擦，防止误擦参数区 */
    W25Q_Bus_Lock();

    for (uint32_t s = 0u; s < LOG_SECTOR_COUNT; s++)
    {
        uint32_t base = sec_base(s);
        if (!log_range_ok(base, W25Q_SECTOR_SIZE))
        {
            ok = false;
            break;
        }

        /* 先读首字节判断扇区是否已全空，空扇区跳过不擦，省掉一次约 45ms 的擦除 */
        uint8_t first = 0u;
        if (W25Q128_ReadBuffer(base, &first, 1u) && (first == 0xFFu))
            continue;

        if (!W25Q128_EraseSector(base))
        {
            ok = false;
            break;
        }
    }

    if (ok)
    {
        g_sec_idx = 0;
        g_slot_idx = 0;
        g_next_seq = 1;
    }

    W25Q_Bus_Unlock();
    return ok;
}

/* 方案 A：立即保存（阻塞式），调用时当场写 Flash */
int Save_Params_Once(void)
{
    PS_Result r = PS_Save(&g_save_params); /* 内部完成参数校验 / 重算 CRC / 写入 */
    if (r != PS_OK)
        return 0; /* 写失败：RAM 里的值保持不变，留给下次再写 */
    return 1;
}

/* 方案 B：Modbus 保持寄存器被主机写入后立即落盘（同步保存） */
void On_Modbus_ParamRegsWritten(void)
{
    /* 先做参数合法性钳位，避免非法值被写进 Flash */
    if (g_save_params.rtu_slave_addr < 1 || g_save_params.rtu_slave_addr > 254)
        g_save_params.rtu_slave_addr = 1;
    if (g_save_params.tcp_port == 0)
        g_save_params.tcp_port = 502;

    Save_Params_Once();
}

/* 方案 C：标记 + 延迟保存，参数改动后等总线空闲再写 Flash
 *  4KB 扇区擦一次约 45ms，改一次写一次会拖慢任务，所以不当场调 PS_Save
 *  统一交给 Params_SaveMaintenance 在空闲时落盘 */
static volatile int g_params_dirty = 0;   /* 参数有改动 = 1 */
static unsigned int g_last_save_tick = 0; /* 最后一次改动的时间戳(ms) */
#define SAVE_IDLE_MS 3000u                /* 空闲满 3s 才真正写 Flash */

void Mark_Params_Dirty(void) /* 标记 g_save_params 已被修改 */
{
    g_params_dirty = 1;
    g_last_save_tick = HAL_GetTick(); /* 每次改动都重置计时，重新凑满"空闲 3s" */
}

/* 周期调用（建议 100ms 一次），满足空闲条件时把参数写入 Flash */
void Params_SaveMaintenance(void)
{
    unsigned int now = HAL_GetTick();

    if (g_params_dirty && (now - g_last_save_tick) >= SAVE_IDLE_MS)
    {
        if (Save_Params_Once())
        {
            g_params_dirty = 0;
            g_last_save_tick = now;
        }
        /* 写失败就保留 dirty 标志，下一轮继续重试 */
    }
}

/* 典型用法（改参数不立即写 Flash） --
 *   g_save_params.tcp_port = 8080;
 *   Mark_Params_Dirty();            // 只打标记，不写 Flash
 *   ... 之后由 Params_SaveMaintenance 在空闲时统一落盘 ...
 */

/* ------------------------------------------------------------------------
 * 丢弃 RAM 中的未保存修改，重新从 Flash 读回
 * ---------------------------------------------------------------------- */
void Discard_And_Reload(void)
{
    PS_Load(&g_save_params); /* 用 Flash 内容覆盖 RAM，未保存的修改全部作废 */
}

void PS_Init(void)
{
    W25Q_Bus_Init(); // 初始化 SPI 总线互斥锁（必须在调度器启动前调用）
    RCC->AHBENR |= RCC_AHBENR_CRCEN;
    CRC->CR |= CRC_CR_RESET;
    bool flash_ok = W25Q128_Init(); // 初始化 W25Q128 存储器（内部含读 ID 校验）
    if (!flash_ok)                  // 初始化失败，再试一次
    {
        flash_ok = W25Q128_Init();
    }

#if UART_ENABLE
    printf("W25Q128_Init: %s\r\n", flash_ok ? "OK" : "FAIL");
#endif

    if (!flash_ok)
    {
        /* 芯片没响应 / 未焊接 / 引脚被别的模块占用：退回默认参数继续跑
         * 设备仍能联网，只是参数无法持久化
         * 后续 PS_Save 会因写失败返回错误，不会写坏 Flash */
        PS_LoadDefaults(&g_save_params);
        return;
    }

    W25Q128_LogRecover();   // 恢复日志区，清掉写坏的记录
    AL_LogInit();           // 扫描日志区，重建写指针
    Params_LoadAtPowerOn(); // 从 Flash 读参数，填进 RAM 的 g_save_params

    /* 端口兜底：0 视为无效，改成 502，避免 TCP / W5500 / 协议栈初始化失败 */
    if (g_save_params.tcp_port == 0u)
        g_save_params.tcp_port = 502;

#if UART_ENABLE
    /* 打印当前生效参数，方便确认 Flash 里的值是否被正确读出 */
    printf("===== params in use =====\r\n");
    printf("IP  : %d.%d.%d.%d / %d.%d.%d.%d\r\n",
           g_save_params.tcp_ip[0], g_save_params.tcp_ip[1],
           g_save_params.tcp_ip[2], g_save_params.tcp_ip[3],
           g_save_params.subnet_mask[0], g_save_params.subnet_mask[1],
           g_save_params.subnet_mask[2], g_save_params.subnet_mask[3]);
    // printf("GW  : %d.%d.%d.%d  dhcp=%d\r\n",
    //        g_save_params.gateway[0], g_save_params.gateway[1],
    //        g_save_params.gateway[2], g_save_params.gateway[3],
    //        (int)g_save_params.dhcp_enabled);
    // printf("MAC : %02X:%02X:%02X:%02X:%02X:%02X\r\n",
    //        g_save_params.mac_addr[0], g_save_params.mac_addr[1],
    //        g_save_params.mac_addr[2], g_save_params.mac_addr[3],
    //        g_save_params.mac_addr[4], g_save_params.mac_addr[5]);
    // printf("TCP : port=%d unit=%d mode=%d conn=%d read=%d retry=%d en=%d\r\n",
    //        (int)g_save_params.tcp_port, (int)g_save_params.tcp_unit_id,
    //        (int)g_save_params.tcp_mode, (int)g_save_params.tcp_connect_timeout,
    //        (int)g_save_params.tcp_read_timeout, (int)g_save_params.tcp_retry_times,
    //        (int)g_save_params.tcp_enabled);
    // printf("RTU : addr=%d parity=%d baud=%lu\r\n",
    //        (int)g_save_params.rtu_slave_addr, (int)g_save_params.rtu_parity,
    //        (unsigned long)g_save_params.rtu_baudrate);
    // printf("MISC: temp=%d (x100) ver=0x%04X\r\n",
    //        (int)g_save_params.temperature, (unsigned int)g_save_params.version);
    // printf("ADDR: resv=0x%06lX ps=0x%06lX bak=0x%06lX log=0x%06lX\r\n",
    //        (unsigned long)PS_SECTOR0_RESERVED, (unsigned long)d_BASE_ADDR,
    //        (unsigned long)PS_BACKUP_ADDR, (unsigned long)LOG_START);
    // printf("LAYOUT: ps %lu x %luB x %lu sec, bak same, log %lu sec x %lu rec\r\n",
    //        (unsigned long)PS_TOTAL_RECORDS, (unsigned long)PS_RECORD_SIZE,
    //        (unsigned long)PS_SECTOR_COUNT, (unsigned long)LOG_SECTOR_COUNT,
    //        (unsigned long)LOG_RECORDS_PER_SEC);
    // printf("========================\r\n");
    {
        uint32_t ps_addr = 0u, ps_seq = 0u;
        uint8_t ps_zone = 0u;
        PS_GetActiveInfo(&ps_addr, &ps_seq, &ps_zone);
        if (ps_addr != 0u)
            printf("PS  : addr=0x%06lX seq=%lu zone=%s\r\n",
                   (unsigned long)ps_addr, (unsigned long)ps_seq,
                   ps_zone ? "backup" : "primary");
        else
            printf("PS  : no valid record, using defaults\r\n");
    }
#endif
    /* 把 Flash 里的参数下发给 W5500，让 IP / 掩码 / 网关 / MAC 立即生效 */
    w5500_apply_params(g_save_params.tcp_ip, g_save_params.subnet_mask,
                       g_save_params.gateway, g_save_params.mac_addr,
                       g_save_params.tcp_port);
}

extern uint8_t Flash_have;
extern uint8_t remote_mubiao_ip;
void Flash_have_req(void)
{
    if (g_b_flash_have_req && !Flash_have)
    {
        Flash_have = 1;
        g_b_flash_have_req = 0;
        /*数据保存*/
        g_save_params.tcp_ip[0] = 192u;
        g_save_params.tcp_ip[1] = 168u;
        g_save_params.tcp_ip[2] = 18u;
        if (key_value1 == KEY_ADD && g_save_params.tcp_ip[3] > 10)
        {
            g_save_params.tcp_ip[3] -= 10u;
        }
        else if (key_value1 == KEY_SUB && g_save_params.tcp_ip[3] < 230)
        {
            g_save_params.tcp_ip[3] += 10u;
        }
        if (g_save_params.tcp_ip[3] == remote_mubiao_ip)
        {
            g_save_params.tcp_ip[3] = remote_mubiao_ip + 1;
            if (remote_mubiao_ip > 250u)
            {
                g_save_params.tcp_ip[3] = remote_mubiao_ip - 1;
            }
        }
        else if (g_save_params.tcp_ip[3] < 2u)
        {
            g_save_params.tcp_ip[3] = 253u;
            if (remote_mubiao_ip > 250u)
            {
                g_save_params.tcp_ip[3] = remote_mubiao_ip - 1;
            }
        }
        else if (g_save_params.tcp_ip[3] >= 253u)
        {
            g_save_params.tcp_ip[3] = 1u;
            if (remote_mubiao_ip < 2u)
            {
                g_save_params.tcp_ip[3] = remote_mubiao_ip + 1;
            }
        }

        BKP_Unlock_Save_CRC();
        W25Q_Bus_Lock();                       /* 与日志、OTA 等 Flash 访问互斥 */
        PS_Result r = PS_Save(&g_save_params); /* 整包追加写：主区 + 备份区 */
        W25Q_Bus_Unlock();

        /*打印更新后的数据：从 Flash 回读校验，确认已持久化*/
        {
            SaveParams_t rb;
            PS_Result lr;
            W25Q_Bus_Lock();
            lr = PS_Load(&rb); /* 读回最新一条记录 */
            W25Q_Bus_Unlock();

            if (lr == PS_OK || lr == PS_MIGRATED)
            {
                /* 每次保存后打印一行最新地址，方便直接看出变化 */
                Log_Send(LOG_INFO, ">>> LATEST ADDR: %u.%u.%u.%u <<<",
                         (unsigned)rb.tcp_ip[0], (unsigned)rb.tcp_ip[1],
                         (unsigned)rb.tcp_ip[2], (unsigned)rb.tcp_ip[3]);

                Log_Send(LOG_INFO, "IP  : %u.%u.%u.%u",
                         (unsigned)rb.tcp_ip[0], (unsigned)rb.tcp_ip[1],
                         (unsigned)rb.tcp_ip[2], (unsigned)rb.tcp_ip[3]);
                Log_Send(LOG_INFO, "MASK: %u.%u.%u.%u GW: %u.%u.%u.%u",
                         (unsigned)rb.subnet_mask[0], (unsigned)rb.subnet_mask[1],
                         (unsigned)rb.subnet_mask[2], (unsigned)rb.subnet_mask[3],
                         (unsigned)rb.gateway[0], (unsigned)rb.gateway[1],
                         (unsigned)rb.gateway[2], (unsigned)rb.gateway[3]);
                Log_Send(LOG_INFO, "MAC : %02X:%02X:%02X:%02X:%02X:%02X PORT:%u",
                         (unsigned)rb.mac_addr[0], (unsigned)rb.mac_addr[1],
                         (unsigned)rb.mac_addr[2], (unsigned)rb.mac_addr[3],
                         (unsigned)rb.mac_addr[4], (unsigned)rb.mac_addr[5],
                         (unsigned)rb.tcp_port);
            }
            else
            {
                Log_Send(LOG_ERROR, "PS load back FAIL r=%d", (int)lr);
            }
            /*打印保存结果*/
            if (r == PS_OK)
            {
                uint32_t addr = 0u, seq = 0u;
                uint8_t zone = 0u;
                PS_GetActiveInfo(&addr, &seq, &zone); // 获取当前活动记录的地址、序号和备份区
                Log_Send(LOG_INFO, "PS save OK seq=%lu zone=%s addr=0x%06lX",
                         (unsigned long)seq, zone ? "bak" : "main",
                         (unsigned long)addr);
            }
            else
            {
                Log_Send(LOG_ERROR, "PS save FAIL r=%d", (int)r);
            }
        }
    }
}

#endif

#if 0 /* 旧版 STM32 片内 Flash 掉电保存实现，已停用，仅留作参考 */
#include "main.h"
#include "APP_FLASH.h"
#include "main_2.h"
u16		R_Flash_i;
u8 	R_Flash_WB;					
const  FLASH_Power_typedef		FLASH_Power_down_save		 __attribute__((section(".ARM.__at_0x800F000")))={0};
#define d_FLASH_Date_maxbyte 32 // 每块 32 字节
#define d_FLASH_Date_maxword 8  // 32 字节 = 8 个字
u8	R_0xA5=0xA5;
u8	R_0xFF=0xFF;
u8	R_0x5A=0x5A;
u8 *const FLASH_Date[]={																						                                             	
	(u8 *)&R_User_Watt_Set,                                     
	(u8 *)((u8 *)&R_User_Watt_Set+1),  
    (u8 *)&R_User_Vout_Set,  
    (u8 *)((u8 *)&R_User_Vout_Set+1),
    (u8 *)&R_User_Temp_Set_C,     
    (u8 *)((u8 *)&R_User_Temp_Set_C+1),
    (u8 *)&R_User_Temp_Set_F,  
    (u8 *)((u8 *)&R_User_Temp_Set_F+1),
	(u8 *)&Mode_Color_index, 
	(u8 *)&R_Statistics_number,  
    (u8 *)((u8 *)&R_Statistics_number+1), 
	(u8 *)((u8 *)&R_Statistics_number+2), 
	(u8 *)((u8 *)&R_Statistics_number+3),
	(u8 *)((u8 *)&R_Statistics_number+4),
    (u8 *)&R_Temp_metric, 
	(u8 *)&R_Atomizer,
	(u8 *)&Load_Ss316.WattsMAX,
	(u8 *)((u8 *)&Load_Ss316.WattsMAX+1),   
	(u8 *)&Load_Ni200.WattsMAX,
	(u8 *)((u8 *)&Load_Ni200.WattsMAX+1),
	(u8 *)&Load_Ti.WattsMAX,
	(u8 *)((u8 *)&Load_Ti.WattsMAX+1),
	(u8 *)&Load_M1.Gradient,
	(u8 *)((u8 *)&Load_M1.Gradient+1),
	(u8 *)&Load_M1.WattsMAX,
	(u8 *)((u8 *)&Load_M1.WattsMAX+1),      
    (u8 *)&R_Work_mode, 
	(u8 *)&B_ADDSUB_LOCK,
    (u8 *)&R_Res_Initial_jiyi, 
    (u8 *)((u8 *)&R_Res_Initial_jiyi+1),
	(u8 *)&R_0xA5, 
    (u8 *)&R_0xA5, 
	(u8 *)&R_0xA5,    
};

void Rflash(void)
{
   u16	i;
	R_Flash_i=0; 
	for(i=0;i<1024;i+=d_FLASH_Date_maxbyte)   // 在 1K 环形区里找第一个结束标记 0xA5A5
	{
		if(((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash16[(i+d_FLASH_Date_maxbyte)/2-1]==0xA5A5)
		{
			R_Flash_i=i;
			break;
		}
	}
	if(((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash16[d_FLASH_Date_maxbyte/2-1]!=0xA5A5 && R_Flash_i==0)
	{
	   __set_PRIMASK(1);  		/* 临界区（关/开中断） */
		flash_unlock();
        __FLASH_FLAG_CLEAR(FLASH_FLAG_ENDF | FLASH_FLAG_PGERR | FLASH_FLAG_WPERR);
        flash_page_erase((uint32_t)(FLASH_Power_down_save_ADDR));
		 flash_lock();
	   __set_PRIMASK(0);  		/* 临界区（关/开中断） */
	}
	else    // 已有记录：读出备份数据并回填到 RAM 参数
	{
		for(i=0;i<d_FLASH_Date_maxbyte;i++)
		{
			*FLASH_Date[i]=FLASH_Power_down_save.R_Flash8[R_Flash_i+i];  //д??flash???棨??????40????
		}
        //????У??
		 if(R_User_Watt_Set>d_User_Watt_max || R_User_Watt_Set<d_User_Watt_min)
			R_User_Watt_Set=d_User_Watt_min;
         
		 if(R_User_Vout_Set>d_User_Vout_max || R_User_Vout_Set<d_User_Vout_min)
			R_User_Vout_Set=d_User_Vout_min;         
        
		 if(R_User_Vout_Set>d_User_Vout_max || R_User_Vout_Set<d_User_Vout_min)
			R_User_Vout_Set=d_User_Vout_min;      
         
         if(R_User_Temp_Set_C>d_User_TempC_max||R_User_Temp_Set_C<d_User_TempC_min)
            R_User_Temp_Set_C=d_User_TempC_min;
         
         if(R_User_Temp_Set_F>d_User_TempF_max||R_User_Temp_Set_F<d_User_TempF_min)
            R_User_Temp_Set_F=d_User_TempF_min; 
         
         R_TCR_term=M1;
         
         if(R_Atomizer>=Atomizer_NC)
             R_Atomizer=Ss;
         
		 if(R_Temp_metric>=Temp_metric_NC)
                R_Temp_metric=F_metric;
         
         if(R_Work_mode>=d_NOP_mode)
             R_Work_mode=d_Watt_mode;
         
         if(B_ADDSUB_LOCK>1)
             B_ADDSUB_LOCK=0;
         
          if(Mode_Color_index>2)
          {
            Mode_Color_index=0;
          }
		if(Load_Ni200.WattsMAX>d_User_Watt_max/10 || Load_Ni200.WattsMAX<d_User_Watt_min/10)
			Load_Ni200.WattsMAX  =10;
		if(Load_Ti.WattsMAX>d_User_Watt_max/10 || Load_Ti.WattsMAX<d_User_Watt_min/10)
			Load_Ti.WattsMAX  =10;
		if(Load_Ss316.WattsMAX>d_User_Watt_max/10 || Load_Ss316.WattsMAX<d_User_Watt_min/10)
			Load_Ss316.WattsMAX  =10;		  
		if(Load_M1.WattsMAX>d_User_Watt_max/10 || Load_M1.WattsMAX<d_User_Watt_min/10)
			Load_M1.WattsMAX  =10;	
        
		if(Load_M1.Gradient>1000 || Load_M1.Gradient<100)
			Load_M1.Gradient=100;
       
        if(R_Res_Initial_jiyi>d_Res_usable)
			R_Res_Initial_jiyi=0;

		  if(R_Statistics_number>d_Statistics_number_MAX)
		  {
			  R_Statistics_number=0;
		  }
	}
}
void Data_retention(void)
{
	u8	i;
	u8	j;
    volatile u32 Addr0=0;
	volatile u32 Addr1=0;
    uint16_t buff[1]={0};
	if(!B_Out_Yes && !key_value)  //????????????????
	{
		if(!R_Flash_WB)
		{
			R_Flash_WB=50;
			for(i=0; i<d_FLASH_Date_maxbyte; i++)
			{
				if(*FLASH_Date[i]!=((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash8[R_Flash_i+i])
				{	
                    __set_PRIMASK(1);  		/* 临界区（关/开中断） */
                    flash_unlock();
					__FLASH_FLAG_CLEAR(FLASH_FLAG_ENDF | FLASH_FLAG_PGERR | FLASH_FLAG_WPERR);					
                    flash_half_word_program((uint32_t)(&(((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash16[(R_Flash_i+d_FLASH_Date_maxbyte)/2-1])),buff[0]);
					R_Flash_i+=d_FLASH_Date_maxbyte;              //???????????????д??λ??
					if(R_Flash_i+d_FLASH_Date_maxbyte>1024)
					{
						R_Flash_i  = 0;
						
						flash_page_erase((uint32_t)(FLASH_Power_down_save_ADDR));
					}
					
					for(i=0; i<d_FLASH_Date_maxword; i++)
					{
						j=i*4; 
						Addr0=(uint32_t)(&(FLASH_Power_down_save.R_Flash32[R_Flash_i/4+i]));
						if(Addr0>=FLASH_Power_down_save_ADDR&&Addr0<=(FLASH_Power_down_save_ADDR+0x400))
						  flash_word_program(Addr0, *FLASH_Date[j+3]<<24 | *FLASH_Date[j+2]<<16 | *FLASH_Date[j+1]<<8 | *FLASH_Date[j]);
					}
					flash_lock();
				   __set_PRIMASK(0);  		/* 临界区（关/开中断） */
					break;
				 }
			 }
            
			/////////////////////////////////////
		 }	
	}
	else
	{
		R_Flash_WB=50;
	}
}
#endif
