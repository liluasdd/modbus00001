#include "ota_layout.h"
#include "w25q128.h"
#include "stm32f1xx_hal.h"
#include <string.h>

#define CHUNK 256u



#include "ota_layout.h"
#include "w25q128.h"
#include "stm32f1xx_hal.h"
#include "gpio.h"

static void boot_clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_ON;
    osc.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
    osc.PLL.PLLState   = RCC_PLL_ON;
    osc.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLMUL     = RCC_PLL_MUL9;
    HAL_RCC_OscConfig(&osc);

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2);
}

static void boot_gpio_init(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_AFIO_CLK_ENABLE();

    /* PA4 = W25Q128 CS，推挽输出，默认拉高 */
    g.Pin   = GPIO_PIN_4;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &g);
    w25q128_CS_high;

    /* PA5/6/7 = SPI1 SCK/MISO/MOSI */
    g.Pin   = GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7;
    g.Mode  = GPIO_MODE_AF_PP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &g);

    /* W5500 片选拉高，避免抢总线（Bootloader 不初始化 W5500） */
    g.Pin  = GPIO_PIN_4;    /* 屏 CS，按板子实际 */
    g.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(GPIOA, &g);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);
}

static bool boot_ext_init(void)
{
    w25q128_spi_init();
    return (w25q128_read_id() == 0xEF17u);
}

int main(void)
{
    OtaMeta_t meta;
    uint32_t crc;
    uint8_t  s;

    HAL_Init();
    boot_clock_init();
    boot_gpio_init();
    if (!boot_ext_init())
        while (1) { }                 /* 外部 Flash 异常：停在此，防止跳进空 APP */

    if (!Ota_Meta_Read(&meta))        /* 首次上电：无 OTA 记录，直接跳 APP */
        Ota_JumpToApp();

    /* ---- 场景 1：有待安装固件 ---- */
    if (meta.pending)
    {
        s = meta.pending_slot;
        uint32_t size = (s == SLOT_A) ? meta.slot_a_size : meta.slot_b_size;
        uint32_t want = (s == SLOT_A) ? meta.slot_a_crc  : meta.slot_b_crc;

        /* 先验外部槽，再擦内部——绝不能先擦后验 */
        if (Ota_Ext_CrcOfSlot(s, size, &crc) && crc == want)
        {
            if (Ota_Int_EraseApp() &&
                Ota_Int_CopyFromExt(s, size) &&
                Ota_Int_CrcOfApp(size, &crc) && crc == want)
            {
                meta.active_slot  = s;
                meta.boot_attempt = 0;
                meta.pending      = 0;
                if (s == SLOT_A) meta.slot_a_valid = 1;
                else             meta.slot_b_valid = 1;
            }
            else
            {
                /* 搬运/内部校验失败：内部 APP 可能已被擦，重试一次 */
                if (!(Ota_Int_EraseApp() &&
                      Ota_Int_CopyFromExt(s, size) &&
                      Ota_Int_CrcOfApp(size, &crc) && crc == want))
                {
                    meta.pending = 0;        /* 放弃本次升级，标记失败 */
                }
            }
        }
        else
        {
            meta.pending = 0;                /* 外部槽损坏，丢弃升级包 */
        }
        Ota_Meta_Write(&meta);
        Ota_JumpToApp();
    }

    /* ---- 场景 2：连续启动失败 → 回退到另一槽 ---- */
    if (meta.boot_attempt >= OTA_MAX_BOOT_ATTEMPT)
    {
        uint8_t back = (meta.active_slot == SLOT_A) ? SLOT_B : SLOT_A;
        uint32_t size = (back == SLOT_A) ? meta.slot_a_size : meta.slot_b_size;
        uint32_t want = (back == SLOT_A) ? meta.slot_a_crc  : meta.slot_b_crc;
        uint8_t  valid = (back == SLOT_A) ? meta.slot_a_valid : meta.slot_b_valid;

        if (valid && Ota_Ext_CrcOfSlot(back, size, &crc) && crc == want &&
            Ota_Int_EraseApp() && Ota_Int_CopyFromExt(back, size) &&
            Ota_Int_CrcOfApp(size, &crc) && crc == want)
        {
            meta.active_slot  = back;
            meta.boot_attempt = 0;
            Ota_Meta_Write(&meta);
        }
        Ota_JumpToApp();
    }

    /* ---- 场景 3：正常启动，累加尝试计数 ---- */
    meta.boot_attempt++;
    Ota_Meta_Write(&meta);
    Ota_JumpToApp();

    while (1) { }
}


