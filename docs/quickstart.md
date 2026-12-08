# X-HiBer-CAN 快速开始

## 1. 引入

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-CAN.git submodules/X-HiBer-CAN
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-CAN)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_can)
```

可选：`set(XH_CAN_USE_CCM ON CACHE BOOL "" FORCE)` 启用 CCM 接收缓冲，
此时还需先 `add_subdirectory(submodules/X-HiBer-CCM)` 并在 CAN 之前初始化。

## 2. 初始化时序

1. **Init**：`main()` 里、CubeMX 外设初始化（`MX_CAN1_Init()`）之后、
   RTOS 启动之前。只做绑定与注册。
2. **注册全部信道**：`XH_CAN_v1_ChannelRegister()` 可重复调用，直到所有
   逻辑信道注册完。
3. **Start**：注册完成后调用一次，按已注册设备 ID 一次性生成硬件过滤器并
   启动总线。之后注册的信道不会有过滤器，收不到数据。

无 RTOS 时不调用 Start 的线程部分也可以工作，但必须由主循环周期调用
`XH_CAN_v1_Poll()`（发送队列泵 + bus-off 恢复）。

## 3. 最小示例

```c
#include "xh_can.h"

static void OnMotor(void *ctx, const uint8_t *data, uint8_t len)
{
  /* 中断上下文：只做轻量处理，禁止阻塞 */
  (void)ctx; (void)data; (void)len;
}

static void *s_motor;

void App_Init(void)
{
  XH_CAN_BusCfg bus = {
      .hcan    = &hcan1,
      .bitrate = 1000000,              /* 仅记录，位时序由 CubeMX 配置 */
      .id_mode = XH_CAN_ID_MODE_TAG,   /* 载荷首字节 = 信道号 */
      .ch_bits = 0,
  };
  XH_CAN_Config cfg = { .buses = &bus, .bus_count = 1 };
  (void)XH_CAN_v1_Init(&cfg);

  XH_CAN_ChannelCfg ch = {
      .priority = 8,
      .rx_ring_size = 512,
      .format   = XH_CAN_FRAME_STD,
      .rx_mode  = XH_CAN_RX_MODE_CALLBACK,
      .on_rx    = OnMotor,
  };
  (void)XH_CAN_v1_ChannelRegister(0, "chassis:motor1", 0x201, 1, &ch, &s_motor);
}

void App_Start(void)
{
  (void)XH_CAN_v1_Start();            /* 全部信道注册完之后 */
}

void App_Send(void)
{
  uint8_t payload[7] = {0};           /* TAG 模式有效载荷 ≤ 7 字节 */
  (void)XH_CAN_v1_Write(s_motor, payload, sizeof(payload), 0);
}

void App_Pump(void)                    /* 周期调用 */
{
  XH_CAN_v1_Poll();
}
```

RING 模式接收改为线程里取帧：

```c
uint8_t buf[8];
uint8_t len = 0;
if (XH_CAN_v1_Read(s_motor, buf, &len) > 0) { /* 处理一帧 */ }
```

## 4. 无 RTOS 用法

```c
XH_OS_Config os_cfg = { .tick_fn = HAL_GetTick };
(void)XH_OS_v1_Init(&os_cfg);

/* Init + 注册信道，然后照常 Start（启动总线与中断） */
(void)XH_CAN_v1_Start();

for (;;) {
  XH_CAN_v1_Poll();                   /* 发送泵 + bus-off 恢复，时序由主循环决定 */
}
```

## 5. 常见问题

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| 收不到帧 | 过滤器未覆盖该 ID（信道在 Start 后注册） | 所有信道在 `Start()` 前注册完 |
| 多信道串扰 | 两条信道共用 `(device_id, channel_id, format)` | 保证三元组唯一，或 `channel_id < 0` 自动分配 |
| 发送返回 `XH_STATUS_FULL` | mailbox 与 64 深队列都满 | 降低发送频率，或提高该信道 `priority` |
| `Init` 返回 `XH_STATUS_ARG_ERR` | `cfg`/`buses` 为空，或 `bus_count` 为 0/超过 2 | 检查配置数组 |
| SUBID 注册返回 `XH_STATUS_OUT_OF_RANGE` | `device_id << ch_bits` 超过帧格式上限 | 减小 `device_id` 或 `ch_bits`，或改用扩展帧 |
| 对端长时间大量丢帧 | 总线两端 `device_id` 相同 | 两端使用不同设备 ID |
