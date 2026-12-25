#ifndef KWIK_ELEMENT_LAYOUT_CONTAINER_PROPS_BUS_H
#define KWIK_ELEMENT_LAYOUT_CONTAINER_PROPS_BUS_H

#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/element/typed_prop.h"
#include "kwik/std_umbrella.h"

/**
 * @brief 容器属性运行时总线 — 组件类型（决定同名属性语义与适用白名单）
 *
 * Flex/Grid/List 容器属性存放在各布局类私有 ContainerProps（不在 ViewProps），
 * 由布局类重写 getProperty/setPropertyTyped 经本模块统一映射字符串/数值，
 * 使 setProp / ref 绑定可运行期修改 direction / gap / alignItems / columns 等。
 */
enum class ContainerPropsKind { Flex, Grid, List };

/** @brief 属性名是否属于该容器的 ContainerProps 运行时白名单 */
bool isContainerPropertyName(const char *name, ContainerPropsKind kind);

/**
 * @brief 运行期写入容器属性
 * @param cp    目标容器属性
 * @param name  属性名（必须命中 isContainerPropertyName）
 * @param value TypedProp（字符串或数值/Color；与 parse 期同源口径）
 * @return true=识别并写入；false=未知属性或值非法（保持原值）
 */
bool setContainerProperty(ContainerProps &cp, const char *name, const TypedProp &value,
                                 ContainerPropsKind kind);

/**
 * @brief 运行期读取容器属性（getProperty 回显格式；未知名返回空串）
 */
std::string getContainerProperty(const ContainerProps &cp, const char *name, ContainerPropsKind kind);
#endif // KWIK_ELEMENT_LAYOUT_CONTAINER_PROPS_BUS_H
