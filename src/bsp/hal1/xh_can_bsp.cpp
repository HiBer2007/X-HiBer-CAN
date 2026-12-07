/**
 * @file    xh_can_bsp.cpp
 * @brief   X-HiBer-CAN 的 BSP 层（HAL1，STM32 bxCAN）。
 *
 * 唯一允许出现 HAL/CAN 寄存器与过滤器细节的地方。
 * RX：FIFO0 中断 → 逐帧取出 → 交给模块层分发。
 * TX：mailbox + TX 完成中断 → 通知模块层继续泵队列。
 * bus-off：本层检测并提供恢复入口（CubeMX 里 AutoBusOff 关闭）。
 */
#include "xh_can_bsp.h"

#include "main.h"
#include "can.h"

namespace {

constexpr uint32_t kBusCount = 2u;

CAN_HandleTypeDef *s_hcan[kBusCount];
uint8_t s_next_bank[kBusCount] = {0u, 14u}; /* CAN1: 0..13, CAN2: 14..27 */
bool s_started[kBusCount];

/** 由 HAL 句柄反查总线下标。 */
uint8_t IndexOf(const CAN_HandleTypeDef *hcan)
{
  for (uint8_t i = 0u; i < kBusCount; ++i) {
    if (s_hcan[i] == hcan) {
      return i;
    }
  }
  return 0xFFu;
}

XH_Status MapHal(HAL_StatusTypeDef status)
{
  return (status == HAL_OK) ? XH_STATUS_OK : XH_STATUS_FAILED;
}

}  // namespace

XH_Status XH_CAN_BSP_BusEnable(uint8_t bus_index, void *hcan)
{
  if ((bus_index >= kBusCount) || (hcan == nullptr)) {
    return XH_STATUS_ARG_ERR;
  }
  s_hcan[bus_index] = static_cast<CAN_HandleTypeDef *>(hcan);
  s_next_bank[bus_index] = (bus_index == 0u) ? 0u : 14u;
  s_started[bus_index] = false;
  return XH_STATUS_OK;
}

XH_Status XH_CAN_BSP_SetFilters(uint8_t bus_index,
                                const XH_CAN_BSP_FilterSpec *specs,
                                uint8_t count)
{
  if (bus_index >= kBusCount) {
    return XH_STATUS_ARG_ERR;
  }
  CAN_HandleTypeDef *hcan = s_hcan[bus_index];
  if (hcan == nullptr) {
    return XH_STATUS_STATE_ERR;
  }

  const uint8_t bank_limit = (bus_index == 0u) ? 14u : 28u;

  if ((specs == nullptr) || (count == 0u)) {
    /* 未注册信道：放行全部标准帧，便于调试 */
    CAN_FilterTypeDef filter;
    for (uint32_t i = 0u; i < sizeof(filter); ++i) {
      reinterpret_cast<uint8_t *>(&filter)[i] = 0u;
    }
    filter.FilterBank = s_next_bank[bus_index];
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;
    filter.FilterIdHigh = 0u;
    filter.FilterIdLow = 0u;
    filter.FilterMaskIdHigh = 0u;
    filter.FilterMaskIdLow = 0u;
    filter.FilterFIFOAssignment = CAN_RX_FIFO0;
    filter.FilterActivation = ENABLE;
    filter.SlaveStartFilterBank = 14u;
    return MapHal(HAL_CAN_ConfigFilter(hcan, &filter));
  }

  for (uint8_t i = 0u; i < count; ++i) {
    if (s_next_bank[bus_index] >= bank_limit) {
      return XH_STATUS_NO_MEM; /* 过滤器 bank 用尽 */
    }
    CAN_FilterTypeDef filter;
    for (uint32_t k = 0u; k < sizeof(filter); ++k) {
      reinterpret_cast<uint8_t *>(&filter)[k] = 0u;
    }
    filter.FilterBank = s_next_bank[bus_index];
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;
    if (specs[i].extended) {
      /* 扩展帧：29 位 ID 放在 [31:3]，IDE 位（bit2）置 1 并纳入掩码 */
      const uint32_t id = specs[i].id & 0x1FFFFFFFu;
      const uint32_t mask = specs[i].mask & 0x1FFFFFFFu;
      filter.FilterIdHigh = static_cast<uint16_t>((id >> 13) & 0xFFFFu);
      filter.FilterIdLow = static_cast<uint16_t>(((id & 0x1FFFu) << 3) | CAN_ID_EXT);
      filter.FilterMaskIdHigh = static_cast<uint16_t>((mask >> 13) & 0xFFFFu);
      filter.FilterMaskIdLow = static_cast<uint16_t>(((mask & 0x1FFFu) << 3) | CAN_ID_EXT);
    } else {
      /* 标准帧：11 位 ID 放在 [31:21]，IDE 位为 0 */
      filter.FilterIdHigh = static_cast<uint16_t>((specs[i].id << 5) & 0xFFFFu);
      filter.FilterIdLow = 0u;
      filter.FilterMaskIdHigh = static_cast<uint16_t>((specs[i].mask << 5) & 0xFFFFu);
      filter.FilterMaskIdLow = 0u;
    }
    filter.FilterFIFOAssignment = CAN_RX_FIFO0;
    filter.FilterActivation = ENABLE;
    filter.SlaveStartFilterBank = 14u;
    if (HAL_CAN_ConfigFilter(hcan, &filter) != HAL_OK) {
      return XH_STATUS_FAILED;
    }
    ++s_next_bank[bus_index];
  }
  return XH_STATUS_OK;
}

