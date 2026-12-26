# Modbus 从站功能码全景对照卡（详解版）

> 适用工程：FreeRTOS_modbus_TCP（FreeModbus 1.6，`MB_RTU_ENABLED = 0`、`MB_TCP_ENABLED = 1`）
> 用途：抓包对号、代码定位、异常码归因、实测验证、优化清单
> 全文所有数值均按本工程当前实际代码推导，可直接抄进 Modbus Poll 复现

---

## 目录

| 章 | 标题 | 什么时候看它 |
|---|---|---|
| 0 | 症状 → 章节 快速导航 | 手上有一帧报文 / 一个现象，不知道从哪查 |
| 1 | 全链路 7 步 | 想搞清一帧从网口到缓冲区到底走了哪些函数 |
| 2 | MBAP 头逐字节详解 | 抓包看不懂前 7 个字节 / Length 算不对 |
| 3 | 主表：10 个功能码一站到底 | 查「这个 FC 用哪个宏、哪个函数、哪个缓冲区」 |
| 4 | 报文形状表 | 判断请求长度对不对、数量上限是多少 |
| 5 | 8 个功能码逐行拆解 | 想彻底吃透某一个功能码的变量与指针 |
| 6 | 位操作数学（16 位窗口） | 线圈/离散输入为什么缓冲区要 `N/8+2` |
| 7 | 缓冲区内存布局 + 初始值位展开 | 想预知「读出来应该是多少」 |
| 8 | 地址映射链（4 区 × 4 步） | 主站地址和数组下标对不上 |
| 9 | 诊断打点矩阵 | 想知道错误被记到哪个 4xxxx 寄存器 |
| 10 | 异常码 → 触发点 → 主站表现 | 主站报 01/02/03/04 时定位到具体分支 |
| 11 | 实测用例集（可直接抄） | 烧进去后逐条验证 |
| 12 | 已知瑕疵与修复状态 | 知道自己改了什么、还剩什么 |
| 13 | 优化建议清单（按优先级） | 想继续加固 |
| 14 | 记忆锚点 | 收尾背诵 |

---

## 0. 症状 → 章节 快速导航

| 现象 | 先看 | 大概率原因 |
|---|---|---|
| 主站发 FC03 收到异常码 `0x02` | 第 10 章 + 第 8 章 | 主站地址超范围（本工程只认 0x0000~0x007C） |
| 主站发 FC16 收到异常码 `0x03` | 第 10 章 + 5.4 | 字节数 ≠ 2×数量，或帧长 ≠ 6+字节数（本次新增校验） |
| 主站收到空响应 / 超时 | 第 2 章 | 功能码没注册（查表返回 NULL）或 MBAP Length 错 |
| 读线圈读出来全是 0 | 第 6、7 章 | 位偏移算错，或 `N/8+2` 被改成 `N/8+1` |
| FC17 响应只有 `11` 没有后续 | 5.6 | `eMBSetSlaveID` 没调用（本次已修） |
| 读 125 个输入寄存器被拒 | 12 章瑕疵① | FC04 用了 `< 0x7D` |
| 关掉线圈功能后 FC02 一起失效 | 12 章瑕疵② | FC02 守卫宏抄成了 `MB_FUNC_READ_COILS_ENABLED` |

---

## 1. 全链路 7 步（一帧的完整生命）

以「主站读 2 个保持寄存器」为例，一帧要穿过 7 个函数：

| 步 | 位置 | 做什么 | 关键动作 |
|---|---|---|---|
| ① 收 | [porttcp.c](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/midwares/FreeModbus/modbus/tcp/porttcp.c) | TCP 收到原始字节，切帧（本次已把非法帧门槛从 `< 7` 提到 `< 8`） | 把整帧塞进 `ucTCPFrame`，长度写进 `usTCPFrameLen` |
| ② 验 + 平移 | [eMBTCPReceive](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/midwares/FreeModbus/modbus/tcp/mbtcp.c) | 校验 PID==0；**指针 +7**、**长度 ?7**；填伪站号 `1` | `*ppucFrame = &pucMBTCPFrame[MB_TCP_FUNC]` |
| ③ 调度 | [eMBPoll](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/midwares/FreeModbus/modbus/mb.c) | 站号过滤 → 功能码查表 → 调处理函数 → 发响应 | 查表前预设 `eException = MB_EX_ILLEGAL_FUNCTION` |
| ④ 解析 | `eMBFuncReadHoldingRegister` | 按 PDU 偏移取地址/数量，`usRegAddress++` 转 1 基 | `MB_PDU_FUNC_READ_ADDR_OFF`=1、`REGCNT_OFF`=3 |
| ⑤ 回调 | [eMBRegHoldingCB](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/app/app_modubs/user_mb_app.c) | 边界检查 → 逐寄存器拷进 PDU | `usAddress` 已是 1 基，**不再 `--`** |
| ⑥ 回填 | 回到 ④ | `pucFrameCur = &pucFrame[MB_PDU_FUNC_OFF]` 重建响应头 | 覆盖原请求，`*usLen` 重新计数 |
| ⑦ 发 | [eMBTCPSend](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/midwares/FreeModbus/modbus/tcp/mbtcp.c) | **指针 ?7** 回到帧首，只重写 Length（+1 含 UID） | TID/PID/UID **不重写**，靠同一块缓冲区天然回显 |

> **关键理解**：第 ⑥ 步「回填」之所以敢覆盖请求，是因为**收发共用同一块 `ucTCPFrame`**。
> 也正因为共用，`eMBTCPSend` 才能不回写 TID —— 主站的 TID 一直躺在缓冲区前 2 字节里。

---

## 2. MBAP 头逐字节详解

### 2.1 7 个字节分别是什么

