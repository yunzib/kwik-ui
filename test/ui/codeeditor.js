// CodeEditor 扩展示例（./example.exe codeeditor；需 KWIK_ENABLE_CODEEDITOR=ON）
// 左：可编辑（Tab/Shift+Tab 缩进、Ctrl+C/V/Z/Y、滚轮纵向/横向滚动）；右：readOnly（替代 CodeView）
import { Root, Flex, Text, CodeEditor } from 'kwikui';

const cppSample = `// CodeEditor · 渲染管线示例
// Tab 缩进 / Shift+Tab 反缩进 · 滚轮滚动 · 光标自动跟随
#include <vector>
#include <string>
#include <algorithm>
#include <cstdint>

struct Glyph {
    unsigned int index = 0;
    float advanceX = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t cluster = 0;
};

struct Line {
    std::uint32_t glyphStart = 0;
    std::uint32_t glyphCount = 0;
    float width = 0.0f;
    float height = 0.0f;
};

struct TextLayoutResult {
    std::vector<Glyph> glyphs;
    std::vector<Line> lines;
    float totalWidth = 0.0f;
    float totalHeight = 0.0f;
};

static float lineHeight(float fontSize) {
    return fontSize * 1.4f;
}

static float downsampledMin(const std::vector<float>& values, int columns) {
    if (columns <= 0 || values.empty()) return 0.0f;
    const int step = std::max(1, static_cast<int>(values.size()) / columns);
    float best = values[0];
    for (int i = 1; i < step && i < static_cast<int>(values.size()); ++i)
        best = std::min(best, values[i]);
    return best;
}

int main() {
    std::vector<Glyph> glyphs;
    const char* text = "Hello, KwiK CodeEditor!";
    // 只读/编辑共用同一 TextEditSession
    for (int i = 0; i < 16; ++i) {
        Glyph g;
        g.index = i;
        g.advanceX = 8.5f;
        g.width = 8.0f;
        g.height = lineHeight(13.0f);
        glyphs.push_back(g);
    }
    TextLayoutResult result;
    result.totalWidth = glyphs.size() * 8.5f;
    result.totalHeight = lineHeight(13.0f) * 3.0f;
    return static_cast<int>(glyphs.size());
}`;

const pySample = `# CodeEditor readOnly（CodeView 替代模式）
# 滚轮可上下/左右滚动查看长文档与长行
from dataclasses import dataclass
from typing import List

@dataclass
class Series:
    name: str
    values: List[float]

def downsample(values: List[float], columns: int) -> List[float]:
    """min/max 列聚合，用于长时间序列降采样预览"""
    if columns <= 0 or not values:
        return []
    step = max(1, len(values) // columns)
    result: List[float] = []
    for start in range(0, len(values), step):
        chunk = values[start:start + step]
        local_min = min(chunk)
        local_max = max(chunk)
        result.append(local_min)
        result.append(local_max)
    return result

def moving_average(values: List[float], window: int) -> List[float]:
    """滑动平均：窗口越界时自动收缩"""
    if window <= 0:
        return []
    result: List[float] = []
    total = 0.0
    for index, value in enumerate(values):
        total += value
        if index >= window:
            total -= values[index - window]
        count = min(index + 1, window)
        result.append(total / count)
    return result

sensor = Series("temperature", [23.5, 24.1, 25.0, 24.8, 26.2, 25.7, 24.9, 25.3])
column_values = downsample(sensor.values, 3)
average_values = moving_average(sensor.values, 3)
print("downsample:", column_values)
print("average:", average_values)
print("peak:", max(sensor.values), "low:", min(sensor.values))`;

const panel = {
    width: 580,
    height: 660,
    background: '#161b22',
    borderWidth: 1,
    borderColor: '#30363d',
    borderRadius: 8,
    padding: 12,
};

export default () => Root(Flex({
    direction: 'row',
    width: 1240,
    height: 760,
    background: '#0d1117',
    padding: 16,
    gap: 16,
}, [
    Flex({ direction: 'column', width: 580, gap: 8 }, [
        Text({ text: 'CodeEditor · 可编辑（Tab 缩进 / 滚轮滚动 / 行号 / 高亮 / 撤销）', fontSize: 14, color: '#58a6ff' }),
        CodeEditor({
            id: 'codeEdit',
            ...panel,
            value: cppSample,
            language: 'cpp',
            fontSize: 13,
            tabSize: 4,
            textColor: '#e6edf3',
            lineNumberColor: '#6e7681',
            activeLineColor: '#58a6ff18',
            cursorColor: '#58a6ff',
            keywordColor: '#ff7b72',
            stringColor: '#a5d6ff',
            numberColor: '#79c0ff',
            commentColor: '#8b949e',
        }),
    ]),
    Flex({ direction: 'column', width: 580, gap: 8 }, [
        Text({ text: 'CodeEditor · readOnly 替代 CodeView（选择 / 复制 / 滚轮滚动）', fontSize: 14, color: '#58a6ff' }),
        CodeEditor({
            id: 'codeRead',
            ...panel,
            value: pySample,
            language: 'python',
            readOnly: true,
            fontSize: 13,
            textColor: '#e6edf3',
            lineNumberColor: '#6e7681',
            keywordColor: '#ff7b72',
            stringColor: '#a5d6ff',
            numberColor: '#79c0ff',
            commentColor: '#8b949e',
        }),
    ]),
]));
