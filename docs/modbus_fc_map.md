# Modbus 从站功能码全景对照卡

> 适用工程：FreeRTOS_modbus_TCP（FreeModbus 1.6，`MB_RTU_ENABLED = 0`、`MB_TCP_ENABLED = 1`）
> 用途：抓包对号、代码定位、异常码归因

---

## 一、主表：10 个功能码一站到底

| FC（十进制） | 帧字节 | mbproto.h 宏 | 处理函数（所在文件） | 回调函数 | 参数 | 数据区 | 用户缓冲区 | 读/写 |
|---|---|---|---|---|---|---|---|---|
| **01** | `0x01` | `MB_FUNC_READ_COILS` | `eMBFuncReadCoils`（mbfunccoils.c） | `eMBRegCoilsCB` | 4（`MB_REG_READ`） | 0x 线圈 | `ucSCoilBuf[64/8+2]` | 读 |
| **02** | `0x02` | `MB_FUNC_READ_DISCRETE_INPUTS` | `eMBFuncReadDiscreteInputs`（mbfuncdisc.c） | `eMBRegDiscreteCB` | 3 | 1x 离散输入 | `ucSDiscInBuf[16/8+2]` | 读 |
| **03** | `0x03` | `MB_FUNC_READ_HOLDING_REGISTER` | `eMBFuncReadHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（`MB_REG_READ`） | 4x 保持寄存器 | `usSRegHoldBuf[125]` | 读 |
| **04** | `0x04` | `MB_FUNC_READ_INPUT_REGISTER` | `eMBFuncReadInputRegister`（mbfuncinput.c） | `eMBRegInputCB` | 3 | 3x 输入寄存器 | `usSRegInBuf[125]` | 读 |
| **05** | `0x05` | `MB_FUNC_WRITE_SINGLE_COIL` | `eMBFuncWriteCoil`（mbfunccoils.c） | `eMBRegCoilsCB` | 4（`MB_REG_WRITE`） | 0x 线圈 | `ucSCoilBuf` | 写 |
| **06** | `0x06` | `MB_FUNC_WRITE_REGISTER` | `eMBFuncWriteHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（`MB_REG_WRITE`） | 4x 保持寄存器 | `usSRegHoldBuf` | 写 |
| **15** | `0x0F` | `MB_FUNC_WRITE_MULTIPLE_COILS` | `eMBFuncWriteMultipleCoils`（mbfunccoils.c） | `eMBRegCoilsCB` | 4（`MB_REG_WRITE`） | 0x 线圈 | `ucSCoilBuf` | 写 |
| **16** | `0x10` | `MB_FUNC_WRITE_MULTIPLE_REGISTERS` | `eMBFuncWriteMultipleHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（`MB_REG_WRITE`） | 4x 保持寄存器 | `usSRegHoldBuf` | 写 |
| **17** | `0x11` | `MB_FUNC_OTHER_REPORT_SLAVEID` | `eMBFuncReportSlaveID`（mbfuncother.c） | **无** | **无** | 静态串 | `ucMBSlaveID[32]` | 只读静态 |
| **23** | `0x17` | `MB_FUNC_READWRITE_MULTIPLE_REGISTERS` | `eMBFuncReadWriteMultipleHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` ×2 | 4（先 `WRITE` 后 `READ`） | 4x 保持寄存器 | `usSRegHoldBuf` | 先写后读 |

**注意十进制与十六进制**：FC01~06 恰好十进制等于十六进制；FC15 是十进制 15，帧里是 `0x0F`；FC16 → `0x10`；FC23 → `0x17`。

---

## 二、报文形状表

`PDU 长度` 指功能码层的字节数；TCP 的 `Length` 字段 = 1（UID）+ PDU 长度；总帧字节 = `Length + 6`。

| FC | 请求 PDU 长度 | 响应 PDU 长度 | 数量上限 | 上限依据 |
|---|---|---|---|---|
| 01 | `5`（定长） | `2 + ceil(n/8)` | **1999**（代码 `< 0x07D0`） | 响应 253 字节 |
| 02 | `5`（定长） | `2 + ceil(n/8)` | **1999**（代码 `< 0x07D0`） | 同上 |
| 03 | `5`（定长） | `2 + 2n` | **125**（`<= 0x7D`） | 同上 |
| 04 | `5`（定长） | `2 + 2n` | **124**（`< 0x7D`，已知瑕疵） | 同上 |
| 05 | `5`（定长） | `5`（原样回显） | 1 | — |
| 06 | `5`（定长） | `5`（原样回显） | 1 | — |
| 15 | `6 + ceil(n/8)` | `5`（截断到 addr+cnt） | **1968**（`0x07B0`） | 请求 253 字节 |
| 16 | `6 + 2n` | `5`（截断到 addr+cnt） | **120**（`0x0078`） | 同上 |
| 17 | `1`（只有功能码） | `1 + usMBSlaveIDLen` | — | 静态数组 32 |
| 23 | `10 + 2nw` | `2 + 2nr` | 读 **125** / 写 **121** | 请求+响应双限 |

**异常响应**：`PDU = [FC | 0x80][异常码]` → 2 字节 → TCP `Length = 3`。

---

## 三、帧字节逐位图解

```
【FC03 读保持寄存器】请求 5 字节 → 响应 2+2n 字节
请求 [03][addrH][addrL][cntH][cntL]
响应 [03][2n ][d0H][d0L]...[dn-1H][dn-1L]