| 偏移 | 字段 | 长度 | 含义 | 谁写 | 谁校验 |
|---|---|---|---|---|---|
| 0~1 | **TID** 事务标识符 | 2 | 主站每次请求自增的「流水号」，用于把响应和请求配对 | 主站 | **从站不校验**（工程里 `DIAG_TID_MISMATCH` 计数器预留未用） |
| 2~3 | **PID** 协议标识符 | 2 | 恒为 `0x0000` 表示「这是 Modbus 协议」 | 主站 | 从站校验，非 0 直接丢弃（`eMBTCPReceive`） |
| 4~5 | **Length** 长度 | 2 | **本字段之后**还有多少字节 = `1(UID) + PDU长度` | 主站（请求）/ 从站（响应） | 从站靠它切帧，响应靠它告诉主站读多少 |
| 6 | **UID** 单元标识符 | 1 | 目标从站地址（TCP 下语义弱化） | 主站 | TCP 下被**强制覆盖**为伪地址 `1` |

### 2.2 Length 的两次换算（最容易错的地方）

```
接收侧（eMBTCPReceive）：
    PDU长度 = 整帧长度 ? 7            ← 因为要跳过整个 MBAP 头

发送侧（eMBTCPSend）：
    响应Length字段 = PDU长度 + 1       ← 因为 Length 的语义包含 UID 这一字节
    实际发出的整帧长度 = PDU长度 + 7
```

举例：PDU 长度 5（FC03 读 2 个寄存器）
- 请求 Length = 5 + 1 = `0x0006`，整帧 = 12 字节
- 响应 PDU 长度 7（`03 04` + 4 字节数据），Length = 8 → `0x0008`，整帧 = 14 字节

> **为什么不是 +7**：Length 的官方定义是「从 Length 字段**之后**开始计数」，也就是从 UID 算起，所以只加 1（UID），不是加 7。这就是 `eMBTCPSend` 里 `usLength + 1` 的出处，也是很多人写裸 TCP Modbus 时最容易写成 `usLength + 7` 的地方。

### 2.3 TCP vs RTU 的传输层差异（只在这 3 处不同）

| 维度 | TCP | RTU |
|---|---|---|
| 帧定界 | MBAP 的 Length 字段 | 3.5 字符静默间隔 |
| 站号 | MBAP 的 UID（被覆盖为 1，过滤恒真） | 帧首字节真实站号，参与过滤 |
| 校验 | TCP/IP 自带 | CRC16 追加在帧尾 |
| **功能码层 / 回调层** | **完全相同** | **完全相同** |

> 结论：第 3~12 章所有内容 100% 通用，改动 RTU 也一样生效。

---

## 3. 主表：10 个功能码一站到底

