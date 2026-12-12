#if 1 /*外部Flash*/

#include "APP_FLASH.h"
#include "app_w25q128.h"
#include "w25q128.h"
#include "main.h"

/* 全局参数变量，平时业务代码只操作这个 RAM 变量 */
SaveParams_t g_save_params;
u16 R_Flash_i;

u8 R_Flash_WB;

/* ---------- 存储区配置 ---------- */
#define PS_VERSION d_VERSION     /* ★ 与 d_VERSION 同一个值，16 位，能装进 PS_Header.version */
#define PS_SLOT_COUNT 4u         /* 槽位数量：4 个扇区 = 16KB */
#define PS_BASE_ADDR 0x00010000u /* 参数区：0x10000~0x1FFFF，避开日志区 0x1000 */
#define PS_SECTOR_SIZE 4096u
// #define PS_SECTOR_SIZE d_SECTOR_SIZE /* 每个槽独占一个 4KB 扇区 */

void PS_Init(void)
{
    RCC->AHBENR |= RCC_AHBENR_CRCEN;
    CRC->CR |= CRC_CR_RESET;
    W25Q128_Init(); /* ← 加这一行 */
}

/* ---------- 16 字节头部 ---------- */
typedef struct __attribute__((packed))
{
    uint16_t magic;
    uint16_t version; // 版本号，0x00010000u
    uint32_t size;    /* 写入时 sizeof(SaveParams_t)，自适应核心 */
    uint32_t crc;     /* 对 PAYLOAD(size 字节) 的 CRC32 */
    uint32_t seq;     /* ★ 写入序号，越大越新。0 表示旧版数据/无序号 */
} PS_Header;

typedef char _sa_hdr[(sizeof(PS_Header) == 16u) ? 1 : -1];         /* 编译期断言 */
typedef char _sa_size[(sizeof(SaveParams_t) <= 0xFFFFu) ? 1 : -1]; // 新增，替代

// 计算槽位地址
static inline uint32_t ps_slot_addr(uint32_t slot)
{
    return PS_BASE_ADDR + slot * PS_SECTOR_SIZE; //
}

/* ---------- 硬件 CRC32：流式、无栈缓冲、自开时钟 ---------- */
static uint32_t ps_hw_crc32(const uint8_t *data, uint32_t len)
{
    RCC->AHBENR |= RCC_AHBENR_CRCEN; /* ★ 幂等自保，不依赖 PS_Init 顺序 */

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
        memcpy(&w, data, len); /* 尾部补 0 */
        CRC->DR = w;
    }
    return CRC->DR;
}