【FC06 写单寄存器】请求 5 → 响应 5（原样）
请求 [06][addrH][addrL][valH][valL]
响应 [06][addrH][addrL][valH][valL]

【FC15 写多线圈】请求 6+m → 响应 5
请求 [0F][addrH][addrL][cntH][cntL][m][d0]...[dm-1]
响应 [0F][addrH][addrL][cntH][cntL]      ← 砍掉后 3 段

【FC16 写多寄存器】请求 6+2n → 响应 5
请求 [10][addrH][addrL][cntH][cntL][2n][v0H][v0L]...
响应 [10][addrH][addrL][cntH][cntL]

【FC23 读写多寄存器】请求 10+2nw → 响应 2+2nr
请求 [17][rAddrH][rAddrL][rCntH][rCntL][wAddrH][wAddrL][wCntH][wCntL][2nw][data...]
响应 [17][2nr][read data...]        ← 响应里只回读的数据，不回写地址

【FC17 报告从站ID】请求 1 → 响应 1+L
请求 [11]
响应 [11][slaveID][runFlag][附加数据...]    ← L = usMBSlaveIDLen
```

规律：

- 读类：请求短、响应长；
- 写类：请求长、响应短（FC05/06 相等，因为单点写回显）；
- FC23 是唯一「一帧两用」的。

---

## 四、地址映射表（4 个数据区）

| 数据区 | 前缀 | 起始宏 | 数量宏 | 数组 | 实际可寻址范围 | 步进单位 |
|---|---|---|---|---|---|---|
| 线圈 | 0x | `S_COIL_START = 1` | `S_COIL_NCOILS = 64` | `ucSCoilBuf[64/8+2]` | **1 ~ 64** | 1 位 |
| 离散输入 | 1x | `S_DISCRETE_INPUT_START = 1` | `S_DISCRETE_INPUT_NDISCRETES = 16` | `ucSDiscInBuf[16/8+2]` | **1 ~ 16** | 1 位 |
| 输入寄存器 | 3x | `S_REG_INPUT_START = 1` | `S_REG_INPUT_NREGS = 125` | `usSRegInBuf[125]` | **1 ~ 125** | 16 位 |
| 保持寄存器 | 4x | `S_REG_HOLDING_START = 1` | `S_REG_HOLDING_NREGS = 125` | `usSRegHoldBuf[125]` | **1 ~ 125** | 16 位 |

**地址链三环必须成对**（最容易整体偏移的坑）：

```
主站发 0x0000 → 功能码层 usAddress++ → 变 1 → 回调层不减 → 索引 = 1 - START(1) = 0 ?
主站发 0x0005 → 功能码层 usAddress++ → 变 6 → 回调层不减 → 索引 = 6 - START(1) = 5 ?
```

结论：**功能码层 `++`，回调层用 `usAddress - START` 换算下标，绝不能再 `--`。**

位缓冲区尺寸为什么是 `N/8 + 2`：`xMBUtilGetBits` / `xMBUtilSetBits` 内部固定读写相邻两个字节（16 位窗口），末尾必须留 2 字节 padding，否则越界。

---

## 五、`mb.c` 查表原文（顺序 ≠ 功能码顺序）

```c
static xMBFunctionHandler xFuncHandlers[MB_FUNC_HANDLERS_MAX] = {
    { MB_FUNC_OTHER_REPORT_SLAVEID,        eMBFuncReportSlaveID },                /* 17 */
    { MB_FUNC_READ_INPUT_REGISTER,         eMBFuncReadInputRegister },            /* 04 */
    { MB_FUNC_READ_HOLDING_REGISTER,       eMBFuncReadHoldingRegister },          /* 03 */
    { MB_FUNC_WRITE_MULTIPLE_REGISTERS,    eMBFuncWriteMultipleHoldingRegister }, /* 16 */
    { MB_FUNC_WRITE_REGISTER,              eMBFuncWriteHoldingRegister },         /* 06 */
    { MB_FUNC_READWRITE_MULTIPLE_REGISTERS,eMBFuncReadWriteMultipleHoldingRegister }, /* 23 */
    { MB_FUNC_READ_COILS,                  eMBFuncReadCoils },                    /* 01 */
    { MB_FUNC_WRITE_SINGLE_COIL,           eMBFuncWriteCoil },                    /* 05 */
    { MB_FUNC_WRITE_MULTIPLE_COILS,        eMBFuncWriteMultipleCoils },           /* 15 */
    { MB_FUNC_READ_DISCRETE_INPUTS,        eMBFuncReadDiscreteInputs },           /* 02 */
};
```

查表是**线性扫描 + 值比对**（拿 `pucFrame[0]` 去比 `ucFunctionCode`），不是下标索引，所以顺序无所谓。
`MB_FUNC_HANDLERS_MAX = 16`，现在用了 10 个，剩 6 个空位可用 `eMBRegisterCB` 注册自定义功能码。

---

## 六、抓包三步法

**第 1 步：读 MBAP 的 Length（偏移 4~5）**

```
Length = 1 + PDU长度
总帧字节 = Length + 6
```

**第 2 步：跳到偏移 7 = PDU[0] = 功能码**

```
偏移:  0    1    2    3    4    5    6   | 7   8     9   ...
内容: TID  TID  PID  PID  Len  Len  UID | FC  addrH addrL ...
```

**第 3 步：查本卡第一节，确定处理函数与回调**

---

## 七、异常码归因表

响应若为 `PDU[0] & 0x80 != 0`，则为异常帧，`PDU[1]` 是异常码。

| 异常码 | 宏 | 产生位置 |
|---|---|---|
| `0x01` | `MB_EX_ILLEGAL_FUNCTION` | `mb.c` 的 `eMBPoll` 查表未命中 |
| `0x02` | `MB_EX_ILLEGAL_DATA_ADDRESS` | 回调返回 `MB_ENOREG`（地址越界） |
| `0x03` | `MB_EX_ILLEGAL_DATA_VALUE` | 数量 / 长度 / 字节数不自洽 |
| `0x04` | `MB_EX_SLAVE_DEVICE_FAILURE` | 回调返回 `MB_EIO` |
| `0x06` | `MB_EX_SLAVE_BUSY` | 回调返回 `MB_ETIMEDOUT` |

---

## 八、10 个功能码 → 4 个回调（收敛关系）

```
FC01 读线圈   ─┐
FC05 写单线圈  ─┼─→ eMBRegCoilsCB(buf, addr, n, eMode)     ← 0x 区
FC15 写多线圈  ─┘

