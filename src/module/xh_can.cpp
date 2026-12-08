/**
 * @file    xh_can.cpp
 * @brief   X-HiBer-CAN 模块层：总线/信道管理、O(1) 分发、发送排队、统计。
 *
 * 设计要点：
 *   - 信道表按「设备 ID 低 6 位」分桶，同桶内链式匹配，平均 O(1)；
 *   - 接收在中断上下文完成解包与分发（回调直调 / 入 SPSC 环）；
 *   - 发送优先直接进空 mailbox，mailbox 满时按信道优先级入队，由 TX 完成中断续发；
 *   - 缓冲区优先取自 CCM（`XH_CAN_USE_CCM=1` 且 CCM 库已初始化），否则用内置静态区；
 *   - 所有 HAL 细节都在 BSP 层，本文件不包含任何 HAL 头。
 */
#include "xh_can.hpp"

#include <cstring>

#include "xh_can_bsp.h"
#include "xh_ring.h"

#ifdef XH_CAN_USE_CCM
#include "xh_ccm.h"
#endif

namespace {

/* ------------------------------------------------------------------------- */
/* 容量配置（编译期常量，无动态分配）                                        */
/* ------------------------------------------------------------------------- */
constexpr uint32_t kMaxBuses = 2u;
constexpr uint32_t kMaxChannels = 32u;
constexpr uint32_t kBuckets = 64u;
constexpr uint32_t kNameMax = 24u;
constexpr uint32_t kTxQueueLen = 64u;
constexpr uint32_t kRxArenaBytes = 4096u;
constexpr uint32_t kDefaultRingBytes = 256u;

struct XH_CAN_BusState;
struct XH_CAN_ChannelImpl;

/** @brief 待发送帧。 */
struct XH_CAN_TxItem {
  uint32_t id;
  uint8_t len;
  uint8_t priority;
  bool extended;
  uint8_t data[8];
};

struct XH_CAN_BusState {
  void *hcan;
  XH_CAN_IdMode id_mode;
  uint8_t ch_bits;
  uint8_t index;
  bool started;
  XH_CAN_Stats stats;
  XH_CAN_ChannelImpl *buckets[kBuckets];
  XH_CAN_TxItem txq[kTxQueueLen];
  uint32_t txq_count;
  volatile bool tx_pending; /**< 中断侧只置此标志，队列推进由线程 Poll 负责 */
  uint32_t last_recover_tick;
};

struct XH_CAN_ChannelImpl {
  XH_CAN_ChannelImpl *next;
  XH_CAN_BusState *bus;
  char ns[kNameMax];
  uint32_t device_id;
  uint8_t ch_id;
  uint8_t priority;
  XH_CAN_FrameFormat format;
  XH_CAN_RxMode rx_mode;
  void (*on_rx)(void *channel, const uint8_t *data, uint8_t len);
  void *on_rx_ctx;
  XH_Base_ByteRing ring;
  uint8_t *ring_mem;
  uint32_t ring_cap;
  uint32_t rx_frames;
  uint32_t rx_dropped;
};

XH_CAN_BusState s_buses[kMaxBuses];
uint32_t s_bus_count;
XH_CAN_ChannelImpl s_channels[kMaxChannels];
uint32_t s_channel_count;
bool s_initialized;

/* 未启用 CCM 时的接收缓冲静态区 */
uint8_t s_rx_arena[kRxArenaBytes];
uint32_t s_rx_arena_used;

bool CopyName(char *dst, uint32_t cap, const char *src)
{
  if ((dst == nullptr) || (cap == 0u) || (src == nullptr)) {
    return false;
  }
  uint32_t i = 0u;
  for (; (i + 1u) < cap && src[i] != '\0'; ++i) {
    dst[i] = src[i];
  }
  dst[i] = '\0';
  return (src[i] == '\0');
}

uint8_t *AllocRxBuffer(uint32_t size, bool use_ccm)
{
#ifdef XH_CAN_USE_CCM
  if (use_ccm) {
    /* 登记占用者名：CCM Walk / 调试器能看到"这块是谁的" */
    void *p = XH_CCM_v1_AllocAlignedTagged(size, 8u, "can.rx_ring");
    if (p != nullptr) {
      return static_cast<uint8_t *>(p);
    }
  }
#else
  (void)use_ccm;
#endif
  const uint32_t aligned = (size + 7u) & ~7u;
  if ((s_rx_arena_used + aligned) > kRxArenaBytes) {
    return nullptr;
  }
  uint8_t *p = &s_rx_arena[s_rx_arena_used];
  s_rx_arena_used += aligned;
  return p;
}

inline uint32_t BucketOf(uint32_t device_id)
{
  return static_cast<uint32_t>(device_id) & (kBuckets - 1u);
}

XH_CAN_ChannelImpl *FindChannel(XH_CAN_BusState *bus, uint32_t device_id, uint8_t ch_id,
                                XH_CAN_FrameFormat format)
{
  if (bus == nullptr) {
    return nullptr;
  }
  for (XH_CAN_ChannelImpl *c = bus->buckets[BucketOf(device_id)]; c != nullptr; c = c->next) {
    if ((c->device_id == device_id) && (c->ch_id == ch_id) && (c->format == format)) {
      return c;
    }
  }
  return nullptr;
}

}  // namespace

