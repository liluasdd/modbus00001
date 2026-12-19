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

/* ---------- 分区隔离守卫：任何擦写都必须完整落在本区之内 ---------- */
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
    RCC->AHBENR |= RCC_AHBENR_CRCEN; /* 幂等自保，不依赖 PS_Init 顺序 */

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
        memcpy(&w, data, len); /* 尾部不足 4 字节补 0 */
        CRC->DR = w;
    }
    return CRC->DR;
}

/* ---------- 初始化：默认参数 ---------- */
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

/* ---------- 内部：读一条记录的 header ---------- */
static bool ps_rec_read(uint32_t sec, uint32_t slot, PS_Header *hdr)
{
    return W25Q128_ReadBuffer(ps_rec_addr(sec, slot), (uint8_t *)hdr, sizeof(PS_Header));
}

/* ---------- 扫描全部记录：找 seq 最大的有效记录 ---------- */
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
                continue; /* 空位 / 其它数据，跳过 */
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

/* ---------- 判断某条记录是否还没写过：只探 1 字节（与日志区同一策略） ---------- */
static bool ps_slot_blank(uint32_t sec, uint32_t slot)
{
    uint8_t first = 0u;
    if (!W25Q128_ReadBuffer(ps_rec_addr(sec, slot), &first, 1u))
        return false; /* 读失败按"非空"处理：宁可多擦一个扇区，也不盲写 */
    return (first == 0xFFu);
}

/* ---------- 计算下一条该写的位置：沿最大 seq 向后找第一条空白记录 ---------- */
static void ps_find_write_pos(uint32_t *out_sec, uint32_t *out_slot, uint32_t *out_seq)
{
    uint32_t bs = 0u, bi = 0u, mseq = 0u;

    if (!ps_scan_best(&bs, &bi, &mseq)) // 没有找到有效记录
    {
        *out_sec = 0u;
        *out_slot = 0u;
        *out_seq = 0u;
        return;
    }
    uint32_t slot = bi + 1u;
    while (slot < PS_RECORDS_PER_SECTOR && !ps_slot_blank(bs, slot)) // 从最大 seq 向后找第一条空白记录
        slot++;

    if (slot < PS_RECORDS_PER_SECTOR) // 找到空白记录
    {
        *out_sec = bs;
        *out_slot = slot;
    }
    else
    {
        /* 本扇区写满 -> 切下一扇区第 0 条（写之前会先擦该扇区） */
        *out_sec = (bs + 1u) % PS_SECTOR_COUNT;
        *out_slot = 0u;
    }

    *out_seq = (mseq >= 0xFFFFFFFEu) ? 0u : mseq; /* 回绕保护：下一份从 1 重新开始 */
}

/* ---------- 把一条记录写到指定 (扇区, 槽)，空白直接追加，非空才擦这一个扇区 ---------- */
static PS_Result ps_write_rec(uint32_t sec, uint32_t slot, const SaveParams_t *params, uint32_t new_seq)
{
    uint32_t payload_size = sizeof(SaveParams_t);

    if (sizeof(PS_Header) + payload_size > PS_RECORD_SIZE)
        return PS_ERR_PARAM;
    if (sec >= PS_SECTOR_COUNT || slot >= PS_RECORDS_PER_SECTOR)
        return PS_ERR_PARAM;

    uint32_t sec_base = s_ps_base + sec * PS_SECTOR_SIZE; /* 跟随当前区：主区或备份区 */
    uint32_t addr = ps_rec_addr(sec, slot);               // 计算目标记录的地址

    /* 分区隔离：整条记录与所在扇区都必须落在参数区内 */
    if (!ps_range_ok(addr, PS_RECORD_SIZE) || !ps_range_ok(sec_base, PS_SECTOR_SIZE))
        return PS_ERR_PARAM;

    /* 只在目标位置已被写过时才擦这一个扇区（新片/空白直接追加，不整块擦） */
    if (!ps_slot_blank(sec, slot))
    {
        if (!W25Q128_EraseSector(sec_base))
            return PS_ERR_ERASE;
        slot = 0u; /* 擦完从本扇区第 0 条开始 */
        addr = ps_rec_addr(sec, slot);
    }

    if (new_seq == 0u)
        new_seq = 1u; /* 绝不写 0 */

    PS_Header hdr = {
        .magic = g_d_Magic,
        .version = PS_VERSION,
        .size = payload_size,
        .crc = ps_hw_crc32((const uint8_t *)params, payload_size),
        .seq = new_seq,
    };

    if (!W25Q128_WriteBufferNoErase(addr, (const uint8_t *)&hdr, sizeof(hdr)))
        return PS_ERR_WRITE;
    if (!W25Q128_WriteBufferNoErase(addr + sizeof(PS_Header),
                                    (const uint8_t *)params, (uint16_t)payload_size))
        return PS_ERR_WRITE;

    return PS_OK;
}

