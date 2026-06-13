# A-Lang TUI Module

通用终端 UI 库是用于A-Lang编程语言的TUI库。零业务知识，可复用于任意 A-Lang 项目。

## 设计原则

1. **零依赖** — 不知道 Agent、Message、LLM 等概念
2. **组件组合** — App(Box(Text, Input)) 构建 UI 树
3. **布局/渲染分离** — layout 阶段算位置，render 阶段输出
4. **直接 ANSI 输出** — 不维护 cell buffer（适合解释执行）
5. **可扩展** — widget.al + render.al 各加分支即可新增组件

## 模块结构

```
tui/
  ansi.al      ANSI 转义码常量（光标、清除、滚动区域、盒绘图、帧动画）
  style.al     样式工具（Apply/Wrap → fg/bg/bold/dim）
  widget.al    组件工厂函数（9 种 widget）
  layout.al    布局引擎（递归计算位置/尺寸）
  render.al    渲染管线（遍历组件树 → ANSI 输出）
  input.al     输入封装（readLine + maxWidth）
  tui.al       主模块（生命周期、尺寸获取、resize、scroll region 管理）
```

## Widget 清单

| 组件 | 工厂函数 | 用途 | 关键属性 |
|------|----------|------|----------|
| App | `App(props, children)` | 根容器，全屏布局 | flexDirection |
| Box | `Box(props, children)` | 带边框容器 | border, padding, title, layout |
| Text | `Text(content, style)` | 静态文本 | content |
| Input | `Input(maxWidth, prompt, style)` | 单行输入 | maxWidth, prompt |
| HLine | `HLine(style)` | 水平分隔线 | — |
| Spinner | `Spinner(frames, frameRate, running)` | 动画指示器 | running |
| ScrollView | `ScrollView(props, children)` | 可滚动视口 | scrollY |
| List | `List(props)` | 可选中列表 | items, selectedIndex |
| Progress | `Progress(value, width, style)` | 进度条 | value(0.0~1.0) |

## 快速开始

### 完整样例

```al
import tui/tui
import tui/widget
import tui/render
import tui/input

function main() {
    tui.Init()

    w = tui.GetWidth()
    h = tui.GetHeight()

    root = widget.Box({"border": true, "padding": 1, "width": w, "height": h},
        widget.Text("Hello, TUI!", {"bold": true, "fg": ansi.RGB(99,149,241)})
    )

    render.RenderTree(root, w, h)

    tui.Cleanup()
}
```

### Agent REPL 中的使用模式

```al
import tui/tui
import tui/render
import tui/widget
import tui/ansi

tui.Init()

# 输入模式：绘制输入框，等待输入
tui.EnterInputMode()
user = readLine(tui.GetWidth() - 4)

# 内容模式：输出内容（自动保护 box）
tui.EnterContentMode()
<: "> " + user + "\n"
<: "  Response text...\n"
<: ansi.CLEAR_LINE + "  " + ansi.S_FRAMES[0] + " Thinking...\n"
```

## 样式系统

每个 widget 可选 `style` 字段：

```al
style = {
    "fg": ansi.RGB(255, 255, 255),   # 前景色（24-bit TrueColor）
    "bg": ansi.BGRGB(0, 0, 0),       # 背景色
    "bold": true,                      # 粗体
    "dim": false,                      # 暗色
}
```

使用 `style.Wrap(text, styleDict)` 为文本套用样式。

## 布局系统

Box 通过 `props.layout` 选择子组件排列方式：

```al
{"layout": "vertical"}    # 从上到下（默认）
{"layout": "horizontal"}  # 从左到右
{"layout": "fixed"}       # 子组件用绝对位置
```

尺寸规则：
- `"auto"` (默认) = 撑满父容器剩余空间
- `number` = 固定尺寸
- 最后一个 auto 组件获得剩余所有空间

## 扩展指南

新增组件类型需要三步：

### 1. widget.al 添加工厂函数

```al
function Button(label, style) {
    return {"type": "Button", "props": {"label": label}, "children": [], "style": style or {}}
}
```

### 2. render.al 添加渲染分支

在 `_RenderWidget` 函数中：

```al
elif t == "Button" { _renderButton(w) }
```

实现 `_renderButton`：

```al
function _renderButton(w) {
    x = w["_x"]; y = w["_y"]
    label = w["props"]["label"]
    styled = style.Wrap("[" + label + "]", w["style"])
    <: ansi.CURSOR_POS(y, x) + styled
}
```

### 3. 使用

```al
root = widget.App({},
    widget.Button("Click me", {"bold": true})
)
```

## 模块依赖

```
tui/ansi.al       → （无依赖）
tui/style.al      → ansi.al
tui/widget.al     → （无依赖）
tui/layout.al     → （无依赖）
tui/render.al     → ansi.al, style.al, layout.al
tui/input.al      → （无依赖，通过 readLine() 内置函数）
tui/tui.al        → ansi.al, input.al
```

## 术语

- **Widget**: 组件树的节点，dict 类型，含 type/props/children/style/\_x/\_y/\_width/\_height
- **Layout**: 计算 widget 在屏幕上的位置和尺寸的过程
- **Render**: 将 widget 输出到终端的过程
- **Content Mode**: 内容输出模式（DECSTBM 滚动区域激活，box 固定在底部）
- **Input Mode**: 输入模式（滚动区域关闭，box 可绘制，readLine 可用）
