# X-HiBer-CAN

STM32 bxCAN 的多信道收发库：把一条物理 CAN 总线复用给多个内部程序
（电机、IMU、遥测、调试……），每个「设备 + 用途」占用一条逻辑信道，
互不干扰。上层按信道读写，不必关心底层 ID 编码与硬件过滤器。

- **两种信道编址**：TAG 模式（CAN ID = 设备 ID，载荷首字节 = 信道号，7 字节
  有效载荷）与 SUBID 模式（CAN ID = `(device_id << ch_bits) | ch_id`，8 字节
  有效载荷），初始化时按总线选定；
- **标准帧 + 扩展帧**：按信道独立选择（11 位 / 29 位），同一总线可混用；
- **两种接收分发**：环形缓冲（ISR 写无锁环、线程读）或回调（ISR 上下文直调）；
- **发送排队**：空闲 mailbox 直发，满时按信道优先级入 64 深队列，由泵推进；
- **bus-off 自恢复**：泵线程/主循环周期检测，限速恢复；
- **接收缓冲可选 CCM**：启用 `XH_CAN_USE_CCM` 后信道接收环放入零等待内存；
- 全库无动态分配，无虚函数、无异常、无 RTTI。

## 依赖与集成

依赖：X-HiBer-OS（必须）；启用 `XH_CAN_USE_CCM` 时还需 X-HiBer-CCM
（须先 `Init`，并在本库之前 `add_subdirectory`）。

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-CAN.git submodules/X-HiBer-CAN
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
# 可选：set(XH_CAN_USE_CCM ON CACHE BOOL "" FORCE) 后还需：
# add_subdirectory(submodules/X-HiBer-CCM)
add_subdirectory(submodules/X-HiBer-CAN)
target_link_libraries(app PRIVATE xhiber_can)   # 别名 XH::can
```

宿主工程若提供 `stm32cubemx` 接口目标，本库自动 PRIVATE 继承其头文件路径
与编译宏。

### CMake 缓存变量

| 变量 | 类型 | 默认 | 说明 |
| --- | --- | --- | --- |
| `XH_CAN_LIB_TYPE` | STRING | `STATIC` | 库类型：`STATIC` 或 `OBJECT` |
| `XH_HAL_VERSION` | STRING | `1` | HAL 后端版本：`1` = STM32Cube HAL（现役）；`2` = 预留 |
| `XH_CAN_USE_CCM` | BOOL | `OFF` | `ON` 时定义 `XH_CAN_USE_CCM=1` 并 PUBLIC 链接 `xhiber_ccm`，信道 `use_ccm` 生效 |

非法取值会使 CMake 直接 `FATAL_ERROR`。编译标准 C23 / C++17。

### 硬件前提（CubeMX 侧）

- 已生成 `hcan1` / `hcan2` 初始化代码（时钟、引脚、位时序在 CubeMX 配置，
  `bitrate` 字段仅用于记录，不重配硬件）；
- 建议 `AutoRetransmission` 保持默认、`AutoBusOff` 关闭：bus-off 检测与恢复
  由本库的泵负责；
- 过滤器由本库在 `Start()` 时按已注册信道自动生成，无需手配。

## 快速上手

C++ 权威接口（`xh_can.hpp`，`XH::CAN::Bus` / `XH::CAN::Channel`）：

```cpp
#include "xh_can.hpp"

void App_Init(void)   /* RTOS 启动前：外设初始化之后 */
{
  XH_CAN_BusCfg bus = {
      .hcan    = &hcan1,
      .bitrate = 1000000,                 /* 仅记录与校验 */
      .id_mode = XH_CAN_ID_MODE_TAG,      /* 载荷首字节 = 信道号 */
      .ch_bits = 0,                       /* TAG 模式忽略 */
  };
  XH_CAN_Config cfg = {.buses = &bus, .bus_count = 1};
  (void)XH::CAN::Bus::Init(&cfg);         /* cfg 不可为 nullptr */

  XH_CAN_ChannelCfg ch_cfg = {
      .priority     = 4,                  /* 大者优先 */
      .rx_ring_size = 512,                /* 0 = 默认 256 */
      .format       = XH_CAN_FRAME_STD,
      .rx_mode      = XH_CAN_RX_MODE_RING,
  };
  XH::CAN::Channel motor;
  (void)XH::CAN::Channel::Register(0, "chassis:motor1", 0x201, 1, &ch_cfg, &motor);
}

void App_Start(void)   /* 全部信道注册完之后 */
{
  (void)XH::CAN::Bus::Start();            /* 一次性配置硬件过滤器并启动总线 */
}