/* ------------------------------------------------------------------------- */
/* 初始化与启动                                                              */
/* ------------------------------------------------------------------------- */
const char *CanVersion(void)
{
  return "0.1.0";
}

XH_Status CanInit(const XH_CAN_Config *cfg)
{
  if ((cfg == nullptr) || (cfg->buses == nullptr) || (cfg->bus_count == 0u)) {
    return XH_STATUS_ARG_ERR;
  }
  if (cfg->bus_count > kMaxBuses) {
    return XH_STATUS_SIZE_ERR;
  }

  std::memset(s_buses, 0, sizeof(s_buses));
  std::memset(s_channels, 0, sizeof(s_channels));
  s_bus_count = cfg->bus_count;
  s_channel_count = 0u;
  s_rx_arena_used = 0u;

  for (uint32_t i = 0u; i < cfg->bus_count; ++i) {
    const XH_CAN_BusCfg &in = cfg->buses[i];
    XH_CAN_BusState &bus = s_buses[i];
    bus.index = static_cast<uint8_t>(i);
    bus.id_mode = in.id_mode;
    bus.ch_bits = in.ch_bits;
    if (in.id_mode == XH_CAN_ID_MODE_SUBID) {
      if ((in.ch_bits == 0u) || (in.ch_bits > 8u)) {
        return XH_STATUS_ARG_ERR;
      }
    } else {
      bus.ch_bits = 0u;
    }
    const XH_Status status = XH_CAN_BSP_BusEnable(static_cast<uint8_t>(i), in.hcan);
    if (status != XH_STATUS_OK) {
      return status;
    }
  }
  s_initialized = true;
  return XH_STATUS_OK;
}

XH_Status CanStart(void)
{
  if (!s_initialized) {
    return XH_STATUS_STATE_ERR;
  }
  for (uint32_t i = 0u; i < s_bus_count; ++i) {
    XH_CAN_BusState &bus = s_buses[i];
    if (bus.started) {
      continue; /* 幂等：重复调用不重复启动硬件 */
    }
    /* 收集去重后的设备 ID，生成过滤器规格 */
    XH_CAN_BSP_FilterSpec specs[16];
    uint8_t spec_count = 0u;
    const uint16_t device_bits =
        static_cast<uint16_t>((1u << bus.ch_bits) - 1u); /* TAG 模式为 0 */
    for (uint32_t k = 0u; (k < kMaxChannels) && (spec_count < 16u); ++k) {
      XH_CAN_ChannelImpl &ch = s_channels[k];
      if ((ch.bus != &bus) || (ch.ring_mem == nullptr)) {
        continue;
      }
      const uint32_t id_mask = (ch.format == XH_CAN_FRAME_EXT) ? 0x1FFFFFFFu : 0x7FFu;
      const uint32_t base = (static_cast<uint32_t>(ch.device_id) << bus.ch_bits) & id_mask;
      bool seen = false;
      for (uint8_t s = 0u; s < spec_count; ++s) {
        if ((specs[s].id == base) && (specs[s].extended == (ch.format == XH_CAN_FRAME_EXT))) {
          seen = true;
          break;
        }
      }
      if (seen) {
        continue;
      }
      specs[spec_count].id = base;
      specs[spec_count].mask = id_mask & ~static_cast<uint32_t>(device_bits);
      specs[spec_count].extended = (ch.format == XH_CAN_FRAME_EXT);
      ++spec_count;
    }

    XH_Status status = XH_CAN_BSP_SetFilters(bus.index, (spec_count != 0u) ? specs : nullptr,
                                             spec_count);
    if (status != XH_STATUS_OK) {
      return status;
    }
    status = XH_CAN_BSP_StartBus(bus.index);
    if (status != XH_STATUS_OK) {
      return status;
    }
    bus.started = true;
  }
  return XH_STATUS_OK;
}

