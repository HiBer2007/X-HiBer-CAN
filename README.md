# X-HiBer-CAN

CAN 收发驱动：**一个物理总线、多个逻辑信道**。同一 `device_id` 下可以注册任意多条信道，
每条信道有自己的收发缓冲与优先级，上层按信道读写，不必关心底层 ID 与过滤器。

## 信道复用

两种编址方式，注册总线时用 `id_mode` 选择：

| 模式 | CAN ID | 信道号来源 | 载荷 |
| --- | --- | --- | --- |
| `XH_CAN_ID_MODE_TAG`（默认） | `device_id` | 载荷第 0 字节 | 最多 7 字节 |
| `XH_CAN_ID_MODE_SUBID` | `device_id << ch_bits \| ch_id` | ID 低位 | 最多 8 字节 |

TAG 模式不占用 ID 空间，信道数最多 256；SUBID 模式不占用载荷，但 `device_id << ch_bits`
必须 ≤ `0x7FF`（标准帧），注册时会校验。

标准帧与扩展帧可混用，同一信道固定一种格式（`XH_CAN_FRAME_STD` / `XH_CAN_FRAME_EXT`）。

## 设计要点

- **接收两种模式**：`XH_CAN_RX_MODE_RING`（中断写无锁环，线程读）或
  `XH_CAN_RX_MODE_CALLBACK`（中断里直接回调）。高吞吐场景用 RING，避免在中断里做重活。
- **发送优先级队列**（64 深）：`XH_CAN_v1_Write()` 按信道优先级插队，入队后立刻尝试推进邮箱。
- **`XH_CAN_v1_Poll()` 只做软件侧工作**：发送队列泵与 bus-off 恢复（限速 100 ms 一次），
  **不做任何硬件轮询**。`HAL_CAN_AddTxMessage()` 本身是邮箱投递，硬件非阻塞。
- **bus-off 自动恢复**：检测 `ESR.BOFF` 后按限速重新初始化总线。
- 收发缓冲可放 CCM（`use_ccm`），但 DMA 缓冲必须在主 RAM。

## 快速开始

```cmake
add_subdirectory(submodules/X-HiBer-OS)
add_subdirectory(submodules/X-HiBer-CCM)
add_subdirectory(submodules/X-HiBer-CAN)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_can)
```

```c
XH_CAN_BusCfg bus = {
    .hcan = &hcan1,
    .bitrate = 1000000u,
    .id_mode = XH_CAN_ID_MODE_TAG,
    .ch_bits = 0u,
    .use_ccm = true,
};
XH_CAN_Config cfg = {.buses = &bus, .bus_count = 1u};
(void)XH_CAN_v1_Init(&cfg);

XH_CAN_ChannelCfg ch = {
    .priority = 4u,
    .rx_ring_size = 512u,
    .use_ccm = true,
    .format = XH_CAN_FRAME_STD,
    .rx_mode = XH_CAN_RX_MODE_RING,
};
void *handle = nullptr;
(void)XH_CAN_v1_ChannelRegister(0u, "a:0", 0x0A1u, 0u, &ch, &handle);
```

```c
/* 必须先把所有信道注册完，再启动总线——过滤器一次性配置 */
(void)XH_CAN_v1_Start();

uint8_t payload[7] = {0};
(void)XH_CAN_v1_Write(handle, payload, sizeof(payload), 0u);

uint8_t buf[8];
uint8_t len = 0u;
while (XH_CAN_v1_Read(handle, buf, &len) > 0u) { /* 取一帧 */ }

XH_CAN_v1_Poll();   /* 周期调用：队列泵 + bus-off 恢复 */
```

## 必须注意的坑

1. **两块板的 `device_id` 不能相同**。相同 ID 会让两端的发送在数据段互相干扰，
   在 `AutoRetransmission=DISABLE`（NART=1）下表现为约 3% 的稳定丢帧。实测换用不同 ID 后归零。
2. **过滤器必须在 `XH_CAN_v1_Start()` 之前配好**。启动后再注册信道，新信道的过滤器不会生效，
   表现为该信道永远收不到数据。
3. **SUBID 模式的 `device_id` 要小**：`device_id << ch_bits` 超过 `0x7FF` 会被截断成别的 ID，
   导致 ID 冲突；注册接口会校验并返回越界错误。
4. **扩展帧的 `device_id` 是 32 位**，早期实现截成 16 位曾导致 `0x12345` 变成 `0x2345` 而串号。

## 状态

`0.1.0`。已验证：TAG/SUBID × 标准帧/扩展帧 × 环形缓冲/回调 全部组合，`bad=0` 且稳态零丢帧；
bus-off 注入实测（对端进 silent，本端 `ESR=0x00800033`，撤掉后 4 秒内自动恢复 `ESR=0`）。

## 许可

LGPL-3.0，见 [LICENSE](LICENSE)。