#include "ota_layout.h"
#include "app_w25q128.h"
#include <string.h>

static uint32_t s_off;        /* 已写偏移 */
static uint8_t  s_slot;       /* 目标槽 */

/* APP 启动正常后调用一次：清零失败计数 */
void Ota_AppConfirm(void)
{
    OtaMeta_t m;
    if (Ota_Meta_Read(&m) && m.boot_attempt != 0u)
    {
        m.boot_attempt = 0;
        Ota_Meta_Write(&m);
    }
}

/* 开始接收：擦除非活动槽 */
bool Ota_BeginReceive(void)
{
    OtaMeta_t m;
    uint32_t sec;

    if (!Ota_Meta_Read(&m))
    {
        m.magic = OTA_META_MAGIC;
        m.seq = 0;
        m.active_slot = SLOT_A;
        m.pending = 0;
    }
    s_slot = (m.active_slot == SLOT_A) ? SLOT_B : SLOT_A;

    for (sec = Ota_SlotBase(s_slot); sec < Ota_SlotBase(s_slot) + EXT_SLOT_SIZE;
         sec += 4096u)
        w25q128_erase_sector(sec);

    s_off = 0;
    return true;
}

/* 分块写入（每块 ≤ 256 字节且不跨页，由调用方保证） */
bool Ota_WriteChunk(uint32_t offset, const uint8_t *data, uint16_t len)
{
    if (offset != s_off)
        return false;
    if (W25Q128_WriteBufferNoErase(Ota_SlotBase(s_slot) + offset,
                                   data, len) == false)
        return false;
    s_off += len;
    return true;
}

/* 接收结束：验 CRC → 写 pending → 复位进 Bootloader */
bool Ota_EndReceive(uint32_t version, uint32_t size)
{
    OtaMeta_t m;
    uint32_t crc;

    if (size != s_off)
        return false;
    if (!Ota_Ext_CrcOfSlot(s_slot, size, &crc))
        return false;

    if (!Ota_Meta_Read(&m))
    {
        memset(&m, 0, sizeof(m));
        m.active_slot = (s_slot == SLOT_A) ? SLOT_B : SLOT_A;
    }
    m.fw_version = version;
    if (s_slot == SLOT_A)
    {
        m.slot_a_size = size;
        m.slot_a_crc  = crc;
        m.slot_a_valid = 1;
    }
    else
    {
        m.slot_b_size = size;
        m.slot_b_crc  = crc;
        m.slot_b_valid = 1;
    }
    m.pending      = 1;
    m.pending_slot = s_slot;
    m.boot_attempt = 0;

    if (!Ota_Meta_Write(&m))
        return false;

    NVIC_SystemReset();   /* 复位 → Bootloader 搬运 */
    return true;
}#include "ota_layout.h"
#include "app_w25q128.h"
#include <string.h>

static uint32_t s_off;        /* 已写偏移 */
static uint8_t  s_slot;       /* 目标槽 */

/* APP 启动正常后调用一次：清零失败计数 */
void Ota_AppConfirm(void)
{
    OtaMeta_t m;
    if (Ota_Meta_Read(&m) && m.boot_attempt != 0u)
    {
        m.boot_attempt = 0;
        Ota_Meta_Write(&m);
    }
}

/* 开始接收：擦除非活动槽 */
bool Ota_BeginReceive(void)
{
    OtaMeta_t m;
    uint32_t sec;

    if (!Ota_Meta_Read(&m))
    {
        m.magic = OTA_META_MAGIC;
        m.seq = 0;
        m.active_slot = SLOT_A;
        m.pending = 0;
    }
    s_slot = (m.active_slot == SLOT_A) ? SLOT_B : SLOT_A;

    for (sec = Ota_SlotBase(s_slot); sec < Ota_SlotBase(s_slot) + EXT_SLOT_SIZE;
         sec += 4096u)
        w25q128_erase_sector(sec);

    s_off = 0;
    return true;
}