XH_Status XH_CAN_BSP_StartBus(uint8_t bus_index)
{
  if (bus_index >= kBusCount) {
    return XH_STATUS_ARG_ERR;
  }
  CAN_HandleTypeDef *hcan = s_hcan[bus_index];
  if (hcan == nullptr) {
    return XH_STATUS_STATE_ERR;
  }
  if (HAL_CAN_Start(hcan) != HAL_OK) {
    return XH_STATUS_FAILED;
  }
  if (HAL_CAN_ActivateNotification(hcan,
                                   CAN_IT_RX_FIFO0_MSG_PENDING | CAN_IT_TX_MAILBOX_EMPTY |
                                       CAN_IT_ERROR) != HAL_OK) {
    return XH_STATUS_FAILED;
  }
  s_started[bus_index] = true;
  return XH_STATUS_OK;
}

XH_Status XH_CAN_BSP_Transmit(uint8_t bus_index, uint32_t id, bool extended, const uint8_t *data,
                              uint8_t len)
{
  if ((bus_index >= kBusCount) || (data == nullptr) || (len > 8u)) {
    return XH_STATUS_ARG_ERR;
  }
  CAN_HandleTypeDef *hcan = s_hcan[bus_index];
  if ((hcan == nullptr) || !s_started[bus_index]) {
    return XH_STATUS_STATE_ERR;
  }

  /* 直接写寄存器发帧，不经过 HAL_CAN_AddTxMessage()。
     原因：HAL 的发送函数要求 hcan->State == HAL_CAN_STATE_READY，一旦该状态被
     某条路径留在非 READY，发送会永久失败而外设本身完全正常（邮箱全空、ESR=0），
     表现为"长跑后发送停摆、发送队列被灌满"。与接收侧同一类问题，同样绕开 HAL。 */
  CAN_TypeDef *can = hcan->Instance;
  const uint32_t tsr = can->TSR;
  uint32_t mb;
  if ((tsr & CAN_TSR_TME0) != 0u) {
    mb = 0u;
  } else if ((tsr & CAN_TSR_TME1) != 0u) {
    mb = 1u;
  } else if ((tsr & CAN_TSR_TME2) != 0u) {
    mb = 2u;
  } else {
    return XH_STATUS_FULL; /* 三个邮箱都忙，交给上层稍后重试 */
  }

  uint8_t payload[8] = {0};
  for (uint32_t i = 0u; (i < len) && (i < 8u); ++i) {
    payload[i] = data[i];
  }
  can->sTxMailBox[mb].TDTR = static_cast<uint32_t>(len) & 0xFu;
  can->sTxMailBox[mb].TDLR = static_cast<uint32_t>(payload[0]) |
                             (static_cast<uint32_t>(payload[1]) << 8) |
                             (static_cast<uint32_t>(payload[2]) << 16) |
                             (static_cast<uint32_t>(payload[3]) << 24);
  can->sTxMailBox[mb].TDHR = static_cast<uint32_t>(payload[4]) |
                             (static_cast<uint32_t>(payload[5]) << 8) |
                             (static_cast<uint32_t>(payload[6]) << 16) |
                             (static_cast<uint32_t>(payload[7]) << 24);
  /* TIR 必须最后写：写入 TXRQ 才会真正触发发送 */
  can->sTxMailBox[mb].TIR =
      extended ? (CAN_TI0R_IDE | ((id & 0x1FFFFFFFu) << CAN_TI0R_EXID_Pos) | CAN_TI0R_TXRQ)
               : (((id & 0x7FFu) << CAN_TI0R_STID_Pos) | CAN_TI0R_TXRQ);
  return XH_STATUS_OK;
}

bool XH_CAN_BSP_IsBusOff(uint8_t bus_index)
{
  if (bus_index >= kBusCount || s_hcan[bus_index] == nullptr) {
    return false;
  }
  CAN_HandleTypeDef *hcan = s_hcan[bus_index];
  /* bxCAN 的 bus-off 通过 ESR.BOFF 反映，HAL 在错误中断里也会置 ErrorCode */
  const bool esr_boff = (hcan->Instance->ESR & CAN_ESR_BOFF) != 0u;
  const bool err_boff = (hcan->ErrorCode & HAL_CAN_ERROR_BOF) != 0u;
  return esr_boff || err_boff || (hcan->State == HAL_CAN_STATE_ERROR);
}