void App_Send(const XH::CAN::Channel &ch)
{
  uint8_t payload[7] = {0};               /* TAG 模式有效载荷 ≤ 7 字节 */
  (void)ch.Write(payload, sizeof(payload));
}

void App_PumpTask(void)   /* 周期调用（见「行为与约束」） */
{
  XH::CAN::Bus::Poll();
}
```

C 兼容层（`xh_can.h`，`XH_CAN_v1_*` 为上述类的浅封装）：

```c
#include "xh_can.h"

static void *s_motor;

void App_Init(void)
{
  XH_CAN_BusCfg bus = {
      .hcan = &hcan1, .bitrate = 1000000,
      .id_mode = XH_CAN_ID_MODE_TAG, .ch_bits = 0,
  };
  XH_CAN_Config cfg = {.buses = &bus, .bus_count = 1};
  (void)XH_CAN_v1_Init(&cfg);

  (void)XH_CAN_v1_ChannelRegister(0, "chassis:motor1", 0x201, 1, NULL, &s_motor);
  /* cfg 传 NULL 使用默认信道配置 */
}

void App_Run(void)
{
  (void)XH_CAN_v1_Start();

  uint8_t tx[7] = {0};
  (void)XH_CAN_v1_Write(s_motor, tx, sizeof(tx), 0);

  uint8_t rx[8];
  uint8_t len = 0;
  if (XH_CAN_v1_Read(s_motor, rx, &len) > 0) { /* 取到一帧，len 为载荷长度 */ }

  XH_CAN_v1_Poll();
}
```

## 配置参考

### `XH_CAN_BusCfg`（总线配置）

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `hcan` | `void *` | `CAN_HandleTypeDef*`（BSP 层解释），不可为空 |
| `bitrate` | `uint32_t` | 期望速率，仅用于记录与校验，不重配硬件 |
| `id_mode` | `XH_CAN_IdMode` | `XH_CAN_ID_MODE_TAG`（默认）/ `XH_CAN_ID_MODE_SUBID` |
| `ch_bits` | `uint8_t` | SUBID 模式下信道号位数，合法范围 1..8；TAG 模式强制为 0 |
| `use_ccm` | `bool` | 预留字段：当前版本缓冲放置以信道级 `use_ccm` 为准 |

### `XH_CAN_Config`（顶层配置）

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `buses` | `const XH_CAN_BusCfg *` | 总线配置数组，不可为空 |
| `bus_count` | `uint8_t` | 总线数，1..2；超过容量返回 `XH_STATUS_SIZE_ERR` |

### `XH_CAN_ChannelCfg`（信道配置）

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `priority` | `uint8_t` | 发送排队优先级，大者优先；同优先级先进先出 |
| `rx_ring_size` | `uint16_t` | 接收环形缓冲字节数；0 = 默认 256；实际容量向下取整到 2 的幂 |
| `use_ccm` | `bool` | 该信道接收环放入 CCM（需 `XH_CAN_USE_CCM=1` 且 CCM 已 `Init`；失败自动回退静态区） |
| `format` | `XH_CAN_FrameFormat` | `XH_CAN_FRAME_STD`（ID ≤ 0x7FF）/ `XH_CAN_FRAME_EXT`（ID ≤ 0x1FFFFFFF） |
| `rx_mode` | `XH_CAN_RxMode` | `XH_CAN_RX_MODE_RING`（默认）/ `XH_CAN_RX_MODE_CALLBACK` |
| `on_rx` | 函数指针 | 回调原型 `void (*)(void *channel, const uint8_t *data, uint8_t len)`，仅 CALLBACK 模式使用；在**中断上下文**执行 |
| `on_rx_ctx` | `void *` | 回调第一个参数；`nullptr` 时传信道句柄本身 |
| `pump_thread` | `XH_OS_ThreadCfg` | 预留字段：当前版本不创建内部泵线程，须调用方周期调用 `Poll()`（字段定义见 X-HiBer-OS `xh_os.h`） |

### `XH_CAN_Stats`（统计，按总线）

| 字段 | 说明 |
| --- | --- |
| `tx_frames` | 已发出帧数（含直发与队列推进） |
| `tx_dropped` | 发送队列满被丢弃的帧数 |
| `rx_frames` | 接收帧数（含未匹配任何信道的帧） |
| `rx_dropped` | 未匹配信道、载荷过短或环满丢弃的帧数 |
| `bus_off_count` | bus-off 恢复次数 |
| `last_error` | 最近一次错误中断回填的 HAL ErrorCode |

## 行为与约束

### 初始化时序

1. `Init()`：`main()` 里外设初始化之后、RTOS 启动之前；只做总线绑定与校验。
2. 注册所有信道（`channel_id < 0` 自动分配；TAG 模式范围 0..255，
   SUBID 模式范围 `0 .. (1 << ch_bits) - 1`）。
3. `Start()`：必须**全部信道注册完之后**调用——硬件过滤器按当时已注册的
   设备 ID 一次性生成，之后注册的信道不会有对应过滤器，表现为收不到数据。
   重复调用幂等。未注册任何信道时放行全部标准帧。

### ISR 上下文规则

- 接收在中断上下文完成解包与分发：CALLBACK 模式直接调用 `on_rx`（回调内
  **禁止任何阻塞或耗时操作**）；RING 模式写 SPSC 无锁环。
- TX 完成中断只置 `tx_pending` 标志，**绝不在中断里推进发送队列**；队列推进
  与 bus-off 恢复都发生在调用 `Poll()` 的线程上下文。
- `Write()` 线程与 ISR 均可调用：先试直发，失败入队；队列满立即返回
  `XH_STATUS_FULL`，`timeout_ms` 当前版本不阻塞等待，保留参数以兼容后续版本。
- `Read()` 非阻塞，从环中整帧取出（无数据返回 0），线程上下文调用。

### 模式声明语义

- TAG 模式：有效载荷 ≤ 7 字节（首字节被信道号占用）；`device_id` 受帧格式
  上限约束（标准帧 ≤ 0x7FF，扩展帧 ≤ 0x1FFFFFFF）。
- SUBID 模式：有效载荷 ≤ 8 字节；`ch_bits` 取 1..8，注册时校验
  `(device_id << ch_bits) | (2^ch_bits - 1)` 不超过帧格式上限，越界返回
  `XH_STATUS_OUT_OF_RANGE`。
- 同一总线上 `(device_id, channel_id, format)` 三元组唯一，重复注册返回
  `XH_STATUS_STATE_ERR`。
- 同一总线两端的 `device_id` 不得相同：相同 ID 的两节点在总线上互为回声，
  正常收发会被破坏，丢帧随流量上升。

### 容量上限（编译期常量）

| 项 | 值 |
| --- | --- |
| 总线数 | 2（CAN1 过滤器 bank 0..13，CAN2 bank 14..27） |
| 信道总数 | 32 |
| 每总线过滤器规格 | 16 条（按设备 ID 去重后仍超限则启动失败） |
| 每总线发送队列 | 64 帧 |
| 无 CCM 时静态接收缓冲区 | 4096 字节（8 字节对齐扣减） |
| 默认接收环 | 256 字节 |
| 信道名 | 23 字符（超长截断，`Find` 按全名精确匹配） |

### Poll 的职责

`Poll()` 是唯一的线程侧推进点：泵发送队列、检测并恢复 bus-off
（限速 100 ms 一次，避免总线持续故障时反复冲击）。有 RTOS 时由自有周期线程
调用；无 RTOS 时在主循环调用。接收完全由 FIFO0 中断驱动，`Poll()` 不做任何
硬件轮询。

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/quickstart.md](docs/quickstart.md) | 引入 → 初始化时序 → 跑通收发，精简流程 |

## 性能与资源开销

以下数值在 STM32F407 @168 MHz、`-Os` 优化、DWT 周期计数（`XH_OS_v1_CycleCount`）、每项 512 轮取 min/avg 的条件下测得；链接期占用取自真实固件 Release 映像的逐库统计。

| 操作 | 最小 | 平均 | 折算 |
| --- | --- | --- | --- |
| `Write` 8 字节载荷入队 | 95 周期 | 106 | ≈0.57 µs |

资源：FLASH 2922 B / SRAM 9695 B（`-Os` 实测固件映像）；`use_ccm=true` 的接收环等缓冲在运行期向 X-HiBer-CCM 池申请，不占链接期 SRAM。

## 版本

`0.1.0`（`XH_CAN_v1_Version()` / `XH::CAN::Bus::Version()`）。

## 许可

本项目采用 **OH IT'S HiBer'S SHIT 私有许可证（OIHS）版本 1.1**。OIHS 是私有、源码可用的许可证，不是开源许可证，不向公众授予使用许可。

除 OIHS 1.1 明确允许的情形外，任何使用均须取得单独的书面 OIHS-UAL；商业使用须取得明确允许商业使用的 UAL。官方发布的二进制发行文件可无需 UAL 用于非商业用途。贡献受 OIHS-CLA 管辖（参见 https://github.com/HiBer2007/OIHS）。

- 英文正式文本：[LICENSE](LICENSE)
- 中文译本：[LICENSE.CN](LICENSE.CN)

SPDX-License-Identifier: LicenseRef-OIHS-1.1