/* 分块写入（每块 ≤ 256 字节且不跨页，由调用方保证） */
bool Ota_WriteChunk(uint32_t offset, const uint8_t *data, uint16_t len)
{
    if (offset != s_off)
        return false;
    if (W25Q128_WriteBufferNoErase(Ota_SlotBase(s_slot) + offset,
                                   data, len) == false)
        return false;
    s_off += len;
    return true;
}

/* 接收结束：验 CRC → 写 pending → 复位进 Bootloader */
bool Ota_EndReceive(uint32_t version, uint32_t size)
{
    OtaMeta_t m;
    uint32_t crc;

    if (size != s_off)
        return false;
    if (!Ota_Ext_CrcOfSlot(s_slot, size, &crc))
        return false;

    if (!Ota_Meta_Read(&m))
    {
        memset(&m, 0, sizeof(m));
        m.active_slot = (s_slot == SLOT_A) ? SLOT_B : SLOT_A;
    }
    m.fw_version = version;
    if (s_slot == SLOT_A)
    {
        m.slot_a_size = size;
        m.slot_a_crc  = crc;
        m.slot_a_valid = 1;
    }
    else
    {
        m.slot_b_size = size;
        m.slot_b_crc  = crc;
        m.slot_b_valid = 1;
    }
    m.pending      = 1;
    m.pending_slot = s_slot;
    m.boot_attempt = 0;

    if (!Ota_Meta_Write(&m))
        return false;

    NVIC_SystemReset();   /* 复位 → Bootloader 搬运 */
    return true;
}