| FC（十进制） | 帧字节 | mbproto.h 宏 | 处理函数（所在文件） | 回调函数 | 回调参数 | 数据区 | 用户缓冲区 | 读/写 |
|---|---|---|---|---|---|---|---|---|
| **01** | `0x01` | `MB_FUNC_READ_COILS` | `eMBFuncReadCoils`（mbfunccoils.c） | `eMBRegCoilsCB` | 4（`MB_REG_READ`） | 0x 线圈 | `ucSCoilBuf[10]` | 读 |
| **02** | `0x02` | `MB_FUNC_READ_DISCRETE_INPUTS` | `eMBFuncReadDiscreteInputs`（mbfuncdisc.c） | `eMBRegDiscreteCB` | 3 | 1x 离散输入 | `ucSDiscInBuf[4]` | 读 |
| **03** | `0x03` | `MB_FUNC_READ_HOLDING_REGISTER` | `eMBFuncReadHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（`MB_REG_READ`） | 4x 保持寄存器 | `usSRegHoldBuf[125]` | 读 |
| **04** | `0x04` | `MB_FUNC_READ_INPUT_REGISTER` | `eMBFuncReadInputRegister`（mbfuncinput.c） | `eMBRegInputCB` | 3 | 3x 输入寄存器 | `usSRegInBuf[125]` | 读 |
| **05** | `0x05` | `MB_FUNC_WRITE_SINGLE_COIL` | `eMBFuncWriteCoil`（mbfunccoils.c） | `eMBRegCoilsCB` | 4（`MB_REG_WRITE`） | 0x 线圈 | `ucSCoilBuf` | 写 |
| **06** | `0x06` | `MB_FUNC_WRITE_REGISTER` | `eMBFuncWriteHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（`MB_REG_WRITE`） | 4x 保持寄存器 | `usSRegHoldBuf` | 写 |
| **15** | `0x0F` | `MB_FUNC_WRITE_MULTIPLE_COILS` | `eMBFuncWriteMultipleCoils`（mbfunccoils.c） | `eMBRegCoilsCB` | 4（`MB_REG_WRITE`） | 0x 线圈 | `ucSCoilBuf` | 写 |
| **16** | `0x10` | `MB_FUNC_WRITE_MULTIPLE_REGISTERS` | `eMBFuncWriteMultipleHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（`MB_REG_WRITE`） | 4x 保持寄存器 | `usSRegHoldBuf` | 写 |
| **17** | `0x11` | `MB_FUNC_OTHER_REPORT_SLAVEID` | `eMBFuncReportSlaveID`（mbfuncother.c） | **无** | **无** | 静态串 | `ucMBSlaveID[32]` | 只读静态 |
| **23** | `0x17` | `MB_FUNC_READWRITE_MULTIPLE_REGISTERS` | `eMBFuncReadWriteMultipleHoldingRegister`（mbfuncholding.c） | `eMBRegHoldingCB` | 4（**两次**：先 W 后 R） | 4x 保持寄存器 | `usSRegHoldBuf` | 读写 |

> **10 → 4 收敛**：10 个功能码只落到 4 个回调，因为 Modbus 只定义了 4 个数据区。
> 线圈和离散输入共用「位」思路但**是两套缓冲区、两个回调**；三个寄存器功能码共用 `eMBRegHoldingCB`。

---

## 4. 报文形状表

| FC | 请求 PDU 结构 | 请求 PDU 最小长度 | 数量上限（代码写法 → 实际值） | 响应 PDU 结构 | 响应长度 |
|---|---|---|---|---|---|
| 01 | `01 地址(2) 数量(2)` | 5 | `usCoilCount < 0x07D0` → **1999** | `01 字节数(1) 数据(n)` | 2 + n |
| 02 | `02 地址(2) 数量(2)` | 5 | `usDiscreteCnt < 0x07D0` → **1999** | `02 字节数(1) 数据(n)` | 2 + n |
| 03 | `03 地址(2) 数量(2)` | 5 | `usRegCount <= 0x007D` → **125** | `03 字节数(1) 数据(2n)` | 2 + 2n |
| 04 | `04 地址(2) 数量(2)` | 5 | `usRegCount < 0x007D` → **124** ? | `04 字节数(1) 数据(2n)` | 2 + 2n |
| 05 | `05 地址(2) 值(2)` | 5 | 固定 1 个 | `05 地址(2) 值(2)` 原样回 | 5 |
| 06 | `06 地址(2) 值(2)` | 5 | 固定 1 个 | `06 地址(2) 值(2)` 原样回 | 5 |
| 15 | `0F 地址(2) 数量(2) 字节数(1) 数据(n)` | 6 | `usCoilCount <= 0x07B0` → **1968** | `0F 地址(2) 数量(2)` | 5 |
| 16 | `10 地址(2) 数量(2) 字节数(1) 数据(2n)` | 6 | `usRegCount <= 0x0078` → **120** | `10 地址(2) 数量(2)` | 5 |
| 17 | `11` | 2 | — | `11 从站ID 运行标志 附加数据` | 2 + 附加长度 |
| 23 | `17 读地址(2) 读数量(2) 写地址(2) 写数量(2) 字节数(1) 数据(2m)` | 10 | 读 ≤ **125**、写 ≤ **121** | `17 字节数(1) 数据(2n)` | 2 + 2n |

> **上限依据**：`MB_PDU_SIZE_MAX = 253`。写类功能码响应里只回地址+数量（5 字节），所以上限由**请求**长度反推；
> 读类功能码响应里要装数据，所以上限由**响应**长度反推。这也是 FC16 只有 120、FC23 只有 121 的原因 —— 它们还要给地址/数量字段留位置。

> ? 注意 FC15 的响应长度是 **5**，实现方式是把 `*usLen` **直接截断**到 `MB_PDU_FUNC_WRITE_MUL_BYTECNT_OFF`（= `MB_PDU_DATA_OFF + 4` = 5），
> 也就是说响应**复用请求缓冲区的前 5 个字节**，后面的数据区被丢弃但不清零 —— 发送时只发前 5 字节，无副作用。

---

## 5. 8 个功能码逐行拆解

### 5.1 FC01 读线圈 / FC02 读离散输入（位读，骨架完全相同）

| 步骤 | FC01（mbfunccoils.c） | FC02（mbfuncdisc.c） | 差异 |
|---|---|---|---|
| 长度检查 | `*usLen >= (MB_PDU_FUNC_READ_SIZE + MB_PDU_SIZE_MIN)` = 5 | 同 | 无 |
| 取地址 | `pucFrame[1]<<8 \| pucFrame[2]`，然后 `usRegAddress++` | 同 | 无 |
| 取数量 | `pucFrame[3]<<8 \| pucFrame[4]` | 同 | 无 |
| 数量上限 | `< 0x07D0` | `< 0x07D0` | 无 |
| 字节数 | `ucNBytes = usCoilCount / 8`，余数非 0 再 +1 | 同 | 无 |
| 回调 | `eMBRegCoilsCB(pucFrameCur, usRegAddress, usCoilCount, MB_REG_READ)` | `eMBRegDiscreteCB(pucFrameCur, usRegAddress, usDiscreteCnt)` | **FC02 少一个 `eMode`** |
| 回填 | `*pucFrameCur = FC`、`+1 = ucNBytes`、`*usLen = 2 + ucNBytes` | 同 | 无 |

**为什么 FC02 没有 `eMode`**：`eMode` 只用于区分「这次回调是读还是写」。离散输入是**物理只读**区，永远只有读，不存在歧义 → 参数天然可以省掉。
反过来，线圈区既可读又可写，同一个 `eMBRegCoilsCB` 被 FC01/FC05/FC15 三种语义调用，必须靠 `eMode` 分叉。

> 所以「回调少一个参数」不是作者偷懒，是**数据区能力决定的接口形状**。

### 5.2 FC03 读保持寄存器 / FC04 读输入寄存器（寄存器读）

| 步骤 | FC03（mbfuncholding.c） | FC04（mbfuncinput.c） | 差异 |
|---|---|---|---|
| 长度检查 | `>= 5` | `>= 5` | 无 |
| 地址 | `usRegAddress++` | 同 | 无 |
| 数量上限 | `<= 0x007D`（125） | `< 0x007D`（**124**）? | **FC04 少 1 个** |
| 回调 | `eMBRegHoldingCB(..., MB_REG_READ)` | `eMBRegInputCB(pucFrameCur, usRegAddress, usRegCount)` | **FC04 少 `eMode`** |
| 响应 | `*usLen = 2 + 2*usRegCount` | 同 | 无 |

**变量游标图（FC03）**：

```
pucFrame  →  [0]=03  [1..2]=地址  [3..4]=数量        ← 请求
             ↓ 回调把数据写到 pucFrame[2] 开始
