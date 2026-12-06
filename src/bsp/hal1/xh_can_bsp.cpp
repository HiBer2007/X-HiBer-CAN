/**
 * @file    xh_can_bsp.cpp
 * @brief   X-HiBer-CAN 的 BSP 层（HAL1，STM32Cube HAL）。
 *
 * M0 阶段：骨架。M2 阶段实现 bxCAN 过滤器规划、TX mailbox 管理与 bus-off 恢复。
 */
#include "xh_can_bsp.h"

XH_Status XH_CAN_BSP_BusEnable(uint8_t bus_index, void *hcan, uint32_t bitrate)
{
  (void)bus_index;
  (void)hcan;
  (void)bitrate;
  return XH_STATUS_NOT_SUPPORT;
}

XH_Status XH_CAN_BSP_SetFilters(uint8_t bus_index)
{
  (void)bus_index;
  return XH_STATUS_NOT_SUPPORT;
}

XH_Status XH_CAN_BSP_StartBus(uint8_t bus_index)
{
  (void)bus_index;
  return XH_STATUS_NOT_SUPPORT;
}

XH_Status XH_CAN_BSP_Transmit(uint8_t bus_index, uint32_t can_id, const uint8_t *data, uint8_t len)
{
  (void)bus_index;
  (void)can_id;
  (void)data;
  (void)len;
  return XH_STATUS_NOT_SUPPORT;
}

void XH_CAN_BSP_IrqHandler(uint8_t bus_index)
{
  (void)bus_index;
}