/* ------------------------------------------------------------------------- */
/* 信道注册与查找                                                            */
/* ------------------------------------------------------------------------- */
XH_Status CanChannelRegister(uint8_t bus_index,
                                 const char *ns,
                                 uint32_t device_id,
                                 int32_t channel_id,
                                 const XH_CAN_ChannelCfg *cfg,
                                 void **out)
{
  if (!s_initialized || (bus_index >= s_bus_count)) {
    return XH_STATUS_ARG_ERR;
  }
  if (s_channel_count >= kMaxChannels) {
    return XH_STATUS_NO_MEM;
  }
  XH_CAN_BusState &bus = s_buses[bus_index];

  const XH_CAN_FrameFormat format =
      (cfg != nullptr) ? cfg->format : XH_CAN_FRAME_STD;
  const uint32_t id_limit = (format == XH_CAN_FRAME_EXT) ? 0x1FFFFFFFu : 0x7FFu;

  /* 编址范围校验：标准帧 11 位、扩展帧 29 位 */
  if (bus.id_mode == XH_CAN_ID_MODE_SUBID) {
    const uint32_t max_id = (static_cast<uint32_t>(device_id) << bus.ch_bits) |
                            ((1u << bus.ch_bits) - 1u);
    if ((device_id > id_limit) || (max_id > id_limit)) {
      return XH_STATUS_OUT_OF_RANGE;
    }
  } else if (device_id > id_limit) {
    return XH_STATUS_OUT_OF_RANGE;
  }

  /* 自动分配信道号 */
  uint8_t ch_id;
  if (channel_id < 0) {
    uint8_t candidate = 0u;
    const uint32_t limit = (bus.id_mode == XH_CAN_ID_MODE_SUBID) ? (1u << bus.ch_bits) : 256u;
    for (; candidate < limit; ++candidate) {
      if (FindChannel(&bus, device_id, candidate, format) == nullptr) {
        break;
      }
    }
    if (candidate >= limit) {
      return XH_STATUS_FULL;
    }
    ch_id = candidate;
  } else {
    const uint32_t limit = (bus.id_mode == XH_CAN_ID_MODE_SUBID) ? (1u << bus.ch_bits) : 256u;
    if (static_cast<uint32_t>(channel_id) >= limit) {
      return XH_STATUS_OUT_OF_RANGE;
    }
    if (FindChannel(&bus, device_id, static_cast<uint8_t>(channel_id), format) != nullptr) {
      return XH_STATUS_STATE_ERR; /* 重复注册 */
    }
    ch_id = static_cast<uint8_t>(channel_id);
  }

  XH_CAN_ChannelImpl &ch = s_channels[s_channel_count];
  std::memset(&ch, 0, sizeof(ch));
  ch.bus = &bus;
  ch.device_id = device_id;
  ch.ch_id = ch_id;
  ch.rx_mode = (cfg != nullptr) ? cfg->rx_mode : XH_CAN_RX_MODE_RING;
  ch.priority = (cfg != nullptr) ? cfg->priority : 0u;
  ch.format = format;
  ch.on_rx = (cfg != nullptr) ? cfg->on_rx : nullptr;
  ch.on_rx_ctx = (cfg != nullptr) ? cfg->on_rx_ctx : nullptr;
  CopyName(ch.ns, kNameMax, ns);

  uint32_t ring_size = (cfg != nullptr) ? cfg->rx_ring_size : 0u;
  if (ring_size == 0u) {
    ring_size = kDefaultRingBytes;
  }
  const bool use_ccm = (cfg != nullptr) && cfg->use_ccm;
  ch.ring_mem = AllocRxBuffer(ring_size, use_ccm);
  if (ch.ring_mem == nullptr) {
    return XH_STATUS_NO_MEM;
  }
  if (XH_Base_ByteRingInit(&ch.ring, ch.ring_mem, ring_size) != XH_STATUS_OK) {
    return XH_STATUS_INIT_ERR;
  }
  ch.ring_cap = XH_Base_ByteRingCapacity(&ch.ring);

  /* 挂到桶链 */
  const uint32_t bucket = BucketOf(device_id);
  ch.next = bus.buckets[bucket];
  bus.buckets[bucket] = &ch;
  ++s_channel_count;

  if (out != nullptr) {
    *out = &ch;
  }
  return XH_STATUS_OK;
}