pucFrame  →  [0]=03  [1]=字节数  [2..]=数据           ← 响应（原地覆盖）
```

回调写指针 `pucFrameCur` 的初值是 `&pucFrame[MB_PDU_DATA_OFF + 1]`，即 **字节 2**；
处理函数在回调**之前**就把 `*pucFrameCur++` 写掉了 2 个字节（FC + 字节数），所以回调落点是字节 2。

### 5.3 FC05 写单个线圈 / FC06 写单个寄存器（单写）

| 步骤 | FC05（mbfunccoils.c） | FC06（mbfuncholding.c） |
|---|---|---|
| 长度检查 | `>= 5` | `>= 5` |
| 地址 | `usCoilAddress++` | `usRegAddress++` |
| 值合法性 | 只接受 `0xFF00`（ON）或 `0x0000`（OFF），其他 → `MB_EX_ILLEGAL_DATA_VALUE` | 任意 16 位值均合法 |
| 回调 | `eMBRegCoilsCB(&pucFrame[1], usCoilAddress, 1, MB_REG_WRITE)` | `eMBRegHoldingCB(&pucFrame[3], usRegAddress, 1, MB_REG_WRITE)` |
| 响应 | **不动 `*usLen`**，直接把请求原样发回 | 同 |

> **FC05 的值为什么只有两个合法值**：线圈只有 0/1 两种状态，协议规定用 `0xFF00`/`0x0000` 表示，是为了让主站不可能写出「中间态」。
> **FC06 为什么不校验值**：保持寄存器本来就是 16 位通用数值，任何值都合法。
> **响应为什么不用重建**：单写功能的响应 == 请求（原样回显），所以代码里一个字节都没改，`*usLen` 保持 5。这就是「写类请求变长、响应定长」里最省事的一档。

### 5.4 FC15 写多个线圈 / FC16 写多个寄存器（多写，三重校验）

FC16 的校验条件（本次已加固）：

```c
if ( (usRegCount >= 1) && (usRegCount <= 0x0078) &&
     (ucRegByteCount == 2 * usRegCount) &&          /* ① 字节数与数量自洽 */
     (*usLen == MB_PDU_FUNC_WRITE_MUL_VALUES_OFF + ucRegByteCount) ) /* ② 帧长与字节数自洽 ← 新增 */
```

三重校验的作用：

| 校验 | 拦截什么攻击/误用 | 不加会怎样 |
|---|---|---|
| ① `ucRegByteCount == 2 * usRegCount` | 数量写 2 但字节数写 4、只给 2 字节数据 | 回调按 2 个寄存器（4 字节）读，**读越界 2 字节脏数据**并写进寄存器 |
| ② `*usLen == 6 + ucRegByteCount` | 字节数写 4 但只给 2 字节 | 同上，越界读 |
| ③ `usRegCount <= 0x0078` | 数量超大导致响应/请求超 253 | 缓冲区越界 |

> 注意 ① 与 ② 不能互相替代：① 保证「数量 ? 字节数」自洽，② 保证「字节数 ? 实际帧长」自洽。
> 只要缺一环，攻击者就能用「两个字段都自洽但帧长不够」构造越界读。

FC15 的校验是 `*usLen > (MB_PDU_FUNC_WRITE_SIZE + MB_PDU_SIZE_MIN)`（即 ≥6）+ `ucCoilCount <= 0x07B0` + `ucByteCount == (ucCoilCount + 7)/8`。
> 位类的字节数公式是 `(n+7)/8`（向上取整），寄存器类是 `2n`（严格倍数）—— 这是两类功能码唯一的「公式差异」。

### 5.5 FC23 读写多个保持寄存器（唯一双回调功能码）

一次请求里包含**两段**地址：

```
pucFrame: [0]=17 [1..2]读地址 [3..4]读数量 [5..6]写地址 [7..8]写数量 [9]字节数 [10..]写数据
```

执行顺序（**先写后读**，这是协议规定的语义，不是实现选择）：

| 步 | 动作 | 回调 | `eMode` |
|---|---|---|---|
| 1 | 先执行写 | `eMBRegHoldingCB(&pucFrame[10], 写地址, 写数量, MB_REG_WRITE)` | `MB_REG_WRITE` |
| 2 | 写成功才继续 | 失败 → `prveMBError2Exception` 转异常码 | — |
| 3 | 重建响应头 | `pucFrameCur = &pucFrame[0]`，写 `17`、`字节数=2n` | — |
| 4 | 再执行读 | `eMBRegHoldingCB(pucFrameCur, 读地址, 读数量, MB_REG_READ)` | `MB_REG_READ` |
| 5 | 读成功才计长 | `*usLen += 2 * usRegReadCount` | — |

> **先写后读的意义**：主站可以用一条报文实现「先改控制字、立刻读回状态」的原子语义（对从站而言是同一帧内完成）。
> **两处 `if (eRegStatus == MB_ENOERR)` 是嵌套关系，不是 if/else 关系** —— 第一处判「写是否成功」，第二处判「读是否成功」。
> 写成 `if/else` 会漏掉「写成功但读失败」这一格，导致返回 `MB_EX_NONE` 但数据区是脏的。

### 5.6 FC17 报告从站 ID（不碰任何用户缓冲区）

| 项 | 内容 |
|---|---|
| 请求 | 只有功能码字节 `11`，无参数 |
| 数据来源 | 静态数组 `ucMBSlaveID[32]` + 长度 `usMBSlaveIDLen`，由 `eMBSetSlaveID` 预置 |
| 实现 | `memcpy(&pucFrame[MB_PDU_DATA_OFF], ucMBSlaveID, usMBSlaveIDLen)`；`*usLen = 1 + usMBSlaveIDLen` |
| 回调 | **无** —— 没有任何用户数据参与 |

**本次修复**：`eMBSetSlaveID` 此前**全工程无调用**，导致 `usMBSlaveIDLen = 0`，响应只有 `11` 一个字节（Length=2）。
现在在 [eMBEnable](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/midwares/FreeModbus/modbus/mb.c) 里、`pvMBFrameStartCur()` 之前加了带守卫的调用：

```c
#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED > 0
    eMBSetSlaveID(ucMBAddress, TRUE, NULL, 0);
