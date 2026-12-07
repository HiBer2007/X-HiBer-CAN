# X-HiBer-CAN

STM32 bxCAN 的信道管理与复用：把一条物理总线拆成多条逻辑信道，供电机、IMU、遥测、调试等不同程序并行走。

## 特性

- **一个设备 ID 多条信道**：同一设备 ID 上承载多条互不干扰的逻辑信道
- **两种编址**：`XH_CAN_ID_MODE_TAG`（默认，载荷首字节信道号）与 `XH_CAN_ID_MODE_SUBID`（ID 左移 | 信道号）
- **命名注册**：代码里始终用 `"chassis:motor1"` 这样的名字，数字 ID 集中在初始化处确定
- **中断驱动的 O(1) 分发**：按 (设备, 信道) 直接索引，不做遍历
- **发送排队**：mailbox 满时按信道优先级入队，TX 空中断续发
- **总线自愈**：bus-off 自动恢复，错误计数进统计
- **CCM 加速**：信道表、收发环、统计可放入 CCM（CAN 不走 DMA，无禁区）
- 依赖 `X-HiBer-Base`；可选 `X-HiBer-CCM`

## 快速开始

```cmake
add_subdirectory(submodules/X-HiBer-Base)
add_subdirectory(submodules/X-HiBer-CAN)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE xhiber_can)
```

## 文档

| 文档 | 内容 |
| --- | --- |
| [docs/quickstart.md](docs/quickstart.md) | 总线配置、信道注册、收发与统计 |

## 状态

`0.1.0`：接口已定稿（M0 骨架），实现在 M2 里程碑落地并通过双板联调。

## 许可

LGPL-3.0，见 [LICENSE](LICENSE)。