void *CanChannelFind(uint8_t bus_index, const char *ns)
{
  if (!s_initialized || (bus_index >= s_bus_count) || (ns == nullptr)) {
    return nullptr;
  }
  for (uint32_t i = 0u; i < s_channel_count; ++i) {
    XH_CAN_ChannelImpl &ch = s_channels[i];
    if ((ch.bus == &s_buses[bus_index]) && (std::strcmp(ch.ns, ns) == 0)) {
      return &ch;
    }
  }
  return nullptr;
}

/* ------------------------------------------------------------------------- */
/* 发送                                                                      */
/* ------------------------------------------------------------------------- */
namespace {

/** 把信道句柄 + 用户数据编码成 (CAN ID, 8 字节载荷, DLC)。 */
bool EncodeFrame(XH_CAN_ChannelImpl *ch, const void *data, uint8_t len, uint32_t *out_id,
                 bool *out_ext, uint8_t *out_payload, uint8_t *out_len)
{
  if ((ch == nullptr) || (data == nullptr)) {
    return false;
  }
  const XH_CAN_BusState &bus = *ch->bus;
  const uint32_t id_limit = (ch->format == XH_CAN_FRAME_EXT) ? 0x1FFFFFFFu : 0x7FFu;
  *out_ext = (ch->format == XH_CAN_FRAME_EXT);
  if (bus.id_mode == XH_CAN_ID_MODE_TAG) {
    if (len > 7u) {
      return false;
    }
    out_payload[0] = ch->ch_id;
    std::memcpy(out_payload + 1, data, len);
    *out_len = static_cast<uint8_t>(len + 1u);
    *out_id = static_cast<uint32_t>(ch->device_id) & id_limit;
  } else {
    if (len > 8u) {
      return false;
    }
    std::memcpy(out_payload, data, len);
    *out_len = len;
    *out_id = ((static_cast<uint32_t>(ch->device_id) << bus.ch_bits) |
               (ch->ch_id & ((1u << bus.ch_bits) - 1u))) &
              id_limit;
  }
  return true;
}

bool Enqueue(XH_CAN_BusState *bus, uint32_t id, bool extended, const uint8_t *payload, uint8_t len,
             uint8_t priority)
{
  if (bus->txq_count >= kTxQueueLen) {
    return false;
  }
  /* 插入位置：优先级高的排前面，同优先级保持先进先出 */
  uint32_t pos = bus->txq_count;
  while ((pos > 0u) && (bus->txq[pos - 1u].priority < priority)) {
    bus->txq[pos] = bus->txq[pos - 1u];
    --pos;
  }
  XH_CAN_TxItem &item = bus->txq[pos];
  item.id = id;
  item.len = len;
  item.priority = priority;
  item.extended = extended;
  std::memcpy(item.data, payload, len);
  ++bus->txq_count;
  return true;
}

/** 尽量把队列里的帧推出去。 */
void PumpBus(XH_CAN_BusState *bus)
{
  while (bus->txq_count > 0u) {
    XH_CAN_TxItem &item = bus->txq[0];
    if (XH_CAN_BSP_Transmit(bus->index, item.id, item.extended, item.data, item.len) !=
        XH_STATUS_OK) {
      break;
    }
    for (uint32_t i = 1u; i < bus->txq_count; ++i) {
      bus->txq[i - 1u] = bus->txq[i];
    }
    --bus->txq_count;
    ++bus->stats.tx_frames;
  }
}

}  // namespace

XH_Status CanWrite(void *channel, const void *data, uint8_t len, uint32_t timeout_ms)
{
  (void)timeout_ms; /* M2：不阻塞等待队列空位，返回 FULL 由调用方重试 */
  auto *ch = static_cast<XH_CAN_ChannelImpl *>(channel);
  if ((ch == nullptr) || !s_initialized) {
    return XH_STATUS_PTR_NULL;
  }
  uint32_t id = 0u;
  bool extended = false;
  uint8_t payload[8] = {0};
  uint8_t dlc = 0u;
  if (!EncodeFrame(ch, data, len, &id, &extended, payload, &dlc)) {
    return XH_STATUS_SIZE_ERR;
  }

  if (!ch->bus->started) {
    return XH_STATUS_STATE_ERR;
  }
  /* 先尝试直接进 mailbox */
  if ((ch->bus->txq_count == 0u) &&
      (XH_CAN_BSP_Transmit(ch->bus->index, id, extended, payload, dlc) == XH_STATUS_OK)) {
    ++ch->bus->stats.tx_frames;
    return XH_STATUS_OK;
  }
  if (!Enqueue(ch->bus, id, extended, payload, dlc, ch->priority)) {
    ++ch->bus->stats.tx_dropped;
    return XH_STATUS_FULL;
  }
  /* 入队后立刻尝试推出去：突发多帧时避免队列在下一个 Poll 前就被填满 */
  PumpBus(ch->bus);
  return XH_STATUS_OK;
}