#endif
```

- 用 `ucMBAddress` 而非硬编码：TCP 下它是伪地址 `1`，RTU 下是真实站号，自动跟随模式；
- 放在 `if (eMBState == STATE_DISABLED)` 分支内：状态非法时不产生副作用；
- 放在 `vTaskStartScheduler()` 之前：单任务上下文，`usMBSlaveIDLen` 无并发风险；
- 响应从 `Length=2` 变成 `Length=4`，内容 `11 01 FF`（ID=1、RunIndicatorStatus=0xFF=ON）。

---

## 6. 位操作数学（16 位窗口）

### 6.1 `xMBUtilGetBits` / `xMBUtilSetBits` 到底怎么干活的

两个函数都是同一个套路 —— **把相邻两个字节拼成一个 16 位窗口，然后在窗口里挪**：

```c
usByteOffset = usBitOffset / 8;          /* 起点落在第几个字节 */
usNPreBits   = usBitOffset % 8;          /* 该字节里前面有几位要跳过 */
usWordBuf    = buf[usByteOffset] | (buf[usByteOffset + 1] << 8);   /* ← 关键：一次读两个字节 */
usWordBuf   >>= usNPreBits;              /* 把前面的位丢掉 */
usWordBuf   &= (1 << ucNBits) - 1;       /* 只留需要的位 */
```

**为什么要读两个字节**：因为 `usNPreBits` 可能不是 0，取 8 位时窗口会跨越字节边界。
例如偏移 3、取 8 位 → 需要 `buf[0]` 的 bit3~7 和 `buf[1]` 的 bit0~2，共 8 位，横跨两个字节。

### 6.2 由此推出缓冲区尺寸公式 `N/8 + 2`

| 场景 | 需要访问的最大下标 | 说明 |
|---|---|---|
| 读最后 1 位（N?1） | `(N-1)/8` 和 `(N-1)/8 + 1` | 窗口永远要 +1 那一字节 |
| N=64（本工程线圈） | `63/8 = 7` 和 **8** | 所以 `ucSCoilBuf` 至少要 9 字节，本工程取 10（`64/8+2`） |
| N=16（本工程离散输入） | `15/8 = 1` 和 **2** | 所以 `ucSDiscInBuf` 至少要 3 字节，本工程取 4（`16/8+2`） |

> 这就是 `ucSCoilBuf[S_COIL_NCOILS / 8 + 2]` 里那个 `+2` 的来历 —— **不是拍脑袋留余量，是 16 位窗口的硬需求**。
> 少这 2 个字节，读最后几位时会越界读相邻内存，表现为「偶发读到随机值」。

### 6.3 回调里那个「移位掩码」在干什么

```c
pucRegBuffer--;                          /* 退回最后一个数据字节 */
usNDiscrete = usNDiscrete % 8;           /* 最后一个字节里有几位是有效的 */
*pucRegBuffer = *pucRegBuffer << (8 - usNDiscrete);
*pucRegBuffer = *pucRegBuffer >> (8 - usNDiscrete);
```

目的：把最后一个数据字节的**高位垃圾清零**（因为窗口取满 8 位，尾部会带出不属于本请求的位）。
当 `usNDiscrete % 8 == 0` 时移位量是 8 —— 由于 `UCHAR` 在表达式里被提升为 `int`，`<<8` 再 `>>8` 是恒等变换，不会清零，**这一步是安全的**（不是 UB）。

---

## 7. 缓冲区内存布局 + 初始值位展开

### 7.1 定义（[user_mb_app.c](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/app/app_modubs/user_mb_app.c)）

```c
UCHAR  ucSCoilBuf[S_COIL_NCOILS / 8 + 2]                 = {0xAA, 0x55, 0x10, 0x09, 0x07, 0, 0, 0};
UCHAR  ucSDiscInBuf[S_DISCRETE_INPUT_NDISCRETES / 8 + 2]  = {0xA5, 0x5A, 0x90, 0x09};
USHORT usSRegInBuf[S_REG_INPUT_NREGS]                    = {0x0101, 0x0203, 0x0305, 0x0007, 0x0009, 0x0011, 0x0013};
USHORT usSRegHoldBuf[S_REG_HOLDING_NREGS]                = {0x0001, 0x0003, 0x0005, 0x0007, 0x0009, 0x0011, 0x0013};
```

> 线圈/离散输入用 `#if N % 8` 分两支：能被 8 整除时走 `#else`，尺寸 `N/8 + 2`，初始化列表恰好 `N/8` 个值（其余自动 0）。

### 7.2 `ucSCoilBuf` 初始值逐位展开（主站读出来就是这个）

| 缓冲区字节 | 十六进制 | 二进制（bit7…bit0） | 对应线圈（1 基，LSB 在前） |
|---|---|---|---|
| buf[0] | `0xAA` | `1010 1010` | 1~8 = `0,1,0,1,0,1,0,1` |
| buf[1] | `0x55` | `0101 0101` | 9~16 = `1,0,1,0,1,0,1,0` |
| buf[2] | `0x10` | `0001 0000` | 17~24 = `0,0,0,0,1,0,0,0` → **21 = 1** |
| buf[3] | `0x09` | `0000 1001` | 25~32 = `1,0,0,1,0,0,0,0` → **25、28 = 1** |
| buf[4] | `0x07` | `0000 0111` | 33~40 = `1,1,1,0,0,0,0,0` → **33、34、35 = 1** |
| buf[5..7] | `0x00` | — | 41~64 = 全 0 |
| buf[8..9] | 未初始化（0） | — | 仅作为 16 位窗口的 padding，不对外可见 |

**推论（可直接拿 Modbus Poll 验）**：
- 读线圈 1~8（地址 0，数量 8）→ 响应数据 `AA`
- 读线圈 9~16（地址 8，数量 8）→ 响应数据 `55`
- 读线圈 1~16（地址 0，数量 16）→ 响应数据 `AA 55`
- 读线圈 21（地址 20，数量 1）→ 响应数据 `01`

### 7.3 `ucSDiscInBuf` 初始值逐位展开

