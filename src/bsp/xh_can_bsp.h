/**
 * @file    xh_can_bsp.h
 * @brief   X-HiBer-CAN BSP 内部接口（HAL1/HAL2 必须提供完全相同的符号）。
 */
#ifndef XH_CAN_BSP_H
#define XH_CAN_BSP_H

#include "xh_can.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 一条硬件过滤器规格（标准帧 11 位或扩展帧 29 位）。 */
typedef struct XH_CAN_BSP_FilterSpec {
  uint32_t id;    /**< 期望匹配的 ID */
  uint32_t mask;  /**< 1 = 必须匹配该位 */
  bool extended;  /**< false = 11 位标准帧，true = 29 位扩展帧 */
} XH_CAN_BSP_FilterSpec;

/** @brief 绑定并启动一条总线（时钟/GPIO 由 CubeMX 的 MSP 负责）。 */
XH_Status XH_CAN_BSP_BusEnable(uint8_t bus_index, void *hcan);

/** @brief 按规格表重写硬件过滤器（NULL/0 表示全部接收）。 */
XH_Status XH_CAN_BSP_SetFilters(uint8_t bus_index,
                                const XH_CAN_BSP_FilterSpec *specs,
                                uint8_t count);

/** @brief 启动总线（normal 模式）并打开 RX/TX 完成/错误中断。 */
XH_Status XH_CAN_BSP_StartBus(uint8_t bus_index);

/** @brief 立即发送一帧；无空闲 mailbox 时返回 XH_STATUS_FULL。 */
XH_Status XH_CAN_BSP_Transmit(uint8_t bus_index,
                              uint32_t id,
                              bool extended,
                              const uint8_t *data,
                              uint8_t len);

/** @brief 查询总线是否处于 bus-off。 */
bool XH_CAN_BSP_IsBusOff(uint8_t bus_index);

/** @brief 从 bus-off 恢复（重新启动总线）。 */
XH_Status XH_CAN_BSP_Recover(uint8_t bus_index);

/* ---- 下列钩子由模块层实现，BSP 在 HAL 回调里调用 ---- */
void XH_CAN_v1_OnRxFrame(uint8_t bus_index, uint32_t id, bool extended, const uint8_t *data,
                      uint8_t len);
void XH_CAN_v1_OnTxComplete(uint8_t bus_index);
void XH_CAN_v1_OnBusError(uint8_t bus_index, uint32_t error_code);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_CAN_BSP_H */