/* ---------- CRC32（反射多项式 0xEDB88320，与标准 crc32 一致） ---------- */
uint32_t Ota_Crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i;
    uint8_t b;
    for (i = 0; i < len; i++)
    {
        crc ^= (uint32_t)data[i];
        for (b = 0; b < 8u; b++)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

/* ---------- 元数据读写（主/备交替写，seq 大者胜） ---------- */
static uint32_t meta_sector(uint32_t seq)
{
    return (seq & 1u) ? EXT_META_BAK_ADDR : EXT_META_ADDR;
}

bool Ota_Meta_Read(OtaMeta_t *m)
{
    OtaMeta_t a, b;
    bool va = false, vb = false;
    uint32_t tmp;

    w25q128_read_data(EXT_META_ADDR, (uint8_t *)&a, sizeof(a));
    if (a.magic == OTA_META_MAGIC)
    {
        tmp = a.meta_crc;
        a.meta_crc = 0;
        va = (Ota_Crc32((uint8_t *)&a, sizeof(a)) == tmp);
        a.meta_crc = tmp;
    }

    w25q128_read_data(EXT_META_BAK_ADDR, (uint8_t *)&b, sizeof(b));
    if (b.magic == OTA_META_MAGIC)
    {
        tmp = b.meta_crc;
        b.meta_crc = 0;
        vb = (Ota_Crc32((uint8_t *)&b, sizeof(b)) == tmp);
        b.meta_crc = tmp;
    }

    if (va && vb)
        *m = (a.seq > b.seq) ? a : b;
    else if (va)
        *m = a;
    else if (vb)
        *m = b;
    else
        return false;
    return true;
}

bool Ota_Meta_Write(const OtaMeta_t *m)
{
    OtaMeta_t t = *m;
    uint32_t sec;
    uint32_t addr;
    uint16_t i;

    t.magic = OTA_META_MAGIC;
    t.seq  += 1u;
    t.meta_crc = 0;
    t.meta_crc = Ota_Crc32((uint8_t *)&t, sizeof(t));

    sec  = meta_sector(t.seq);
    w25q128_erase_sector(sec);

    /* 逐页写（结构 48 字节，单页内完成） */
    for (i = 0; i < sizeof(t); i += CHUNK)
        w25q128_write_page(sec + i, (uint8_t *)&t + i, (uint16_t)CHUNK);

    /* 回读校验 */
    {
        OtaMeta_t r;
        uint32_t c;
        w25q128_read_data(sec, (uint8_t *)&r, sizeof(r));
        c = r.meta_crc;
        r.meta_crc = 0;
        if (Ota_Crc32((uint8_t *)&r, sizeof(r)) != c)
            return false;
    }
    addr = sec;
    (void)addr;
    return true;
}

uint32_t Ota_SlotBase(uint8_t slot)
{
    return (slot == SLOT_A) ? EXT_SLOT_A_ADDR : EXT_SLOT_B_ADDR;
}

/* 分块读外部槽并算 CRC（边读边算，不占 RAM） */
bool Ota_Ext_CrcOfSlot(uint8_t slot, uint32_t size, uint32_t *out_crc)
{
    uint8_t buf[CHUNK];
    uint32_t base, off;
    uint32_t crc = 0xFFFFFFFFu;
    uint32_t i;
    uint8_t b;

    if (size == 0u || size > EXT_SLOT_SIZE)
        return false;

    base = Ota_SlotBase(slot);
    for (off = 0; off < size; off += CHUNK)
    {
        uint32_t n = (size - off < CHUNK) ? (size - off) : CHUNK;
        w25q128_read_data(base + off, buf, n);
        for (i = 0; i < n; i++)
        {
            crc ^= (uint32_t)buf[i];
            for (b = 0; b < 8u; b++)
                crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    *out_crc = crc ^ 0xFFFFFFFFu;
    return true;
}

/* ---------- 内部 Flash 擦除 APP 区 ---------- */
bool Ota_Int_EraseApp(void)
{
    FLASH_EraseInitTypeDef e;
    uint32_t err = 0;

    HAL_FLASH_Unlock();
    e.TypeErase   = FLASH_TYPEERASE_PAGES;
    e.PageAddress = APP_ADDR;
    e.NbPages     = (APP_SIZE / INT_FLASH_PAGE);
    if (HAL_FLASHEx_Erase(&e, &err) != HAL_OK)
    {
        HAL_FLASH_Lock();
        return false;
    }
    HAL_FLASH_Lock();
    return true;
}

/* 外部槽 → 内部 APP（边搬边校验，失败可重搬） */
bool Ota_Int_CopyFromExt(uint8_t slot, uint32_t size)
{
    uint8_t buf[CHUNK];
    uint32_t base, off;
    uint32_t i;
    bool ok = true;

    if (size == 0u || size > APP_SIZE)
        return false;

    base = Ota_SlotBase(slot);
    HAL_FLASH_Unlock();
    for (off = 0; off < size; off += CHUNK)
    {
        uint32_t n = (size - off < CHUNK) ? (size - off) : CHUNK;
        w25q128_read_data(base + off, buf, n);
        for (i = 0; i < n; i += 2u)
        {
            uint16_t hw = (uint16_t)buf[i];
            if (i + 1u < n)
                hw |= (uint16_t)buf[i + 1u] << 8;
            else
                hw |= 0xFF00u;
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD,
                                  APP_ADDR + off + i, hw) != HAL_OK)
            {
                ok = false;
                break;
            }
        }
        if (!ok)
            break;
    }
    HAL_FLASH_Lock();
    return ok;
}

/* 内部 APP 区 CRC */
bool Ota_Int_CrcOfApp(uint32_t size, uint32_t *out_crc)
{
    const uint8_t *p = (const uint8_t *)APP_ADDR;
    *out_crc = Ota_Crc32(p, size);
    return true;
}

/* ---------- 跳转 APP ---------- */
void Ota_JumpToApp(void)
{
    uint32_t sp = *(volatile uint32_t *)APP_ADDR;
    uint32_t pc = *(volatile uint32_t *)(APP_ADDR + 4u);
    uint32_t i;

    /* 栈顶必须落在 0x20000000 区，否则 APP 未烧录 */
    if ((sp & 0x2FFE0000u) != 0x20000000u)
        return;

    __disable_irq();
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;
    for (i = 0; i < 8u; i++)
    {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }
    HAL_RCC_DeInit();
    HAL_DeInit();

    SCB->VTOR = APP_ADDR;
    __set_MSP(sp);
    __enable_irq();
    ((void (*)(void))pc)();
}