/* ---------- 写到指定扇区的第一条记录（调试用） ---------- */
PS_Result PS_SaveToSlot(uint8_t slot, const SaveParams_t *params)
{
    if (params == NULL || slot >= PS_SECTOR_COUNT)
        return PS_ERR_PARAM;

    uint32_t sec, sl, max_seq;
    ps_find_write_pos(&sec, &sl, &max_seq);

    return ps_write_rec((uint32_t)slot, 0u, params, max_seq + 1u);
}

/* ---------- 自动追加保存：主区与备份区各写一份，seq 一致 ---------- */
PS_Result PS_Save(const SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    uint32_t sec, slot, max_seq;

    /* 先写主区：主区失败就直接返回，写备份区没有意义 */
    s_ps_base = PS_BASE_ADDR;
    ps_find_write_pos(&sec, &slot, &max_seq);
    PS_Result r = ps_write_rec(sec, slot, params, max_seq + 1u);
    if (r != PS_OK)
    {
        s_ps_base = PS_BASE_ADDR;
        return r;
    }

    /* 再写备份区：失败不影响本次结果，主区数据仍然有效 */
    s_ps_base = PS_BACKUP_ADDR;
    ps_find_write_pos(&sec, &slot, &max_seq);
    (void)ps_write_rec(sec, slot, params, max_seq + 1u);

    s_ps_base = PS_BASE_ADDR;
    return PS_OK;
}

/* ---------- 内部：完整读取并校验一条记录 ---------- */
static PS_Result ps_load_rec(uint32_t sec, uint32_t slot, SaveParams_t *out, uint32_t *out_seq)
{
    PS_Header hdr;
    if (!ps_rec_read(sec, slot, &hdr)) // 读取 header 失败
        return PS_ERR_READ;
    if (hdr.magic != g_d_Magic)
        return PS_ERR_MAGIC;

    /* 版本号比当前固件新，无法解析 */
    if (hdr.version > PS_VERSION)
        return PS_ERR_VERSION;

    /* 长度超过本固件结构体，无法解析 */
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
        /* 旧版记录没有尾部字段，先铺默认值再按长度受限拷贝，避免读出 0 */
        PS_LoadDefaults(out);
        memcpy(out, raw, hdr.size);
        out->magic = g_d_Magic;
        out->version = d_VERSION;
    }
    if (out_seq)
        *out_seq = hdr.seq;

    return (hdr.size == sizeof(SaveParams_t)) ? PS_OK : PS_MIGRATED;
}

/* ---------- 指定扇区读取：取该扇区内 seq 最大的有效记录 ---------- */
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
 * 调用顺序示例：
 * PS_LoadDefaults(&g_save_params);
 * PS_Result ret = PS_Load(&g_save_params);
 */
static PS_Result ps_load_zone(SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    /* 多轮尝试：取 seq 最大的有效记录；若 CRC 失败，再试次大的，最多 3 轮 */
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
            /* 记下这条记录的物理位置，供上层打印/核对用 */
            s_act_addr = ps_rec_addr(bs, bi);
            s_act_seq = rec_seq;
            s_act_zone = (s_ps_base == PS_BACKUP_ADDR) ? 1u : 0u;
            return res;
        }

        last_err = res;
    }

    return last_err;
}