| 字节 | 十六进制 | 二进制 | 离散输入（1 基） |
|---|---|---|---|
| buf[0] | `0xA5` | `1010 0101` | 1~8 = `1,0,1,0,0,1,0,1` → **1、3、6、8 = 1** |
| buf[1] | `0x5A` | `0101 1010` | 9~16 = `0,1,0,1,1,0,1,0` → **10、12、13、15 = 1** |
| buf[2] | `0x90` | `1001 0000` | padding，不对外可见 |
| buf[3] | `0x09` | `0000 1001` | padding，不对外可见 |

### 7.4 寄存器初始值

| 下标 | 0 | 1 | 2 | 3 | 4 | 5 | 6 |
|---|---|---|---|---|---|---|---|
| 输入寄存器（主站地址 0~6） | `0101` | `0203` | `0305` | `0007` | `0009` | `0011` | `0013` |
| 保持寄存器（主站地址 0~6） | `0001` | `0003` | `0005` | `0007` | `0009` | `0011` | `0013` |

> 下标 7~124 全 0；下标 99~106 是**诊断区**（见第 9 章），主站读 40100 起会看到计数器而不是业务数据 —— 这是设计如此。

---

## 8. 地址映射链（4 区 × 4 步）

### 8.1 四步链

```
主站地址（0 基）→ 功能码层 +1 → 回调层比较 → 数组下标 / 位偏移
```

| 步 | 线圈 | 离散输入 | 保持寄存器 | 输入寄存器 |
|---|---|---|---|---|
| ① 主站给的地址 | `0x0000`~`0x003F` | `0x0000`~`0x000F` | `0x0000`~`0x007C` | `0x0000`~`0x007C` |
| ② 功能码层 `usAddress++` | `1`~`64` | `1`~`16` | `1`~`125` | `1`~`125` |
| ③ 回调边界宏 | `S_COIL_START=1`、`NCOILS=64` | `S_DISCRETE_INPUT_START=1`、`NDISCRETES=16` | `S_REG_HOLDING_START=1`、`NREGS=125` | `S_REG_INPUT_START=1`、`NREGS=125` |
| ④ 落点公式 | `(usAddress-1)/8`、`%8` | 同 | `usAddress-1` | 同 |

**化简后的结论（记住这两行就够）**：

```
线圈 / 离散输入： 位偏移 = 主站地址        （因为 START=1 抵消了 +1）
寄存器：          数组下标 = 主站地址      （同上）
```

推导：`usAddress = 主站地址 + 1`；位偏移 = `(usAddress ? 1)` = 主站地址；数组下标 = `usAddress ? 1` = 主站地址。

### 8.2 三环一致性要求（改一处必改另外两处）

| 环 | 位置 | 内容 |
|---|---|---|
| ① | `user_mb_app.h` | `S_COIL_START` / `S_COIL_NCOILS` 等 8 个宏 |
| ② | 功能码层 | 每个功能码里的 `usAddress++` |
| ③ | 回调层 | `usAddress - usXxxStart` 的减法 |

**陷阱**：如果只删了 `usAddress++` 却没同步改 `START` 宏（或反之），整个区会**整体偏移 1 位**，表现为「读写错一位、末尾少一个、边界越界报 02」。
本工程已统一为 **1 基 + 回调不减 1**，注释里那句 `/* it already plus one in modbus function method. */` 就是这段契约的书面说明。

### 8.3 边界检查的三种写法（本工程实际状态）

| 回调 | 写法 | 是否含回绕保护 |
|---|---|---|
| `eMBRegInputCB` | `(addr >= START) && (addr + n >= addr) && (addr + n <= START + N)` | ? 有 |
| `eMBRegCoilsCB` | `(addr >= START) && (addr + n >= addr) && (addr + n <= START + N)` | ? 有 |
| `eMBRegDiscreteCB` | `(addr >= START) && (addr + n >= addr) && (addr + n <= START + N)` | ? 有 |
| `eMBRegHoldingCB` | `if ((addr + n < addr) \|\| (addr < START) \|\| (addr + n > START + N)) → ENOREG` | ? 有（反向写法） |

> `addr + n >= addr` 这一项拦的是 **16 位加法回绕**：主站给 `0xFFFF` 地址 + 大数量时 `addr + n` 会绕回小值，
> 绕过 `<= START + N` 判断进入回调 → 越界读写。这一项是本次补的，**必须有**。

---

## 9. 诊断打点矩阵