FC02 读离散输入 ───→ eMBRegDiscreteCB(buf, addr, n)        ← 1x 区（无 eMode）

FC03 读保持    ─┐
FC06 写单个    ─┼─→ eMBRegHoldingCB(buf, addr, n, eMode)   ← 4x 区
FC16 写多个    ─┤
FC23 读写      ─┘（调两次：先 WRITE 再 READ）

FC04 读输入寄存器 ─→ eMBRegInputCB(buf, addr, n)           ← 3x 区（无 eMode）

FC17 报告ID    ────→ 无回调，直接 memcpy 静态数组
```

**骨架：10 个功能码，最终只落到 4 个回调 + 1 个静态串。**
可写区（0x / 4x）的回调带 `eMode`，只读区（1x / 3x）的不带 —— 结构必然，不是省事。

---

## 九、读类 vs 写类骨架对比（FC02 ? FC15）

| 维度 | FC02 读离散输入 | FC15 写多线圈 |
|---|---|---|
| 数据区 | 1x（只读） | 0x（可读写） |
| 方向 | 协议栈 → 主站 | 主站 → 用户存储 |
| 请求长度校验 | 死：`== 5` | 活：`>= 6`，再精确自证 |
| 响应长度 | 变长 `1+1+ceil(n/8)` | 定长 `5`（`BYTECNT_OFF` 截断） |
| 校验层次 | 入口一次 | 入口 + 三重（数量 / 字节数 / 帧长） |
| 数量上限 | `0x07D0` = 2000 | `0x07B0` = 1968 |
| 字节数用途 | **算出来写进响应**（生产） | **算出来校验主站**（审计） |
| 回调 | `eMBRegDiscreteCB` 3 参 | `eMBRegCoilsCB` 4 参 |
| 缓冲区语义 | 出口（回调写入） | 入口（回调读出） |

口诀：

> **读：短的进，长的出，回调往里灌。**
> **写：长的进，短的出，回调往外掏。**
> **长度：读一次卡死，写三重对账。**
> **参数：只读 3 个，读写 4 个（差一个 eMode）。**

---

## 十、已知瑕疵与处理状态

| 位置 | 现象 | 影响 | 状态 |
|---|---|---|---|
| `mbfuncinput.c` FC04 | `usRegCount < 0x7D` → 最多 124 | 第 125 个被拒 | 未修 |
| `mbfunccoils.c` FC01 | `usCoilCount < 0x07D0` → 最多 1999 | 第 2000 个被拒 | 未修 |
| `mbfuncdisc.c` FC02 | 守卫写成 `MB_FUNC_READ_COILS_ENABLED` | 关线圈时 FC02 一起消失 | 未修（潜伏） |
| `mbfuncother.c` FC17 | `eMBSetSlaveID` 无人调用 | 响应 PDU 只有 `11`，无 ID 内容 | **已修**：`mb.c` 的 `eMBEnable` 内新增调用 |
| FC02/04/05/15 | 无诊断打点 | 诊断计数 ≠ 全量错误 | 未补 |

FC17 修复后的验证方法（Modbus Poll 发 `00 01 00 00 00 02 01 11`）：

```
改之前：响应 Length = 2，PDU = [11]
改之后：响应 Length = 4，PDU = [11 01 FF]
```

`Length` 从 2 变 4，就是 `eMBSetSlaveID` 生效的证据。

---

## 十一、一句话记忆锚点

> **功能码 = 报文 PDU 第 1 字节的值（十进制叫，十六进制看）。**
> **读：短进长出；写：长进短出；FC23 进出都长。**
> **10 个码 → 4 个回调；可写的带 eMode，只读的不带。**
> **地址：功能码层 `++`，回调层 `- START`，一次都不能多。**