/* ---------- 对外入口：先读主区，主区不可用再读备份区 ---------- */
PS_Result PS_Load(SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    s_ps_base = PS_BASE_ADDR;
    PS_Result r = ps_load_zone(params);
    if (r == PS_OK || r == PS_MIGRATED)
        return r;

    /* 主区不可用（空白/CRC 坏/读失败）：改用备份区 */
    s_ps_base = PS_BACKUP_ADDR;
    PS_Result rb = ps_load_zone(params);
    s_ps_base = PS_BASE_ADDR;

    return (rb == PS_OK || rb == PS_MIGRATED) ? rb : r;
}

/* 查询当前生效参数的物理位置：addr=0 表示未使用 Flash 记录（用的是默认值） */
void PS_GetActiveInfo(uint32_t *addr, uint32_t *seq, uint8_t *zone)
{
    if (addr != NULL)
        *addr = s_act_addr;
    if (seq != NULL)
        *seq = s_act_seq;
    if (zone != NULL)
        *zone = s_act_zone;
}

/* ---------- 从 Flash 恢复参数：按 seq 从大到小依次尝试 ---------- */

/* ---------- 擦除整个参数区 ---------- */
PS_Result PS_EraseAll(void)
{
    for (uint32_t zone = 0u; zone < 2u; zone++)
    {
        uint32_t zbase = (zone == 0u) ? PS_BASE_ADDR : PS_BACKUP_ADDR;
        s_ps_base = zbase;
        for (uint32_t s = 0u; s < PS_SECTOR_COUNT; s++)
        {
            uint32_t base = zbase + s * PS_SECTOR_SIZE;
            if (!ps_range_ok(base, W25Q_SECTOR_SIZE))
            {
                s_ps_base = PS_BASE_ADDR;
                return PS_ERR_PARAM;
            }
            if (!W25Q128_EraseSector(base))
            {
                s_ps_base = PS_BASE_ADDR;
                return PS_ERR_ERASE;
            }
        }
    }
    s_ps_base = PS_BASE_ADDR;
    return PS_OK;
}

/* ============================================================
 *  恢复出厂设置
 *  - Params_FactoryReset()     : 擦除参数主备两区，重新写入出厂默认值
 *  - Params_PollFactoryReset() : 周期调用，检测 g_b_factory_reset_req，
 *                                为 1 时执行一次恢复出厂并自动清零
 * ============================================================ */
bool Params_FactoryReset(void)
{
    if (PS_EraseAll() != PS_OK)
        return false;

    PS_LoadDefaults(&g_save_params);

    /* 写回一份默认值；失败不致命：下次上电读不到有效记录时会自动用默认值 */
    (void)PS_Save(&g_save_params);

    /* 立即用默认参数重配 W5500，无需重启设备 */
    w5500_apply_params(g_save_params.tcp_ip, g_save_params.subnet_mask,
                       g_save_params.gateway, g_save_params.mac_addr,
                       g_save_params.tcp_port);

    /* 协议栈的监听端口同步切到默认值，否则重连时仍用旧端口 */
    (void)xMBTCPPortInit(g_save_params.tcp_port);
    return true;
}