诊断区挂在 `usSRegHoldBuf[99..106]`（主站读 **40100~40107**），由 [modbus_diag.h](file:///h:/3759/李路/新建文件夹/FreeRTOSmodbusTCP001%20-%20ad7%20-%20副本/FreeRTOS_modbus_TCP/software/midwares/FreeModbus/modbus/include/modbus_diag.h) 提供 `diag_inc` / `diag_set`（内部用 `taskENTER_CRITICAL` 保证原子）。

| 下标 | 地址 | 宏 | 含义 |
|---|---|---|---|
| 99 | 40100 | `DIAG_CONN_DISCONNECT` | 断线重连次数 |
| 100 | 40101 | `DIAG_ILLEGAL_FUNC` | 非法功能码次数 |
| 101 | 40102 | `DIAG_ILLEGAL_ADDR` | 非法地址次数 |
| 102 | 40103 | `DIAG_MALFORMED_PKT` | 畸形包次数 |
| 103 | 40104 | `DIAG_TID_MISMATCH` | TID 失配次数（预留，未使用） |
| 104 | 40105 | `DIAG_LAST_ERRCODE` | 最近错误码（见下表） |
| 105/106 | 40106/40107 | `DIAG_UPTIME_L/H` | 运行秒数 |

`DIAG_LAST_ERRCODE` 编码（本工程自定义，非 Modbus 规范）：

| 值 | 含义 |
|---|---|
| `0x01` | 请求 PDU 长度不足 |
| `0x02` | 回调返回错误（地址/寄存器范围问题） |
| `0x03` | 数量/字节数/帧长自洽校验失败 |

### 9.1 当前打点覆盖情况

| 功能码 | 长度不足 | 数量/帧长非法 | 回调失败 |
|---|---|---|---|
| FC01 / FC05 / FC15 | ? 无 | ? 无 | ? 无 |
| FC02 / FC04 | ? 无 | ? 无 | ? 无 |
| FC03 | ? `MALFORMED` + `0x01` | ? `ILLEGAL_ADDR` + `0x03` | ? `MALFORMED` + `0x02` |
| FC06 | ? `MALFORMED` + `0x01` | ? `ILLEGAL_ADDR` + `0x03`（值非法） | ? `ILLEGAL_ADDR` + `0x02` |
| FC16 | ? `MALFORMED` + `0x01` | ? `MALFORMED` + `0x03` | ? `ILLEGAL_ADDR` + `0x02` |
| FC23 | ? `MALFORMED` + `0x01` | ? `MALFORMED` + `0x03` | ? `ILLEGAL_ADDR` + `0x02` |
| FC17 | ? 无 | — | — |

> ? **FC03 的「回调失败」用了 `DIAG_MALFORMED_PKT`（应为 `DIAG_ILLEGAL_ADDR`），与 FC06/16/23 不一致** —— 见第 13 章优化项 ③。
> ? **FC16 的「数量非法」用 `MALFORMED`，FC06 的同位用 `ILLEGAL_ADDR`** —— 语义上 FC16 这里更贴 `MALFORMED`，属于可接受的差异，但要在团队内统一口径。

> 另外 `diag_inc` 内含 `taskENTER_CRITICAL()`，只能在**任务上下文**调用。`eMBPoll` 由 task1 驱动，所以安全；
> 若将来把功能码层挪进中断/回调中断，会直接 `configASSERT` 死锁 —— 这条约束要记住。

---

## 10. 异常码 → 触发点 → 主站表现

| 异常码 | 含义 | 本工程产生点 | 主站看到 |
|---|---|---|---|
| `0x01` | 非法功能码 | `eMBPoll` 查表返回 `NULL`（未注册或编译时关闭） | 响应 `FC\|0x80` + `01` |
| `0x02` | 非法数据地址 | 回调返回 `MB_ENOREG` → `prveMBError2Exception` | `FC\|0x80` + `02` |
| `0x03` | 非法数据值 | 数量超上限 / 字节数不匹配 / 帧长不符 / FC05 值非 `FF00`·`0000` | `FC\|0x80` + `03` |
| `0x04` | 从站设备故障 | 回调返回其他错误码（如 `MB_EIO`） | `FC\|0x80` + `04` |
| `0x05` | 确认（处理中） | 本工程未使用 | — |
| `0x06` | 从站忙 | 回调返回 `MB_ETIMEDOUT` | `FC\|0x80` + `06` |

**异常响应的长度**：`*usLen = MB_PDU_DATA_OFF + 1 = 2`，即 `[FC|0x80][异常码]` 两字节 —— 由 `eMBPoll` 统一组装，功能码层只负责返回 `eException`。

---

## 11. 实测用例集（可直接抄进 Modbus Poll）

> 全部按 TCP 原始帧（含 MBAP 头）给出，TID 用 `00 01`，UID 用 `01`。

### 11.1 正常读

| 目的 | 发送 | 期望响应 |
|---|---|---|
| FC03 读 2 个保持寄存器（地址 0） | `00 01 00 00 00 06 01 03 00 00 00 02` | `00 01 00 00 00 08 01 03 04 00 01 00 03` |
| FC01 读 8 线圈（地址 0） | `00 01 00 00 00 06 01 01 00 00 00 08` | `00 01 00 00 00 04 01 01 01 AA` |
| FC02 读 16 离散输入（地址 0） | `00 01 00 00 00 06 01 02 00 00 00 10` | `00 01 00 00 00 06 01 02 02 A5 5A` |
| FC04 读 2 输入寄存器（地址 0） | `00 01 00 00 00 06 01 04 00 00 00 02` | `00 01 00 00 00 08 01 04 04 01 01 02 03` |
| FC17 报告从站 ID | `00 01 00 00 00 02 01 11` | `00 01 00 00 00 04 01 11 01 FF` |

### 11.2 正常写

| 目的 | 发送 | 期望响应 |
|---|---|---|
| FC06 写 1 个寄存器（地址 5 = `0x1234`） | `00 01 00 00 00 06 01 06 00 05 12 34` | 原样回显 `00 01 00 00 00 06 01 06 00 05 12 34` |
| FC05 线圈 ON（地址 2） | `00 01 00 00 00 06 01 05 00 02 FF 00` | 原样回显 |
| FC16 写 2 个寄存器（地址 0） | `00 01 00 00 00 0B 01 10 00 00 00 02 04 00 0A 00 0B` | `00 01 00 00 00 06 01 10 00 00 00 02` |
| FC15 写 8 线圈（地址 0，全 ON） | `00 01 00 00 00 08 01 0F 00 00 00 08 01 FF` | `00 01 00 00 00 06 01 0F 00 00 00 08` |

### 11.3 异常用例（验证本次加固）

| 目的 | 发送 | 期望响应 | 验证点 |
|---|---|---|---|
| FC16 字节数与数量不自洽（数量 2、字节数 4、只给 2 字节） | `00 01 00 00 00 08 01 10 00 00 00 02 04 00 0A` | `00 01 00 00 00 03 01 90 03` | 校验① |
| FC16 帧长不足（数量 2、字节数 4、一个字节都没给） | `00 01 00 00 00 06 01 10 00 00 00 02 04` | `00 01 00 00 00 03 01 90 03` | 校验② |
| FC05 值非法（写 `0x1234`） | `00 01 00 00 00 06 01 05 00 02 12 34` | `00 01 00 00 00 03 01 85 03` | 值白名单 |
| FC03 地址越界（地址 200） | `00 01 00 00 00 06 01 03 00 C8 00 01` | `00 01 00 00 00 03 01 83 02` | 回调边界 |
| 未注册功能码（如 FC08） | `00 01 00 00 00 02 01 08` | `00 01 00 00 00 03 01 88 01` | 查表默认值 |
| PID 非 0 | `00 01 00 05 00 06 01 03 00 00 00 02` | **无响应**（丢弃） | `eMBTCPReceive` 校验 |

> 异常响应的 MBAP Length 恒为 `0x0003`（UID 1 + PDU 2）。

---

## 12. 已知瑕疵与修复状态

| # | 瑕疵 | 位置 | 影响 | 状态 |
|---|---|---|---|---|
| ① | FC04 数量上限用 `< 0x7D`，最多 124 个 | mbfuncinput.c | 合规上限 125，少支持 1 个 | ? 未修 |
| ② | FC02 条件编译守卫抄成 `MB_FUNC_READ_COILS_ENABLED` | mbfuncdisc.c | 关闭线圈功能时 FC02 一起消失 | ? 未修 |
| ③ | FC01/FC02 上限用 `< 0x07D0`，最多 1999 | mbfunccoils.c / mbfuncdisc.c | 规范上限 2000 | ? 未修 |
| ④ | FC03 回调失败打点用了 `MALFORMED_PKT` | mbfuncholding.c | 计数器语义错位，排障时误判 | ? 未修 |
| ⑤ | FC01/FC02/FC04/FC05/FC15 无诊断打点 | 各文件 | 这些码出错时 4xxxx 无记录 | ? 未修 |
| ⑥ | 位读回调在 `n % 8 == 0` 时会多读 1 字节并写回响应缓冲尾部 | user_mb_app.c | 响应声明长度内无影响，但缓冲尾被改写 | ? 已知、无害 |
| ⑦ | FC17 响应无内容 | mb.c / mbfuncother.c | 主站读不到从站 ID | ? 已修（`eMBEnable` 内预置） |
| ⑧ | 非法帧门槛 `< 7` 放过 Length=1 空壳帧 | porttcp.c | 读缓冲区残留被当数据 | ? 已修（改为 `< 8`） |
| ⑨ | 回调缺加法回绕保护 | user_mb_app.c | 地址 `0xFFFF` + 大数量可越界 | ? 已修 |
| ⑩ | 位缓冲区尺寸 `N/8+1` | user_mb_app.c | 读末尾越界 | ? 已修（`N/8+2`） |
| ? | FC16/FC23 缺帧长自证校验 | mbfuncholding.c | 越界读写脏寄存器 | ? 已修 |
| ? | `eMBSetSlaveID` 无调用 | mb.c | FC17 空响应 | ? 已修 |

---

## 13. 优化建议清单（按优先级）

| 优先级 | 优化项 | 改法（一行可落） | 风险 |
|---|---|---|---|
| P0 | 瑕疵① FC04 上限 | `usRegCount <= 0x007D` | 极低 |
| P0 | 瑕疵② FC02 守卫 | 改成 `MB_FUNC_READ_DISCRETE_INPUTS_ENABLED` | 极低（仅条件编译） |
| P1 | 瑕疵③ 位读上限 | `< 0x07D0` → `<= 0x07D0` | 极低 |
| P1 | 瑕疵④ FC03 打点错位 | 回调失败处 `diag_inc(DIAG_ILLEGAL_ADDR)` | 极低（仅统计） |
| P1 | 瑕疵⑤ 打点缺失 | 按第 9.1 表给 FC01/02/04/05/15 补三个分支打点 | 低（多 3 行/分支） |
| P2 | 统一打点口径 | 定文档：长度→`0x01`、回调→`0x02`、自洽→`0x03`，三个计数器对应 `MALFORMED`/`ILLEGAL_ADDR` | 无（纯规范） |
| P2 | TID 回环校验 | 在 `eMBTCPReceive` 里记录请求 TID，`eMBTCPSend` 前比对，失配时 `diag_inc(DIAG_TID_MISMATCH)` | 中（需保存上一帧 TID，多客户端时易误报） |
| P3 | FC23 读失败回滚 | 写成功、读失败时返回异常，但写已生效 —— 协议允许，若要「全成功或全失败」需在回调层做影子副本 | 高（改业务逻辑） |
| P3 | 诊断区与业务区隔离 | 现在诊断占 `usSRegHoldBuf[99..106]`，主站可写覆盖；可移到独立数组并只读映射 | 中（需改主站映射表） |

> P0/P1 全部是「改一个比较符 / 一个宏 / 加 3 行统计」，**不触碰任何业务逻辑**，与前面所有改动的通用性一致（RTU/TCP 通用）。

---

## 14. 记忆锚点

1. **10 → 4**：10 个功能码 → 4 个数据区 → 4 个回调。
2. **两套形状**：读类「请求定长、响应变长」；写类「请求变长、响应定长」。
3. **两套回调签名**：只读区 3 参数（无 `eMode`）；可写区 4 参数（带 `eMode`）。
4. **两套字节公式**：位类 `(n+7)/8`；寄存器类 `2n`。
5. **一个 +2**：位缓冲区 `N/8 + 2`，来自 `xMBUtil*Bits` 的 16 位窗口。
6. **一个 +1 / ?7**：`eMBTCPReceive` 指针 `+7`、长度 `?7`；`eMBTCPSend` 指针 `?7`、Length `+1`。
7. **一个 `++`**：功能码层统一 `usAddress++`，回调层绝不 `--`，与 `START=1` 三环对齐。
8. **一个默认值**：查表前 `eException = MB_EX_ILLEGAL_FUNCTION`，未命中即异常，绝不放空响应。
9. **一条铁律**：`diag_inc` 里有临界区 → **只能任务上下文调用**。