XH_Status XH_CAN_BSP_Recover(uint8_t bus_index)
{
  if (bus_index >= kBusCount || s_hcan[bus_index] == nullptr) {
    return XH_STATUS_ARG_ERR;
  }
  CAN_HandleTypeDef *hcan = s_hcan[bus_index];
  (void)HAL_CAN_Stop(hcan);
  return XH_CAN_BSP_StartBus(bus_index);
}

/* ------------------------------------------------------------------------- */
/* HAL 回调：唯一与 HAL 事件对接的地方                                       */
/* ------------------------------------------------------------------------- */
extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
  const uint8_t index = IndexOf(hcan);
  if (index >= kBusCount) {
    return;
  }
  /* 直接读寄存器排空 FIFO0，不经过 HAL_CAN_GetRxMessage()。
     原因：HAL 的取帧函数要求 hcan->State == HAL_CAN_STATE_READY，一旦该状态被某条
     路径（bus-off 恢复、HAL_CAN_Stop/Start 中途）留在非 READY，排空循环会立刻退出；
     而 RX FIFO 的消息挂起中断是电平触发，于是中断反复空转、FIFO 永久占满，
     表现为"运行几万帧后接收彻底停摆"（实测缺陷）。直接读寄存器既绕开该状态依赖，
     也比走 HAL 更快，适合中断上下文。 */
  CAN_TypeDef *can = hcan->Instance;
  uint32_t guard = 32u; /* 单次最多排 32 帧，避免异常情况下长时间占用中断 */
  while (((can->RF0R & CAN_RF0R_FMP0) != 0u) && (guard-- != 0u)) {
    const uint32_t rir = can->sFIFOMailBox[0].RIR;
    const uint32_t rdtr = can->sFIFOMailBox[0].RDTR;
    const uint32_t rdlr = can->sFIFOMailBox[0].RDLR;
    const uint32_t rdhr = can->sFIFOMailBox[0].RDHR;
    uint8_t data[8];
    data[0] = static_cast<uint8_t>(rdlr & 0xFFu);
    data[1] = static_cast<uint8_t>((rdlr >> 8) & 0xFFu);
    data[2] = static_cast<uint8_t>((rdlr >> 16) & 0xFFu);
    data[3] = static_cast<uint8_t>((rdlr >> 24) & 0xFFu);
    data[4] = static_cast<uint8_t>(rdhr & 0xFFu);
    data[5] = static_cast<uint8_t>((rdhr >> 8) & 0xFFu);
    data[6] = static_cast<uint8_t>((rdhr >> 16) & 0xFFu);
    data[7] = static_cast<uint8_t>((rdhr >> 24) & 0xFFu);
    const bool extended = (rir & CAN_RI0R_IDE) != 0u;
    const uint32_t id = extended ? ((rir & CAN_RI0R_EXID) >> CAN_RI0R_EXID_Pos)
                                 : ((rir & CAN_RI0R_STID) >> CAN_RI0R_STID_Pos);
    const uint8_t dlc = static_cast<uint8_t>(rdtr & CAN_RDT0R_DLC);
    /* 释放 FIFO 输出邮箱，必须放在取完数据之后 */
    SET_BIT(can->RF0R, CAN_RF0R_RFOM0);
    XH_CAN_v1_OnRxFrame(index, id, extended, data, dlc);
  }
}

extern "C" void HAL_CAN_TxMailbox0CompleteCallback(CAN_HandleTypeDef *hcan)
{
  const uint8_t index = IndexOf(hcan);
  if (index < kBusCount) {
    XH_CAN_v1_OnTxComplete(index);
  }
}

extern "C" void HAL_CAN_TxMailbox1CompleteCallback(CAN_HandleTypeDef *hcan)
{
  const uint8_t index = IndexOf(hcan);
  if (index < kBusCount) {
    XH_CAN_v1_OnTxComplete(index);
  }
}

extern "C" void HAL_CAN_TxMailbox2CompleteCallback(CAN_HandleTypeDef *hcan)
{
  const uint8_t index = IndexOf(hcan);
  if (index < kBusCount) {
    XH_CAN_v1_OnTxComplete(index);
  }
}

extern "C" void HAL_CAN_ErrorCallback(CAN_HandleTypeDef *hcan)
{
  const uint8_t index = IndexOf(hcan);
  if (index < kBusCount) {
    XH_CAN_v1_OnBusError(index, hcan->ErrorCode);
  }
}

void XH_CAN_BSP_IrqHandler(uint8_t bus_index)
{
  (void)bus_index;
}