void Params_PollFactoryReset(void)
{
    if (!g_b_factory_reset_req)
        return;

    g_b_factory_reset_req = 0; /* 先清零，避免擦写期间被重复触发 */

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

    // 上电先铺默认值，防止 Flash 完全不可读时结构体是脏数据
    PS_LoadDefaults(&g_save_params);

    // 再尝试从 Flash 读回最新参数
    ret = PS_Load(&g_save_params);

    switch (ret)
    {
    case PS_OK:
        // 读取成功：直接使用 Flash 里的值
        break;

    case PS_MIGRATED:
        // 版本升级（PS_MIGRATED）：把旧版内容迁移成新版结构后立即回写
        // 这样下次上电就不会再走迁移分支
        // 注意此时 g_save_params 已经是迁移后的内容
        PS_Save(&g_save_params);
        break;
        // case PS_ERR_MAGIC:
        // case PS_ERR_CRC:
        // case PS_ERR_VERSION:
        // case PS_ERR_PARAM:
        // case PS_ERR_READ:
        // case PS_ERR_ERASE:
        // case PS_ERR_WRITE:
        //     // Flash 读失败 / 空白 / 数据损坏时使用默认值
        //     // 这里可以加日志："param load failed, use default"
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
 *  报警日志（#3 #4 #6）记录区
 * ##################################################################### */
/* CRC16-CCITT：日志记录用轻量校验，比 CRC32 快 */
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

/* 环形状态（RAM，掉电后由 AL_LogInit 重建） */
static uint32_t g_sec_idx = 0;  /* 活动扇区 0..N-1 */
static uint32_t g_slot_idx = 0; /* 当前扇区内已用槽位 */
static uint32_t g_next_seq = 1; /* 下一条记录 seq */

static uint32_t sec_base(uint32_t s) { return LOG_START + s * W25Q_SECTOR_SIZE; }
static uint32_t rec_addr(uint32_t s, uint32_t slot) { return sec_base(s) + slot * LOG_RECORD_SIZE; }

static bool rec_read(uint32_t s, uint32_t slot, AlarmLogRec_t *r)
{
    return W25Q_Bus_ReadBuffer(rec_addr(s, slot), (uint8_t *)r, sizeof(*r));
}
static bool rec_valid(const AlarmLogRec_t *r)
{
    if (r->seq == 0u || r->seq == 0xFFFFFFFFu)
        return false;
    return crc16_ccitt((const uint8_t *)r, REC_CRC_FIELD_LEN) == r->crc16;
}

/* 返回扇区内"第一个空槽/脏槽"的位置 = 写指针 */
static uint32_t sec_first_free(uint32_t s)
{
    AlarmLogRec_t r;
    for (uint32_t i = 0; i < LOG_RECORDS_PER_SEC; i++)
    {
        if (!rec_read(s, i, &r))
            return i;
        if (r.seq == 0xFFFFFFFFu)
            return i; /* ? 0xFF = δд */
        if (!rec_valid(&r))
            return i; /* 半脏 = 停在它前面 */
    }
    return LOG_RECORDS_PER_SEC; /* 写满 */
}

/**
 * @brief 初始化日志记录器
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
        return; /* 扫描失败时 s_log_ready=false，后续写入走慢路径 */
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

/* 目标槽是否还是空白（全 0xFF）：空白就不擦扇区，只按页追加 */
static bool log_slot_blank(uint32_t addr)
{
    uint8_t buf[LOG_RECORD_SIZE];

    if (!W25Q_Bus_ReadBuffer(addr, buf, (uint16_t)sizeof(buf)))
        return false; /* 参数非法或缓冲区为空，拒绝写入 */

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

    /* 扇区号/槽位越界保护：任何情况下都不能写到区外 */
    if (g_sec_idx >= LOG_SECTOR_COUNT || g_slot_idx > LOG_RECORDS_PER_SEC)
        return false;

    /* 槽位写满 -> 切换到下一扇区，先擦除该扇区 */
    if (g_slot_idx >= LOG_RECORDS_PER_SEC)
    {
        g_sec_idx = (g_sec_idx + 1u) % LOG_SECTOR_COUNT;
        g_slot_idx = 0;
    }

    uint32_t a = rec_addr(g_sec_idx, g_slot_idx);
    if (!log_range_ok(a, sizeof(r)) || !log_range_ok(sec_base(g_sec_idx), W25Q_SECTOR_SIZE))
        return false;

    /* 只在目标位置已被写过时才擦这一个扇区：
     * 空白扇区直接按页追加 10 字节，不做整块擦除。 */
    if (!log_slot_blank(a))
    {
        if (!W25Q_Bus_EraseSector(sec_base(g_sec_idx)))
            return false;
    }

    W25Q_Bus_Lock();
    bool ok = W25Q128_WriteBufferNoErase(a, (const uint8_t *)&r, sizeof(r)); /* 只写 10 字节 */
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
    /* 切换到下一扇区 */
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
    for (uint32_t s = 0; s < LOG_SECTOR_COUNT; s++)
    {
        uint32_t base = sec_base(s);
        if (!log_range_ok(base, W25Q_SECTOR_SIZE))
            return false;

        /* 已经是空白扇区就不再擦：一次扇区擦除约 45ms，跳过能省掉大部分清空时间 */
        uint8_t first = 0u;
        if (W25Q128_ReadBuffer(base, &first, 1u) && (first == 0xFFu))
            continue;

        if (!W25Q_Bus_EraseSector(base))
            return false;
    }
    g_sec_idx = 0;
    g_slot_idx = 0;
    g_next_seq = 1;
    return true;
}

/* 方案 A: 立即保存（参数被改后就调用） */
int Save_Params_Once(void)
{
    PS_Result r = PS_Save(&g_save_params); /* 分配新序号/计算 CRC/写入新记录 */
    if (r != PS_OK)
        return 0; /* 保存失败: 可上报或重试, 切勿当成已存 */
    return 1;
}

/* 方案 B: Modbus 参数寄存器写入回调（声明式，立即保存） */
void On_Modbus_ParamRegsWritten(void)
{
    /* 参数合法性修正，避免把非法值写进 Flash */
    if (g_save_params.rtu_slave_addr < 1 || g_save_params.rtu_slave_addr > 254)
        g_save_params.rtu_slave_addr = 1;
    if (g_save_params.tcp_port == 0)
        g_save_params.tcp_port = 502;

    Save_Params_Once();
}

/* 方案 C: 脏标记 + 空闲合并写（减少 Flash 擦写次数）
 *  4KB 扇区寿命约 10 万次，如果每改一次参数就 PS_Save，频繁修改会加速磨损
 *  因此引入脏标志：改动只置位，等参数稳定后再落盘 */
static volatile int g_params_dirty = 0;   /* 参数被改动后置 1 */
static unsigned int g_last_save_tick = 0; /* 上次落盘时刻(ms) */
#define SAVE_IDLE_MS 3000u                /* 空闲 3s 后再写，避免抖动 */

void Mark_Params_Dirty(void) /* 标记 g_save_params 已被修改 */
{
    g_params_dirty = 1;
    g_last_save_tick = HAL_GetTick(); /* 以最后一次改动为起点重新计时，实现"空闲 3s" */
}

/* 周期调用（建议放在 100ms 任务里）：脏且空闲超时才真正写一次 */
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
        /* 失败保持 dirty, 下个周期自然重试 */
    }
}

