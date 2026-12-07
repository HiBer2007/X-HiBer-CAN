# 快速开始

> 本页描述目标用法；完整行为在 M2 里程碑实现并验证。

## 1. 引入

```bash
git submodule add https://github.com/HiBer2007/X-HiBer-CAN.git submodules/X-HiBer-CAN
```

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-CAN)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_can)
```

## 2. 初始化时序

所有 X-HiBer 库遵守同一规则：

1. **Init**：在 `main()` 里、外设初始化之后、`osKernelInitialize()` 之前完成。
   只做绑定与注册，不调用任何 RTOS API。
2. **Start**：在 RTOS 启动阶段（`MX_FREERTOS_Init` 的线程创建区）调用，
   按 Init 结构体里给定的优先级与栈创建内部线程。

无 RTOS 时不调用 Start，改在主循环里调用 `XH_CAN_v1_Poll()`。

## 3. 最小示例

```c
#include "xh_can.hpp"

static void OnMotor(void *channel, const uint8_t *data, uint8_t len)
{
  (void)channel; (void)data; (void)len;
}

void App_Init(void)
{
  XH_CAN_BusCfg bus = {
      .hcan = &hcan1,
      .bitrate = 1000000,
      .id_mode = XH_CAN_ID_MODE_TAG,   /* 默认：载荷首字节为信道号 */
      .ch_bits = 0,
      .use_ccm = true,
  };
  XH_CAN_Config cfg = { .buses = &bus, .bus_count = 1 };
  XH_CAN_v1_Init(&cfg);

  XH_CAN_ChannelCfg ch_cfg = {
      .priority = 8,
      .rx_ring_size = 512,
      .use_ccm = true,
      .rx_mode = XH_CAN_RX_MODE_CALLBACK,
      .on_rx = OnMotor,
  };
  void *chassis = nullptr;
  XH_CAN_v1_ChannelRegister(0, "chassis:motor1", 0x201, 1, &ch_cfg, &chassis);
}

void App_Start(void)   /* RTOS 线程创建区 */
{
  XH_CAN_v1_Start();
}

void App_Send(void *chassis)
{
  uint8_t payload[7] = {0};       /* TAG 模式：7 字节有效载荷 */
  XH_CAN_v1_Write(chassis, payload, sizeof(payload), 10);
}
```

## 4. 无 RTOS 用法

```c
XH_OS_Config os_cfg = { .tick_fn = HAL_GetTick };
XH_OS_Init(&os_cfg);

XH_CAN_v1_Init(&cfg);          /* 不调用 Start() */

for (;;) {
  XH_CAN_v1_Poll();            /* 时序由你的主循环决定 */
}
```

## 5. 常见问题

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| 收不到帧 | 硬件过滤器未覆盖该 ID | 检查注册时的 `device_id` 与 `id_mode` |
| 多信道串扰 | 两条信道使用了同一 (device_id, channel_id) | 注册时保证唯一，或让 `channel_id < 0` 自动分配 |
| 发送返回 `XH_STATUS_FULL` | mailbox 与发送队列都满 | 降低发送频率，或提高该信道 `priority` |
| `XH_CAN_v1_Init` 返回 `XH_STATUS_INIT_ERR` | `hcan` 未初始化或波特率不符 | 先 `MX_CAN1_Init()`，`bitrate` 与实际配置一致 |