uint32_t CanRead(void *channel, void *data, uint8_t *len_out)
{
  if ((channel == nullptr) || (data == nullptr) || (len_out == nullptr)) {
    return 0u;
  }
  auto *ch = static_cast<XH_CAN_ChannelImpl *>(channel);
  uint32_t available = XH_Base_ByteRingSize(&ch->ring);
  if (available == 0u) {
    *len_out = 0u;
    return 0u;
  }
  /* 环里存的是「长度字节 + 载荷」，每次读一帧 */
  uint8_t dlc = 0u;
  if (XH_Base_ByteRingRead(&ch->ring, &dlc, 1u) != 1u) {
    *len_out = 0u;
    return 0u;
  }
  if (dlc > 8u) {
    dlc = 8u;
  }
  if (XH_Base_ByteRingRead(&ch->ring, data, dlc) != dlc) {
    *len_out = 0u;
    return 0u;
  }
  *len_out = dlc;
  return dlc;
}

void CanPoll(void)
{
  for (uint32_t i = 0u; i < s_bus_count; ++i) {
    XH_CAN_BusState &bus = s_buses[i];
    if (!bus.started) {
      continue;
    }
    /* bus-off 自动恢复：限速 100 ms 一次，避免总线持续故障时反复冲击 */
    if (XH_CAN_BSP_IsBusOff(bus.index)) {
      const uint32_t now = XH_OS_v1_TickGet();
      if ((now - bus.last_recover_tick) >= 100u) {
        bus.last_recover_tick = now;
        ++bus.stats.bus_off_count;
        (void)XH_CAN_BSP_Recover(bus.index);
      }
    }
    bus.tx_pending = false;
    PumpBus(&bus);
  }
}

XH_Status CanGetStats(uint8_t bus_index, XH_CAN_Stats *out)
{
  if (out == nullptr) {
    return XH_STATUS_PTR_NULL;
  }
  if (bus_index >= s_bus_count) {
    return XH_STATUS_ARG_ERR;
  }
  *out = s_buses[bus_index].stats;
  return XH_STATUS_OK;
}

/* ------------------------------------------------------------------------- */
/* BSP 回调（中断上下文）                                                    */
/* ------------------------------------------------------------------------- */
void XH_CAN_v1_OnRxFrame(uint8_t bus_index, uint32_t id, bool extended, const uint8_t *data,
                          uint8_t len)
{
  if (bus_index >= s_bus_count) {
    return;
  }
  XH_CAN_BusState &bus = s_buses[bus_index];
  ++bus.stats.rx_frames;

  const XH_CAN_FrameFormat format = extended ? XH_CAN_FRAME_EXT : XH_CAN_FRAME_STD;
  const uint32_t id_mask = extended ? 0x1FFFFFFFu : 0x7FFu;

  uint32_t device_id;
  uint8_t ch_id;
  const uint8_t *payload;
  uint8_t plen;
  if (bus.id_mode == XH_CAN_ID_MODE_TAG) {
    if (len < 1u) {
      ++bus.stats.rx_dropped;
      return;
    }
    device_id = id & id_mask;
    ch_id = data[0];
    payload = data + 1;
    plen = static_cast<uint8_t>(len - 1u);
  } else {
    device_id = (id >> bus.ch_bits) & id_mask;
    ch_id = static_cast<uint8_t>(id & ((1u << bus.ch_bits) - 1u));
    payload = data;
    plen = len;
  }

  XH_CAN_ChannelImpl *ch = FindChannel(&bus, device_id, ch_id, format);
  if (ch == nullptr) {
    ++bus.stats.rx_dropped;
    return;
  }
  ++ch->rx_frames;

  if (ch->rx_mode == XH_CAN_RX_MODE_CALLBACK && ch->on_rx != nullptr) {
    ch->on_rx((ch->on_rx_ctx != nullptr) ? ch->on_rx_ctx : ch, payload, plen);
    return;
  }
  /* 环形缓冲：先写长度再写数据，保证读侧能整体取出一帧 */
  if ((XH_Base_ByteRingFree(&ch->ring) < (static_cast<uint32_t>(plen) + 1u)) ||
      (XH_Base_ByteRingWrite(&ch->ring, &plen, 1u) != 1u) ||
      (XH_Base_ByteRingWrite(&ch->ring, payload, plen) != plen)) {
    ++ch->rx_dropped;
    ++bus.stats.rx_dropped;
  }
}