/* 用法示例：修改参数后不立即落盘 --
 *   g_save_params.tcp_port = 8080;
 *   Mark_Params_Dirty();            // 只置脏，不立刻写
 *   ... 空闲时 Params_SaveMaintenance 自动落盘 ...
 */

/* ------------------------------------------------------------------------
 * 丢弃 RAM 中的临时修改（重新从 Flash 载入）
 * ---------------------------------------------------------------------- */
void Discard_And_Reload(void)
{
    PS_Load(&g_save_params); /* 用 Flash 里的值覆盖 RAM，丢弃未保存的修改 */
}

void PS_Init(void)
{
    W25Q_Bus_Init(); // 初始化互斥锁
    RCC->AHBENR |= RCC_AHBENR_CRCEN;
    CRC->CR |= CRC_CR_RESET;
    bool flash_ok = W25Q128_Init(); // 初始化 W25Q128 存储
#if UART_ENABLE
    printf("W25Q128_Init: %s\r\n", flash_ok ? "成功" : "失败");
#endif

    if (!flash_ok)
    {
        /* 芯片无响应（未焊/接线不良/上电异常）：不再扫日志区和参数区，
         * 否则每一次读都要等忙超时，会把启动拖住几十秒甚至几分钟。
         * 直接用默认参数；后续所有写入也会因驱动返回错误而失败，不会写坏数据。 */
        PS_LoadDefaults(&g_save_params);
        return;
    }

    W25Q128_LogRecover();   // 恢复日志
    AL_LogInit();           // 初始化日志记录器
    Params_LoadAtPowerOn(); // 从 Flash 读回最新参数，覆盖 RAM 中的默认值

    /* 端口兜底：参数异常读到 0 时退回 502，保证打印/W5500/协议栈三处一致 */
    if (g_save_params.tcp_port == 0u)
        g_save_params.tcp_port = 502;

#if UART_ENABLE
    /* 打印本次上电实际生效的配置，便于对照 Flash 参数 */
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
    /* 用 Flash 中保存的参数初始化 W5500：持久化的 IP/掩码/网关/MAC 直接生效 */
    w5500_apply_params(g_save_params.tcp_ip, g_save_params.subnet_mask,
                       g_save_params.gateway, g_save_params.mac_addr,
                       g_save_params.tcp_port);
}

