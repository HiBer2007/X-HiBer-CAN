/**
 * @file    xh_can.hpp
 * @brief   X-HiBer-CAN 的 C++ 推荐接口。
 *
 * C++ 侧以对象表达"总线"与"信道"，内部仍调用 C ABI 实现（零额外开销）。
 */
#ifndef XH_CAN_HPP
#define XH_CAN_HPP

#include "xh_can_c.h"

/** @brief 一条 CAN 总线上的逻辑信道句柄（不透明，M2 起提供成员函数）。 */
using XH_CAN_Channel = void *;

#endif /* XH_CAN_HPP */