/**
 * @file    xh_can_bsp.h
 * @brief   X-HiBer-CAN BSP 内部接口（HAL1/HAL2 必须提供相同符号）。
 */
#ifndef XH_CAN_BSP_H
#define XH_CAN_BSP_H

#include "xh_can.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 使能总线硬件：时钟、GPIO、中断、启动 CAN。 */
XH_Status XH_CAN_BSP_BusEnable(uint8_t bus_index, void *hcan, uint32_t bitrate);

/** @brief 规划并写入硬件过滤器（按已注册信道表）。 */
XH_Status XH_CAN_BSP_SetFilters(uint8_t bus_index);

/** @brief 启动总线（进入 normal 模式）。 */
XH_Status XH_CAN_BSP_StartBus(uint8_t bus_index);

/** @brief 立即发送一帧；无空闲 mailbox 时返回 XH_STATUS_BUSY。 */
XH_Status XH_CAN_BSP_Transmit(uint8_t bus_index, uint32_t can_id, const uint8_t *data, uint8_t len);

/** @brief 中断入口：读取 RX FIFO 并交给模块层分发。 */
void XH_CAN_BSP_IrqHandler(uint8_t bus_index);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_CAN_BSP_H */