/* ---------- 初始化 / 默认值 ---------- */
void PS_LoadDefaults(SaveParams_t *p)
{
    memset(p, 0, sizeof(*p));      // 初始化所有字段为0
    p->magic = g_d_Magic;          // 魔数，0xA5A5u
    p->version = d_VERSION;        // 版本号，0x00010000u
    p->temperature = 2500;         // 温度，2500℃
    p->rtu_slave_addr = 1;         // RTU 从站地址，1-254
    p->rtu_parity = 0;             // RTU 校验位，0-无，1-偶，2-奇
    p->rtu_baudrate = 9600;        // RTU 波特率，9600-115200
    p->tcp_port = 502;             // TCP 端口号，502-65535
    p->tcp_unit_id = 1;            // TCP 单位ID，1-254
    p->tcp_mode = 1;               // TCP 模式，0-客户端，1-服务器
    p->tcp_connect_timeout = 3000; // TCP 连接超时，3000ms
    p->tcp_read_timeout = 2000;    // TCP 读取超时，2000ms
    p->tcp_retry_times = 3;        // TCP 重试次数，3次
    p->tcp_enabled = 1;            // TCP 是否启用，0-否，1-是
    {
        static const uint8_t ip[4] = {192, 168, 18, 88}; // TCP IP 地址，192.168.1.100
        // MAC 地址，00:08:DC:11:22:33
        static const uint8_t mac[6] = {0x00, 0x08, 0xDC, 0x11, 0x11, 0x11};
        static const uint8_t mask[4] = {255, 255, 255, 0}; // 子网掩码，255.255.255.0
        static const uint8_t gw[4] = {192, 168, 18, 1};    // 网关 IP 地址，192.168.1.1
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

/* ---------- 内部：读一个槽位的 header ---------- */
static bool ps_read_header(uint32_t slot, PS_Header *hdr)
{
    return W25Q128_ReadBuffer(ps_slot_addr(slot), (uint8_t *)hdr, sizeof(PS_Header));
}

/* ---------- 写到指定槽位 ---------- */
PS_Result PS_SaveToSlot(uint8_t slot, const SaveParams_t *params)
{
    if (params == NULL || slot >= PS_SLOT_COUNT)
        return PS_ERR_PARAM;

    uint32_t payload_size = sizeof(SaveParams_t);
    if (sizeof(PS_Header) + payload_size > PS_SECTOR_SIZE)
        return PS_ERR_PARAM;

    /* 找当前最大 seq，新记录 +1 */
    uint32_t max_seq = 0;
    for (uint32_t i = 0; i < PS_SLOT_COUNT; i++)
    {
        PS_Header h;
        if (!ps_read_header(i, &h))
            return PS_ERR_READ; /* 读不到就无法确定最大 seq，宁可不写，避免写出更旧的记录 */
        if (h.magic == g_d_Magic && h.seq > max_seq)
            max_seq = h.seq;
    }
    uint32_t new_seq = max_seq + 1u;
    if (new_seq == 0u)
        new_seq = 1u; /* 回绕保护：绝不写 0 */

    PS_Header hdr = {
        .magic = g_d_Magic,
        .version = PS_VERSION,
        .size = payload_size,
        .crc = ps_hw_crc32((const uint8_t *)params, payload_size),
        .seq = new_seq,
    };

    uint32_t addr = ps_slot_addr(slot);
    if (!W25Q128_EraseSector(addr))
        return PS_ERR_ERASE;
    if (!W25Q128_WriteBufferNoErase(addr, (const uint8_t *)&hdr, sizeof(hdr)))
        return PS_ERR_WRITE;
    if (!W25Q128_WriteBufferNoErase(addr + sizeof(PS_Header),
                                    (const uint8_t *)params, (uint16_t)payload_size))
        return PS_ERR_WRITE;

    return PS_OK;
}

/* ---------- 自动轮换保存：写入 seq 最小（最旧）的槽位 ---------- */
PS_Result PS_Save(const SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    uint32_t target = 0;
    uint32_t min_seq = 0xFFFFFFFFu;
    bool found = false;

    for (uint32_t i = 0; i < PS_SLOT_COUNT; i++)
    {
        PS_Header h;
        if (!ps_read_header(i, &h))
            return PS_ERR_READ; /* 读失败是硬件错误，绝不能当成空槽去擦 */
        if (h.magic != g_d_Magic)
        {
            target = i;
            found = true;
            break;
        } /* 空槽 */
        if (h.seq < min_seq)
        {
            min_seq = h.seq;
            target = i;
            found = true;
        }
    }
    if (!found)
        target = 0;

    return PS_SaveToSlot((uint8_t)target, params);
}

/* ---------- 内部：完整读取并校验一个槽位 ---------- */
static PS_Result ps_load_slot(uint32_t slot, SaveParams_t *out, uint32_t *out_seq)
{
    PS_Header hdr;
    if (!ps_read_header(slot, &hdr))
        return PS_ERR_READ;
    if (hdr.magic != g_d_Magic)
        return PS_ERR_MAGIC;

    /* 允许旧版数据迁移，拒绝高于当前固件版本的未知格式 */
    if (hdr.version > PS_VERSION)
        return PS_ERR_VERSION;

    /* 旧包结构体比当前更大，偏移不可信，拒绝解析 */
    if (hdr.size > sizeof(SaveParams_t))
        return PS_ERR_VERSION;
    if (hdr.size > (PS_SECTOR_SIZE - sizeof(PS_Header)))
        return PS_ERR_PARAM;

    uint8_t raw[sizeof(SaveParams_t)];
    memset(raw, 0, sizeof(raw));
    if (!W25Q128_ReadBuffer(ps_slot_addr(slot) + sizeof(PS_Header),
                            raw, (uint16_t)hdr.size))
        return PS_ERR_READ;

    if (ps_hw_crc32(raw, hdr.size) != hdr.crc)
        return PS_ERR_CRC;

    if (out)
    {
        /* 先铺默认值，再用旧包覆盖已存在的字段；新增字段保留默认，不会是 0 */
        PS_LoadDefaults(out);
        memcpy(out, raw, hdr.size);
        out->magic = g_d_Magic;
        out->version = d_VERSION;
    }
    if (out_seq)
        *out_seq = hdr.seq;

    return (hdr.size == sizeof(SaveParams_t)) ? PS_OK : PS_MIGRATED;
}

/* ---------- 指定槽位读取 ---------- */
PS_Result PS_LoadFromSlot(uint8_t slot, SaveParams_t *params)
{
    if (params == NULL || slot >= PS_SLOT_COUNT)
        return PS_ERR_PARAM;
    return ps_load_slot(slot, params, NULL);
}

/*
 * 调用顺序示例：
 * PS_LoadDefaults(&g_save_params);
 * PS_Result ret = PS_Load(&g_save_params);
 */
PS_Result PS_Load(SaveParams_t *params)
{
    if (params == NULL)
        return PS_ERR_PARAM;

    bool tried[PS_SLOT_COUNT] = {false};
    bool any_read_ok = false;
    PS_Result last_err = PS_ERR_MAGIC;

    for (uint32_t attempt = 0; attempt < PS_SLOT_COUNT; attempt++)
    {
        uint32_t best_slot = PS_SLOT_COUNT;
        uint32_t best_seq = 0;

        // 一轮扫描：选出还没试过、magic/version 合法里 seq 最大的
        for (uint32_t i = 0; i < PS_SLOT_COUNT; i++)
        {
            if (tried[i])
                continue;

            PS_Header h;
            if (!ps_read_header(i, &h))
                continue;

            any_read_ok = true;

            if (h.magic != g_d_Magic)
                continue;
            if (h.version > PS_VERSION)
                continue;
            if (h.size > sizeof(SaveParams_t))
                continue;
            if (h.size > (PS_SECTOR_SIZE - sizeof(PS_Header)))
                continue;

            if (best_slot == PS_SLOT_COUNT || h.seq > best_seq)
            {
                best_seq = h.seq;
                best_slot = i;
            }
        }

        if (best_slot == PS_SLOT_COUNT)
            break; // 没有更多候选槽了

        tried[best_slot] = true;

        PS_Result res = ps_load_slot(best_slot, params, NULL);
        if (res == PS_OK || res == PS_MIGRATED)
        {
            return res;
        }

        // 读到了 header 但是校验失败，记录最后一个有效错误
        if (res != PS_ERR_READ && last_err == PS_ERR_MAGIC)
        {
            last_err = res;
        }
    }

    // 至少读到过 Flash 头部，返回真实错误；完全读不到返回读错误
    return any_read_ok ? last_err : PS_ERR_READ;
}

/* ---------- 自动轮换读取：选 seq 最大且有效的槽位（带掉电容错） ---------- */

/* ---------- 擦除所有槽位 ---------- */
PS_Result PS_EraseAll(void)
{
    for (uint32_t i = 0; i < PS_SLOT_COUNT; i++)
        if (!W25Q128_EraseSector(ps_slot_addr(i)))
            return PS_ERR_ERASE;
    return PS_OK;
}

void Params_LoadAtPowerOn(void)
{
    PS_Result ret;

    // 第一步：先兜底，就算 Flash 全坏，设备也有合法默认配置跑
    PS_LoadDefaults(&g_save_params);

    // 第二步：尝试从 Flash 加载最新备份
    ret = PS_Load(&g_save_params);

    switch (ret)
    {
    case PS_OK:
        // 正常，Flash 版本和当前固件一致，直接使用
        break;

    case PS_MIGRATED:
        // 重点：旧版本配置加载成功，新增字段已经是默认值
        // 业务层可以选择：自动保存一次，把这条记录升级成新版格式
        // 好处：以后再上电就不会反复进入迁移分支
        PS_Save(&g_save_params);
        break;
    // case PS_ERR_MAGIC:
    // case PS_ERR_CRC:
    // case PS_ERR_VERSION:
    // case PS_ERR_PARAM:
    // case PS_ERR_READ:
    // case PS_ERR_ERASE:
    // case PS_ERR_WRITE:
    //     // Flash 全部无效 / 损坏 / 读失败，继续使用上面的默认值
    //     // 这里可以加日志："param load failed, use default"
    //    break;

    default:
        break;
    }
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
	for(i=0;i<1024;i+=d_FLASH_Date_maxbyte)   //查找这2K数据里有没有已经初始化的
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
			*FLASH_Date[i]=FLASH_Power_down_save.R_Flash8[R_Flash_i+i];  //读取flash的值(读取一个结构体的大小40个byte)
		}
        //设定瓦数	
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
	if(!B_Out_Yes && !key_value)  //正在输出标志(没有输出) //当前按键值寄存器(没有按键按下)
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
					R_Flash_i+=d_FLASH_Date_maxbyte;              //每次写完R_Flash_i的值不能变，所以得放在前面					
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
