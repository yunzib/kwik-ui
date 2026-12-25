#ifndef KWIK_ELEMENT_LAYOUT_OUT_OF_FLOW_H
#define KWIK_ELEMENT_LAYOUT_OUT_OF_FLOW_H

#include "kwik/core/props.h"
#include "kwik/core/types.h"
#include "kwik/std_umbrella.h"

/**
 * @brief 共享脱离流（position:"absolute"）定位器
 *
 * 所有布局容器（View / Flex / Grid / Stack / ScrollView / Layer / List）共用：
 *  - 基准 = 直接父内容区（contentX/contentY/contentW/contentH，即 padding 内可用区）
 *  - 缺省轴（该轴两侧 inset 都未设）：从 0 起（内容区左上角，不再居中）
 *  - 单边 inset：贴该侧（left/top 贴起点；right/bottom 贴末端）
 *  - 同轴两侧 inset 都设且该轴无显式尺寸（px 或百分比）：拉伸填满两 inset 之间
 *  - 显式尺寸优先：写了显式尺寸（px 直接取值；百分比按父内容区换算）则只做单边锚定、
 *    不拉伸，且不受子项测量约束上限夹紧（absolute 可越出父内容区）
 *  - 末尾叠加 x/y 最终位置偏移（与流式子项统一语义）
 *  - 不消费 margin（与旧 Stack absolute 行为一致）
 *
 * @param props     子项属性（读取 absolute inset、显式尺寸哨兵与 x/y）
 * @param measured  子项测量尺寸（非显式轴取该值；显式轴应与 props 尺寸一致）
 * @param contentX  父内容区左上角 x
 * @param contentY  父内容区左上角 y
 * @param contentW  父内容区宽
 * @param contentH  父内容区高
 * @return 子项最终 border-box frame（含 x/y 偏移）
 */
Rect solveOutOfFlow(const ViewProps &props, Size measured, float contentX, float contentY, float contentW,
                           float contentH);

/**
 * @brief 单轴绝对定位求解（solveOutOfFlow 内部复用；导出便于测试/诊断）
 *
 * @param base         内容区轴起点
 * @param extent       内容区轴长度
 * @param startInset   起点侧 inset（<0 视为未设）
 * @param endInset     末端侧 inset（<0 视为未设）
 * @param measured     子项测量轴尺寸
 * @param hasExplicit  该轴是否有显式尺寸（px/百分比）——显式时禁止拉伸
 * @param outPos       [out] 子项轴起点（未叠加 x/y）
 * @param outSize      [out] 子项轴尺寸
 */
void solveOutOfFlowAxis(float base, float extent, float startInset, float endInset, float measured,
                               bool hasExplicit, float &outPos, float &outSize);
#endif // KWIK_ELEMENT_LAYOUT_OUT_OF_FLOW_H