void XH_CAN_v1_OnTxComplete(uint8_t bus_index)
{
  /* 中断上下文：**绝不能**在这里调用 PumpBus。
     PumpBus 会移动发送队列元素并改写 txq_count，而线程侧同时可能在 Enqueue
     里做同样的移位——两者并发会把 txq_count 写坏（实测表现：长跑后发送队列
     永久"满"，Enqueue 恒失败、tx_dropped 无限增长，而外设邮箱全空、ESR=0）。
     这里只置一个标志，真正的推进交给线程里的 CanPoll()。 */
  if (bus_index < s_bus_count) {
    s_buses[bus_index].tx_pending = true;
  }
}

void XH_CAN_v1_OnBusError(uint8_t bus_index, uint32_t error_code)
{
  if (bus_index >= s_bus_count) {
    return;
  }
  s_buses[bus_index].stats.last_error = error_code;
}

// ===========================================================================
// 权威接口（C++）：XH::CAN
// ===========================================================================
namespace XH {
namespace CAN {

XH_Status Bus::Init(const XH_CAN_Config *cfg) { return CanInit(cfg); }
XH_Status Bus::Start() { return CanStart(); }
void Bus::Poll() { CanPoll(); }
XH_Status Bus::Stats(uint8_t bus_index, XH_CAN_Stats *out) { return CanGetStats(bus_index, out); }
const char *Bus::Version() { return CanVersion(); }

XH_Status Channel::Register(uint8_t bus_index, const char *ns, uint32_t device_id,
                            int32_t channel_id, const XH_CAN_ChannelCfg *cfg, Channel *out)
{
  void *handle = nullptr;
  const XH_Status st = CanChannelRegister(bus_index, ns, device_id, channel_id, cfg, &handle);
  if (out != nullptr) {
    out->handle_ = (st == XH_STATUS_OK) ? handle : nullptr;
  }
  return st;
}

Channel Channel::Find(uint8_t bus_index, const char *ns)
{
  return Channel(CanChannelFind(bus_index, ns));
}

XH_Status Channel::Write(const void *data, uint8_t len, uint32_t timeout_ms)
{
  return CanWrite(handle_, data, len, timeout_ms);
}

uint32_t Channel::Read(void *data, uint8_t *len_out)
{
  return CanRead(handle_, data, len_out);
}

}  // namespace CAN
}  // namespace XH

// ===========================================================================
// C 兼容层：只做转调
// ===========================================================================
extern "C" {

XH_Status XH_CAN_v1_Init(const XH_CAN_Config *cfg) { return XH::CAN::Bus::Init(cfg); }
XH_Status XH_CAN_v1_Start(void) { return XH::CAN::Bus::Start(); }
void XH_CAN_v1_Poll(void) { XH::CAN::Bus::Poll(); }
XH_Status XH_CAN_v1_GetStats(uint8_t bus_index, XH_CAN_Stats *out) {
  return XH::CAN::Bus::Stats(bus_index, out);
}
const char *XH_CAN_v1_Version(void) { return XH::CAN::Bus::Version(); }

XH_Status XH_CAN_v1_ChannelRegister(uint8_t bus_index, const char *ns, uint32_t device_id,
                                 int32_t channel_id, const XH_CAN_ChannelCfg *cfg, void **out)
{
  XH::CAN::Channel ch;
  const XH_Status st = XH::CAN::Channel::Register(bus_index, ns, device_id, channel_id, cfg, &ch);
  if (out != nullptr) {
    *out = ch.Handle();
  }
  return st;
}

void *XH_CAN_v1_ChannelFind(uint8_t bus_index, const char *ns) {
  return XH::CAN::Channel::Find(bus_index, ns).Handle();
}

XH_Status XH_CAN_v1_Write(void *channel, const void *data, uint8_t len, uint32_t timeout_ms) {
  return XH::CAN::Channel(channel).Write(data, len, timeout_ms);
}

uint32_t XH_CAN_v1_Read(void *channel, void *data, uint8_t *len_out) {
  return XH::CAN::Channel(channel).Read(data, len_out);
}

}  // extern "C"