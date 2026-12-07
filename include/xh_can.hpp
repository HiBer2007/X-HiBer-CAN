/**
 * @file    xh_can.hpp
 * @brief   X-HiBer-CAN 的权威接口（C++）。
 *
 * 这是**默认接口**：用户与其余 X-HiBer 库都直接用这里的类。
 * `xh_can.h` 里的 C 函数是浅封装兼容层，转调这些类，供 C 工程使用。
 *
 * 约定：
 *   - 无虚函数、无异常、无 RTTI、无动态分配；
 *   - 信道句柄是不透明指针，内嵌在对象里；
 *   - BSP 层（HAL1/HAL2）只通过 `XH_CAN_On*` 回调与模块对接。
 */
#ifndef XH_CAN_HPP
#define XH_CAN_HPP

#include "xh_can.h"

namespace XH {
namespace CAN {
/** @brief 当前默认 API 版本；将来加 v2 时把 inline 从 v1 换成 v2 即可切换默认版本。 */
inline namespace v1 {

/** @brief 一条 CAN 总线（初始化、启动、泵、统计）。 */
class Bus {
 public:
  /** @brief 初始化总线；cfg 为 nullptr 时用默认（1 Mbps、TAG 模式）。 */
  static XH_Status Init(const XH_CAN_Config *cfg = nullptr);
  /** @brief 启动总线（注册完所有信道后再调用）。 */
  static XH_Status Start();
  /** @brief 发送队列泵 + bus-off 恢复；有泵线程时由线程调用。 */
  static void Poll();
  static XH_Status Stats(uint8_t bus_index, XH_CAN_Stats *out);
  static const char *Version();
};

/** @brief 一条逻辑信道。 */
class Channel {
 public:
  Channel() = default;
  explicit Channel(void *handle) : handle_(handle) {}

  /** @brief 注册信道；channel_id < 0 表示自动分配。 */
  static XH_Status Register(uint8_t bus_index, const char *ns, uint32_t device_id,
                            int32_t channel_id, const XH_CAN_ChannelCfg *cfg,
                            Channel *out);

  /** @brief 按命名查找已注册信道；找不到返回空对象。 */
  static Channel Find(uint8_t bus_index, const char *ns);

  /** @brief 发送一帧。 */
  XH_Status Write(const void *data, uint8_t len, uint32_t timeout_ms = 0u);

  /** @brief 从信道环形缓冲取一帧，返回实际长度；无数据返回 0。 */
  uint32_t Read(void *data, uint8_t *len_out);

  /** @brief 底层不透明句柄。 */
  void *Handle() const { return handle_; }
  explicit operator bool() const { return handle_ != nullptr; }

 private:
  void *handle_ = nullptr;
};

}  // namespace v1
}  // namespace CAN
}  // namespace XH

#endif /* XH_CAN_HPP */
