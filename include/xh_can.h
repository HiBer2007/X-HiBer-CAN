/**
 * @file    xh_can.h
 * @brief   X-HiBer-CAN 的 C ABI 接口。
 *
 * 设计目标：把一条物理 CAN 总线复用给多个内部程序（电机、IMU、遥测、调试…），
 * 每个"设备 + 用途"占用一条逻辑信道，互不干扰。
 *
 * 两种信道编址方式（初始化时选定）：
 *   XH_CAN_ID_MODE_TAG：CAN_ID = 设备 ID，载荷首字节 = 信道号（默认，7 字节有效载荷）
 *   XH_CAN_ID_MODE_SUBID：CAN_ID = (device_id << ch_bits) | ch_id（8 字节有效载荷）
 */
#ifndef XH_CAN_C_H
#define XH_CAN_C_H

#include "xh_def.h"
#include "xh_os.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 信道编址方式。 */
typedef enum XH_CAN_IdMode : int32_t {
  XH_CAN_ID_MODE_TAG = 0,   /**< 设备 ID + 载荷首字节信道号（默认） */
  XH_CAN_ID_MODE_SUBID = 1  /**< 设备 ID 左移 | 信道号 */
} XH_CAN_IdMode;

/** @brief 接收分发方式。 */
typedef enum XH_CAN_RxMode : int32_t {
  XH_CAN_RX_MODE_RING = 0,     /**< 入信道环形缓冲，调用方读取 */
  XH_CAN_RX_MODE_CALLBACK = 1  /**< 回调（可在中断上下文直接回调） */
} XH_CAN_RxMode;

/**
 * @brief 帧格式（每条信道独立选择，同一总线上可混用）。
 *
 *   XH_CAN_FRAME_STD  11 位标准帧，ID ≤ 0x7FF
 *   XH_CAN_FRAME_EXT  29 位扩展帧，ID ≤ 0x1FFFFFFF
 */
typedef enum XH_CAN_FrameFormat : int32_t {
  XH_CAN_FRAME_STD = 0,
  XH_CAN_FRAME_EXT = 1
} XH_CAN_FrameFormat;

/** @brief 一条总线（对应一个 CAN_HandleTypeDef）。 */
typedef struct XH_CAN_BusCfg {
  void *hcan;            /**< CAN_HandleTypeDef*（BSP 层解释） */
  uint32_t bitrate;      /**< 期望速率，仅用于记录与校验 */
  XH_CAN_IdMode id_mode; /**< 信道编址方式 */
  uint8_t ch_bits;       /**< SUBID 模式下信道号位数（0 表示 TAG 模式） */
  bool use_ccm;          /**< 信道表/环/统计放入 CCM */
} XH_CAN_BusCfg;

typedef struct XH_CAN_Config {
  const XH_CAN_BusCfg *buses;
  uint8_t bus_count;
} XH_CAN_Config;

/** @brief 信道配置。 */
typedef struct XH_CAN_ChannelCfg {
  uint8_t priority;        /**< 发送排队优先级（大者优先） */
  uint16_t rx_ring_size;   /**< 接收环形缓冲字节数（0 = 默认 256） */
  bool use_ccm;            /**< 该信道缓冲放入 CCM */
  XH_CAN_FrameFormat format; /**< 帧格式：标准帧 / 扩展帧 */
  XH_CAN_RxMode rx_mode;   /**< 接收分发方式 */
  void (*on_rx)(void *channel, const uint8_t *data, uint8_t len); /**< 仅 CALLBACK 模式 */
  void *on_rx_ctx;         /**< 回调上下文（nullptr 时传 channel） */
  XH_OS_ThreadCfg pump_thread; /**< 可选发送泵线程；name 为 nullptr 表示不创建 */
} XH_CAN_ChannelCfg;

typedef struct XH_CAN_Stats {
  uint32_t tx_frames;
  uint32_t tx_dropped;
  uint32_t rx_frames;
  uint32_t rx_dropped;
  uint32_t bus_off_count;
  uint32_t last_error;
} XH_CAN_Stats;

XH_Status XH_CAN_v1_Init(const XH_CAN_Config *cfg);
XH_Status XH_CAN_v1_Start(void);

/**
 * @brief 注册一条逻辑信道。
 * @param bus_index  总线下标
 * @param ns         命名（如 "chassis:motor1"），仅初始化期使用，用于反查
 * @param device_id  对端/本端设备 ID
 * @param channel_id 信道号；SUBID 模式取值 < (1 << ch_bits)，TAG 模式 < 256；< 0 表示自动分配
 * @param cfg        信道配置，可为 nullptr 使用默认
 * @param out        成功时写入不透明信道句柄
 */
XH_Status XH_CAN_v1_ChannelRegister(uint8_t bus_index,
                                 const char *ns,
                                 uint32_t device_id,
                                 int32_t channel_id,
                                 const XH_CAN_ChannelCfg *cfg,
                                 void **out);

/** @brief 按命名查找已注册信道。 */
void *XH_CAN_v1_ChannelFind(uint8_t bus_index, const char *ns);

/** @brief 发送一帧（有效载荷 TAG 模式 ≤ 7 B，SUBID 模式 ≤ 8 B）。 */
XH_Status XH_CAN_v1_Write(void *channel, const void *data, uint8_t len, uint32_t timeout_ms);

/** @brief 从信道环形缓冲读取一帧，返回实际长度；无数据返回 0。 */
uint32_t XH_CAN_v1_Read(void *channel, void *data, uint8_t *len_out);

/** @brief 无 RTOS 时的泵（有泵线程时由线程调用，用户无需调用）。 */
void XH_CAN_v1_Poll(void);

XH_Status XH_CAN_v1_GetStats(uint8_t bus_index, XH_CAN_Stats *out);

const char *XH_CAN_v1_Version(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* XH_CAN_C_H */