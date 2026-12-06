/**
 * @file    xh_can.cpp
 * @brief   X-HiBer-CAN 模块层：信道表、过滤器规划、收发调度。
 *
 * M0 阶段：接口骨架，所有操作返回 XH_STATUS_NOT_SUPPORT。
 * M2 阶段：实现信道注册/分发、TX 排队、bus-off 恢复与统计。
 */
#include "xh_can.hpp"

const char *XH_CAN_Version(void)
{
  return "0.1.0";
}

XH_Status XH_CAN_Init(const XH_CAN_Config *cfg)
{
  (void)cfg;
  return XH_STATUS_NOT_SUPPORT;
}

XH_Status XH_CAN_Start(void)
{
  return XH_STATUS_NOT_SUPPORT;
}

XH_Status XH_CAN_ChannelRegister(uint8_t bus_index,
                                 const char *ns,
                                 uint16_t device_id,
                                 int32_t channel_id,
                                 const XH_CAN_ChannelCfg *cfg,
                                 void **out)
{
  (void)bus_index;
  (void)ns;
  (void)device_id;
  (void)channel_id;
  (void)cfg;
  if (out != nullptr) {
    *out = nullptr;
  }
  return XH_STATUS_NOT_SUPPORT;
}

void *XH_CAN_ChannelFind(uint8_t bus_index, const char *ns)
{
  (void)bus_index;
  (void)ns;
  return nullptr;
}

XH_Status XH_CAN_Write(void *channel, const void *data, uint8_t len, uint32_t timeout_ms)
{
  (void)channel;
  (void)data;
  (void)len;
  (void)timeout_ms;
  return XH_STATUS_NOT_SUPPORT;
}

uint32_t XH_CAN_Read(void *channel, void *data, uint8_t *len_out)
{
  (void)channel;
  (void)data;
  (void)len_out;
  return 0u;
}

void XH_CAN_Poll(void)
{
}

XH_Status XH_CAN_GetStats(uint8_t bus_index, XH_CAN_Stats *out)
{
  (void)bus_index;
  if (out == nullptr) {
    return XH_STATUS_PTR_NULL;
  }
  *out = XH_CAN_Stats{};
  return XH_STATUS_NOT_SUPPORT;
}