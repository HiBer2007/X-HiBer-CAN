# -----------------------------------------------------------------------------
# X-HiBer-CAN —— STM32 bxCAN 的信道管理与复用：一个设备 ID 承载多个内部程序的多条逻辑信道。
#
# 依赖：X-HiBer-Base（核心 + OS）
# 用法：
#   add_subdirectory(submodules/X-HiBer-Base)
#   add_subdirectory(submodules/X-HiBer-CAN)
#   target_link_libraries(app PRIVATE xhiber_can)
# -----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.20)

project(X-HiBer-CAN VERSION 0.1.0 LANGUAGES C CXX)

set(XH_CAN_LIB_TYPE "STATIC" CACHE STRING "xhiber_can library type: STATIC or OBJECT")
set_property(CACHE XH_CAN_LIB_TYPE PROPERTY STRINGS STATIC OBJECT)

if(NOT XH_CAN_LIB_TYPE MATCHES "^(STATIC|OBJECT)$")
    message(FATAL_ERROR "X-HiBer-CAN: XH_CAN_LIB_TYPE must be STATIC or OBJECT")
endif()
set(XH_HAL_VERSION "1" CACHE STRING "STM32 HAL version: 1 or 2")
set_property(CACHE XH_HAL_VERSION PROPERTY STRINGS 1 2)
set(XH_CAN_USE_CCM "OFF" CACHE BOOL "Enable X-HiBer-CCM accelerated buffers")
add_library(xhiber_can ${XH_CAN_LIB_TYPE}
    ${CMAKE_CURRENT_SOURCE_DIR}/src/module/xh_can.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bsp/hal${XH_HAL_VERSION}/xh_can_bsp.cpp)

add_library(XH::can ALIAS xhiber_can)

target_include_directories(xhiber_can PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_include_directories(xhiber_can PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/bsp)
target_link_libraries(xhiber_can PUBLIC xhiber_base xhiber_base_os)
# 若宿主工程提供 stm32cubemx 接口目标（STM32CubeMX 生成的工程），
# 自动继承其包含路径与编译宏（FreeRTOS / CMSIS / HAL 头文件）。
if(TARGET stm32cubemx)
    target_link_libraries(xhiber_can PRIVATE stm32cubemx)
endif()

set_target_properties(xhiber_can PROPERTIES
    C_STANDARD 23
    C_STANDARD_REQUIRED ON
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE OFF
)

if(XH_CAN_USE_CCM)
    target_compile_definitions(xhiber_can PUBLIC XH_CAN_USE_CCM=1)
    target_link_libraries(xhiber_can PUBLIC xhiber_ccm)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(xhiber_can PRIVATE -Wall -Wextra)
endif()