#endif

#if 0 /*内部Flash*/
#include "main.h"
#include "APP_FLASH.h"
#include "main_2.h"
u16		R_Flash_i;
u8 	R_Flash_WB;					
const  FLASH_Power_typedef		FLASH_Power_down_save		 __attribute__((section(".ARM.__at_0x800F000")))={0};
#define d_FLASH_Date_maxbyte 32 // 字节
#define d_FLASH_Date_maxword 8  // 字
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
	for(i=0;i<1024;i+=d_FLASH_Date_maxbyte)   //查找 1K 数据里有没有已经初始化的
	{
		if(((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash16[(i+d_FLASH_Date_maxbyte)/2-1]==0xA5A5)
		{
			R_Flash_i=i;
			break;
		}
	}
	if(((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash16[d_FLASH_Date_maxbyte/2-1]!=0xA5A5 && R_Flash_i==0)
	{
	   __set_PRIMASK(1);  		/* 关中断 */
		flash_unlock();
        __FLASH_FLAG_CLEAR(FLASH_FLAG_ENDF | FLASH_FLAG_PGERR | FLASH_FLAG_WPERR);
        flash_page_erase((uint32_t)(FLASH_Power_down_save_ADDR));
		 flash_lock();
	   __set_PRIMASK(0);  		/* 开中断 */
	}
	else    //有已经初始化的
	{
		for(i=0;i<d_FLASH_Date_maxbyte;i++)
		{
			*FLASH_Date[i]=FLASH_Power_down_save.R_Flash8[R_Flash_i+i];  //写入flash缓存（每次最多40字节）
		}
        //参数校验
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
	if(!B_Out_Yes && !key_value)  //无输出且无按键动作
	{
		if(!R_Flash_WB)
		{
			R_Flash_WB=50;
			for(i=0; i<d_FLASH_Date_maxbyte; i++)
			{
				if(*FLASH_Date[i]!=((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash8[R_Flash_i+i])
				{	
                    __set_PRIMASK(1);  		/* 关中断 */
                    flash_unlock();
					__FLASH_FLAG_CLEAR(FLASH_FLAG_ENDF | FLASH_FLAG_PGERR | FLASH_FLAG_WPERR);					
                    flash_half_word_program((uint32_t)(&(((FLASH_Power_typedef*)FLASH_Power_down_save_ADDR)->R_Flash16[(R_Flash_i+d_FLASH_Date_maxbyte)/2-1])),buff[0]);
					R_Flash_i+=d_FLASH_Date_maxbyte;              //累加偏移，指向下一次写入位置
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
				   __set_PRIMASK(0);  		/* 开中断 */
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
