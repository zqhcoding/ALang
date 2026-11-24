# ALang 语言规格说明书

## 概述

ALang 是一门字节码解释型语言：源代码先编译为字节码，由虚拟机执行，同时支持 JIT（just-in-time）即时编译。语言同时支持函数式与面向对象两种编程范式。

### 核心设计

代码块以花括号 `{ }` 界定，空白字符只用于分隔记号，缩进不具有语法含义，语句末尾不写分号。类型系统是可选的：可以完全不做类型注解，也可以按 `a : int = 5` 的形式书写注解，由编译器完成类型推断与编译期类型验证，并支持 `list[str]` 这类参数化类型。语言提供三种组织代码的手段：函数（`function`）、类（`class`，支持多重继承）和模块（`import`）。

### 主要特性

- 内置数据结构：列表 `[1, 2, 3]`、字典 `{"a": 1}`、集合 `{1, 2, 3}`，字符串支持切片 `s[1:5:2]` 与方法链式调用
- 异常处理：`try` / `catch e` / `finally` / `throw`，支持按异常类型匹配，允许编写多个 catch 块
- 标准库：re（正则表达式）、socket（TCP/UDP/DNS）、http、math（数学）、array（数组/矩阵）、fs（文件系统）、path（路径处理）、time（时间）、os（操作系统）、json（JSON）
- 控制流：`if` / `else` 条件分支，`while` 循环，`for x : arr` 迭代与 `for x : ~arr` 反向迭代，支持 `break` / `continue`；条件部分不使用括号

### 语法速览
```
# 方括号 [ ] → 列表字面量和下标访问
# 圆括号 ( ) → 表达式分组、函数调用、类初始化、模块初始化
# 花括号 { } → 代码块、字典/集合字面量、格式化字符串插值
#
# <: 输出 | >: x 输入（读取目标为其后的变量名） | %"text {x}" 格式化字符串
```

### 标识符命名规则

标识符是变量名、函数名、类名、模块名等的统称，命名须遵循以下规则。

基本规则：

- 首字符必须是字母（`a-z`、`A-Z`）、下划线 `_` 或 Unicode 字母（UTF-8 多字节序列）
- 其余字符可以是字母、数字（`0-9`）、下划线或 Unicode 字母
- 用正则表达式描述，ASCII 部分为 `[a-zA-Z_][a-zA-Z0-9_]*`；一个 Unicode 字母（含多字节序列）整体算作一个标识符字符
- 标识符区分大小写：`foo` 与 `Foo` 是两个不同的标识符
- 支持 Unicode。标识符可包含 Unicode 字母：非 ASCII 字符按 Unicode 的 XID_Start / XID_Continue 字符类（Unicode 16.0）判定；UTF-8 序列必须合法，词法器按 RFC 3629 严格校验，过长编码、代理区、超界与截断序列一律拒绝。关键字全部为 ASCII，因此合法的 Unicode 标识符不会与关键字冲突（如 `ifπ` 是一个标识符）。标识符不做 NFC/NFD 归一化：组合形式与分解形式（如 `é` U+00E9 与 `e`+U+0301）是不同的标识符。不可见的格式字符（零宽空格、双向控制符等）以及符号、emoji 都不是标识符字符，在词法阶段报错
- 长度无显式限制：词法器采用动态行缓冲，单行长度不受限；实测 5000 字符的单行标识符可正常处理（见 `tests/lexer/test_long_string_line.al`）

保留字：关键字列表中定义的所有关键字均不能用作标识符；其中 `true`、`false`、`not` 在词法分析中优先级高于标识符匹配，同样不可用作标识符。

模块名与目录名遵循 ASCII 标识符规则，只能由字母、数字、下划线组成（Unicode 标识符特性不适用于模块/目录命名），不允许使用 `-`、`.` 或其他特殊字符。例如 `utils`、`math_v2` 有效，`my-utils`、`math.v2` 无效。

私有成员约定：以 `_` 开头的标识符（如 `_balance`、`_helper`、`__internal`）为私有成员，包括双下划线 `__` 开头的形式。模块级私有的 `_var`、`_func()` 只能在定义它的模块内部访问；类级私有的 `_attr`、`_method()` 只能在类方法内部访问（可写作 `_attr` 或 `this._attr`）。从外部访问 `_` 开头的成员（如 `module._var`、`obj._attr`）会产生编译错误，动态路径上则为运行时错误。这类标识符本身仍符合标识符命名规则，只是带有访问限制的语义。

---


## 文档结构

| 部分 | 章节 |
|---|---|
| 第一部分 · 语言核心 | 1 注释 · 2 字面量 · 3 变量与类型 · 4 运算符与表达式 · 5 控制流 · 6 函数 · 7 类 · 8 异常与错误处理 |
| 第二部分 · 程序组织 | 9 列表 · 10 字符串 · 11 字典 · 12 集合 · 13 模块与包 · 14 协程与并发 |
| 第三部分 · 标准库 | 15 内置函数 · 16 标准库模块 |
| 第四部分 · 工具与运行时 | 17 内存与泄漏治理 · 18 CLI 与运行方式 · 19 环境变量 · 20 实现架构 · 21 原生模块开发 · 25 语言服务（als） |
| 第五部分 · 参考与附录 | 22 语法速查 · 23 命名约定 · 24 附录：完整示例 · 26 版本信息 |

---

**第一部分 · 语言核心**

---

## 1. 注释

支持多种注释语法。包括单行注释：`//`，`#`，和块注释：`/*...*/`，三引号块注释：`'''...'''` / `"""..."""`。多种注释风格可以在同一文件中混用，但建议风格统一。

### 1.1 单行注释

`//` 和 `#` 两种注释用于单行注释。

#### 1.1.1 # 注释

使用 `#` 开头的单行注释。

```al
# 这是单行注释
x = 10  # 行尾注释

a = 90  # 行尾注释
    + 10
```

示例：
```al
# Comment before code
val = 100  # inline comment
# Multiple comments
# Comment line 1
# Comment line 2
```

#### 1.1.2 // 注释

使用 `//` 开头的单行注释。

```al
// 这是单行注释
x = 10  // 行尾注释

a = 90  // 行尾注释
    + 10
```

示例：
```al
// Single line // comment
a = 5  // inline comment after code
// Multiple // comments
// Comment line 1
// Comment line 2
```

### 1.2 块注释

`/*...*/` 块注释和 `'''...'''` / `"""..."""` 三引号块注释一样，支持单行和多行，作用相似。

#### 1.2.1 `/*...*/` 块注释

C 语言风格的块注释，支持单行和多行：

```al
/* 单行块注释 */
x = 5 /* 行内注释 */ + 3

/*
  多行
  块注释
*/
y = 10
```

语法规则：
- 以 `/*` 开始，以 `*/` 结束
- `/*` 和 `*/` 之间的内容（包括换行）全部被词法分析器忽略，不产生任何 Token
- 块注释可以出现在代码中间：`x = 5 /* 注释 */ + 3`
- `/*` 不会嵌套，第一个 `*/` 结束注释

#### 1.2.2 `'''...'''` / `"""..."""` 三引号块注释

三引号块注释用于跳过/注释大段代码，支持单行和多行：

```al
'''SKIP
function SkippedCode() {
  return 42
}
'''

"""跳过
for i : arr {
  process(i)
}
"""
```

语法规则：
- 使用连续三个单引号 `'''` 或三个双引号 `"""` 包裹
- 开闭引号必须匹配（`'''` 配 `'''`，`"""` 配 `"""`）
- 内容全部被词法分析器忽略，不产生任何 Token（与 `/* */` 同理）
- 适合临时禁用大段代码，或作为多行注释使用
- 三引号注释与字符串字面量 `''`（空字符串）不冲突：仅当连续三个相同引号时才触发

### 1.3 文档注释

文档注释是紧贴声明上方的一段连续 `#` 单行注释块。它对解释器完全是普通注释，不改变任何语义；工具链（als 语言服务的 hover 与补全）把它识别为该声明的文档并对外提供。

```al
# 计算两个数的和。
# 参数：
#   a - 左操作数
#   b - 右操作数
# 返回：a + b
function add(a, b) {
    return a + b
}

# 最大重试次数
const kMaxRetry = 3
```

识别规则：
- 注释块与声明之间不允许出现空行（出现空行则视为独立注释块，不附着于声明）
- 文档注释块附着于紧随其后的第一个声明（函数、类、图、`const`/变量声明、类成员）
- 块内每行去掉前导 `#` 与一个可选空白后按原样拼接为文档文本
- 文档注释不参与编译产物，不影响运行行为，仅在工具链元数据中出现

---

## 2. 字面量

### 2.1 整数字面量

支持正整数和零，负整数通过一元运算符实现。

```al
pos_int = 42
zero = 0
large_int = 999999
neg_int = -17  # 使用一元负号
```

整数也支持十六进制（`0x` / `0X` 前缀）、八进制（`0o` / `0O` 前缀）与二进制（`0b` / `0B` 前缀），前缀后至少须有一位对应进制的数字（前导零八进制如 `010` 不是合法字面量，见下方校验规则）：

```al
hex1 = 0xFF          # 255
hex2 = 0x0A          # 10
hex3 = 0Xff          # 大写 X、小写字母皆可
hex4 = 0xDEADBEEF    # 3735928559

oct1 = 0o17          # 15
oct2 = 0O755         # 493（POSIX 权限位写法）
oct3 = 0o0           # 0

bin1 = 0b1010        # 10
bin2 = 0B11111111    # 255
```

> 整数范围：`int` 类型采用 NaN-boxing 编码，Int47 内联与堆装箱两种表示并存。`[-2^47, 2^47-1]` 范围内的整数直接内联在 8 字节 Slot 中；超出该范围（最大到完整 int64 范围 `[-2^63, 2^63-1]`）的整数自动改为堆装箱表示（`kTagInt64Box`），运算结果精确、无截断。int64 算术按二补码环绕，例如 `INT64_MAX + 1 == INT64_MIN`。详见 §21.3。
>
> 字面量校验：
> - 字面量超出 uint64 范围（如 `99999999999999999999`）是编译错误，报 `integer literal out of range for int64`
> - 十进制字面量不允许前导零（如 `0123`、`09`），报 `leading zeros are not allowed`；八进制、二进制、十六进制分别使用 `0o`/`0b`/`0x` 前缀，前导零的十进制形式不存在
> - `0x`/`0X`、`0o`/`0O`、`0b`/`0B` 前缀后必须跟对应进制的数字（如 `0x`、`0o`、`0b`），否则报 `invalid numeric literal '0o': expected octal digits after the prefix`，hex/binary 同理
> - 数字与标识符字符粘连（如 `123abc`、`1e`、`1excel`），或进制前缀后尾随非法字符（如 `0x1G`、`0o18`、`0b129`、`0b12x`），报 `invalid numeric literal`，不会拆分为「截断数字 + 裸名语句」
> - 超过 int64 但仍在 uint64 范围内的字面量按二补码环绕，如 `9223372036854775808` 得 `INT64_MIN`
> - 注意区分：`int()` 的字符串转换遵循严格解析（仅接受单个字面量、无隐式八进制、`0o` 前缀按八进制解析，见 §15.2），与本节的字面量校验规则不同

### 2.2 浮点数字面量

支持标准浮点数格式，包括小数形式和科学计数法（指数部分为 `e`/`E`，后接可选的正负号和至少一位数字；只要含指数部分就是浮点类型，小数点可以省略）。

```al
float1 = 3.14
float2 = 0.001
large_float = 12345.6789
neg_float = -2.718  # 使用一元负号
sci1 = 1e18         # 1 × 10^18,科学计数法,浮点类型
sci2 = 1.5e-3       # 0.0015
sci3 = 2E+3         # 2000.0
sci4 = 5e0          # 5.0
```

> 字面量校验：
> - 指数部分必须完整，`1e`、`1excel` 等数字与字母粘连报 `invalid numeric literal`，不会拆分为「截断数字 + 裸名语句」
> - 以小数点结尾（`5.`）同样拒绝，报 `invalid float literal '5.'`
> - 不支持数字分隔符（`1_000`），报 `invalid character '_' in numeric literal`
> - 字面量幅值超出 double 范围（如 `1e999`）是编译错误，报 `float literal ... out of double range`

### 2.3 字符串字面量

使用双引号或者单引号定义字符串。

```al
str1 = "hello"
str2 = 'world'
empty = ""
spaced = "  hello world  "
multi_word = "the quick brown fox"
```

字符串支持 `\n`、`\t`、`\u` 等转义序列，完整转义表见 §10.3；多行字符串写法见 §10.5。

### 2.4 格式化字符串

格式化字符串支持变量和表达式插值，使用 `%"..."` 语法（也可使用 `f"..."` 前缀），插值表达式使用 `{}` 包围。

基本变量插值：
```al
x = 10
str = %"x = {x}"  # 结果: "x = 10"
```

多变量插值：
```al
a = 1
b = 2
c = 3
str = %"a={a}, b={b}, c={c}"  # 结果: "a=1, b=2, c=3"
```

表达式插值：
```al
x = 5
y = 10
str = %"x + y = {x + y}"  # 结果: "x + y = 15"
str2 = %"x * y = {x * y}"  # 结果: "x * y = 50"
```

复杂表达式插值：
```al
a = 10
b = 5
str = %"(a + b) * 2 = {(a + b) * 2}"  # 结果: "(a + b) * 2 = 30"
```

列表元素插值：
```al
arr = [1, 2, 3]
str = %"arr[0] = {arr[0]}"  # 结果: "arr[0] = 1"
str2 = %"arr[1] + arr[2] = {arr[1] + arr[2]}"  # 结果: "arr[1] + arr[2] = 5"
```

函数调用插值：
```al
function Double(n) {
  return n * 2
}
x = 10
str = %"Double({x}) = {Double(x)}"  # 结果: "Double(10) = 20"
```

相邻插值：
```al
a = 1
b = 2
str = %"{a}{b}"  # 结果: "12"
```

转义花括号：
```al
str = %"literal {{ brace }}"  # 结果: "literal { brace }"
str2 = %"{{x = {42}}}"       # 结果: "{x = 42}"
```

多行格式化字符串：
```al
str = %"hello
world"  # 结果包含换行符
```

`f"..."` 与 `f'...'` 前缀与 `%"..."`、`%'...'` 等价，双引号/单引号变体均可使用。插值表达式支持任意子表达式，包括三元运算符 `? :`（见 §4.9）。

### 2.5 布尔字面量

使用 `true` 和 `false` 布尔字面量（注意：二者不是关键字，见 §23.1）。

```al
t = true
f = false
```

### 2.6 列表字面量

列表使用方括号 `[ ]` 定义。

基本列表：
```al
int_arr = [1, 2, 3, 4, 5]
float_arr = [1.1, 2.2, 3.3]
mixed_arr = [1, 2.5, "text", true]
```

空列表：
```al
empty = []
```

单元素列表：
```al
single = [42]  # 单元素列表
```

变量元素：
```al
a = 10
b = 20
var_arr = [a, b, a + b]
```

表达式元素：
```al
expr_arr = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
```

嵌套列表：
```al
nested = [[1, 2], [3, 4]]
```

需要注意三种语法的区分：
- `[expr]` 表示单元素列表
- `(expr)` 用于表达式分组（改变运算优先级）
- `arr[index]` 是下标访问

---

## 3. 变量与类型

### 3.1 变量定义

命名规则：变量名遵循标识符通用规则（见概述「标识符命名规则」）。推荐使用 camelCase 命名风格（如 `userName`、`itemCount`），也支持下划线风格（如 `user_name`）。

使用 `=` 进行变量定义。

```al
x = 10
a = 1
b = 2
c = 3
```

### 3.2 变量赋值

变量可以重新赋值。

```al
val = 100
val = 200  # 重新赋值
result = 5 * 10 + 3  # 表达式赋值
```

#### 3.2.1 多重赋值（解构）

支持一次将多个变量赋值为一个列表中的各个元素：

```al
# 从函数返回值解构
a, b = MakePair(10, 20)          # a=10, b=20

# 从已有列表解构
c = [1, 2, 3, 4, 5]
x, y = c                          # x=1, y=2

# 左侧变量可以少于右侧列表元素
m, n = [10, 20, 30, 40]          # m=10, n=20（多余元素被忽略）

# 带类型注解
p : int, q : float = Pair()      # per-target 类型注解

# 下标/属性作为目标
arr[0], obj.attr = val
```

左侧变量可以是标识符、下标表达式（`arr[i]`）或属性访问（`obj.attr`）。右侧须为可按下标取值的表达式（列表、字符串或返回列表的调用），编译器按 0 基索引逐个提取；右侧不是列表时抛 `TypeError`。

带类型注解的目标与普通赋值同规则：注解约束每一次元素赋值。右侧为列表字面量时，编译期对各元素做注解校验（mismatch 报编译错误，caret 指向违规元素）；元素类型无法静态推断时（如函数调用返回的列表）跳过编译期校验，与普通赋值一致，无运行时复查。

### 3.3 类型注解

支持多种类型注解语法：

#### 3.3.1 值后注解

```al
x = 5 : int       # 值后类型注解
y = 3.14 : float  # 浮点数类型注解
s = "hello" : str # 字符串类型注解
```

#### 3.3.2 类型前置注解

```al
x : int = 5       # 类型前置注解
y : float = 3.14  # 类型前置注解
s : str = "hello" # 类型前置注解
```

#### 3.3.3 仅类型声明

```al
a : int           # 仅类型声明，无初始化
a = 10            # 使用前必须赋值，否则运行时错误
```

#### 3.3.4 函数参数类型注解

```al
function Foo(a : int, b : float) {
  return a + b
}
```

> 注意：参数位置的类型注解是真实约束（不是文档性标注）：
>
> 1. **注解名校验**：内置注解名（`int`/`float`/`bool`/`str`/`bytes`/`list`/`set`/`dict`/`tensor`/`void`，含 `string` 别名）之外的名字若非 PascalCase 类名，编译期即报指导性错误（拒绝非法类型名，如 `'strng'`）
> 2. **类名注解**：PascalCase 标识符（非内置注解名）按用户类处理——运行时按实参的类名做 MRO 匹配（父类链可满足）
> 3. **运行时校验**：调用进入被调函数时对**每个实参**校验注解（默认值填充与未注解参数跳过）；不匹配抛可捕获 `TypeError: parameter '<名>' expects '<类型>', got '<类型>'`，报告在调用点位置。数值不做提升（`x : float` 注解的参数不接受 int 实参，与变量注解的双向严格一致）。参数化容器注解（`list[int]`/`dict[str, int]`/`set[int]` 等）额外做元素级校验：list/set 逐成员、dict 逐键值对按元素注解递归检查，类元素按 MRO 匹配，`*` 通配与未参数化的容器注解（裸 `list`）不校验元素；元素不匹配的消息为 `parameter '<名>' expects '<注解>', got element '<类型>'`
> 4. **编译期字面量检查**：关键字参数路径上可静态解析的调用点，字面量实参与注解矛盾时为编译错误（非字面量实参由运行时校验覆盖）

#### 3.3.5 函数返回类型注解

```al
function Bar() : int {
  return 42
}

function Process() : str {
  return "result"
}

function Empty() : void {
  # 无返回值函数
}
```

非 void 返回注解在运行时检查实际返回类型，不匹配则报 `TypeError`（如 `function Bar() : int` 返回字符串）。`: void` 注解当前不做返回值检查，仅作标注。

合法注解类型名（变量注解与返回注解通用）：

- 小写规范拼写：`int`、`float`、`bool`、`str`、`bytes`、`list`、`set`、`dict`、`tensor`、`void`
- `string` 是 `str` 的合法别名（两者等价）
- 类名不支持作为注解类型（当前版本）：变量注解、仅类型声明与返回注解位置出现类名或清单之外的名字均为编译错误（报指导性错误并列出合法清单）；参数注解位置支持 PascalCase 类名（按用户类做运行时 MRO 匹配，见 §3.3.4）
- 大小写变体（`Int`/`Float`/`Bool`/`String`/`Void`/`Tensor` 等）非法，报 `'X' is incorrect, use '<canonical>'` 指引错误（见 §24 命名约定）

> 注意：调用参数位置不支持后缀类型注解（如 `foo(5 : int)`）。需要类型转换时使用内置函数：`foo(int(x))`、`foo(float(x))`、`foo(str(x))`。

### 3.4 变量作用域

全局变量：
```al
global_var = 999  # 全局变量
```

局部变量：
```al
function Inner() {
  local_var = 111  # 局部变量
  return local_var
}
```

作用域嵌套：
```al
outer_var = "outer"

function Level1() {
  level1_var = "level1"
  
  function Level2() {
    level2_var = "level2"
    <: %"level2: {outer_var}"  # 可访问外层变量
  }
  
  Level2()
}
```

块不引入新作用域（函数级作用域模型）：

作用域以函数为界。`if`/`while`/`for` 体内（以及裸 `{}` 块）创建的变量在块外同样可见，块结束后仍然存活；块内读写外层变量就地生效（不产生按块副本）。跨函数边界才需要 `extern`（见 6.7）或闭包捕获机制。

### 3.5 const 只读绑定

`const` 修饰变量声明时创建只读绑定：声明之后对该名字的任何写入都是编译错误。生效形式：`const x = 值`、`const x : T = 值`、`const x : T`（仅声明，读取未初始化的 const 同样按未定义变量处理）、`const a, b = 列表`。类属性与其余形式（如 `const function`）暂不支持，保持静默忽略。

```al
const PI = 3.14
const MAX : int = 100

PI = 3        # ❌ 编译错误：cannot assign to constant 'PI'
MAX += 1      # ❌ 编译错误：cannot assign to constant 'MAX'
```

const 拒绝的写入路径包括：同作用域重赋值与复合赋值、for-in 元素复用 const 槽位（§5.2.2）、嵌套函数经 `extern` 写入 const 外层变量（§6.7）。const 绑定在声明时必须创建新绑定：对已存在的同名变量使用 `const` 是编译错误。`const` 是编译期约束，读取没有任何运行时开销。

```al
if true {
  block_var = 1      # 在 if 体内创建
}
<: block_var          # 1 —— 块结束后仍可见

for i : [1, 2, 3] { }
<: i                  # 3 —— for 元素变量循环后存活（见 5.2.2）
```

---

### 3.6 void 类型

void 是特殊类型，表示"无值"或"未找到"（常见误写：Python/JS 风格的 `None`/`null`/`undefined`——得到引导性错误 `ALang uses 'void' for the absence of a value`）。

```al
x = void           # void 字面值
<: void             # 输出 "void"

# void 比较
void == void        # true
void != void        # false
void != 0           # true
void == 0           # false

# void 在条件中为 falsy
if void { }         # 不执行
not void            # true

# void 类型注解表示无约束
function Foo() : void { }  # 可以返回任意类型
d.get("missing") == void   # true
```

### 3.7 参数化类型注解

支持 `list[T]`、`list[*]`、`dict[K,V]` 等参数化类型注解形式：

```al
a : list[str] = ["hello", "world"]
b : list[*] = [1, "hello", true]     # * 表示通配符（接受任意类型）
c : list[bool, str, int] = [true, "hi", 42]
d : list[dict] = [{"k": 1}]          # 嵌套类型

e : dict = {"k": 1}                  # 无参数时仅检查基础类型

function Foo() : list[str] { return ["a", "b"] }
```

参数化校验范围：

- `list[T]` / `set[T]`：校验元素类型。列表/集合字面量的元素逐一推断并匹配；混合元素推断为通配，通配推断仅与 `[*]` 形式的注解兼容（如 `[1, "a"]` 不能赋给 `list[int]`，可以赋给 `list[*]`）；空字面量匹配任何参数化注解
- `dict[K, V]`：校验键与值类型（与 list/set 对齐；`{}` 空字典匹配任何参数化注解）
- 多参数位置形式（`list[bool, str, int]`）：按位置对应元素校验
- 基础类型不匹配（如 list 值赋给 dict 注解）始终为编译错误

### 3.8 编译时类型推断与验证

编译器在编译时验证类型注解与表达式是否匹配：

```al
x : int = 5          # OK
# x : int = "hello"  # COMPILE ERROR: expected 'int' but inferred 'str'
# x : list[str] = [1, 2, 3]  # COMPILE ERROR: expected 'list[str]' but inferred 'list[int, int, int]'
x : list[*] = [1, "hello"]   # OK（通配符接受任意类型）
x : void = 5         # OK（void 注解无约束）
```

类型推断规则：
- 字面量：`5` → int, `3.14` → float, `true` → bool, `"hi"` → str, `b"ab"` → bytes
- f-string `%"..."` 与任一侧为 str 的 `+` 表达式 → str（f-string 由词法器展开为 `"文本" + fstr(expr)` 拼接链）
- 列表/集合：按元素逐一推断（`[1, 2, 3]` → 每元素 int；`[1, "a"]` → 逐元素 int、str，仅与 `[*]` 参数或逐元素兼容的注解匹配，多参位置形态须覆盖每个元素）
- 字典：`{"k": 1}` → `dict`（按列推断 `[keyType, valType]`，键值各自一致、混合则通配）
- 集合：`{1, 2, 3}` → 逐元素同列表

校验规则细则：

- 注解校验不做数值提升，双向严格：`x : float = 5` 与 `x : int = 5.5` 均为编译错误。需要其他数值类型时，书写对应字面量（`5.0`）或做显式转换（`int(x)`/`float(x)`）
- 注解一经声明，后续赋值受同一约束（重赋值没有豁免）：带注解初始化、裸声明后赋值、普通重赋值都走同一校验。已有注解变量上的后缀注解（`a = "s" : int`）是重注解：值先受旧注解校验（因此不能放宽既有约束，除非旧注解为 void 或无约束），通过后再按新注解校验并切换约束
- 合法注解类型名与拼写规则见 §3.3.5（小写规范拼写，`string` 为别名；变体拼写与未知名都是编译错误，参数化注解的参数名适用同样规则，`list[foo]`、`list[Int]` 均报错）
- 通配推断仅与 `[*]` 注解兼容（§3.7 参数化校验范围）

## 4. 运算符与表达式

### 4.1 算术运算符

#### 4.1.1 加法 (+)

```al
int_add = 10 + 20           # 整数加法: 30
float_add = 3.14 + 2.86     # 浮点加法: 6.0
mixed_add = 10 + 3.5        # 混合加法: 13.5
chain_add = 1 + 2 + 3 + 4   # 链式加法: 10
```

#### 4.1.2 减法 (-)

```al
int_sub = 20 - 10           # 整数减法: 10
float_sub = 3.14 - 1.14     # 浮点减法: 2.0
neg_sub = 5 - 10            # 结果: -5
chain_sub = 100 - 20 - 10   # 链式减法: 70
```

#### 4.1.3 乘法 (*)

```al
int_mul = 10 * 5            # 整数乘法: 50
float_mul = 2.5 * 4.0       # 浮点乘法: 10.0
zero_mul = 100 * 0          # 零乘法: 0
chain_mul = 2 * 3 * 4       # 链式乘法: 24
```

#### 4.1.4 除法 (/)

```al
int_div = 20 / 5            # 整数除法: 4.0
float_div = 3.14 / 1.57     # 浮点除法: 2.0
rem_div = 10 / 3            # 真除法（浮点除法）: 3.333...
chain_div = 100 / 10 / 2    # 链式除法: 5.0
```

#### 4.1.5 模运算 (%)

```al
mod1 = 10 % 3               # 结果: 1
mod2 = 10 % 20              # 结果: 10
mod3 = 20 % 5               # 结果: 0
mod4 = 100 % 7              # 结果: 2
```

### 4.2 混合算术运算与类型强制规则

```al
mix1 = 10 + 5 - 3           # 结果: 12
mix2 = 100 / 5 * 2          # 结果: 40.0
complex = 10 + 5 * 2 - 8 / 4  # 运算符优先级: 10 + 10 - 2 = 18
```

类型强制规则：

二元算术运算（`+`、`-`、`*`、`/`、`%`）的操作数类型决定结果类型：

| 左操作数 | 右操作数 | 结果类型 | 说明 |
|----------|----------|----------|------|
| int | int | int（`/` 例外→float） | int/int 用 `/` 返回 float，不截断 |
| int | float | float | int 提升为 float |
| float | int | float | int 提升为 float |
| float | float | float | — |
| str | str | str（仅 `+`） | 字符串拼接 |
| str | int/float/bool | error | 不自动拼接，需用 `str(x)` 或 `fstr()` 显式转换 |
| int/float | str | error | 同上 |
| bool | bool | error | bool 不参与算术，需用 `int(b)` 显式转换 |
| 其他类型 | 任意 | error | 对象、集合、字典等不可参与算术（列表例外，见下方特殊行为） |

特殊行为：
- `int + int` → int（除 `/` 外所有算术运算）
- `int / int` → float（如 `10 / 2` = `5.0`，不是 `5`）
- 除零 → ZeroDivisionError（`division by zero`），int 和 float 均触发
- 字符串拼接仅支持 `+` 运算符，不支持 `-`/`*`/`/`
- 列表拼接：`[1,2] + [3,4]` → `[1,2,3,4]`（仅 `+`，返回新列表）
- 列表追加：`[1,2] + 3` → `[1, 2, 3]`（仅 `+`，list + 标量追加单元素，返回新列表）

比较运算类型规则：

| 左 | 右 | 行为 |
|----|----|------|
| int | int | 数值比较 |
| int | float | 提升为 float 比较 |
| float | int | 提升为 float 比较 |
| float | float | 数值比较 |
| str | str | `strcmp` 字典序比较 |
| bool | bool | 布尔比较（false < true） |
| 同类型（对象等） | 同类型 | 指针相等性比较（`==`/`!=`），排序比较返回 false |
| 不同类型 | 不同类型 | `==` → false，`!=` → true，排序比较 → false |
| void | 任意 | `void == void` → true；对非 void 值：`void == X` → false、`void != X` → true；排序 → false |

运算符优先级：
- 最高：一元运算符 (`-`, `not`, `!`, `~`)
- 高：乘法/除法 (`*`, `/`, `%`)
- 中上：加法/减法 (`+`, `-`)
- 中：移位 (`<<`, `>>`)
- 中下：比较运算符
- 低：位与 (`&`)
- 更低：位异或 (`^`)
- 再低：位或 (`|`)
- 次低：逻辑与 (`&&`)
- 低：逻辑或 (`||`)
- 最低：三元条件 (`? :`，右结合，§4.9)

注意：`&&` 与 `||` 是两个优先级档，`&&` 比 `||` 结合更紧密。例如 `true || false && false` 按 `true || (false && false)` 求值，结果为 `true`。三元条件低于所有二元运算符：`a ? b : c` 的条件子表达式按完整表达式解析（如 `1 || false ? "x" : "y"` 按 `(1 || false) ? "x" : "y"`），两个分支同为完整表达式，因此嵌套三元右结合。

> `and`/`or` 不是 ALang 运算符：书写 `a and b` 会得到引导性编译错误 `'and' is not an operator; use '&&'`（`or` 同理指向 `||`）。一元 `not` 是关键字运算符，与之不对称属刻意取舍。

### 4.3 位运算符

#### 4.3.1 按位与 (&)

```al
band1 = 5 & 3               # 0101 & 0011 = 0001 → 1
band2 = 12 & 10              # 1100 & 1010 = 1000 → 8
band3 = 255 & 15             # 1111 1111 & 0000 1111 = 15
band4 = 0xFF & 0x0F          # 255 & 15 = 15
```

#### 4.3.2 按位或 (|)

```al
bor1 = 5 | 3                # 0101 | 0011 = 0111 → 7
bor2 = 12 | 10               # 1100 | 1010 = 1110 → 14
bor3 = 0 | 255               # 255
bor4 = 128 | 64 | 32         # 224
```

#### 4.3.3 按位异或 (^)

```al
bxor1 = 5 ^ 3               # 0101 ^ 0011 = 0110 → 6
bxor2 = 12 ^ 10              # 1100 ^ 1010 = 0110 → 6
bxor3 = 255 ^ 255            # 0
bxor4 = 0xFF ^ 0x0F          # 240
```

#### 4.3.4 左移 (<<)

```al
shl1 = 1 << 1               # 1 * 2^1 = 2
shl2 = 1 << 8               # 1 * 2^8 = 256
shl3 = 3 << 2               # 3 * 2^2 = 12
shl4 = 1024 << 1            # 2048
```

#### 4.3.5 右移 (>>)

```al
shr1 = 16 >> 2              # 16 / 2^2 = 4
shr2 = 1024 >> 5            # 1024 / 32 = 32
shr3 = 7 >> 1               # 7 / 2^1 = 3
shr4 = 100 >> 3             # 100 / 8 = 12
```

移位计数限制：移位计数必须在 `[0, 63]` 范围内，越界抛出 `ValueError`（`shift count out of range`，如 `1 << 64`、`1 >> -1`）。`>>` 为算术右移（符号位扩展，负数右移保持符号）；`<<` 结果按二补码 64 位环绕（如 `1 << 63 == INT64_MIN`）。

#### 4.3.6 按位非 (~)

`~` 运算符对整数进行按位取反（补码运算）：

```al
bnot1 = ~0                  # -1
bnot2 = ~1                  # -2
bnot3 = ~(-1)               # 0
bnot4 = ~255                # -256
```

注意：`~` 对列表执行反转操作（`~arr` 返回逆序列表），对整数执行按位非。

#### 4.3.7 混合位运算

```al
mix1 = (5 & 3) | (2 ^ 1)   # 1 | 3 = 3
mix2 = (1 << 3) & 15        # 8 & 15 = 8
mix3 = ~0xFF & 0xFF         # -256 & 255 = 0
mix4 = 1 | 2 | 4 | 8        # 15（位掩码组合）
```

### 4.4 比较运算符

#### 4.4.1 等于 (==)

```al
eq1 = 10 == 10              # true
eq2 = 10 == 20              # false
eq3 = 3.14 == 3.14          # true
eq4 = "hello" == "hello"    # true
eq5 = "hello" == "world"    # false
```

#### 4.4.2 不等于 (!=)

```al
neq1 = 10 != 20             # true
neq2 = 10 != 10             # false
neq3 = 3.14 != 2.71         # true
neq4 = "hello" != "world"   # true
```

#### 4.4.3 小于 (<)

```al
lt1 = 5 < 10                # true
lt2 = 10 < 5                # false
lt3 = 10 < 10               # false
lt4 = 1.5 < 2.5             # true
```

#### 4.4.4 大于 (>)

```al
gt1 = 10 > 5                # true
gt2 = 5 > 10                # false
gt3 = 10 > 10               # false
gt4 = 2.5 > 1.5             # true
```

#### 4.4.5 小于等于 (<=)

```al
le1 = 5 <= 10               # true
le2 = 10 <= 10              # true
le3 = 15 <= 10              # false
```

#### 4.4.6 大于等于 (>=)

```al
ge1 = 10 >= 5               # true
ge2 = 10 >= 10              # true
ge3 = 5 >= 10               # false
```

#### 4.4.7 组合比较

使用逻辑运算符组合多个比较：

```al
x = 5
if 0 < x && x < 10 {
  <: "x is between 0 and 10"
}

y = 15
in_range = y >= 10 && y <= 20  # true
```

警告：不支持链式比较语义。链式写法 `0 < x < 10` 不会按 `(0 < x) && (x < 10)` 求值，而是按 `(0 < x) < 10` 求值：左边的 bool 与右边的 int 做排序比较，结果不可靠（实测对满足条件的 `x` 也返回 `false`，静默出错）。范围判断必须用 `&&` 组合。

### 4.5 逻辑运算符

#### 4.5.1 逻辑与 (&&)

```al
and1 = true && true         # true
and2 = true && false        # false
and3 = false && true        # false
and4 = false && false       # false
and5 = 5 > 3 && 10 > 5      # true
```

#### 4.5.2 逻辑或 (||)

```al
or1 = true || true          # true
or2 = true || false         # true
or3 = false || true         # true
or4 = false || false        # false
or5 = 5 > 10 || 10 > 5      # true
```

#### 4.5.3 逻辑非 (not / !)

`not` 关键字和 `!` 符号均为逻辑非运算符，功能完全等价：

操作数真值判定与条件上下文（§4.5.4 `if`/`while`/`&&`/`||`）一致：空串 falsy、非空串 truthy（bytes 同）；容器既不能作条件也不能作 `not` 操作数（抛 `TypeError`）。

```al
not1 = not true             # false
not2 = not false            # true
not3 = not (5 > 10)         # true
not4 = not (10 > 5)         # false
not5 = not not true         # true
not6 = not not false        # false

# ! 等价写法
bang1 = !true               # false
bang2 = !false              # true
bang3 = !(5 > 10)           # true
bang4 = !!true              # true
```

#### 4.5.4 短路求值

```al
# && 短路：第一表达式为 false 时，第二表达式不求值
result1 = false && true     # false（不求值右边）

# || 短路：第一表达式为 true 时，第二表达式不求值
result2 = true || false     # true（不求值右边）
```

#### 4.5.5 复杂逻辑表达式

```al
complex1 = true && false || true      # true
complex2 = false || true && true      # true
complex3 = (true && false) || true    # true
complex4 = true && (false || true)    # true
complex5 = not (true && false)        # true
complex6 = not false && not false     # true
```

### 4.6 赋值运算符

#### 4.6.1 简单赋值 (=)

```al
x = 10
y = 3.14
str = "hello"
```

#### 4.6.2 复合赋值运算符

加法赋值 (+=)：
```al
x = 10
x += 5      # x = 15
y = 3.14
y += 0.86   # y = 4.0
z = 10
z += 5 * 2  # z = 20（表达式赋值）
```

减法赋值 (-=)：
```al
a = 20
a -= 5      # a = 15
b = 10.5
b -= 2.5    # b = 8.0
```

乘法赋值 (*=)：
```al
m = 5
m *= 4      # m = 20
n = 2.5
n *= 2.0    # n = 5.0
```

除法赋值 (/=)：
```al
d = 20
d /= 4      # d = 5.0
e = 15.0
e /= 3.0    # e = 5.0
```

模赋值 (%=)：
```al
r = 17
r %= 5      # r = 2
s = 10
s %= 20     # s = 10
```

位与赋值 (&=)：
```al
b = 5       # 0101
b &= 3      # b = 1 (0101 & 0011 = 0001)
```

位或赋值 (|=)：
```al
c = 5       # 0101
c |= 3      # c = 7 (0101 | 0011 = 0111)
```

位异或赋值 (^=)：
```al
d = 5       # 0101
d ^= 3      # d = 6 (0101 ^ 0011 = 0110)
```

左移赋值 (<<=)：
```al
e = 1
e <<= 4     # e = 16 (1 * 2^4)
```

右移赋值 (>>=)：
```al
f = 256
f >>= 3     # f = 32 (256 / 2^3)
```

> 目标合法性：复合赋值的目标与普通赋值遵循同一白名单，只有三种形态：变量名（§4.6.1）、属性（`obj.attr`，§7）与下标（`arr[i]`，§10.2/§11.2）。字面量（`1 += 2`）或调用结果（`f() += 1`）等不可存储的目标是编译错误（`invalid augmented-assignment target`，带行列位置），不会被静默丢弃。

#### 4.6.3 链式复合赋值

```al
val = 100
val += 10   # 110
val -= 5    # 105
val *= 2    # 210
val /= 10   # 21.0
```

#### 4.6.4 自增/自减写法建议

自增/自减操作推荐使用复合赋值运算符，而非展开的 `i = i + 1` / `i = i - 1`：

```al
i += 1   # 等价于 i = i + 1
i -= 1   # 等价于 i = i - 1
```

> 注意：ALang 不支持 `++` / `--` 运算符（词法层没有对应的 token），使用会报错。

对于有界计数循环，更推荐直接使用 `for i : range(...)`（见 §5.2.3），完全省略手动增量：

```al
# 手写 while + 自增
i = 0
while i < n {
  process(i)
  i += 1
}

# 推荐：for + range
for i : range(n) {
  process(i)
}
```

### 4.7 一元运算符

#### 4.7.1 一元负号 (-)

```al
x = 10
y = -x          # y = -10
neg5 = -5
z = -neg5       # z = 5（双重否定）
sum = 10 + 20
a = -sum        # a = -30
```

注意：`(expr)` 是表达式分组（与 `[expr]` 单元素列表区分），因此可以直接对括号内的表达式应用一元运算符：

```al
# 正确方式（表达式分组）:
result = -(10 + 20)  # result = -30

# 复杂表达式:
result2 = -((10 + 20) * 2)  # result2 = -60
```

### 4.8 I/O 运算符

#### 4.8.1 输出运算符 (<:)

使用 `<:` 进行标准输出。

```al
<: "hello world\n"     # 输出字符串
<: 100                  # 输出整数
<: "\n"                 # 输出换行
<: 5 + 10               # 输出表达式结果
<: "\n"
```

多值输出：
```al
<: "value1: "
<: 10
<: ", value2: "
<: 20
<: "\n"
```

输出变量：
```al
x = 42
<: "x = "
<: x
<: "\n"
```

> 常见误写：shell/浏览器风格的 `echo`/`console.log`——得到引导性错误 `use 'print(x)' or '<: x' for output`；语句级输出用 `print(...)`（空格分隔、无换行），`<:` 面向流式与精确拼接。

输出列表：
```al
arr = [1, 2, 3, 4, 5]
<: "list = "
<: arr
<: "\n"
```

在循环中输出：
```al
i = 0
while i < 5 {
  <: "iteration "
  <: i
  <: "\n"
  i = i + 1
}
```

在条件中输出：
```al
x = 10
if x > 5 {
  <: "x is greater than 5\n"
} else {
  <: "x is not greater than 5\n"
}
```

格式化字符串输出：
```al
val = 123
<: %"direct output: {val}\n"
```
注： `print()` 是内置函数，作用等同于 `<:` ，用于标准输出。
`input()` 是内置函数（表达式形式），返回读取值并自动推断类型；`>:` 运算符（语句形式）的读取目标是其后的变量名，详见下节。

#### 4.8.2 输入运算符 (>:)

`>:` 是输入语句：`>:` 之后紧跟目标变量名，读取一行标准输入存入该变量。

> 解析规则（按内容推断，不看声明类型）：`>:` 会忽略目标变量的类型注解，按行内容自动解析：带引号解析为 str、含 `.` 解析为 float、否则解析为 int。类型注解只是形式上的文档标注。

```al
name = ""
>: name                 # 读取一行文本存入 name

age = 0
>: age                  # 输入 "25" → int 25；输入 "3.5" → float 3.5

height = 0.0
>: height               # 输入 "3" → int 3（内容优先于目标类型）
```

EOF 时抛 `EOFError`；数字解析失败抛 `ValueError`。目标变量无需预先声明类型。

注意：`x = >:input` 形式不可用：`>:` 的读取目标是其后的变量名，不是表达式的值；赋值目标会被静默丢弃，`x` 不会被赋值。

使用 input() 内置函数（表达式形式）：
```al
name = input()          # 表达式形式，自动推断类型
<: type(name).name      # 输出类型名
```

输入验证模式：
```al
num = input()           # 使用 input() 函数
if num > 0 {
  <: "valid\n"
} else {
  <: "invalid\n"
}
```

`input()` 与 `>: x` 的差异：

| 行为 | `input()`（表达式） | `>: x`（语句） |
|------|--------------------|----------------|
| 类型 | 自动推断（数字→int/float，否则 str） | 按行内容推断（引号→str、含 `.`→float、否则 int），忽略声明类型 |
| EOF | 返回 void | 抛出 `EOFError` |
| 解析失败 | 降级为 str | 抛出 `ValueError` |

注意：`>:input` 在协程上下文（见 §14）中使用非阻塞检查（见 §14.3），无输入时自动让出协程；在主协程（顶层代码）中保持阻塞行为不变。在协程中使用 `>:input` 前可配合 `feedInput()` 预置输入，或通过其他协程提供输入。

### 4.9 三元条件运算符 (?:)

`条件 ? 表达式1 : 表达式2`：条件为真时取表达式1的值，否则取表达式2的值。三元运算符，可作为表达式出现在任何需要值的位置：

```al
path = "/home/user/notes.txt"
slash = path.rfind("/")
dir = slash >= 0 ? path[0:slash] : "."
base = slash >= 0 ? path[slash + 1:len(path)] : path

function max2(x, y) { return x > y ? x : y }
tag = n % 2 == 0 ? "even" : "odd"
d = {"mode": 1 > 0 ? "fast" : "slow"}
```

求值语义（惰性）：与 `&&`/`||` 相同的短路机制，仅对被选中的分支求值，另一分支完全不执行（包括副作用）：

```al
calls = 0
function bump(tag) {
  extern calls
  calls = calls + 1
  return tag
}
v = false ? bump("t") : bump("f")   # 仅 bump("f") 执行，calls == 1
```

优先级与结合性：三元优先级低于 `||`（条件子表达式按完整表达式解析），高于赋值；右结合，`a ? b : c ? d : e` 等价于 `a ? b : (c ? d : e)`。分支中再嵌三元无需括号，需要改变与 `||`/比较运算的结合时使用 `( )`：

```al
r = true ? "T" : false ? "F1" : "F2"   # r == "T"（右结合）
m = 1 || false ? "x" : "y"             # (1 || false) ? "x" : "y" → "x"
nested = (1 > 0 ? 10 : 20) + 1         # 11
```

注意：
- 条件真值判定与条件上下文（§4.5.4）一致。
- 分支与下标/切片共用 `:`：`arr[a ? b : c]` 中三元先吞并 `:`（整个三元作为下标表达式）；若需在切片边界使用三元且分支含三元，用括号消歧。
- 编译为条件跳转（`JumpFalse` + `Jump`），仅选中分支进入执行轨迹；与 `&&`/`||` 共享同一短路指令族。

---

### 4.10 运算符优先级

| 优先级 | 运算符 | 说明 |
|--------|--------|------|
| 最高 | `-`, `not`, `!`, `~` | 一元运算符 |
| 高 | `*`, `/`, `%` | 乘除模 |
| 中上 | `+`, `-` | 加减 |
| 中 | `<<`, `>>` | 移位 |
| 中下 | `==`, `!=`, `<`, `>`, `<=`, `>=` | 比较 |
| 低 | `&` | 位与 |
| 更低 | `^` | 位异或 |
| 再低 | `\|` | 位或 |
| 次低 | `&&` | 逻辑与 |
| 低 | `\|\|` | 逻辑或 |
| 最低 | `? :` | 三元条件（右结合，§4.9） |

示例：
```al
# 10 + 5 * 2 = 10 + 10 = 20（乘法优先）
result = 10 + 5 * 2

# 使用位运算符
mask = 1 << 3 | 1 << 1     # 8 | 2 = 10

# 使用逻辑运算符组合比较
if 0 < x && x < 10 {
  <: "x in range"
}
```

---

### 4.11 符号速查表

#### 4.11.1 算术运算符

| 符号 | 用途 | 示例 |
|------|------|------|
| `+` | 加法、字符串拼接 | `1 + 2`, `"a" + "b"` |
| `-` | 减法（二元）、负号（一元） | `5 - 3`, `-x` |
| `*` | 乘法 | `3 * 4` |
| `/` | 除法（结果始终为 float） | `10 / 3` → `3.333...` |
| `%` | 取模（支持 int 和 float） | `10 % 3` → `1` |

#### 4.11.2 比较运算符

| 符号 | 用途 | 示例 |
|------|------|------|
| `==` | 相等比较 | `a == b` |
| `!=` | 不等比较 | `a != b` |
| `<` | 小于 | `a < b` |
| `>` | 大于 | `a > b` |
| `<=` | 小于等于 | `a <= b` |
| `>=` | 大于等于 | `a >= b` |

#### 4.11.3 位运算符

| 符号 | 用途 | 示例 |
|------|------|------|
| `&` | 按位与 | `a & b` |
| `\|` | 按位或 | `a \| b` |
| `^` | 按位异或 | `a ^ b` |
| `~` | 按位非（一元）；对列表执行反转 | `~x`, `~arr` |
| `<<` | 左移 | `a << b` |
| `>>` | 右移（算术右移） | `a >> b` |

#### 4.11.4 逻辑运算符

| 符号 | 用途 | 示例 |
|------|------|------|
| `&&` | 逻辑与（短路求值） | `a && b` |
| `\|\|` | 逻辑或（短路求值） | `a \|\| b` |
| `not` / `!` | 逻辑非（关键字 / 符号一元运算符） | `not a` / `!a` |
| `? :` | 三元条件（惰性求值，右结合，§4.9） | `a ? b : c` |

#### 4.11.5 赋值运算符

| 符号 | 用途 | 示例 | 等价于 |
|------|------|------|--------|
| `=` | 赋值 | `x = 10` | — |
| `+=` | 加法赋值 | `x += 5` | `x = x + 5` |
| `-=` | 减法赋值 | `x -= 5` | `x = x - 5` |
| `*=` | 乘法赋值 | `x *= 5` | `x = x * 5` |
| `/=` | 除法赋值 | `x /= 5` | `x = x / 5` |
| `%=` | 取模赋值 | `x %= 5` | `x = x % 5` |
| `&=` | 位与赋值 | `x &= 5` | `x = x & 5` |
| `\|=` | 位或赋值 | `x \|= 5` | `x = x \| 5` |
| `^=` | 位异或赋值 | `x ^= 5` | `x = x ^ 5` |
| `<<=` | 左移赋值 | `x <<= 2` | `x = x << 2` |
| `>>=` | 右移赋值 | `x >>= 2` | `x = x >> 2` |

#### 4.11.6 I/O 运算符

| 符号 | 用途 | 示例 |
|------|------|------|
| `<:` | 输出运算符（标准输出） | `<: "hello"` |
| `>:` | 输入运算符（标准输入） | `x : int` + `>: x` |

#### 4.11.7 分隔符

| 符号 | 用途 | 示例 |
|------|------|------|
| `,` | 参数/元素/表达式分隔（可选） | `foo(1, 2)`, `[1, 2, 3]` |
| `;` | 模块初始化器内可选参数分隔 | `import m(name="a"; level=3)` |
| `.` | 属性/方法访问 | `obj.attr`, `str.method()` |
| `:` | for-in 循环分隔符 | `for x : arr { }` |
| `:` | 类型注解 | `a : int`, `x = 5 : int` |
| `:` | 切片语法分隔符 | `arr[1:5:2]` |
| `:` | 字典键值对分隔 | `{"key": "value"}` |
| `:` | 函数返回类型注解 | `function foo() : int` |

注意：`;` 在语句末尾会产生编译错误，错误消息为 `"semicolons are not used as separators for statements or expressions. use whitespace and newlines instead — remove ';'"`。分号仅可在模块初始化器（§13.2）的括号内作为可选的参数分隔符使用（与 `,` 等价）。

括号内换行属于纯排版：表达式内的成对括号 `()`、`[]` 与字面量 `{}`（字典/集合）内部，换行与缩进不参与语法：`{` 之后、`,` 之后、键值 `:` 之后均可直接换行续写（词法器在开放括号深度内不启用缩进块机制）。注意行尾 `:` 只有在语句级（无开放括号）才是缩进块起始（如 `function f():` 的缩进块体）；括号内行尾的 `:` 属于普通的键值/注解分隔符。

#### 4.11.8 注释符号

| 符号 | 用途 | 示例 |
|------|------|------|
| `#` | 单行注释 | `# 注释内容` |
| `//` | 单行注释 | `// 注释内容` |
| `#!al` | Shebang 脚本标识（首行 `#!...` 作为注释跳过，无特殊语义，见 §18.6） | `#!al` |

#### 4.11.9 格式化字符串前缀符号

| 符号 | 用途 | 示例 |
|------|------|------|
| `%"` | 格式化字符串前缀（双引号） | `%"value = {x}"` |
| `f"` | 格式化字符串前缀（双引号） | `f"value = {x}"` |
| `%'` | 格式化字符串前缀（单引号） | `%'value = {x}` |
| `f'` | 格式化字符串前缀（单引号） | `f'value = {x}` |

#### 4.11.10 其他符号

| 符号 | 用途 | 示例 |
|------|------|------|
| `\` | 字符串转义引导符 | `"\n"`, `"\t"`, `"\""`, `"\\"` |
| `?` | 三元条件运算符（见 §4.9） | `cond ? a : b` |
| `!` | 逻辑非一元运算符；也作为 `!=` 的一部分 | `!a`, `a != b` |
| `_` | 标识符中的有效字符 | `my_var`, `_count` |

---

## 5. 控制流

### 5.1 条件语句

#### 5.1.1 单 if 语句

```al
x = 10
if x > 5 {
  <: "x is greater than 5"
}
```

条件为假时跳过：
```al
y = 3
if y > 5 {
  <: "should not execute"
}
<: "skipped false condition"
```

表达式条件：
```al
if 5 + 5 == 10 {
  <: "expression condition works"
}
```

#### 5.1.2 if-else 语句

```al
a = 10
if a > 5 {
  <: "true branch taken"
} else {
  <: "false branch"
}

b = 3
if b > 5 {
  <: "true branch"
} else {
  <: "else branch taken"
}
```

复杂条件：
```al
c = 50
if c > 10 && c < 100 {
  <: "complex true condition"
} else {
  <: "else branch"
}
```

#### 5.1.3 if-else-if 链

```al
grade = 85

if grade >= 90 {
  <: "Grade: A"
} elif grade >= 80 {
  <: "Grade: B"
} elif grade >= 70 {
  <: "Grade: C"
} else {
  <: "Grade: F"
}
```

`elif` 与 `else if` 完全等价，可混合使用：

```al
if x > 0 {
  <: "positive"
} else if x == 0 {
  <: "zero"
} elif x < 0 {
  <: "negative"
}
```

> 注意：`elif` 不能单独出现，必须跟在 `if` 或另一个 `elif` 之后；`elif` 前面没有 `if` 是编译错误。

多分支匹配：
```al
val = 50

if val == 100 {
  <: "branch 100"
} else if val == 50 {
  <: "branch 50 taken"
} else if val == 25 {
  <: "branch 25"
} else {
  <: "default branch"
}
```

#### 5.1.4 嵌套 if

```al
x = 10
y = 5

if x > 5 {
  if y > 3 {
    <: "nested if"
  }
}
```

三层嵌套：
```al
level1 = true
level2 = true
level3 = true

if level1 {
  if level2 {
    if level3 {
      <: "three level nesting"
    }
  }
}
```

#### 5.1.5 if 中的空块

使用 `pass` 语句：

```al
x = 10
if x > 5 {
  pass  # 空块
}

y = 5
if y > 10 {
  <: "should not execute"
} else {
  pass  # 空 else 块
}
```

### 5.2 循环语句

#### 5.2.1 while 循环

基本计数循环：
```al
i = 0
while i < 5 {
  <: %"i = {i}"
  i = i + 1
}
<: %"final i = {i}"
```

条件为假时跳过：
```al
count = 0
x = 100
while x < 10 {
  count = count + 1
  x = x - 1
}
<: %"count = {count}"  # count = 0
```

累加器模式：
```al
sum = 0
n = 1
while n <= 10 {
  sum = sum + n
  n = n + 1
}
<: %"sum of 1..10 = {sum}"  # sum = 55
```

乘积累加器：
```al
product = 1
m = 1
while m <= 5 {
  product = product * m
  m = m + 1
}
<: %"product of 1..5 = {product}"  # product = 120
```

嵌套 while：
```al
outer = 0
while outer < 3 {
  inner = 0
  while inner < 2 {
    <: %"outer={outer}, inner={inner}"
    inner = inner + 1
  }
  outer = outer + 1
}
```

复杂条件：
```al
x = 10
y = 0
while x > 0 && y < 5 {
  <: %"x={x}, y={y}"
  x = x - 2
  y = y + 1
}
```

使用 not 条件：
```al
z = 10
while not (z == 0) {
  z = z - 2
}
<: %"final z = {z}"
```

#### 5.2.2 for-in 循环

基本迭代：
```al
arr = [1, 2, 3, 4, 5]

for x : arr {
  <: %"x = {x}"
}
```

> 常见误写：Python/JS 风格的 `for x in arr`——ALang 的分隔符是 `:`，写出 `in` 得到引导性错误 `'in' is not the for-in separator; use ':'`。

内联列表迭代：
```al
for x : [1, 2, 3, 4, 5] {
  <: %"x = {x}"
}
```

迭代器表达式求值一次语义：

`for x : expr` 的迭代器表达式 `expr` 在循环开始前求值恰好一次，整个循环期间复用同一个结果对象。循环体不会重复执行该表达式：

```al
count = 0
function Make() {
  extern count           # 写模块级变量必须 extern（见 §6.7），否则会创建局部同名变量
  count = count + 1      # 副作用：统计调用次数
  return [1, 2, 3]
}
s = 0
for x : Make() {         # Make() 只被调用 1 次，而非每轮重复调用
  s = s + x
}
<: count                 # 1
```

注意：
- 迭代器为简单变量名（`for x : arr`）时直接读取该变量，行为不变。
- 循环体若通过别名修改了被迭代的列表本身，`.len` 每轮重新读取，变异仍然可见。
- `for x : ~expr` 的 `~` 是纯编译期语法糖：编译器剥离 `~`，按递减下标直接遍历原对象本身，不构造逆序副本；操作数 `expr` 同样只求值一次。（作为普通表达式使用的 `~arr` 才会返回新的逆序列表，见下文。）
- 循环元素变量在循环结束后保留最后一次迭代的值（`for x : [7, 8, 9] {}` 之后 `x == 9`）。在循环体内定义的闭包捕获的是元素槽位本身，之后调用时看到的是最后一次迭代的值。
- 元素变量复用同名既有绑定：若函数内已存在与元素同名的局部变量或参数，`for` 元素不创建新绑定，而是复用同一槽位，循环体通过该名字读写的是同一个变量（无每轮新作用域），循环结束后该名字保持最后一次迭代的值。
- 元素绑定受 `extern` 影响（§6.7）：若元素名已用 `extern` 声明且当前无同名局部，每轮迭代将元素写入该外层绑定（经隐藏槽位中转），循环体对该名字的读写也解析到外层；循环结束后外层变量保持最后一次迭代的值。若该外层名字此前已被读取且未声明 `extern`，元素创建局部绑定是编译错误（"先读后写"，见 §6.7）。
- 若元素名与 `import` 导入的模块命名空间同名（如 `import path` 之后 `for path : arr`），循环体会遮蔽该模块名。模块级 import 的遮蔽在循环结束后恢复，循环之后该名字重新解析回模块命名空间（`path.toSlash(...)` 等模块方法可用）。函数内 import 的元素遮蔽在循环结束后保持最后一次迭代的值（既有例外，见下条复用规则）。循环体内定义的闭包捕获的仍是元素槽位（调用时返回最后一次迭代的值）。

累加：
```al
arr = [10, 20, 30, 40, 50]
sum = 0
for n : arr {
  sum = sum + n
}
<: %"sum = {sum}"  # sum = 150
```

逆向迭代 `~arr`：

使用 `~arr` 语法对列表进行逆向迭代（编译器自动生成逆序遍历字节码）：

```al
arr = [1, 2, 3, 4, 5]

for x : ~arr {
  <: %"x = {x}"
}
# 输出: 5, 4, 3, 2, 1
```

累加逆向：
```al
arr = [10, 20, 30]
sum = 0
for n : ~arr {
  sum = sum + n
}
<: sum  # 60（但遍历顺序为 30→20→10）
```

`~` 运算符返回原列表的逆序副本（原列表不变），因此可用于任何需要列表的上下文：

```al
arr = [1, 2, 3]
reversed = ~arr      # [3, 2, 1]（新列表）
<: arr[0]            # 1（原列表不变）
```

嵌套 for：
```al
arr1 = [1, 2]
arr2 = [10, 20]

for a : arr1 {
  for b : arr2 {
    <: %"a={a}, b={b}, a*b={a*b}"
  }
}
```

可迭代对象（for-in 的完整支持范围）：

`for x : expr` 的 `expr` 求值结果必须是以下五种形态之一，否则抛 `TypeError`
（`for-in requires a list, string, bytes, dict, or iterator`）：

| 形态 | 元素 | 游标语义 |
|---|---|---|
| List | 列表元素（下标序） | 每轮实时读取 `.len`，循环体对列表的变异可见 |
| String | UTF-8 码点字符（同 `str[i]` 下标语义） | 码点序 |
| Bytes | 字节（同 `bytes[i]` 下标语义） | 字节序 |
| Dict | 键（按首次插入序，同 `keys()`，SPEC §11.4） | 实时读取条目数，循环体内的插入/删除在后续轮次可见 |
| iterator | 由迭代器产生（见下） | 游标位于迭代器对象内部 |

迭代器（iterator）与惰性求值：

部分函数返回惰性迭代器，元素在 for-in 每轮按需产生，而非预先物化：`map(fn, list)` / `filter(fn, list)`（管道组合，SPEC §15.2）、`re.findIter(pattern, text)`（逐个匹配，SPEC §16.2），以及原生模块通过迭代器协议暴露的序列。注意 `range(...)` 不是惰性迭代器，它立即物化为整数列表（见 §5.2.3、§15.2）。

迭代器语义：
- 单遍、单向：元素只能消费一次；耗尽后再迭代得到空序列，不会重新开始。
- 惰性：元素在每次 for-in 推进时才计算，迭代器被提前放弃（`break`、异常传播、提前 `return` 或迭代器被垃圾回收）时剩余元素永不计算。
- for-in 直接消费：`for m : re.findIter(...) { ... }` 合法且为推荐用法。
- `break` / `continue` 语义与列表迭代一致：`break` 跳出整个循环并放弃迭代器；`continue` 前进到下一个元素。

```al
# 惰性管道：filter 返回迭代器，不物化中间列表（range 本身物化为列表）
s = 0
for x : filter(function(n) { return n % 2 == 0 }, range(10)) {
  s = s + x        # 累加 0..9 中的偶数
}
<: s                # 20
```

原生模块可按与上述一致的迭代器协议暴露惰性序列（元素逐个产生、单遍消费、提前放弃即不再计算）；迭代器对象被垃圾回收时，其持有的原生资源由运行时保证释放。

#### 5.2.3 数值范围循环 (for i : range(...))

`for x : range(...)` 遍历整数序列，用于替代"初始化 + 条件 + 自增"的手写 `while` 计数循环。序号变量由 range 序列提供，循环体无需手动增量：

```al
# range(n): 0, 1, ..., n-1
for i : range(5) {
  <: i
}

# range(s, e): s, s+1, ..., e-1
for i : range(2, 6) {
  <: i
}

# range(s, e, step): 自定义步长（支持负数逆序）
for i : range(0, 10, 2) {
  <: i
}
for i : range(5, 0, -1) {
  <: i
}
```

写法对照：

```al
# 经典 while 写法
i = 0
while i < n {
  process(i)
  i += 1
}

# 推荐 for + range 写法
for i : range(n) {
  process(i)
}
```

> `range(n)` / `range(s, e)` / `range(s, e, step)` 生成整数列表（见 §15.2 内置函数），因此也可以先存入变量再迭代：`nums = range(0, 5)`。

### 5.3 循环控制语句

#### 5.3.1 break 语句

在 while 中使用 break：
```al
i = 0
while i < 10 {
  if i == 5 {
    <: "breaking at i=5"
    break
  }
  <: %"i = {i}"
  i = i + 1
}
<: "after break"
```

在 for 中使用 break：
```al
arr = [1, 2, 3, 4, 5, 6, 7]
for x : arr {
  if x == 4 {
    <: "breaking at x=4"
    break
  }
  <: %"x = {x}"
}
```

#### 5.3.2 continue 语句

在 while 中使用 continue：
```al
i = 0
count = 0
while i < 5 {
  i = i + 1
  if i == 3 {
    <: "skipping i=3"
    continue
  }
  count = count + 1
  <: %"processed i = {i}"
}
<: %"count = {count}"  # count = 4
```

在 for 中使用 continue：
```al
arr = [1, 2, 3, 4, 5]
sum = 0
for x : arr {
  if x == 3 {
    <: "skipping x=3"
    continue
  }
  sum = sum + x
}
<: %"sum = {sum}"  # sum = 12
```

#### 5.3.3 pass 语句

`pass` 语句表示空操作，用于空块或占位。

```al
x = 10
if x > 5 {
  pass  # 空块
}

function Placeholder() {
  pass  # 占位函数
}
```

### 5.4 return 语句

#### 5.4.1 单返回值

```al
function GetValue() {
  return 42
}

v = GetValue()  # v = 42
```

#### 5.4.2 早返回

```al
function CheckPositive(n) {
  if n < 0 {
    return false
  }
  return true
}

result1 = CheckPositive(5)   # true
result2 = CheckPositive(-3)  # false
```

#### 5.4.3 多返回路径

```al
function Classify(n) {
  if n < 0 {
    return "negative"
  } else if n == 0 {
    return "zero"
  } else if n < 10 {
    return "small"
  } else {
    return "large"
  }
}

c1 = Classify(-5)   # "negative"
c2 = Classify(0)    # "zero"
c3 = Classify(5)    # "small"
c4 = Classify(100)  # "large"
```

#### 5.4.4 返回表达式

```al
function Compute(a, b, c) {
  return a + b * c
}

result = Compute(10, 5, 3)  # 25
```

#### 5.4.5 循环中返回

```al
function FindFirst(arr, target) {
  for x : arr {
    if x == target {
      return x
    }
  }
  return -1  # 未找到
}

arr = [10, 20, 30, 40, 50]
result1 = FindFirst(arr, 30)  # 30
result2 = FindFirst(arr, 25)  # -1
```

#### 5.4.6 空返回

```al
function VoidFunc(x) {
  <: %"value: {x}"
  return  # 无返回值
}

function NoReturn(x) {
  <: %"processing {x}"
  # 无 return 语句
}
```

#### 5.4.7 多返回值

`return` 后跟逗号分隔的多个表达式，等价于返回一个包含这些表达式的列表：

```al
function MakePair(a, b) {
  return a, b           # 等价于 return [a, b]
}

function MakeTriple(a, b, c) {
  return a, b, c        # 等价于 return [a, b, c]
}

result = MakePair(10, 20)        # result = [10, 20]
assert(result[0] == 10)
assert(result[1] == 20)

result = MakeTriple(1, 2, 3)     # result = [1, 2, 3]
assert(result[0] == 1)
assert(result[1] == 2)
assert(result[2] == 3)
```

`return` 多返回值与 `3.2.1 多重赋值（解构）` 配合使用效果最佳：

```al
function MakePair(a, b) {
  return a, b
}
x, y = MakePair(10, 20)  # x=10, y=20
```

#### 5.4.8 返回不同类型

```al
function ReturnInt() {
  return 100
}

function ReturnFloat() {
  return 3.14159
}

function ReturnStr() {
  return "hello"
}

function ReturnBool() {
  return true
}
```

---

## 6. 函数

### 6.1 函数定义

命名规则：函数名遵循标识符通用规则（见概述「标识符命名规则」）。推荐使用 PascalCase 命名风格（如 `ComputeSum`、`ProcessData`），也支持下划线风格（如 `calculate_average`）。

支持多种函数定义关键字：`function`、`func`、`def`、`method`。`static` / `inline` 修饰符同样被解析器识别，但会被静默忽略，无语义效果（§23.2）。

#### 6.1.1 无参数函数

```al
function Greet() {
  <: "Hello from greet!"
}

Greet()
```

#### 6.1.2 单参数函数

```al
function Square(x) {
  return x * x
}

sq = Square(5)  # 25
sq2 = Square(10)  # 100
```

#### 6.1.3 多参数函数

```al
function Add3(a, b, c) {
  return a + b + c
}

sum = Add3(1, 2, 3)  # 6
sum2 = Add3(10, 20, 30)  # 60
```

```al
function Five(a, b, c, d, e) {
  return a + b + c + d + e
}

total = Five(1, 2, 3, 4, 5)  # 15
```

### 6.2 函数参数

#### 6.2.1 默认参数值

默认参数允许在函数定义时通过 `name = value` 语法为参数指定默认值。调用时可以省略对应参数。

```al
function GreetName(name = "World") {
  <: %"Hello, {name}!"
}

GreetName("Alice")  # Hello, Alice!
GreetName()         # Hello, World!
```

支持的默认值类型：

默认值必须是编译期常量：标量字面量、容器字面量（元素同样必须是编译期常量）或 `void`。不支持任意表达式。

| 类型 | 示例 |
|------|------|
| int | `count = 0`, `step = 1`, `size = 0xFF` |
| float | `rate = 1.5`, `eps = 0.000001` |
| bool | `verbose = true`, `enabled = false` |
| str | `name = "World"`, `prefix = ""` |
| list 字面量 | `extra = [1, 2]`, `rows = []`, `grid = [[1, 2], [3, 4]]` |
| dict 字面量 | `acc = {}`, `host = {"a": 1, "b": [2]}` |
| set 字面量 | `tags = {"x"}`, `ids = {}`（空花括号按 dict 解析；空 set 用函数体内哨兵赋值） |
| void | `v = void` |

容器默认值语义（逐调用新值）：省略实参时，容器字面量默认值在每次调用时重新构造。每次调用取得独立的新容器，函数体内对该容器的变更不会跨调用累积（与"属性初始化器逐实例求值"同一机制，规避共享可变默认值的陷阱）。显式传参照常覆盖缺省。dict 键与 set 元素必须为可哈希标量字面量（int/float/bool/str）。

限制：默认值必须是编译期常量（见上表）。不支持负数字面量（如 `step = -1`，`-` 在此位置被解析为运算符）和任何表达式（函数调用、变量引用、含非字面量元素的容器等都在编译期拒绝，报 `invalid function parameters` 指引）。科学计数法字面量（如 `eps = 1e-6`）自词法器支持指数后是合法默认值（单 token 浮点）。需要负数默认值时，应在函数体内检查哨兵值后赋值。但要注意：调用时省略无默认值参数，会在函数体执行前就抛 `missing required argument`，函数体内的 `if param == void` 观察不到这种省略；该技巧只在调用点显式传 `void` 时可行（如 `K(void)`）；`= void` 默认值使省略与显式传 `void` 在函数体内不可区分（都读到 `void`）。

多默认参数：
```al
function Power(base = 2, exponent = 3) {
  result = 1
  i = 0
  while i < exponent {
    result = result * base
    i = i + 1
  }
  return result
}

p1 = Power()      # 8 (2^3)
p2 = Power(3)     # 27 (3^3)
p3 = Power(2, 5)  # 32 (2^5)
```

混合必需参数和默认参数：

推荐写法是必需参数排在默认参数之前（解析器不强制顺序，但按位置传参时省略中间参数会从左往右匹配）。

```al
function FormatMsg(prefix, msg = "default message", suffix = "!") {
  return prefix + msg + suffix
}

m1 = FormatMsg(">>")                    # ">>default message!"
m2 = FormatMsg(">>", "custom")          # ">>custom!"
m3 = FormatMsg(">>", "custom", "!!!")   # ">>custom!!!"
```

如果省略了必需参数（没有默认值的参数），运行时报错：

```al
FormatMsg()                   # 错误：missing required argument 'prefix'
```

与关键字参数结合：

利用关键字参数可以跳过中间默认参数，直接为靠后的参数传值：

```al
function Greet(name = "World", greeting = "Hello") {
  return greeting + ", " + name + "!"
}

g1 = Greet()                       # "Hello, World!"
g2 = Greet(name = "Alice")         # "Hello, Alice!"
g3 = Greet(greeting = "Hi")        # "Hi, World!"
g4 = Greet("Bob", greeting = "Hey")  # "Hey, Bob!"
```

方法中的默认参数：

类方法定义同样支持默认参数：

```al
class Counter {
  count = 0
  function Inc(step = 1) {
    this.count = this.count + step
  }
  function GetCount() {
    return this.count
  }
}

c = Counter()
c.Inc()        # count = 1
c.Inc(5)       # count = 6
```

方法默认参数也可以与关键字参数混合使用。

动态函数中的默认参数：

通过变量间接调用的函数（动态分发）同样支持默认参数：

```al
function Add(a, b = 10) {
  return a + b
}

f = Add
assert(f(a = 5) == 15)   # 使用默认 b=10
assert(f(5, 20) == 25)    # 覆盖默认
```

限制：
- 默认值必须是编译期字面量（int、float、bool、str、fstr），不支持变量引用或表达式
- 参数顺序不强制：`function F(a = 1, b)` 合法（不会报语法错误）；但按位置调用省略必需参数时，调用期抛 `missing required argument`（如 `F()` 缺 `b`）
- 调用时若省略无默认值的参数，运行时抛出 `missing required argument` 错误
- 若省略有默认值的参数，该参数取默认值

#### 6.2.2 参数类型推断

```al
function ProcessInt(n) {
  return n * 10
}

function ProcessFloat(f) {
  return f + 0.5
}

function ProcessStr(s) {
  return s + "!"
}

ProcessInt(5)     # 50
ProcessFloat(2.5) # 3.0
ProcessStr("hi")  # "hi!"
```

#### 6.2.3 参数修改

函数内部修改参数不影响原始值（标量按值传递）。

```al
function ModifyParam(x) {
  x = x + 10  # 局部修改
  return x
}

original = 5
result = ModifyParam(original)

<: original  # 5（未改变）
<: result    # 15
```

容器按引用传递：list/dict/set/bytes/对象参数传的是同一底层对象的引用，函数内对容器的原位修改（`append`/`insert`/下标写/属性写等）对调用方可见；对参数整体重新赋值（让参数名指向新对象）仍只影响函数内的局部绑定。标量（int/float/bool/str）按值传递。

```al
function AppendTo(xs) {
  xs.append(4)      # 原位修改 —— 引用语义
  return xs
}

nums = [1, 2, 3]
AppendTo(nums)
<: nums             # [1, 2, 3, 4]（调用方可见）
```

#### 6.2.4 列表作为参数

```al
function SumList(arr) {
  total = 0
  for x : arr {
    total = total + x
  }
  return total
}

nums = [1, 2, 3, 4, 5]
s = SumList(nums)  # 15
```

### 6.3 函数调用

#### 6.3.1 基本调用

```al
function Add(a, b) {
  return a + b
}

result = Add(3, 7)
```

#### 6.3.2 函数在表达式中

```al
function Double(x) {
  return x * 2
}

result1 = Double(5) + 10         # 20
result2 = Double(5) * Double(3)  # 60  (10 * 6)
result3 = 100 - Double(20)       # 60
```

#### 6.3.3 链式调用

```al
function F1(x) {
  return x + 1
}

function F2(x) {
  return F1(x) * 2
}

function F3(x) {
  return F2(F1(x))
}

r1 = F1(10)  # 11
r2 = F2(10)  # 22
r3 = F3(10)  # 24
```

#### 6.3.4 嵌套调用

```al
function Add(a, b) {
  return a + b
}

function TripleAdd(x) {
  return Add(x, Add(x, x))
}

tri = TripleAdd(10)  # 30
```

#### 6.3.5 关键字参数

函数调用支持使用 `name=value` 语法按参数名传参（关键字参数），不依赖参数位置顺序。

全关键字调用：
```al
function Foo(a, b, c) {
  return a + b + c
}

r1 = Foo(a=1, b=2, c=3)  # 6
r2 = Foo(c=3, a=1, b=2)  # 6（顺序无关）
r3 = Foo(b=2, c=3, a=1)  # 6
```

关键字参数可任意排列，不要求与函数定义中的参数顺序一致。

位置参数 + 关键字参数混合：
```al
function Foo(a, b, c) {
  return a * b - c
}

r = Foo(2, b=5, c=3)  # 2*5-3=7
```

位置参数必须排在关键字参数之前，否则编译报错：
```al
Foo(b=2, 5)  # 错误：positional argument cannot follow keyword argument
```

与默认参数值结合：
```al
function Greet(name = "World", greeting = "Hello") {
  return greeting + ", " + name + "!"
}

g1 = Greet()                  # "Hello, World!"
g2 = Greet(name="Alice")      # "Hello, Alice!"
g3 = Greet(greeting="Hi")     # "Hi, World!"
g4 = Greet("Bob", greeting="Hey")  # "Hey, Bob!"
```

利用关键字参数可以跳过中间默认参数，直接为靠后的参数传值。

限制：
- 关键字参数必须出现在所有位置参数之后
- 同一参数名不能重复出现，编译期拒绝（提示以 `warning:` 前缀打印但进程以错误退出，不会运行）
- 未知参数名报错（函数没有名为该名的参数）
- 不能与内置函数（如 `print`、`readLine`、`range` 等）混用
- 不支持 `*args`/`kwargs` 展开语法

实现细节：
- 已知函数（直接调用函数名）：编译器在编译期将关键字参数按函数参数顺序重排，生成 `CallDirect` 指令，运行期无额外开销
- 动态函数（通过变量、闭包上值、方法调度等间接调用）：编译器生成 `DoCallKw` 或 `CallMethodKw` 指令，运行期按参数名匹配
- 编译器会为缺失参数填充默认值，无默认值时报 missing required argument 错误

原生模块函数：

原生模块函数（`module.func(...)`）默认不支持关键字参数。若模块注册时通过 `RegisterFunctionN` 提供了参数名，则支持关键字参数调用，规则与 ALang 函数一致：

- 参数按名称重排，与声明顺序无关；可与位置参数混合（位置参数在前）
- 未提供的参数对应参数槽以 `void` 传入，原生函数通过 `LANG_SLOT_VOID` 检测缺失
- 未知参数名、重复参数（位置 + 关键字指向同一参数）、位置参数过多均运行时报错
- 未注册参数名的原生函数使用关键字参数报错：`native functions do not support keyword arguments`
- 关键字参数原生函数可通过 `CoroBlock` 让出协程（如网络 I/O），恢复后指令重新分派，行为与位置调用一致

### 6.4 递归函数

```al
function Countdown(n) {
  <: %"countdown: {n}"
  if n <= 0 {
    <: "done!"
    return
  }
  Countdown(n - 1)
}

Countdown(5)
```

斐波那契递归：
```al
function Fibonacci(n) {
  if n <= 1 {
    return n
  }
  return Fibonacci(n - 1) + Fibonacci(n - 2)
}

fib = Fibonacci(10)  # 55
```

### 6.5 嵌套函数

嵌套函数可以定义在其他函数内部，并可以访问外层函数的参数和局部变量。

基本嵌套函数：
```al
function Outer(x) {
  function Inner(y) {
    return y * 2
  }
  return Inner(x) + 10
}

r = Outer(5)  # 20
```

> 语法限制：函数字面量直接作为调用实参时只能用匿名形式，如 `fns.append(function(m) { return m })`；带名字的 `function _(m) {...}` 写在实参表内会报"未闭合调用"编译错误。命名嵌套函数请先定义再引用。

访问并修改外层变量（需 `extern`）：

按作用域规则（见 §3.4、§6.7），嵌套函数中对一个名字的赋值默认创建局部变量；如需修改外层变量，必须先用 `extern` 声明：

```al
function MakeCounter() {
  count = 0

  function Increment() {
    extern count           # 声明修改外层 count（否则会创建局部 count）
    count = count + 1
    return count
  }

  Increment()
  Increment()
  Increment()
  return count  # 3
}
```

只读取外层变量（无需 `extern`）：

读取外层作用域的变量不需要 `extern`，编译器会沿作用域链向外查找：

```al
function MakeAdder(delta) {
  function Add(x) {
    return x + delta       # 只读取外层 delta
  }
  return Add(10)           # 20
}
```

嵌套函数访问外层模块导入：
```al
import math                # 在函数外导入

function UseModule() {
  function Compute(x) {
    return math.pow(x, 2)  # 访问外层导入的 math 模块
  }

  return Compute(5)        # 25.0
}
```

记忆化模式：
```al
function FibWithMemo() {
  memo = [0, 1, 0, 0, 0, 0, 0, 0, 0, 0]

  function FibMemo(n) {
    if memo[n] != 0 || n <= 1 {
      return memo[n]
    }
    memo[n] = FibMemo(n - 1) + FibMemo(n - 2)  # 访问并修改外层 memo
    return memo[n]
  }

  return FibMemo(9)  # 34
}
```

### 6.6 函数别名关键字

支持多种函数定义关键字：

| 关键字 | 说明 |
|--------|------|
| `function` | 标准函数定义 |
| `func` | 函数定义简写 |
| `def` | 函数定义别名（等同 `function`） |
| `method` | 方法定义 |

```al
function Standard() {
  return 1
}

func Shorthand() {
  return 2
}

def AliasDef() {
  return 3
}

method MethodStyle() {
  return 4
}
```

### 6.7 extern 关键字

`extern` 用于在嵌套函数中声明变量来自外层作用域（父函数或全局）。写入外层变量（包括父函数局部变量和模块级全局变量）时必须使用 `extern`，否则编译器会创建一个新的局部变量；若同名外层变量在本次赋值前已被本作用域读取过，该赋值直接编译报错（见下文"先读后写是编译错误"）。读取外层变量则无需 `extern`，编译器会自动通过 upvalue 或全局机制解析。

```al
function Outer() {
  x = 10

  function Inner() {
    extern x          # 声明 x 来自外层作用域
    x = x + 1         # ✅ 修改 Outer 中的 x
  }

  Inner()
  return x            # 11
}
```

不带 extern 的写入会创建局部变量（同名覆盖）：
```al
function Outer() {
  msg = "outer"

  function Inner() {
    msg = "inner"     # ⚠️ 创建新的局部变量 msg，不修改 Outer 的 msg
    <: msg            # "inner"（局部）
  }

  Inner()
  <: msg              # "outer"（外部未被修改）
}
```

先读后写是编译错误（重要）：

赋值是否创建局部变量，只取决于是否声明了 `extern`，与该名字在同一函数内此前的出现方式无关。但先读取外层变量、随后不带 `extern` 对同名变量赋值，会在编译期被拒绝：该赋值会创建一个新局部，使后续读写与前一行刚刚读到的外层值静默分叉（回调闭包中跨调用累加状态时丢失更新的典型根源）。编译错误提示使用 `extern` 声明以写入外层变量：

```al
counter = 0

function Bump() {
    v = counter      # 读取自动解析到全局 counter（值 0）
    counter = v + 1  # ❌ 编译错误：外层 counter 刚被读过，
                     #    此赋值须 extern counter 才能写回外层
}
```

修正方式二选一：`extern counter` 声明后写入外层；或将局部变量改名（写入前未读过外层的裸赋值仍创建新局部，不受影响）。

复合赋值（`+=`、`-=` 等）目标名解析到外层作用域（父函数局部或模块全局）时一律编译错误，因为复合赋值本质是先读后写。目标名已有同名局部槽位时不经外层解析，不受影响。多重赋值、带类型注解的声明与 `for-in` 元素绑定遵循同一规则：目标名在本作用域内被读过且无同名局部时，创建新局部即编译错误。`extern` 声明的 for-in 元素名每轮将元素写入外层绑定（见 §5.2.2）。`catch` 变量与函数参数的绑定不经过赋值路径，不触发该错误。

> 已知缺陷（当前版本）：`extern` 与多重赋值目标组合时不生效：`extern a; a, b = [1, 2]` 写入的是局部槽位，外层 `a` 不被更新；若外层名从未赋值，还会在后续读取时报 `NameError`。需要写入外层时请拆成单变量赋值。

多个变量：
```al
function Outer() {
  a = 1
  b = 2

  function Inner() {
    extern a, b        # 逗号分隔多个外部变量
    a = a + b
  }
}
```

指向全局作用域：
```al
globalVar = 100

function Outer() {
  function Inner() {
    extern globalVar   # 引用全局变量
    globalVar = globalVar + 1
  }

  Inner()
}
```

extern 不存在的名字即创建模块级全局：若 `extern` 声明的名字既不解析到父函数局部变量，也不解析到模块级全局变量，编译器按模块级全局处理：首次赋值会在模块级创建该全局变量（伴随编译期警告，见下文）。因此 extern 的解析顺序为：父函数局部 → 模块全局 → 均不存在则创建模块全局。

```al
function Make() {
  extern fresh_name    # 两层作用域都不存在 fresh_name
  fresh_name = 7       # 在模块级创建全局 fresh_name
}
Make()
<: fresh_name           # 7 —— 模块级全局可见
```

创建全局时发出警告：上述"extern 声明了无处解析的名字"路径会触发编译期警告（§8.2.1），提示该名字可能是拼写错误，正常的外层写入应解析到已存在的变量。警告不改变行为（全局照常创建）。若该名字随后在模块级任何位置被声明（赋值/函数/类/导入绑定等），警告抑制（单遍编译下"先 extern、后声明"的场景视为合法）。`AL_WARN_SUPPRESS=1` 可静默。

原理说明：`extern` 是编译时指令，只在编译期起作用。编译器将其标记的变量名解析到最近的外层作用域（通过 `StoreUpvalue` 或 `StoreGlobal` 指令）；未标记 `extern` 的赋值解析为当前函数的局部槽（`StoreLocal`/`StoreLocalFast`），其中"外层同名变量已被读过"的赋值被编译期拒绝（避免静默分叉），写入优先（先写后读）的赋值仍创建新局部。读取则始终自动解析。运行时没有额外的 `extern` 开销。

#### 6.7.1 extern 的实际作用范围

`extern` 的效果统一适用于所有外层作用域：

| 场景 | 变量位置 | 读取（无 extern） | 写入（无 extern） | 写入（带 extern） |
|------|---------|-----------------|-----------------|-----------------|
| 父函数局部变量 | 直接外层函数 | ✅ 自动 upvalue | ⚠️ 创建局部变量（同名覆盖；若外层已被读过则编译错误，见 §6.7） | ✅ 修改外层变量 |
| 模块级全局变量 | 模块顶层 | ✅ 自动全局 | ⚠️ 创建局部变量（同名覆盖；若外层已被读过则编译错误，见 §6.7） | ✅ 修改全局变量 |

读取始终自动解析：

无论变量在父函数还是模块顶层，读取时都无需 `extern`：

```al
function Outer() {
  outerMsg = "hello"
  globalMsg = "world"

  function Inner() {
    <: outerMsg        # ✅ 自动读取父函数变量
    <: globalMsg       # ✅ 自动读取全局变量
  }
}
```

写入必须使用 extern（否则创建新局部变量）：

```al
function Outer() {
  x = 10

  function Inner() {
    extern x           # 声明修改外层 x
    x = 88             # ✅ 修改 Outer.x=88
    <: x               # 88
  }

  Inner()
  <: x                 # 88（已被 extern 写入修改）
}
```

extern 必须在写入前声明，且不能与同名的局部变量混用。如果在 `extern` 之前已经对该名字赋值（创建局部变量），`extern` 不会"重新绑定"到外层变量，随后的写入仍作用于局部变量，外层变量不会被修改。该模式会触发编译期警告（§8.2.1，`AL_WARN_SUPPRESS=1` 可静默）；extern 前仅有对外层名字的读取不算局部赋值，不触发警告且正常重绑定：

```al
function Buggy() {
  x = 10

  function Inner() {
    x = 99             # 创建局部 x=99
    extern x           # ⚠️ 此时局部 x 已存在，extern 不会重新绑定
    x = 88             # 写入局部 x，外层 x 不变
  }

  Inner()
  <: x                 # 10（不是 88）
}
```

模块级全局变量同理：

```al
shared = 0

function Modify() {
  shared = 1          # ⚠️ 创建局部 shared=1，不修改全局
}

function ExternModify() {
  extern shared
  shared = 1          # ✅ 修改全局 shared=1
}

Modify()
<: shared             # 0（全局未被修改）

ExternModify()
<: shared             # 1（全局被修改）
```

闭包中的读写模式：

由于读取自动解析、写入需 `extern`，闭包函数对共享可变状态的每一次写入都必须显式标记 `extern`：

```al
function MakeCounter() {
  i = 0
  return function _() {
    extern i            # 必须：否则每次调用创建新的局部 i
    i = i + 1           # 写入需 extern，读取自动
    return i
  }
}

counter = MakeCounter()
<: counter()            # 1
<: counter()            # 2
<: counter()            # 3
```

建议：对于外层作用域的写入（无论父函数还是模块级），始终使用 `extern` 显式声明变量来源。对于只读访问，无需 `extern`。

---

## 7. 类

### 7.1 类定义

命名规则：类名遵循标识符通用规则（见概述「标识符命名规则」）。推荐使用 PascalCase 命名风格（如 `HttpClient`、`Point2D`），也支持下划线风格（如 `vector_3d`）。

支持两种类定义关键字：`class`、`cls`。

#### 7.1.1 基本类定义

```al
class Point {
  x = 0
  y = 0
}

p = Point()
<: p.x  # 0
<: p.y  # 0
```

#### 7.1.2 类属性

带默认值的属性：
```al
class Counter {
  count = 10
}

c = Counter()
<: c.count  # 10
```

无默认值的属性：
```al
class Required {
  name       # 无默认值，初始化时必须提供
  value = 0  # 有默认值
}

r = Required(name="test")
<: r.name   # "test"
<: r.value  # 0
```

weak 属性（弱引用槽）：
```al
class Holder {
  weak target   # 弱引用槽：不写初始化器，初始为 void
  n = 0
}

h = Holder()
t = Target()
h.target = t      # 堆值（对象/字符串/bytes）入槽时包装为弱持有
<: h.target.tag   # 读取时解包回目标本身
t = void          # 最后一个强引用消失，目标即时回收
<: h.target == void  # true：弱槽不阻止回收，死亡后读取得 void
```

- `weak` 只能修饰类体内的裸属性声明（不带初始化器），槽初始为 void；`weak x = 1` 或在方法/普通语句位置使用 `weak` 为定位编译错误
- 赋值语义：堆值（对象/字符串/bytes）包装为弱持有；int/float/bool 等无堆生命周期的标量原样存取（往返保值）；存 `void` 即清空
- 读取语义：目标存活则解包返回目标本身；目标已死读 void，弱槽从不延长值的生命周期
- `weak` 修饰随属性继承（同模块与跨模块基类一致），派生类槽位保持弱语义（见 §21.5 弱引用协议）

#### 7.1.3 多对象独立性

```al
class Box {
  width = 0
  height = 0
}

b1 = Box()
b2 = Box()

b1.width = 10
b2.width = 20

<: b1.width  # 10
<: b2.width  # 20
```

### 7.2 对象创建（初始化器）

使用圆括号 `()` 进行对象初始化，支持多种初始化方式。

对象构造方式：ALang 对象的构造只由两部分组成：

1. 属性初始化器：类体第一层级为属性书写的初始化器提供默认值（子类同时继承父类的属性初始化器，见 §7.9.1）
2. 初始化器调用：`ClassName(args)` 按名称（§7.2.2）或按声明顺序（§7.2.3）绑定参数，覆盖默认值

构造过程中不会自动调用任何方法，ALang 没有构造方法。定义与类同名的方法是编译错误；`function __init__` / `function constructor` 同样是编译错误（它们只会编译成永不自动运行的普通方法，编译器直接拒绝并给出引导信息）；`function Init(...)` 等也只是普通方法，不会被自动调用（另见 §13.1.12）。

#### 7.2.1 空初始化器

```al
class Point {
  x = 0
  y = 0
}

p = Point()  # 使用默认值
<: p.x  # 0
<: p.y  # 0
```

#### 7.2.2 命名初始化器

使用 `(attr=val)` 语法按名称初始化属性。

```al
class Contact {
  email = "default"
  phone = "000"
}

c = Contact(email="test@test.com")
<: c.email  # "test@test.com"
<: c.phone  # "000"（使用默认值）
```

多命名参数：
```al
c2 = Contact(email="new@test.com", phone="123")
<: c2.email  # "new@test.com"
<: c2.phone  # "123"
```

可初始化字段包含继承的属性：子类的初始化器调用可以按名称指定继承自父类的属性（覆盖优先级见 §7.9.1）：

```al
class BaseContact {
  email = "default"
}

class WorkContact(BaseContact) {
  company = "acme"
}

w = WorkContact(email="w@acme.com", company="acme2")
<: w.email     # "w@acme.com"（继承属性）
<: w.company   # "acme2"
```

> 注意：命名初始化器传入未声明的属性名时会被静默忽略（不报错、也不创建新属性），之后访问该名字抛 `AttributeError`。拼写错误（如 `Contact(emial=...)`）不会被编译器捕获，注意核对属性名。

#### 7.2.3 位置初始化器

使用 `(val1, val2)` 语法按属性声明顺序逐个初始化（位置初始化）。

```al
class Point {
  x = 0
  y = 0
}

p = Point(5, 3)
<: p.x  # 5
<: p.y  # 3
```

部分位置初始化：
```al
class Contact {
  email = "default"
  phone = "000"
}

c = Contact("partial@test.com")
<: c.email  # "partial@test.com"
<: c.phone  # "000"（使用默认值）
```

继承属性的顺序绑定：位置参数按"继承属性在前（按父类声明顺序），自有属性在后"的顺序绑定：

```al
class BasePoint {
  x = 0
  y = 0
}

class Point3D(BasePoint) {
  z = 0
}

p = Point3D(1, 2, 3)   # 1->x, 2->y（继承），3->z（自有）
<: p.x  # 1
<: p.y  # 2
<: p.z  # 3

q = Point3D(9)          # 部分顺序：只绑定 x
<: q.y  # 0（继承默认值）
```

### 7.3 类别名

使用变量赋值创建类别名，别名创建对象与原类创建对象使用相同的初始化流程。

```al
class Point {
  x = 0
  y = 0
}

alias = Point  # 类别名
p = alias(5, 3)
<: p.x  # 5
<: p.y  # 3
```

别名命名初始化：
```al
class Contact {
  email = "default"
  phone = "000"
}

alias = Contact
c = alias(email="alias@test.com")
<: c.email  # "alias@test.com"
<: c.phone  # "000"
```

别名部分位置初始化：
```al
alias = Contact
c = alias("seq@test.com")
<: c.email  # "seq@test.com"
<: c.phone  # "000"
```

### 7.4 属性访问

#### 7.4.1 属性读取

```al
class Person {
  name = "unknown"
  age = 0
}

p = Person()
p.name = "Alice"
p.age = 25

<: p.name  # "Alice"
<: p.age   # 25
```

#### 7.4.2 属性修改

```al
class Counter {
  count = 0
}

c = Counter()
c.count = 100
<: c.count  # 100
```

#### 7.4.3 嵌套属性

```al
class Inner {
  value = 0
}

class Outer {
  inner = Inner()
  count = 0
}

o = Outer()
o.inner.value = 100
<: o.inner.value  # 100
```

### 7.5 类方法

#### 7.5.1 方法定义

在类内部定义函数即为方法。方法名不能与类名相同（编译错误）：对象构造不经过任何方法（见 §7.2）。

```al
class Calculator {
  result = 0

  function Add(x) {
    result = result + x
  }

  function Get() {
    return result
  }
}

calc = Calculator()
calc.Add(10)
calc.Add(20)
<: calc.Get()  # 30
```

#### 7.5.2 带返回值的方法

```al
class Math {
  function Square(x) {
    return x * x
  }

  function Cube(x) {
    return x * x * x
  }
}

m = Math()
<: m.Square(5)  # 25
<: m.Cube(3)    # 27
```

#### 7.5.3 this/self 关键字

使用 `this` 或 `self` 引用当前对象实例。

```al
class Counter {
  count = 0

  function Increment() {
    this.count = this.count + 1
  }

  function Get() {
    return this.count
  }
}

c = Counter()
c.Increment()
c.Increment()
c.Increment()
<: c.Get()  # 3
```

self 关键字别名：

`self` 是 `this` 的词法别名，两者在方法内部完全等价。下面的示例改用 `self` 引用当前对象：

```al
class Value {
  val = 100

  function Double() {
    self.val = self.val * 2     # 使用 self 而非 this
  }

  function Show() {
    return self.val             # 使用 self
  }
}

v = Value()
v.Double()
<: v.Show()  # 200
```

#### 7.5.4 带参数的方法

```al
class Adder {
  base = 0

  function SetBase(b) {
    base = b
  }

  function AddToBase(n) {
    return base + n
  }
}

adder = Adder()
adder.SetBase(100)
<: adder.AddToBase(50)  # 150
```

#### 7.5.5 方法调用其他方法

方法内部调用其他成员方法或成员变量时，`this.`/`self.` 前缀是可选的。以下两种写法等价：

```al
class Processor {
  data = ""

  function Set(data) {
    this.data = data         # 显式 this（this前缀指定使用类成员变量）
  }

  function Transform() {
    return Prefix(data)      # 隐式 this（推荐写法，this前缀仅用于命名冲突场景）
  }

  function Prefix(s) {
    return ">> " + s
  }
}

p = Processor()
p.Set("test")
<: p.Transform()  # ">> test"
```

#### 7.5.6 嵌套类

类可以在内部定义嵌套类。嵌套类可以在类方法中直接实例化。

```al
class Factory {
  class Product {
    id = 0
    name = ""
  }

  function CreateProducts() {
    p1 = Product()  # 直接实例化嵌套类
    p2 = Product()
    p1.id = 1
    p2.id = 2
    return [p1, p2]
  }
}

f = Factory()
products = f.CreateProducts()
<: products[0].id  # 1
<: products[1].id  # 2
```

多层嵌套类：
```al
class Level1 {
  l1 = 1

  class Level2 {
    l2 = 2

    class Level3 {
      l3 = 3
    }

    l3_obj = Level3()
  }

  l2_obj = Level2()
}

l1 = Level1()
<: l1.l2_obj.l3_obj.l3  # 3
```

嵌套类方法构造外层类：

嵌套类的方法中可以实例化其外层类（含更外层），初始化规则与模块级完全相同（§7.2.2、§7.2.3）。外层类包含嵌套类时，命名初始化也按属性定义顺序正确绑定（嵌套类槽位排在属性之后）：

```al
class Outer {
  x = 0
  y = 0

  class Helper {
    function Make(v) {
      return Outer(v, 2)  # 在嵌套类方法中构造外层类
    }
  }

  function GetHelper() {
    return Helper()  # 外层方法中实例化嵌套类
  }
}

o = Outer().GetHelper().Make(1)
<: o.x  # 1
<: o.y  # 2

d = Outer(y=6)  # 含嵌套类的类同样支持命名初始化
<: d.y  # 6
```

限制：同一层级中定义在后的"兄弟"嵌套类尚未编译完成，先定义的嵌套类方法不能实例化它，编译器报错 `class 'X' is still being compiled and cannot be instantiated yet`。

#### 7.5.7 方法内部名称解析优先级

在类方法内部，当引用一个裸名（如调用 `method()` 或读取 `attr`）时，按以下优先级逐级解析：

| 优先级 | 分类 | 说明 | 示例 |
|--------|------|------|------|
| 1 | **内置函数** | 语言内置的全局函数，`type()`、`assert()`、`range()` 等 | `type(42).name` 返回 `"int"` |
| 2 | **类实例化** | 当前作用域已知的类名，直接创建对象 | `User()` 创建 `User` 实例 |
| 3 | **局部函数/闭包** | 方法内部定义的嵌套函数或闭包 | `function Helper() {}` |
| 4 | **方法表（隐式 this）** | 当前类或父类的方法（含递归调自身） | `Add(x)` 等价于 `this.Add(x)` |
| 5 | **全局函数** | 模块级别定义的函数 | `topLevelFunc()` |
| 6 | **上值/作用域链函数** | 外部函数作用域捕获的函数 | 外层函数中定义的函数 |
| 7 | **未定义** | 以上均不匹配时引发运行时错误 | `nonexistent()` → error |

> 注意：优先级 #2 意味着编译器在遇到 `Name()` 形式的调用时，会先检查 `Name` 是否为已知类名并生成 `Inst_NewObject`。如果同名存在函数/方法，编译器仍走 NewObject 路径，调用在运行期抛 `TypeError: expected class slot for NewObject, got: function`，即类名优先级严格高于函数/方法，不会回退到函数调用。

> 注意：非类函数的递归自调用（如 `fibonacci(n-1)`）在优先级上属于"全局函数"，编译器会为这类调用自动生成 `CallDirect` 快速路径优化，避免 `LoadGlobal` + `DoCall` 的 slot 间接开销。

`this.` 和 `self.` 在方法内部调用其他方法或访问属性时均为可选项。`self` 是 `this` 的词法别名，两者完全等价。

综合示例：

```al
# 全局函数（优先级 5）
function Lookup() { return "global" }

# 外部函数（优先级 6）
function Wrapper() {
    function Upval() { return "upvalue" }

    class Demo {
        data = "Demo"

        # 类方法（优先级 4）
        function Lookup() { return "method" }
        function Upval() { return "method" }

        function Run() {
            # 优先级 1：内置函数 > 方法
            <: type(42)          # "int"（非 "method"）

            # 优先级 2：类实例化 > 局部函数 > 方法
            # 若有同名 Nested 类，Nested() 创建对象（编译器生成 NewObject），
            # 即使存在同名方法/局部函数也走类实例化路径

            # 优先级 3：局部函数 > 方法
            function Helper() { return "local" }
            <: Helper()          # "local"（局部优先于类方法）

            # 优先级 4：隐式 this 方法调用（含递归调自身）
            <: Lookup()          # "method"（隐式 this.Lookup() 优先于全局 lookup）
            # Sum(n) { return Sum(n-1) + n }  方法递归调自身

            # 优先级 5：全局函数
            # 若方法 lookup 不存在，则调全局 Lookup()
            # 递归自调用（fibonacci(n-1)）属于此优先级，编译器自动生成 CallDirect 优化

            # 优先级 6：上值函数
            # Upval() → "method"（方法优先于外部作用域捕获的函数）

            # 优先级 7：未定义 → 运行时错误
            # nonexistent() → error
        }
    }
}
```

与属性访问的关系：

类属性（`data`）同样支持隐式 `this.` 前缀。在方法内部读写属性时，以下三种方式等价：

```al
class Example {
  value = 0

  function SetV1(x) { this.value = x }    # 显式 this.
  function SetV2(x) { value = x }          # 隐式 this.（属性写入）
  function GetV1() { return this.value }   # 显式 this.
  function GetV2() { return value }        # 隐式 this.（属性读取）
}
```

#### 7.5.8 内置符号遮蔽与类方法重名

语言内置函数（intrinsics，见 §15.2）位于全局符号池的最前部，在名称解析中占据最高优先级（§7.5.7 优先级 #1）。因此：

- 类方法不会覆盖内置函数：类方法名即使与内置函数重名（如 `format`），方法内部裸调用该名字仍解析到内置函数，而非方法表。只有显式 `this.`/`self.` 前缀才会调用类方法。
- 模块级变量赋值与 `import` 绑定会覆盖内置函数：在模块作用域对内置名字赋值（如 `format = "x"`）或 `import` 一个与内置同名的绑定，会使该名字在整个模块内指向自定义绑定，不再解析为内置函数。

```al
# 示例 1：类方法与内置 format 重名
class Demo {
  function format(x) {
    return "class-format:" + str(x)
  }

  function Bare() {
    return format("arg")       # 解析为全局 format(x, spec) 内置 → ToString("arg") = "arg"
  }

  function Explicit() {
    return this.format("arg")  # 显式 this. → 调用类方法 → "class-format:arg"
  }
}

d = Demo()
<: d.Bare()      # "arg"（内置函数胜出）
<: d.Explicit()  # "class-format:arg"（this. 调用类方法）
```

```al
# 示例 2：模块级赋值覆盖内置
format = "user-string"      # 模块级赋值使 format 在整个模块内指向字符串
function GetFmt() {
  extern format
  return format             # "user-string"，不再是内置函数
}
```

> 注意：标准库 `logging` 模块的 `_Handler.handle()` 正是依赖这一规则，它必须用 `this.format(record)` 调用自定义格式化逻辑；若写成裸 `format(record)` 会解析到 §15.2 的 `format(x, spec)` 内置函数，把整个 `record` 字典的 `ToString()` 表示当作格式化结果写入 `record["formatted"]`（历史回归的根因）。凡是类方法名与内置函数重名时，方法内部调用一律使用 `this.`/`self.` 前缀。

裸成员读取/调用的属性优先：上表第一条（内置最高优先）仅约束裸调用方法名的解析（被调者名字与内置撞名时，调用解析到内置函数）。普通成员读取/调用的接收者（`obj.attr` 形态中 `obj` 为裸名）与裸属性写入不受该规则影响：当外围类存在同名属性（或方法）且本作用域没有真局部绑定遮蔽时，裸名接收者一律解析到实例成员（等价 `this.attr`），即属性优先。这保证属性名与内置函数撞名（如属性 `input` 与内置 `input(prompt)`）时成员依旧可达。

`builtin.<name>(...)` 逃逸通道：属性遮蔽内置后，如需在该类方法内调用同名内置函数，使用 `builtin.` 前缀：`builtin.input("提示")`、`builtin.str(42)`、`builtin.len(s)` 等。该形态总是解析到 §15.2 的内置函数，等价于模块顶层未被遮蔽时的裸调用；仅当 `builtin` 不是用户绑定名（未被赋值、导入或声明为类/别名）时生效。`builtin` 仅支持调用形态（`builtin.name(args)`），不是可引用的名字空间对象，裸写 `builtin.str` 会报 `NameError`。内置函数不接受关键字实参（`sorted` 除外，见 §15.2）。

#### 7.5.9 属性持有的可调用值

方法调用语法 `obj.attrFn(args)` / `this.attrFn(args)` 在类中不存在同名方法时，直接调用属性中存储的可调用值（函数值/闭包）。调用不注入接收者：实参与形参一一对应，默认参数、关键字参数、闭包上值与直接调用完全一致。声明属性（先声明后赋值）与动态属性（运行期新增）均可。

派发顺序（位置调用与关键字调用一致）：

1. 声明方法（含继承）：类方法表中命中即调用，`this` 绑定接收者
2. 属性可调用值：方法未命中且属性持有函数值/闭包时，无接收者直接调用
3. 报错：两者均未命中抛 `AttributeError`；属性存在但不可调用（如 int/void）同样抛 `AttributeError`

```al
class Logger {
    _sink = void                 # 声明属性，稍后赋值为闭包

    function Attach(fn) {
        this._sink = fn
        return void
    }

    function Emit(msg) {
        this._sink(msg)          # 直接调用属性中的闭包，msg 一一对应
        return void
    }
}

lines = []
lg = Logger()
lg.Attach(function(m) { lines.append(m) })
lg.Emit("hello")
<: lines        # ["hello"]
```

```al
class Host {
    function Run() {
        return this.op(a=1, b=2)     # 关键字参数同样走属性调用
    }
}
h = Host()
h.op = function(a, b) { return a * 100 + b }
<: h.Run()                            # 102
```

> 注意：无需先将属性复制到局部变量再调用：`this._sink(line)` 与局部 `fn = this._sink; fn(line)` 语义完全等价。

> 注意：属性调用不注入 `this`。若确需绑定接收者的方法引用形态（首参名为 `this` 的可调用值），运行时按 `vars[0] = 接收者` 传参；普通闭包/函数值的参数永远从 `vars[0]` 开始映射。


### 7.6 对象在列表中

```al
class Item {
  id = 0
  name = ""
}

items = [Item(), Item(), Item()]

items[0].id = 1
items[1].id = 2
items[2].id = 3

<: items[0].id  # 1
<: items[1].id  # 2
```

### 7.7 对象作为函数参数

```al
class Data {
  value = 0
}

function ProcessData(d) {
  return d.value * 10
}

data = Data()
data.value = 5
<: ProcessData(data)  # 50
```

### 7.8 从函数返回对象

```al
class Result {
  status = ""
  code = 0
}

function MakeResult(s, c) {
  r = Result()
  r.status = s
  r.code = c
  return r
}

res = MakeResult("success", 200)
<: res.status  # "success"
<: res.code    # 200
```

### 7.9 类继承

支持单继承、多重继承和方法覆盖。

#### 7.9.1 单继承

```al
class Parent {
  base_val = 100

  function BaseMethod() {
    return this.base_val
  }
}

class Child(Parent) {
  extra_val = 50

  function Combined() {
    return this.base_val + this.extra_val
  }
}

c = Child()
<: c.base_val    # 100 (继承自Parent)
<: c.extra_val   # 50 (Child自己的属性)
<: c.BaseMethod()  # 100 (继承的方法)
```

属性初始化器的继承规则：子类继承父类属性时，属性的初始化器一并继承，与初始化器的书写形式无关。标量字面量（`100`、`"s"`、`false`）、`void`、以及列表/字典/集合字面量（`[]`、`{}`、`[1, 2]`）都遵循同一规则：子类实例化时，每个未显式提供值的继承属性都按父类声明的初始化器取默认值。

```al
class Container {
  items = []           # 列表字面量初始化器
  mapping = {}         # 字典字面量初始化器
  payload = void       # void 初始化器
  base_val = 100       # 标量字面量初始化器
}

class ChildContainer(Container) {}
c = ChildContainer()
<: len(c.items)        # 0
<: len(c.mapping)      # 0
<: c.payload == void   # true
<: c.base_val          # 100
```

覆盖优先级：同一属性多处声明时，以最终生效的初始化器为准，优先级从高到低为：

1. 初始化器调用参数：`Child(属性=值)` 或位置参数（§7.2.2/§7.2.3），最后回填，优先级最高
2. 子类体初始化器：子类体中重新声明的同名属性（§7.9.5）
3. 父类体初始化器：沿继承链取最近声明（§7.9.3 MRO）

被覆盖的初始化器不会执行：每个属性在实例化时只按生效的初始化器赋值一次，父类中被子类覆盖的初始化器不会先求值再丢弃。

继承属性若没有任何初始化器（裸属性），必须在初始化器调用中显式提供，否则编译报错（见 §7.2）。

跨模块继承（父类定义在被导入的模块中，见 §13.1.12）遵循同样的初始化器继承规则，容器/`void`/标量初始化器的行为与同模块继承完全一致；父类初始化器引用父类模块的局部代码（调用模块级函数、构造父模块的类）同样可跨模块携带，子类实例化时按父模块语义求值。

#### 7.9.2 多重继承

```al
class A {
  a_val = 1
  function MethodA() { return this.a_val }
  function Common() { return "A" }
}

class B {
  b_val = 2
  function MethodB() { return this.b_val }
  function Common() { return "B" }
}

class C(A, B) {
  c_val = 3
  function Combined() {
    return this.a_val + this.b_val + this.c_val
  }
}

c = C()
<: c.a_val       # 1 (继承自A)
<: c.b_val       # 2 (继承自B)
<: c.c_val       # 3 (C自己的)
<: c.Common()    # "A" (MRO: A优先于B)
<: c.Combined()  # 6
```

#### 7.9.3 MRO（Method Resolution Order）

采用深度优先搜索（DFS），从左到右遍历父类链：
- 左侧父类的同名方法优先
- `class C(A, B)` 中，若A和B都有`common()`方法，则调用`c.common()`执行A的版本
- 处理菱形继承时自动避免重复访问祖先类

#### 7.9.4 父类方法调用

使用显式父类名调用特定父类的方法：

```al
class X {
  x_val = 10
  function GetX() { return this.x_val }
}

class Y {
  y_val = 20
  function GetY() { return this.y_val }
}

class Z(X, Y) {
  function CallParentX() {
    return X.GetX()  # 调用X的方法，隐式传递this
  }
  function CallParentY() {
    return Y.GetY()  # 调用Y的方法，隐式传递this
  }
}

z = Z()
<: z.CallParentX()  # 10
<: z.CallParentY()  # 20
```

注意：父类方法调用时，`this`仍然指向当前对象，因此方法中访问`this.attr`使用的是当前对象的属性值（如果有覆盖）。

#### 7.9.5 属性和方法覆盖

```al
class Base {
  base_val = 100

  function BaseMethod() { return this.base_val + 10 }
  function Compute() { return this.base_val * 2 }
}

class Derived(Base) {
  base_val = 200  # 覆盖父类属性

  function BaseMethod() { return this.base_val + 20 }  # 覆盖父类方法

  function CallExplicitParent() {
    return Base.BaseMethod()  # 显式调用父类方法
  }
}

d = Derived()
<: d.base_val              # 200 (覆盖后的值)
<: d.BaseMethod()         # 220 (Derived的覆盖方法)
<: d.Compute()             # 400 (MRO向上找到Base.compute)
<: d.CallExplicitParent()  # 210 (Base.base_method用this.base_val=200)
```

#### 7.9.6 嵌套类与继承

子类继承父类时，也会继承父类中定义的嵌套类。继承的方法可以访问父类的嵌套类。

```al
class BaseWithNested {
  base_val = 10

  class NestedInBase {
    nested_val = 20
  }

  function GetNested() {
    return NestedInBase()
  }
}

class DerivedFromBase(BaseWithNested) {
  derived_val = 30

  function Combined() {
    n = this.GetNested()  # 调用继承的方法，返回父类的嵌套类实例
    return this.base_val + this.derived_val + n.nested_val
  }
}

d = DerivedFromBase()
<: d.GetNested().nested_val  # 20 (父类的嵌套类)
<: d.Combined()               # 60 (10 + 30 + 20)
```

### 7.10 私有属性和方法

以 `_` 开头（包括 `_` 和 `__`）的类属性和方法为类私有成员，只能在类方法内部访问：

```al
class Account {
  _balance = 0
  __id = 0

  function Deposit(amount) {
    # 内部访问：可直接使用私有属性（不加 this 前缀）
    _balance = _balance + amount
  }

  function SetId(val) {
    # 内部访问：也可通过 this 前缀
    this.__id = val
  }

  function Get() {
    return _balance       # 直接访问私有属性
  }

  function GetId() {
    return this.__id      # 通过 this 访问私有属性
  }
}

acc = Account()
acc.Deposit(100)
acc.SetId(42)
<: acc.Get()              # 100（通过公共方法间接访问）
<: acc.GetId()           # 42

# acc._balance            # 错误：不能从外部访问私有成员 '_balance'
# acc._balance = 50       # 错误：不能从外部赋值私有成员 '_balance'
# acc.__id                # 错误：不能从外部访问私有成员 '__id'
```

规则：
- 类级私有：以 `_` 开头（包括 `__`）的属性和方法只能在类方法内部访问
- 类方法内可直接访问 `_attr`（不加 `this` 前缀），也可通过 `this._attr` 访问
- 访问检查只放行 `this`/`self`（或隐式裸名）接收者：即使同类方法内部，通过其他实例访问（如 `other._balance`）同样触发编译错误
- `obj._attr` 和 `obj._method()` 从外部访问会触发编译错误
- 以 `_` 开头的标识符仍符合命名规则，但具有访问限制语义

### 7.11 原生类（Native Classes）

原生类是由 C++ 后端在运行时注册的特殊类。它们与普通类的使用方式相同，通过 `ClassName(args)` 构造函数创建实例，可访问属性、赋值变量。

当前内置的原生类：

| 类名 | 属性 | 说明 |
|---|---|---|
| `Exception` | `message` | 异常对象，可通过 `throw Exception("msg")` 抛出 |

```al
# 通过构造语法创建原生类实例
e = Exception("error message")

# 属性访问
<: e.message              # "error message"

# 类型检查
<: type(e).name           # "Exception"（返回具体类名，含根类 Exception；见 §8.3.1）

# 作为函数参数
throw Exception("fail")
```

限制：
- 原生类的定义和注册只能在 C++ 侧完成，用户代码无法定义新的原生类
- 普通类继承原生类当前不受支持：编译期直接拒绝并报指引性错误（如 `class 'MyErr' cannot inherit native class 'Exception' (not supported yet)`），不产生段错误或运行期异常
- 原生类的构造函数支持位置参数和命名参数（如 `Exception(message="kw")`）；未提供的参数对应属性使用默认值或 void

---

## 8. 异常与错误处理

程序运行中的错误按「可捕获的异常值」统一处理：语言层提供 try/catch/finally 与 throw，运行期错误按原因分类为内置异常类，错误输出与退出码遵循统一格式。

### 8.1 异常处理

异常处理使用 `try`/`catch`/`finally`/`throw` 关键字。

#### 8.1.1 try/catch

基本语法（catch 变量无括号包裹）：

```al
# 基本 try/catch
try {
  risky_operation()
} catch e {
  <: e
}

# 裸 catch（无变量）
try {
  throw "error"
} catch {
  <: "caught"
}

# 类型特定的 catch
try {
  throw "string error"
} catch e : str {
  <: "caught string"
} catch e : int {
  <: "caught int"
} catch e {
  <: "fallback"
}

# throw 任意值
throw "message"
throw 404
throw %"invalid value: {x}"

# 使用 Exception 原生类
throw Exception("custom error")
throw Exception(%"invalid value: {x}")

# 捕获运行时错误（类型不匹配、除零等）
try {
  x = 10 / 0
} catch e {
  <: e
}
```

#### 8.1.2 try/finally

```al
# finally 块（无论是否异常都执行）
try {
  x = risky()
} finally {
  <: "cleanup"
}

# try/catch/finally 组合
try {
  throw "error"
} catch e {
  <: "handled"
} finally {
  <: "always runs"
}
```

#### 8.1.3 throw 重抛

在 catch 块内部使用裸 `throw` 重新抛出当前异常：

```al
try {
  try {
    throw "deep"
  } catch e {
    throw  # 重抛当前异常
  }
} catch e {
  <: "caught outer"
}
```

#### 8.1.4 exception 类型

运行时错误（除零、类型不匹配、未定义变量等）均可被捕获（抛出 §8.3 分类体系中对应的异常类，而非调用 `exit(EXIT_FAILURE)`）。

无匹配的 catch 处理器时，打印错误信息（带 `^~~~` 跨度标记）并退出。

##### exception 类型（RuntimeError 捕获后的异常对象）

捕获 `RuntimeError` 时，`catch e` 获得的 `e` 数据类型为 exception（`type(e).name` 返回 `"RuntimeError"`，见 §8.3 异常分类体系），携带完整的错误元数据：

```al
try {
  x = 10 / 0
} catch e {
  <: type(e).name            # "RuntimeError"

  # 属性访问
  <: e.message               # 错误消息字符串，如 "division by zero"
  <: e.filename              # 源文件名
  <: e.lineno                # 行号（int）
  <: e.colStart              # 列起始（int）
  <: e.colLen                # 列长度（int）
  <: e.className             # 异常类名（str），如 "RuntimeError"

  # <: 默认输出格式
  <: e                       # <filename:lineno:colno>: <类名>: <message>
}

# 用户使用 throw 抛出的值保持原类型不变
try {
  throw "hello"
} catch e {
  <: type(e).name            # "str"（不变，用户抛什么就是什么）
  <: e                       # "hello"（原值输出）
}
```

##### Exception 原生类

内置了名为 `Exception` 的原生类（native class），可通过构造函数直接创建异常对象：

```al
e = Exception("something went wrong")
<: e                      # <filename:lineno:colno>: something went wrong
<: e.message              # "something went wrong"
<: type(e).name           # "Exception"
```

`Exception` 对象可以通过 `throw` 抛出，在 `catch` 中捕获后访问其 `.message` 属性：

```al
try {
  throw Exception("custom error")
} catch e {
  <: e.message            # "custom error"
  <: type(e).name          # "Exception"
}
```

§8.3 异常层级中的全部内置异常类同样可构造，构造形态与根类一致：`RuntimeError`、`TimeoutError`、`ValueError`、`TypeError`、`FileNotFoundError`、`DnsError` 等。构造对象的 `type(e).name`/`e.className` 为该子类名；类型过滤 catch（§8.1.5）按同一层级表做 MRO 匹配，可构造类型与可捕获类型保持一致。无参构造时 `e.message` 默认为类名：

```al
try {
  throw TimeoutError("deadline exceeded")
} catch e : TimeoutError {
  <: e.message             # "deadline exceeded"
}
e0 = ValueError()          # e0.message == "ValueError"
```

特性说明：
- `type(e).name`/`e.className` 返回具体异常类名：主动构造的 `Exception("msg")` 返回 `"Exception"`，捕获的除零错误返回 `"ZeroDivisionError"`，运行期通用错误返回 `"RuntimeError"`
- 用户 `throw` 的值保持原始类型（如 `throw "hello"` 仍为 `str`）
- `<: e` 格式：`<filename:lineno:colno>: <message>`，包含源代码位置信息
- exception 类型可作为 dict key 使用，按对象指针比较
- 异常对象使用 GC 自动管理生命周期

> 常见误写：JS/Python 风格的 `catch (e)`——ALang 的 catch 变量不带括号，写出括号得到引导性错误 `catch variables are written without parentheses: 'catch e {'`。

#### 8.1.5 类型过滤 catch 语义

`catch e : Type` 语法支持类型过滤捕获，可声明多个 catch 块按顺序匹配，第一个类型匹配者胜出。`Type` 可为：

- 值类型名：`str`、`int`、`float`、`bool`、`list`、`dict`、`set`、`bytes`、`void`、`function`、`class`、`module`、`tensor`、`type`、`exception`、`coro`、`graph` 等（示例见 §15.1）
- 异常类名：`Exception`、`Error`、`TypeError`、`ValueError`、`OSError`、`FileNotFoundError`、`PermissionError`、`TimeoutError`、`ConnectionError`、`DnsError`、`ProcessError`、`JSONDecodeError`、`RegexError`、`ArithmeticError`、`ZeroDivisionError`、`OverflowError`、`DomainError`、`ParseError`、`SystemExit`、`StopIteration`、`AssertionError`、`RuntimeError`（完整层次见 §8.3）

匹配规则：

1. 多个 `catch` 块按声明顺序匹配，第一个类型匹配者胜出
2. 类型匹配 = `type(e)` 是声明类或其子类（沿 MRO 链向上查找）
3. 未匹配的异常向上一级 `try` 传播
4. `catch e`（无类型过滤）= 捕获一切（含用户 `throw "string"` 等非 Exception 类型值）
5. 裸 `throw` = 重抛当前异常，保留类型
6. `finally` 块无论是否异常都执行。`finally` 内 `return` 的语义是覆盖在途返回值、吞掉在途异常：若 try/catch 已有未处理异常或 try 正常返回，finally 的 return 取而代之，在途异常被吞掉。这是当前缺省行为，已显式文档化（回归用例 `tests/exception/test_finally_edge_cases.al` case 5）

示例：

```al
import fs

# 用例 1：异常子类分层捕获
try {
  content = fs.readFile("/nonexistent")
} catch e : FileNotFoundError {
  <: "文件不存在: " + e.path     # e.path 是 OSError 子类的扩展属性
} catch e : PermissionError {
  <: "权限不足"
} catch e : OSError {
  # 兜底所有其他 OSError（IsADirectoryError/NotADirectoryError 等）
  <: "IO 错误: " + e.message + " (errno=" + str(e.errno) + ")"
}

# 用例 2：值类型过滤
try {
  throw "string error"
} catch e : str {
  <: "捕获字符串: " + e           # "捕获字符串: string error"
} catch e : int {
  <: "捕获整数"
}

# 用例 3：多个 catch 块顺序敏感
try {
  riskyOperation()
} catch e : FileNotFoundError {
  handleMissing(e)
} catch e : OSError {
  # 必须在 FileNotFoundError 之后，因为 FileNotFoundError 是 OSError 子类
  handleOtherIO(e)
} catch e : Error {
  # 兜底所有模块错误（非 VM 错误）
  handleModuleError(e)
} catch e {
  # 兜底一切（含用户 throw 字符串/整数等）
  handleAny(e)
}

# 用例 4：重抛保留类型
try {
  try {
    throw FileNotFoundError.internalThrow("/tmp/x")  # 假设的内部抛出
  } catch e : OSError {
    <: "外层先记录: " + e.message
    throw  # 重抛，类型仍是 FileNotFoundError
  }
} catch e : FileNotFoundError {
  <: "外层捕获 FileNotFoundError"
}
```

注意：§8.3 异常层级中的全部内置异常类（`FileNotFoundError`、`TimeoutError`、`TypeError` 等）都可直接构造，如 `throw TimeoutError("deadline exceeded")` 合法（见 §8.1.4）。用户也可以 `throw Exception("msg")`、`throw "string"`、`throw 42` 抛出任意值。捕获时可用任意异常类名做类型过滤。

#### 8.1.6 异常对象的字符串表示

`<: e` 输出格式取决于异常类型：

| 异常类型 | 输出格式 |
|---|---|
| 具体类异常实例（`Error` 子类、`ZeroDivisionError`、`NameError` 等类型化异常） | `<filename:lineno:colno>: <类名>: <message>` |
| `Exception` 根类实例 | `<filename:lineno:colno>: <message>`（有位置前缀，无类名段） |
| 用户 `throw` 的字符串、整数等原始值 | `<原值字符串表示>`（裸值输出，无位置前缀） |

未捕获的异常向顶层传播时，VM 以类型化形式打印错误信息（`<filename:lineno:colno>: <类名>: <message>`，带 `^~~~` 跨度标记）并退出，退出码见 §8.2.3。

方法调用形式 `e.toString()` 与 `str(e)`/`<: e` 使用同一字符串化路径：VM 内部抛出的异常（裸 exception 槽位）与用户 `Exception` 实例均返回上表的完整形式（含位置前缀），因此 catch 处理器内对任何来源的异常调用 `e.toString()` 都是安全的。

### 8.2 错误消息格式

### 8.2.1 错误输出格式

ALang 的编译时错误（词法/语法/编译）和运行时错误使用统一格式：

```
<filename>:<line>:<col+1>: <message>
    <源代码行>
    ^~~~   (caret + (colLen-1) 个 ~，标记出错位置和跨度)
```

示例：
```
test.al:3:5: AssertionError: assertion failed, got false
    assert(x > 10)
    ^~~~~~~~~~~~~~~~~
```

- 运行时异常的类型化渲染：未被捕获的运行时异常由 VM 顶层以 `<TypeName>: <message>` 形式报告（`TypeName` 为异常类名，见 §8.3.5；根 `Exception` 类与用户 `throw` 的普通值省略类型前缀）。异常对象内部（`.message`/`str(e)`）不含任何前缀标记
- 编译时诊断（词法/语法/编译错误）由 `ReportError` 直接输出，message 为纯文本（无类型前缀）
- 输出流：错误消息默认输出到 **stderr**，与程序数据（stdout）自然分离；这与主流运行时一致（Python/Node.js/Go/Deno/javac 的诊断均输出 stderr）。`--stdout-diagnostics` 为过渡期兼容开关，可把诊断改道 stdout（供既有管道迁移使用）；stderr 无缓冲、VM 程序输出为 raw write，`2>&1` 合并流中的顺序即真实发射顺序
- 源位置：`filename:line:col` 三元组，col 从 1 开始（内部 0-based + 1 显示）
- 跨度标记：`^` 指向起始列，`~~~` 覆盖 `colLen - 1` 个字符（单字符错误时只有 `^`）
- 错误码前缀：诊断 headline 行首带阶段码前缀——`[AL1001]`（词法/语法）、`[AL2001]`（编译语义）、`[AL3001]`（运行时）。前缀位于 `filename` 之前，`filename:line:col: 类名: 消息` 形态保持不变；`als --check` 的 JSON 诊断在 `code` 字段携带同一编码（不带方括号）
- 调用栈回溯：未捕获异常的错误报告之后追加完整 ALang 调用链（每帧一行 `  at <函数名> (<文件>:<行>)`，最内层在前，模块层帧显示为 `<main>`，最深 32 帧，超出截断计数）。回溯默认开启；`AL_STACKTRACE=0`（或 `off`/`false`）退回仅抛出点的单帧报告（§19.7）
- 缓存模块：从 `.alc` 加载的模块，filename 显示为 `<cached>`，不包含源行和跨度

警告输出（非致命诊断）与错误共用同一布局，headline 额外带 `warning:` 前缀，编译继续、退出码不受影响：

```
<filename>:<line>:<col+1>: warning: <message>
    <源代码行>
    ^~~~
```

- 环境变量 `AL_WARN_SUPPRESS` 置为非空且非 `"0"` 的值时，静默全部编译期警告（运行时错误不受影响）

### 8.2.2 错误类别

| 类别 | 触发阶段 | 可捕获 |
|------|----------|--------|
| 词法错误 | Lexer | 否（编译阶段退出） |
| 语法错误 | Parser | 否 |
| 编译错误 | Compiler | 否 |
| 运行时异常（类型化，见 §8.3） | VM 执行 | ✅ `try/catch` 捕获 |
| 警告（`warning:` 前缀，见 §8.2.1；`AL_WARN_SUPPRESS=1` 静默） | Compiler 等 | —（不退出，不影响退出码） |

### 8.2.3 退出码

- 成功：exit code 0
- 未捕获的运行时错误：exit code `EXIT_FAILURE` (1)
- `exit(code)` 内置函数：以指定 code 退出
- `assert` 失败：`EXIT_FAILURE`

### 8.2.4 运行时错误捕获

运行时错误（除零、类型不匹配、未定义变量等）可通过 `try/catch` 捕获：

```al
try {
    x = 10 / 0
} catch e {
    <: e.message     # "division by zero"
    <: e.filename    # 源文件路径
    <: e.lineno      # 行号
    <: e.colStart    # 列起始
    <: e.colLen      # 列长度
}
```

`Exception` 原生类实例具有 `.message`、`.filename`、`.lineno`、`.colStart`、`.colLen` 属性（见 §8.3.3）。

---

### 8.3 内置异常目录

### 8.3.1 异常分类体系

ALang 异常体系以 `Exception` 为顶层基类（一切异常的根），按原因语义分类：名字解析失败、类型不匹配、值非法、查找失败、属性缺失、算术错误、模块装载失败等各自独立成类，使 `catch e : 具体类型` 具备真实筛选价值。完整层次如下：

```
Exception                       # 顶层基类（一切异常的根）
├── ArithmeticError             # 算术运算错误
│   ├── ZeroDivisionError      # 除零、模零
│   ├── OverflowError           # 数值溢出
│   ├── DomainError             # 数学域错误（如 sqrt(-1)）
│   └── FloatingPointError      # 【预留】浮点运算错误
├── NameError                   # 名字解析失败（未定义符号、变量先使用后初始化）
├── LookupError                 # 查找失败公共父类
│   ├── IndexError              # 序列下标越界、空容器 pop/first/last
│   └── KeyError                # 映射键不存在
├── AttributeError              # 属性/方法查找失败（含 snake_case 拒绝）
├── RuntimeError                # 其余运行期错误（协程停滞、VM 内部不变量等）
│   ├── NotImplementedError    # 【预留】语言预留特性被触达
│   ├── RecursionError          # 【预留】托管递归深度超限
│   ├── CancelledError          # 协程取消注入（c.cancel() / coScope fail-fast；见 §14.2.3）
│   └── ChannelClosedError      # channel close 后 send/recv（见 §14.12）
├── MemoryError                 # 【预留】GC 堆分配失败
├── KeyboardInterrupt           # 【预留】SIGINT / Ctrl+C 中断
├── ImportError                 # 模块解析/装载失败（原生库或字节码模块）
├── EOFError                    # 读取 API EOF（feedInput(void) 关流后类型槽读取触发；见 §8.3.5.14）
├── SystemExit                  # sys.exit() / exit()（替代 std::exit）
├── StopIteration               # 迭代器耗尽（next() 越界）
└── Error                       # 标准错误中间根（原生模块函数错误）
    ├── AssertionError         # assert 失败
    ├── CapabilityError        # 能力门控拒绝（执行管控；见 §20）
    ├── BudgetExceededError    # 资源预算耗尽（执行管控；见 §20）
    ├── TypeError              # 参数类型或数量不匹配
    ├── ValueError             # 参数值非法（如 mode="q"、负数 size）
    │   └── UnicodeError      # 【预留】UTF-8 编解码特化
    ├── OSError                # 操作系统/IO 错误（统一覆盖 fs/socket/http/pty/os 模块）
    │   ├── FileNotFoundError  # 路径不存在 (ENOENT)
    │   ├── PermissionError      # 权限不足 (EACCES)
    │   ├── FileInUseError       # 文件被占用（Windows 共享/锁冲突；close 后可重试）
    │   ├── FileExistsError      # 文件已存在 (EEXIST)
    │   ├── IsADirectoryError     # 期望文件但路径是目录 (EISDIR)
    │   ├── NotADirectoryError    # 期望目录但路径是文件 (ENOTDIR)
    │   ├── TimeoutError          # 操作/等待超时（协程 .wait 超时与 socket/http 等模块超时）
    │   ├── ConnectionError       # 网络连接错误
    │   │   ├── ConnectionRefusedError  # 连接被拒绝 (ECONNREFUSED)
    │   │   ├── VerifyError             # TLS 证书校验失败 (http)
    │   │   ├── ConnectionResetError    # 连接被重置 (ECONNRESET)
    │   │   └── BrokenPipeError           # 管道断裂 (EPIPE)
    │   ├── DnsError              # DNS 解析失败
    │   └── ProcessError         # 子进程执行错误
    └── ParseError
        ├── JSONDecodeError      # JSON 解析错误
        ├── RegexError           # 正则编译/匹配错误
        └── SyntaxError          # 【预留】编译期错误异常化后使用
```

预留类（FloatingPointError/RecursionError/MemoryError/KeyboardInterrupt/SyntaxError/UnicodeError）已定义并参与继承链匹配，`catch e : <预留类>` 语法合法。除 `MemoryError`（`std::bad_alloc` 在 VM 边界转换为本类并以致命错误渲染，不可经 try/catch 捕获，见 §8.3.5.14）外，当前语言表面尚无触发这些类的抛出点，为未来语义演进预留（如编译期错误异常化、SIGINT 中断转换、浮点运算错误特化等）。`EOFError` 已从预留转为实际生效：读取 API 的 EOF 语义改造落地后，类型槽读取 `>:x` 在输入流关闭（`feedInput(void)` 或重定向文件 EOF）时抛出（见 §15.2 内置 I/O 函数）。`UnicodeError` 是 `ValueError` 的子类、`SyntaxError` 是 `ParseError` 的子类、`FloatingPointError` 是 `ArithmeticError` 的子类、`RecursionError` 是 `RuntimeError` 的子类，均保持既有的 catch 兼容。`NotImplementedError` 同为预留命名，但已接入一个运行时抛出点（切片赋值，编译期先行拒绝）。

继承链关系：每个异常子类的 `type().name` 返回其自身类名（如 `ZeroDivisionError`、`RuntimeError`）；`Exception` 基类的 `type().name` 返回 `"Exception"`。`catch e : Type` 类型过滤按继承链匹配：捕获 `LookupError` 会同时捕获 `IndexError`、`KeyError`；捕获 `ArithmeticError` 会同时捕获 `ZeroDivisionError`、`OverflowError`、`DomainError`；捕获 `Exception` 捕获一切异常（含 `SystemExit`/`StopIteration`）。

### 8.3.2 异常构造规则

目录中全部异常类均可由用户代码直接构造并抛出：`Exception`、各按原因分类的
运行期错误（`RuntimeError`/`NameError`/`IndexError`/`KeyError`/`AttributeError`/
`TypeError`/`ValueError`）、`ImportError`、算术类（`ArithmeticError`/`ZeroDivisionError`/
`OverflowError`/`DomainError`）、`SystemExit`、`StopIteration`、`Error` 及其全部子类
（`OSError` 层次、`TimeoutError`、`JSONDecodeError`、`RegexError` 等）以及预留类都
注册为可构造的原生类：

```al
try {
  throw TypeError("bad input")     # 合法：构造并抛出任意目录内异常类
} catch e : TypeError {
  <: e.message                     # "bad input"
}
```

- 任意值 — `throw "string"`、`throw 42`、`throw %"..."` 等保持原类型
- 各异常类的常规触发方仍是 VM/模块运行时（见 §8.3.5 触发场景表）；用户构造只是同一构造通道的开放使用，不改变类的继承匹配规则
- `MemoryError` 的 `std::bad_alloc` 转换路径不可经 try/catch 捕获（见 §8.3.5.14），但 `throw MemoryError("...")` 显式构造的对象可捕获

用户捕获时可使用任意异常类名做类型过滤（`catch e : FileNotFoundError`）。详见 §8.1.5 类型过滤 catch 语义。

### 8.3.3 异常属性

所有异常继承 `Exception`，含基础属性：

| 属性 | 类型 | 说明 |
|------|------|------|
| `.message` | `str` | 错误消息（必有） |
| `.filename` | `str` | 抛出异常的源文件路径 |
| `.lineno` | `int` | 行号 |
| `.colStart` | `int` | 列起始偏移 |
| `.colLen` | `int` | 列长度 |

各子类扩展属性：

| 类 | 扩展属性 | 类型 | 说明 |
|---|---|---|---|
| `OSError` | `.errno` | `int` | POSIX errno 整数（如 ENOENT=2、EACCES=13） |
| `OSError` | `.strerror` | `str` | 【预留】系统错误消息（如 "No such file or directory"），当前实现未投递此属性 |
| `OSError` | `.path` | `str` | 关联的路径（文件系统类错误） |
| `ValueError`（fs 文本解码） | `.position` | `int` | 非法 UTF-8 字节偏移（fs 文本读取严格校验失败时投递，见 §16.7） |
| `TimeoutError` | `.timeoutSec` | `float` | 配置的超时秒数 |
| `ConnectionError` | `.peerHost` | `str` | 远端主机名或 IP |
| `ConnectionError` | `.peerPort` | `int` | 远端端口 |
| `ProcessError` | `.exitCode` | `int` | 子进程退出码（成功为 0） |
| `ProcessError` | `.cmd` | `str` | 触发错误的命令字符串 |
| `ProcessError` | `.signal` | `int` | 【预留】信号终止时的信号编号，当前实现未投递此属性（仅 `.exitCode`/`.cmd`） |
| `JSONDecodeError` | `.position` | `int` | 解析失败的位置（码点索引，B8；`.line`/`.col` 同为码点计数） |
| `JSONDecodeError` | `.line` | `int` | 行号（从 1 开始） |
| `JSONDecodeError` | `.col` | `int` | 列号（从 1 开始） |
| `JSONDecodeError` | `.doc` | `str` | 原始 JSON 文本 |
| `RegexError` | `.position` | `int` | 模式中错误位置（码点索引；运行期替换错误为 `-1`） |
| `RegexError` | `.pattern` | `str` | 出错的正则模式 |
| `RegexError` | `.errorCode` | `int` | 正则引擎错误码 |
| `SystemExit` | `.code` | `int` | 退出码 |

### 8.3.4 throw 语法

`throw` 可抛出任意值：

```al
throw "error message"           # 抛出字符串
throw 42                        # 抛出整数
throw %"invalid value: {x}"     # 抛出格式化字符串
throw Exception("file error")   # 抛出 Exception 原生类实例
throw                           # 裸 throw：在 catch 块内重新抛出当前异常，保留类型
```

用户抛出的值保持原类型不变，被 `catch` 变量接收。`Exception` 实例具有 `.message` 等属性；其他类型的值无这些属性。

### 8.3.5 各异常类的触发场景

#### 8.3.5.1 RuntimeError（其余运行期错误）

不适配更具体类的运行期错误抛出 `RuntimeError`，可被 `try/catch` 捕获。常见消息（非穷举）：

协程：
- `unhandled exception in coroutine: <msg>` — 协程内未捕获异常（前缀为来源标记，原异常类名保留）
- `coroutine stalled on I/O - no event loop available` — 所有协程阻塞且无事件循环

VM 内部不变量（正常程序不应触达）：
- `stack too small for binary <op>` / `stack is empty for <inst>` / `not enough slots for <inst>` — 操作数栈形状被破坏
- `internal VM error: <details>` — 内部一致性校验失败
- `invalid iterator in for-in loop` 等句柄/表校验失败

> 历史注记：早期版本中未定义符号、下标越界、键不存在、属性缺失、运算数类型不匹配等均归入 `RuntimeError`；现行版本已按原因语义拆分至独立异常类：`NameError`（挂载于 `Exception` 之下）、`IndexError`/`KeyError`（挂载于 `LookupError` 之下）、`AttributeError`、`TypeError`（挂载于 `Error` 之下）（见 §8.3.5.10–§8.3.5.13 与 §8.3.1 层次图）。这些新类不再经 `RuntimeError`：既有的 `catch e : RuntimeError` 不能捕获它们，迁移时需改用具体新类名或 `catch e : Exception`。

#### 8.3.5.2 SystemExit

由 `sys.exit(code)` 或 `exit(code)` 抛出。未捕获时终止进程并返回退出码 `code`。可被捕获以便清理资源：

```al
import sys

function Cleanup() {
  # 释放资源
  closeHandles()
}

try {
  doWork()
  sys.exit(0)
} catch e : SystemExit {
  Cleanup()
  throw  # 重抛以传播退出码
}
```

> 执行管控（§20）下的条件行为：门控模式（`--permission`）中 `exit()` 是宿主的终止手段，抛出的 `SystemExit` **绕过全部 catch**（仅 `finally` 块照常执行），未捕获路径不变——退出码 `code` 契约保留。非门控运行可捕获如上。

#### 8.3.5.3 StopIteration

由 `next(it)` 在迭代器耗尽时抛出。`for x : iterable` 循环内部捕获此异常以终止循环。

#### 8.3.5.4 AssertionError

由 `assert(cond, msg=void)` 在 `cond` 为 falsy 时抛出。`msg` 为空时使用默认消息 `"assertion failed, got <value>"`。

#### 8.3.5.5 TypeError

参数/操作数类型不匹配。所有原生模块函数与内置函数在类型错误时抛出；二元/一元运算的操作数类型不兼容（如 `1 - "x"`）、条件表达式类型不可转换（`if 42 {}`）同样抛出 `TypeError`。例：

```al
fs.readFile(42)            # 抛 TypeError（path 必须是 str）
fs.open("/tmp/x", "q")     # 抛 ValueError（mode 非法，不是 TypeError）
math.sqrt("hello")        # 抛 TypeError（参数必须是 num）
r = 1 - "x"               # 抛 TypeError（二元运算操作数类型不兼容）
```

#### 8.3.5.6 ValueError

参数值非法但类型正确。例：

```al
fs.open("/tmp/x", "q")       # 抛 ValueError（mode 非法）
math.sqrt(-1)                # 抛 DomainError（ArithmeticError 子类）
array.arange(0, 10, 0)       # 抛 ValueError（step 不能为 0）
range(0, 10, 0)              # 抛 ValueError（step 不能为 0）
int("abc")                   # 抛 ValueError（无法转换为整数）
```

#### 8.3.5.7 ArithmeticError 层次

`ArithmeticError` 直接继承 `Exception`，覆盖算术运算错误。除零、模零由 VM 在二元运算中抛出 `ZeroDivisionError`；其余子类由 `math` 模块触发。

| 子类 | 触发场景 |
|---|---|
| `ZeroDivisionError` | 整数/浮点除零、模零（VM 二元运算 `InstBinaryDiv`/`InstBinaryMod` 直接抛出） |
| `OverflowError` | `math.pow` 溢出、数值转换溢出 |
| `DomainError` | 数学域错误（`math.sqrt(-1)`、`math.log(-1)`、`math.asin(2)` 等） |
| `FloatingPointError` | 【预留】浮点运算错误特化 |

继承链：`Exception → ArithmeticError → ZeroDivisionError`。`type(e).name` 返回子类自身名（如 `"ZeroDivisionError"`）。

#### 8.3.5.8 OSError 层次

`OSError` 统一覆盖文件系统、网络、操作系统、子进程类错误。所有子类的 `.errno` 字段对应 POSIX errno 整数。

| 子类 | errno | 触发场景 |
|---|---|---|
| `FileNotFoundError` | ENOENT | 路径不存在 |
| `PermissionError` | EACCES | 权限不足 |
| `FileExistsError` | EEXIST | `fs.open(path, "x")` 时文件已存在 |
| `IsADirectoryError` | EISDIR | 期望文件但路径是目录（如 `fs.removeFile(dir)`） |
| `NotADirectoryError` | ENOTDIR | 期望目录但路径是文件（如 `fs.listDir(file)`） |
| `TimeoutError` | ETIMEDOUT | 操作超时（fs/socket/http/pty 的 timeout 参数触发） |
| `ConnectionRefusedError` | ECONNREFUSED | 远端拒绝连接 |
| `VerifyError` | — | TLS 证书校验失败（http 模块；附 `.peerHost`/`.peerPort`） |
| `ConnectionResetError` | ECONNRESET | 连接被对端重置 |
| `BrokenPipeError` | EPIPE | 写入已关闭的管道/连接 |
| `DnsError` | — | DNS 解析失败（无 errno） |
| `ProcessError` | — | 子进程非零退出（`.exitCode` 字段携带退出码） |

#### 8.3.5.9 ParseError 层次

| 子类 | 触发场景 |
|---|---|
| `JSONDecodeError` | `json.parse(text)` 解析失败 |
| `RegexError` | `re.compile(pattern)` 编译失败 |

#### 8.3.5.10 NameError（名字解析失败）

| 消息 | 触发场景 |
|---|---|
| `not defined symbol: '<name>'.` | 引用未定义的标识符（运行期符号装载失败；消息以句点结尾） |
| `undefined module symbol '<name>'` | 引用模块命名空间中不存在的符号 |
| `variable '<name>' used before initialization.` | 仅类型声明的变量（`a : int`）未赋值先使用 |
| `free variable '<name>'` | 闭包自由变量解析失败 |

#### 8.3.5.11 LookupError / IndexError / KeyError（查找失败）

| 消息 | 类 | 触发场景 |
|---|---|---|
| `list index out of bounds: <i>` | `IndexError` | 列表下标越界 |
| `list.pop() index out of bounds: <i>` | `IndexError` | `.pop(i)` 下标越界 |
| `list.pop() on empty list` / `list.first()/.last()/.min()/.max() on empty list` | `IndexError` | 对空列表做位置取值 |
| `set.pop() on empty set` | `IndexError` | 对空集合 pop |
| `string index out of bounds: <i>` / `bytes index out of bounds: <i>` | `IndexError` | 字符串/字节序列下标越界 |
| `str.char()/.byte() index out of bounds: <i>` | `IndexError` | 字符/字节访问越界 |
| `dict key not found: <k>` | `KeyError` | 字典键不存在且无默认值 |
| `dict.pop() key not found: <k>` | `KeyError` | `.pop(key)` 键不存在 |

#### 8.3.5.12 AttributeError（属性/方法查找失败）

| 消息 | 触发场景 |
|---|---|
| `object has no attribute '<name>'` | 对象无此属性 |
| `class '<name>' has no method '<method>'` | 类无此方法 |
| `unknown string/list/dict/set/bytes method '<name>'` | 内置类型方法不存在 |
| `'<snake_case>' is incorrect, use '<camelCase>'` | snake_case 方法名被拒绝 |
| `'<name>' is a property, not a method` | 对属性加括号调用 |
| `cannot access private member '<name>'` | 访问 `_` 前缀私有成员 |
| `type descriptor has no attribute '<name>'` | `type()` 描述符无此属性 |

#### 8.3.5.13 ImportError（模块解析/装载失败）

| 消息 | 触发场景 |
|---|---|
| `module '<name>' not found` | 运行期模块解析失败 |
| `failed to load pre-compiled .alc module '<name>'` | 字节码模块装载失败 |
| `native module '<name>' <lib> missing LangModuleInit entry point` | 原生库缺少模块入口 |
| `native module '<name>' init failed with code: <n>` | 原生模块初始化失败 |
| `module '<name>' resolved to native library '<lib>' but was imported as bytecode module` | 缓存/库形态不一致（提示重建 .alc） |

#### 8.3.5.14 预留类

以下类已定义并参与继承链匹配。除 `NotImplementedError`（VM 运行时抛出点已接入：切片赋值，但编译期先行拒绝，语言表面暂不可达）与 `MemoryError`（`std::bad_alloc` 转换已接入，致命渲染、不可捕获）外，当前语言表面无触发它们的抛出点，为未来语义演进预留：

| 类 | 继承自 | 预留触发场景 |
|---|---|---|
| `NotImplementedError` | `RuntimeError` | 语言预留特性被触达（切片赋值的 VM 抛出点已接入） |
| `RecursionError` | `RuntimeError` | 托管递归深度超限，当前递归超限抛 `RuntimeError`（VM 深度计数器已存在，见 §19.7）；类名为未来特化预留 |
| `FloatingPointError` | `ArithmeticError` | 浮点运算错误特化（当前算术错误归入 `OverflowError`/`DomainError`） |
| `MemoryError` | `Exception` | 已接入：GC 堆分配失败（`std::bad_alloc` 在 VM 边界转换为本类，致命渲染退出，不可经 try/catch 捕获） |
| `KeyboardInterrupt` | `Exception` | SIGINT / Ctrl+C 中断转换（raw 模式下 Ctrl+C 仍按输入处理） |
| `EOFError` | `Exception` | 已接入：类型槽读取 `>:x` 在输入流关闭（`feedInput(void)` 或重定向文件 EOF）时抛出 |
| `SyntaxError` | `ParseError` | 编译期错误异常化后使用（当前编译错误走诊断输出） |
| `UnicodeError` | `ValueError` | UTF-8 编解码错误特化（当前抛 `ValueError`） |

#### 8.3.5.15 CapabilityError / BudgetExceededError（执行管控）

执行管控（§20）引入的两个异常类，均挂载于 `Error` 之下，可被 `try/catch` 捕获：

| 类 | 继承自 | 触发场景 | 扩展属性 |
|---|---|---|---|
| `CapabilityError` | `Error` | 门控模式下能力被拒绝（fs/net/env/spawn/eval/native.load/signal/terminal 等，见 §20.3–§20.6） | `.capability`（能力名，如 `"fs.write"`）、`.resource`（资源，路径/host/变量名/模块名） |
| `BudgetExceededError` | `Error` | 软资源预算耗尽（`--timeout-ms` 与四项 `--max-*` 配额，见 §20.7） | `.kind`（预算种类：`"time"`/`"output"`/`"fs"`/`"heap"`/`"coroutines"`） |

agent 宿主可按类捕获后降级处理（清理并优雅退出），而不是让进程以未捕获错误终止。

### 8.3.6 catch 类型过滤语法

详见 §8.1.5 类型过滤 catch 语义。要点：

- `catch e : Type` 仅捕获 `type(e)` 是 `Type` 或其子类的异常
- 多个 catch 块按声明顺序匹配
- `catch e`（无类型）捕获一切
- 裸 `throw` 重抛当前异常

### 8.3.7 Exception 原生类

`Exception` 是唯一用户可构造的内置原生异常类，通过 `throw Exception("msg")` 抛出：

```al
try {
    throw Exception("custom error")
} catch e {
    assert(type(e).name == "Exception")
    assert(e.message == "custom error")
    assert(e.filename != "")     # 源文件路径
    assert(e.lineno > 0)         # 行号
}
```

`Exception("msg")` 构造函数接受一个字符串参数作为消息。实例属性：

| 属性 | 类型 | 说明 |
|------|------|------|
| `.message` | str | 错误消息 |
| `.filename` | str | 源文件路径 |
| `.lineno` | int | 行号 |
| `.colStart` | int | 列起始 |
| `.colLen` | int | 列长度 |

### 8.3.8 无匹配 catch 处理器

异常未被任何 `try/catch` 捕获时，VM 打印错误信息（带 `^~~~` 跨度标记）并退出。详见 §8.2 错误消息格式。

`SystemExit` 未捕获时不打印跨度标记，仅以退出码终止进程。

---

**第二部分 · 程序组织**

---

## 9. 列表

列表是有序可变容器：按下标读写、支持切片与方法链，是 ALang 最常用的数据结构。

使用方括号 `[ ]` 定义列表和下标访问，圆括号 `( )` 用于表达式分组和函数调用。

### 9.1 列表创建

#### 9.1.1 基本列表

```al
int_arr = [1, 2, 3, 4, 5]
<: int_arr.len  # 5
```

#### 9.1.2 空列表

```al
empty = []
<: empty.len  # 0
```

#### 9.1.3 单元素列表

```al
single = [42]
<: single.len  # 1
```

注意：`[42]` 是单元素列表，`(42)` 是表达式分组（值为 42）。

#### 9.1.4 变量元素

```al
a = 10
b = 20
var_arr = [a, b, a + b]
<: var_arr[2]  # 30
```

#### 9.1.5 表达式元素

```al
expr_arr = [1 + 1, 2 * 2, 10 - 5, 100 / 10]
<: expr_arr[0]  # 2
<: expr_arr[1]  # 4
```

#### 9.1.6 大列表

```al
large = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20]
<: large.len  # 20
```

#### 9.1.7 混合类型列表

```al
mixed = [1, 2.5, "text", true, [1, 2]]
```

#### 9.1.8 嵌套列表

```al
nested = [[1, 2], [3, 4]]
<: nested[0][0]  # 1
<: nested[1][1]  # 4
```

### 9.2 列表访问

#### 9.2.1 下标访问（0-based）

使用 0-based 索引，支持负数索引（`-1` 表示最后一个元素）。

```al
arr = [10, 20, 30, 40, 50]
<: arr[0]   # 10
<: arr[2]   # 30
<: arr[4]   # 50
<: arr[-1]  # 50
<: arr[-2]  # 40
```

#### 9.2.2 列表长度属性

```al
arr = [1, 2, 3, 4, 5]
<: arr.len  # 5
```

#### 9.2.3 索引遍历

```al
arr = [1, 2, 3, 4, 5]
i = 0
while i < arr.len {
  <: arr[i]
  i = i + 1
}
```

#### 9.2.4 反向遍历

```al
arr = [1, 2, 3, 4, 5]
i = arr.len - 1
while i >= 0 {
  <: arr[i]
  i = i - 1
}
```

#### 9.2.5 列表元素比较

```al
arr = [5, 10, 15]
if arr[0] < arr[1] && arr[1] < arr[2] {
  <: "ordered"
}
```

### 9.3 列表迭代

#### 9.3.1 for-in 迭代

```al
arr = [10, 20, 30, 40, 50]
for x : arr {
  <: %"x = {x}"
}
```

#### 9.3.2 累加求和

```al
nums = [1, 2, 3, 4, 5]
sum = 0
for n : nums {
  sum = sum + n
}
<: sum  # 15
```

#### 9.3.3 查找元素

```al
arr = [5, 10, 15, 20, 25]
target = 15
found = false

for x : arr {
  if x == target {
    found = true
    <: %"found {target}"
  }
}
```

#### 9.3.4 嵌套迭代

```al
matrix = [[1, 2], [3, 4]]
total = 0

for row : matrix {
  for val : row {
    total = total + val
  }
}
<: total  # 10
```

#### 9.3.5 带中断迭代

```al
arr = [1, 2, 3, 4, 5]
sum = 0

for x : arr {
  if x == 3 {
    break
  }
  sum = sum + x
}
<: sum  # 3 (1+2)
```

#### 9.3.6 带跳过迭代

```al
arr = [1, 2, 3, 4, 5]
count = 0

for x : arr {
  if x == 3 {
    continue
  }
  count = count + 1
}
<: count  # 4
```

### 9.4 列表赋值

```al
arr = [1, 2, 3, 4, 5]
arr[0] = 10
arr[2] = 30
<: arr[0]  # 10
<: arr[2]  # 30
```

下标写边界语义（与读路径同规则）：

- 负下标写入与读取一致（`arr[-1] = x` 写末位）；越界的负下标写抛 `IndexError`，不会静默钳到元素 0
- 正向下标超过当前长度时自动扩容，空隙以 `0`（int）填充，两种存储模式一致，不会出现 `<invalid>`/void 槽进入用户数据
- 扩容后的列表长度上限为 1,000,000：超出该值的下标写抛 `IndexError`（防止垃圾下标触发无界内存分配）

### 9.5 列表在表达式中

```al
arr1 = [1, 2, 3]
arr2 = [10, 20, 30]

val = arr1[0] + arr2[0]
<: val  # 11
```

### 9.6 从函数返回列表

```al
function MakeList(n) {
  arr = [n, n * 2, n * 3]
  return arr
}

result = MakeList(5)
<: result[2]  # 15
```

### 9.7 列表方法

#### 9.7.1 append / push

在列表末尾添加元素，返回列表自身（支持链式调用）。

```al
arr = [1, 2, 3]
arr.append(4)
arr.push(5)
<: arr.len  # 5
```

#### 9.7.2 pop

移除并返回最后一个元素，或指定索引的元素。列表为空或索引越界抛 `IndexError`。

```al
arr = [10, 20, 30]
<: arr.pop()    # 30
<: arr.pop(0)   # 10
```

#### 9.7.3 insert

在指定位置插入元素，返回列表自身。负索引从列表末尾回绕，回绕后仍为负或索引超过 `len` 时夹取到边界（`insert(-99, x)` 等价头部插入，`insert(99, x)` 等价尾部追加）。

```al
arr = [10, 30]
arr.insert(1, 20)
<: arr[1]  # 20
```

#### 9.7.4 remove

移除第一个匹配的元素，返回列表自身。元素不存在抛 `ValueError`（`list.remove() element not found`）。

```al
arr = [1, 2, 3, 2]
arr.remove(2)
<: arr.len  # 3
```

#### 9.7.5 contains

检查列表是否包含指定元素。

```al
arr = [10, 20, 30]
<: arr.contains(20)  # true
<: arr.contains(99)  # false
```

#### 9.7.6 index

查找元素的首次出现位置，未找到返回 -1。

```al
arr = [10, 20, 30, 20]
<: arr.index(20)  # 1
<: arr.index(99)  # -1
```

#### 9.7.7 count

统计元素出现次数。

```al
arr = [1, 2, 3, 2, 2]
<: arr.count(2)  # 3
```

#### 9.7.8 sort

原地排序（稳定排序），返回列表自身。排序规则：int < float < string < bool；其余类型（列表、字典、对象等）排在布尔之后，按对象地址比较，混合类型排序不报错，但同类对象的相对顺序不稳定，不要依赖。

```al
arr = [3, 1, 4, 1, 5]
arr.sort()
<: arr[0]  # 1
<: arr[4]  # 5
```

#### 9.7.9 reverse

原地反转列表，返回列表自身。

```al
arr = [1, 2, 3]
arr.reverse()
<: arr[0]  # 3
```

#### 9.7.10 clear

清空列表，返回列表自身。

```al
arr = [1, 2, 3]
arr.clear()
<: arr.empty()  # true
```

#### 9.7.11 first / last

返回列表第一个/最后一个元素。列表为空抛 `IndexError`。

```al
arr = [10, 20, 30]
<: arr.first()  # 10
<: arr.last()   # 30
```

#### 9.7.12 empty

检查列表是否为空。

```al
arr = []
<: arr.empty()  # true
```

#### 9.7.13 min / max

返回列表中的最小/最大值，比较规则与 `sort` 相同。列表为空抛 `IndexError`。

```al
arr = [3, 1, 4, 1, 5, 9]
<: arr.min()  # 1
<: arr.max()  # 9
```

#### 9.7.14 sum

对列表中的数值元素求和。

```al
arr1 = [1, 2, 3, 4, 5]
<: arr1.sum()  # 15

arr2 = [1.5, 2.5]
<: arr2.sum()  # 4
```

#### 9.7.15 join

将列表元素用分隔符连接为字符串。

```al
arr = ["hello", "world"]
<: arr.join(" ")   # "hello world"
<: arr.join(",")   # "hello,world"
```

#### 9.7.16 slice

功能性切片，返回新列表。支持 start、end、step 参数。

```al
arr = [0, 1, 2, 3, 4, 5]
<: arr.slice(1, 4).len  # 3
<: arr.slice(0, 6, 2)[0]  # 0
```

#### 9.7.17 flatten

将嵌套列表展平一层，返回新列表。

```al
arr = [[1, 2], [3, 4], [5]]
<: arr.flatten().len  # 5
```

#### 9.7.18 unique

去除重复元素（保持首次出现的顺序），返回新列表。等值判定与 `set`
成员语义一致（§10.1/§11.1）：不同类型相互独立，`2` 与 `"2"`、`1` 与 `1.0`
不去重；元素必须是可哈希值类型（int/float/bool/str/bytes）或类实例，
容器元素报 TypeError（与 `set.add` 一致）。

```al
arr = [1, 2, 2, 3, 3, 4]
<: arr.unique().len  # 4
<: [1, 2, "2"].unique()  # [1, 2, "2"]（跨类型独立）
```

#### 9.7.19 map

对每个元素应用函数，返回新列表。支持闭包函数。

```al
function Double(x) {
  return x * 2
}
arr = [1, 2, 3, 4, 5]
result = arr.map(Double)
<: result[0]  # 2
<: result[4]  # 10
```

闭包函数：

```al
function MakeMultiplier(factor) {
  function Multiply(x) {
    return x * factor
  }
  return Multiply
}
double = MakeMultiplier(2)
arr = [1, 2, 3]
<: arr.map(double)[0]  # 2
```

#### 9.7.20 filter

保留函数返回 true 的元素，返回新列表。

```al
function IsEven(x) {
  return x % 2 == 0
}
arr = [1, 2, 3, 4, 5, 6]
result = arr.filter(IsEven)
<: result.len  # 3
<: result[0]   # 2
```

#### 9.7.21 reduce

用两参数函数累积列表元素。

```al
function Add(a, b) {
  return a + b
}
arr = [1, 2, 3, 4, 5]
<: arr.reduce(Add)       # 15

<: arr.reduce(Add, 10)   # 25（带初始值，10 + 1 + 2 + 3 + 4 + 5）
```

#### 9.7.22 链式调用

map、filter 可链式调用：

```al
function IsPositive(x) {
  return x > 0
}
function Double(x) {
  return x * 2
}
arr = [-1, 2, -3, 4, 5]
result = arr.filter(IsPositive).map(Double)
<: result[0]  # 4
<: result[2]  # 10
```

---

## 10. 字符串

字符串按 UTF-8 编码存储、按码点（而非字节）索引与迭代，切片与方法语义与列表同风格。

### 10.1 字符串定义

```al
str1 = "hello"
str2 = "world"
empty = ""
spaced = "  hello world  "
multi_word = "the quick brown fox"
```

UTF-8 编码与码点语义：字符串内部以 UTF-8 编码存储。所有字符串操作（`len`、下标、切片、`find`、方法）均在码点（Unicode 字符）层面操作。每个多字节 UTF-8 字符被视为一个字符；`s[i]` 返回完整字符而非单字节。

| 操作 | 行为 |
|------|------|
| `s.len` | 返回码点数（字符数），非字节数 |
| `s.byteLen` | 返回字节数（UTF-8 编码总长度） |
| `s[i]` | 返回完整字符（码点索引）；越界抛错 |
| `s.char(i)` | 返回完整字符（与 `s[i]` 等价的方法形式）；越界抛错 |
| `s.byte(i)` | 返回第 `i` 个字节（`int`，0~255）；越界抛错 |
| `s.bytes()` | 返回 `bytes` 对象（原始字节序列） |
| `s[start:end:step]` | 切片索引按码点计；step<0 反向按字符遍历；越界自动截断 |
| `s.slice(start, end, step)` | 同上，码点索引 |
| `s.find(sub)` | 返回匹配位置（码点索引） |
| `s.rfind(sub)` | 返回最后匹配位置（码点索引） |
| `s.reverse()` | 按字符反转 |
| `s.split("")` | 按字符拆分 |
| `s.upper()` / `s.lower()` | 仅转换 ASCII 字母，非 ASCII 字符原样保留 |

> 字符级语义：`s.len` 返回字符数、`s[i]` 返回完整字符、切片按码点索引且永不产生半字符。如需字节级访问，使用 `s.byteLen` / `s.byte(i)` / `s.bytes()`；如需处理二进制数据，使用 `bytes` 类型与 `b"..."` 字面量。设计文档见 `design/SpecChange_String_processing_from_byte_based_to_character_based_Unicode_mode.md`。

> 原始字节（非法 UTF-8）的码点语义：字符串底层按原始字节存储，可能携带无法组成合法 UTF-8 序列的字节（典型来源：`readRaw` 从 stdin 读入的原始字节流）。此类字符串的码点解释遵循 ValidSeqLenAt 规则，与 `bytes.decode(replace)` 的替换策略一致：
>
> 1. 位置 `i` 处若开始一个极大合法 UTF-8 序列（含对超长编码、代理区、越界 `U+10FFFF` 的拒绝），该序列计为 1 个码点；
> 2. 其余每个字节（孤立连续字节 `0x80-0xBF`、非法首字节 `0xF8-0xFF`、被截断或格式错误的序列首字节）各自计为 1 个无效码点，任何字节都不会被跳过或丢失；
> 3. `ord()` 作用于无效码点时返回 U+FFFD (65533)，绝不读取字符串边界之外的内存；
> 4. `len` / `s[i]` / 切片 / 迭代均按同一规则步进，三者互相一致；
> 5. 拼接与相等比较按原始字节进行，因此 `readRaw` 逐字节累积可无损重建原始流（完整合法序列在累积完成后照常解码，见 `tests/io/test_readraw_cjk_roundtrip.al`）。
>
> 需要字节级精确访问时使用 `s.byte(i)` / `s.byteLen` / `s.bytes()`，它们不受上述码点解释影响。

> 空串、NUL 与 EOF 的辨析：三者是不同层面的概念，不得混用：
> - `""`：0 字节、0 码点的合法字符串值。作为 `feedInput` 的实参时它是一条空数据项，读取器不可见，不是 EOF。
> - `"\0"` / `chr(0)`：1 字节、值为 0 的 NUL 数据（U+0000 合法码点）。ALang 字符串按显式长度存储（无 C 的 NUL 终止约定），因此 `""` 与 `"\0"` 不等价；`ord(chr(0)) == 0`、`readRaw` 可原样返回 NUL 字节，长度与比较均按真实内容计算。
> - EOF 不是字符串值，而是输入流的状态：读取原语（`readRaw`/`readLine`/`input`）返回 `void` 表示 EOF；注入侧以 `feedInput(void)` 关闭输入流（置流状态并唤醒等待方）。类型槽读取 `>:x` 在 EOF 抛 `EOFError`（显式失败）。
> - 应用层不得将 NUL 或空串用作数据流内的带内信号（VM 层两者恒为普通数据）。

### 10.2 字符串拼接

#### 10.2.1 基本拼接

```al
str1 = "hello"
str2 = "world"
result = str1 + str2
<: result  # "helloworld"
```

#### 10.2.2 带空格拼接

```al
a = "hello"
b = " "
c = "world"
result = a + b + c
<: result  # "hello world"
```

#### 10.2.3 多字符串拼接

```al
result = "a" + "b" + "c" + "d" + "e"
<: result  # "abcde"
```

#### 10.2.4 拼接空字符串

```al
empty = ""
non_empty = "text"
result1 = empty + non_empty  # "text"
result2 = non_empty + empty  # "text"
```

#### 10.2.5 循环中拼接

```al
result = ""
arr = ["a", "b", "c"]
for x : arr {
  result = result + x
}
<: result  # "abc"
```

#### 10.2.6 数字与字符串拼接

`+` 对混合类型操作数抛出 TypeError（§4.2 类型强制规则：不自动拼接）：

```al
num = 10
str = "value: "
result = str + num  # TypeError: 'str' and 'int' cannot be added
```

数字转字符串使用显式转换或 f-string 插值：

```al
num = 10
result = str + str(num)   # "value: 10"（显式转换）
result = %"value: {num}"  # "value: 10"（f-string，推荐）
```

### 10.3 字符串转义

| 转义序列 | 说明 |
|----------|------|
| `\n` | 换行 |
| `\t` | 制表符 |
| `\\` | 反斜杠 |
| `\"` | 双引号 |
| `\'` | 单引号 |
| `\xNN` | 十六进制转义（恰好两位）：产生码位 U+00NN（`NN ≥ 0x80` 时按 UTF-8 编码）；完整转义表见 §23.3.4 |
| `\uXXXX` | Unicode 转义（恰好 4 位十六进制）：产生对应码位并按 UTF-8 编码，见 §10.3.7 |
| `\UXXXXXXXX` | Unicode 转义（恰好 8 位十六进制，码位 ≤ U+10FFFF），见 §10.3.7 |
| `\0` … `\377` | 八进制转义（1-3 位八进制数字，值 ≤ 0o377），见 §10.3.8 |
| `\e` | ESC 字符（U+001B） |

#### 10.3.1 换行

```al
str = "hello\nworld"
<: str
# 输出:
# hello
# world
```

#### 10.3.2 制表符

```al
str = "col1\tcol2\tcol3"
<: str
# 输出: col1    col2    col3
```

#### 10.3.3 反斜杠

```al
str = "path\\to\\file"
<: str  # "path\to\file"
```

#### 10.3.4 引号

双引号字符串内的 `"` 需用 `\"` 转义，单引号字符串内的 `'` 需用 `\'` 转义；孤立的同引号会提前结束字符串。

```al
str = "she said \"hello\""
<: str  # "she said "hello""

str2 = 'it\'s fine'
<: str2  # "it's fine"
```

注意：`''` 为空字符串字面量（两个连续单引号），不是注释。

#### 10.3.5 混合转义

```al
str = "line1\nline2\t\"quoted\"\nline3\\path"
<: str
```

#### 10.3.6 格式化字符串中的转义

```al
name = "test"
result = %"value={name}\nnext line"
<: result
# 输出:
# value=test
# next line
```

#### 10.3.7 Unicode 转义（`\u` / `\U`）

`\uXXXX`（恰好 4 位十六进制）与 `\UXXXXXXXX`（恰好 8 位十六进制）产生对应码位，并按 UTF-8 编码存入字符串：

```al
s = "\u4f60\u597d"      # "你好"
emoji = "\U0001F600"    # U+1F600（4 字节 UTF-8）
assert(s.len == 2)
assert(emoji.len == 1)
```

代理对规则（字符串字面量必须保持合法 UTF-8）：
- `\uD83D\uDE00` 这类高位+低位代理对自动合并为单个增补码位（`"\uD83D\uDE00" == chr(0x1F600)`）；
- 孤立代理（如 `"\ud800"`）为编译错误（`invalid \u escape (lone surrogate)`）；
- `\U` 码位超过 U+10FFFF 为编译错误；
- 位数为零或非十六进制字符为编译错误（`incomplete/invalid \u escape`）。

`b"..."` 字节串字面量中 `\u` / `\U` 非法（字节串是原始字节数据，不做码位解释）。

#### 10.3.8 八进制转义与 `\e`

`\0` … `\377`（1-3 位八进制数字，非八进制字符提前终止，值上限 0o377）：

```al
assert("\101" == "A")
assert("\012" == "\n")
assert("\0" == chr(0))    # NUL 是合法码位，`"" != "\0"`
assert("\200" == chr(128))
```

- 字符串中值 ≥ 0x80 时按码位 U+00NN 的 UTF-8 编码处理（与 `\xNN` 一致）；值超过 0o377 为编译错误（`octal escape value out of range`）；
- `b"..."` 字节串中为原始字节（`b"\377" == b"\xff"`）；
- `\e` 产生 ESC 字符（U+001B），常见于终端控制序列（如 `"\e[31mred\e[0m"`）。

### 10.4 字符串比较

```al
str1 = "hello"
str2 = "hello"

if str1 == str2 {
  <: "strings equal"
}
```

### 10.5 多行字符串

多行字符串有两种写法，均可用 `'...'` 或 `"..."` 包裹：

写法一：`\n` 转义

```al
multiline = "line1\nline2\nline3"
<: multiline
```

写法二：源码内直接换行（不限定使用 `\n`）

```al
a =
'hello,
world'

b = "第一行
第二行"

<: a
<: b
```

单引号和双引号都支持在源码中直接换行来生成多行字符串，换行符会被当作字符串内容的一部分计入长度。

两种写法等价：
```al
x = "line1\nline2\nline3"
y =
"line1
line2
line3"
<: x == y   # true
```

注意：
- `'''` / `"""` 三引号是块注释（见 §1.2.2 / §23.3.7），不是多行字符串。

### 10.6 字符串方法

字符串支持以下方法调用（`str.method(args)`）和属性访问（`str.attr`）：

#### 10.6.1 长度

```al
s = "hello"
<: s.len  # 5（5 个码点）
```

`s.len` 返回字符串的码点数（字符数）。对于包含中文等多字节 UTF-8 字符的字符串，码点数小于字节数：

```al
s = "你好"
<: s.len      # 2（2 个码点，"你"、"好"各一个）
<: s.byteLen  # 6（UTF-8 编码共 6 字节，"你"占3字节，"好"占3字节）
```

`s.byteLen` 返回 UTF-8 编码的字节数。对于纯 ASCII 字符串，`s.len == s.byteLen`。

#### 10.6.2 大小写转换

```al
s = "Hello World"
<: s.upper()  # "HELLO WORLD"
<: s.lower()  # "hello world"
```

注意：`upper()` 和 `lower()` 仅对 ASCII 字母（A-Z、a-z）进行大小写转换。非 ASCII 字符（如中文、重音字符）原样保留，不做转换也不会被破坏。

#### 10.6.3 去除空白

```al
s = "  hello  "
<: s.trim()   # "hello"
<: s.strip()  # "hello"（无参 strip 等价 trim）
```

- `trim()` — 去除字符串两端的空白字符（空格、制表符、换行符等）。
- `strip()` / `lstrip()` / `rstrip()` 无参调用 — 分别去除两端 / 左端 / 右端空白，空白集与 `trim()` 一致。
- `strip(prefix)` / `lstrip(prefix)` — 若匹配前缀则删除前缀，否则不变（见 §10.6.11）。
- `rstrip(suffix)` — 若匹配后缀则删除后缀，否则不变（见 §10.6.11）。

#### 10.6.4 查找

```al
s = "hello world"
<: s.find("world")   # 6
<: s.find("xyz")     # -1
<: s.rfind("hello")  # 0
<: s.contains("world")  # true
```

- `find(sub[, startPos])` — 从左查找子串位置，返回码点索引，未找到返回 -1；`startPos` 为起始查找的码点索引（可选）
- `rfind(sub)` — 从右查找子串位置，返回码点索引，未找到返回 -1
- `contains(sub)` — 是否包含子串，返回 bool

查找返回码点索引。对含多字节字符的字符串，返回值可直接用作 `s[i]` / 切片索引：

```al
s = "你好world"
<: s.find("world")  # 2（码点索引，"你""好"各占1个码点）
<: s[2]             # "w"
```

#### 10.6.5 前缀/后缀判断

```al
s = "hello world"
<: s.startsWith("hello")  # true
<: s.endsWith("world")    # true
```

#### 10.6.6 替换

```al
s = "hello world"
<: s.replace("world", "earth")  # "hello earth"
<: "aaa".replace("a", "b")      # "bbb"
```

替换所有匹配的子串。搜索串为空字符串时返回原串不变（不做逐字符插入）。

#### 10.6.7 分割

```al
result = "a,b,c".split(",")
<: result[0]  # "a"
<: result[1]  # "b"
<: result.len # 3
```

使用空字符串作为分隔符时，按 UTF-8 字符拆分（而非按字节拆分），多字节字符保持完整：

```al
chars = "你好".split("")
<: chars[0]  # "你"
<: chars[1]  # "好"
<: chars.len # 2（而不是6）
```

#### 10.6.8 重复

```al
<: "ab".repeat(3)  # "ababab"
```

> 常见误写：Python 风格的 `"ab" * 3`（字符串乘法）——得到引导性错误，消息指明 `strings repeat via s.repeat(n)`。


`n <= 0` 返回空字符串。

#### 10.6.9 反转

```al
<: "hello".reverse()  # "olleh"
<: "你好".reverse()   # "好你"（按字符反转，UTF-8 编码保持完整）
```

`reverse()` 按字符（码点）反转（而非按字节）。多字节字符保持完整：

#### 10.6.10 计数

```al
<: "hello".count("l")    # 2
<: "abcabc".count("abc") # 2
```

非重叠计数。

#### 10.6.11 前缀/后缀删除

```al
<: "hello.py".strip("hello.")  # "py"
<: "hello.py".rstrip(".py")    # "hello"
```

- `strip([prefix])` — 无参去除两端空白（等价 `trim()`）；带参若匹配前缀则删除，否则不变
- `lstrip([prefix])` — 无参去除左端空白；带参若匹配前缀则删除，否则不变
- `rstrip([suffix])` — 无参去除右端空白；带参若匹配后缀则删除，否则不变

#### 10.6.12 字符串下标访问

```al
s = "hello"
<: s[0]    # "h"
<: s[4]    # "o"
<: s[-1]   # "o"
<: s[-2]   # "l"
```

支持负数下标：`-1` 表示最后一个字符（码点），`-2` 表示倒数第二个。

`s[i]` 返回完整的 UTF-8 字符（码点索引）。多字节字符索引与字节数无关：

```al
s = "你好"
<: s.len     # 2
<: s[0]      # "你"（完整字符）
<: s[1]      # "好"（完整字符）
<: s[-1]     # "好"
```

对于纯 ASCII 字符串，每个码点恰好 1 字节，`s[i]` 与字节索引一致。

#### 10.6.13 char / byte / bytes（字符与字节访问）

`s.char(i)` 返回完整的 UTF-8 字符（码点索引），与 `s[i]` 等价：

```al
s = "你好"
<: s.char(0)   # "你"
<: s.char(1)   # "好"
<: s.char(-1)  # "好"
```

`s.byte(i)` 提供字节级访问，返回第 `i` 个字节（`int`，范围 0~255）：

```al
s = "你好"
<: s.byteLen     # 6
<: s.byte(0)     # 228（"你"的 UTF-8 起始字节 0xE4）
<: s.bytes()     # bytes 对象，共 6 字节
```

`s.bytes()` 返回 `bytes` 对象，`s.bytes().decode("utf-8") == s`（UTF-8 往返一致）：

```al
s = "你好"
<: s.bytes().decode("utf-8")   # "你好"
```

`s[i]` 与 `s.char(i)` 的关系：

| 操作 | `s[i]` | `s.char(i)` |
|------|--------|-------------|
| 索引基准 | 码点 | 码点 |
| 返回 | 完整 UTF-8 字符 | 完整 UTF-8 字符 |
| 对 ASCII | 单字符 | 单字符 |
| 对多字节 | 完整字符 | 完整字符 |
| 越界 | 抛出运行时错误 | 抛出运行时错误 |

字节级操作（`byteLen`/`byte(i)`/`bytes()`）用于需要底层编码访问的场景；`bytes` 类型与 `b"..."` 字面量见 §10.8。

### 10.7 字符串/列表切片

使用 `[start:end:step]` 语法对字符串或列表进行切片：

```al
s = "hello world"
<: s[:]       # "hello world"
<: s[:5]      # "hello"
<: s[6:]      # "world"
<: s[1:4]     # "ell"
<: s[-5:]     # "world"
<: s[:-5]     # "hello "
```

步长参数：

```al
s = "abcdefghij"
<: s[::2]     # "acegi"
<: s[::-1]    # "jihgfedcba"
<: s[1:7:2]   # "bdf"
```

列表切片：

```al
arr = [0, 1, 2, 3, 4, 5]
<: arr[1:4]   # [1, 2, 3]
<: arr[::2]   # [0, 2, 4]
<: arr[::-1]  # [5, 4, 3, 2, 1, 0]
```

规则：
- `start` 省略时默认为 0（step>0）或末尾（step<0）
- `end` 省略时默认为长度（step>0）或 -1（step<0）
- `step` 省略时默认为 1
- 支持负数索引：`-1` 表示最后一个元素
- 超出范围的索引会被自动截断（不报错）
- `step` 为负数时反向遍历
- `step` 为 0 时抛出 ValueError：`slice step cannot be zero`
- 字符串切片的索引按码点计：`start`/`end`/`step` 均为码点索引，多字节字符不会被切裂，反向切片按字符（非字节）遍历

`.slice()` 方法（函数式等价）：字符串、列表还提供 `.slice(start[, end[, step]])` 方法，与下标语法功能等价但可链式调用；字典的 `.slice(keys_list)` 接受键列表（见 §11.5.13）：

```al
s = "hello world"
<: s.slice(1, 4)      # "ell"（等价于 s[1:4]）
<: s.slice(0, 5, 2)   # "hlo"（每隔一个字符取）
# s.slice(0, 5, 0)    # 错误：step 不能为 0
arr = [0, 1, 2, 3, 4]
<: arr.slice(1, 4)    # [1, 2, 3]
<: arr.slice(0, 5, 2) # [0, 2, 4]
```
- 切片也支持表达式作为 `start`、`end`、`step`
- 方法语法：`arr.slice(start, end, step)` / `str.slice(start, end, step)`

字符串切片的码点语义：字符串切片的索引按码点计，多字节 UTF-8 字符始终作为一个整体参与切片，不会产生残缺字节：

```al
s = "你好世界"
<: s[0:2]     # "你好"（前 2 个码点）
<: s[1:]      # "好世界"（第 2 个码点到末尾）
<: s.slice(0, 2)  # "你好"（等价）
<: s[::-1]    # "界世好你"（按字符反向，UTF-8 字节序列完整）
```

step < 0 时按字符反向遍历，每个多字节字符保持完整。

切片赋值（待支持）：

```al
# arr[1:3] = [99, 100]  # 未支持
```

### 10.8 `bytes` 类型

`bytes` 是不可变的字节序列类型，用于处理二进制数据（文件、网络、子进程输出）。

#### 10.8.1 创建

```al
b1 = bytes("你好")        # 字符串 → bytes（UTF-8 编码），6 字节
b2 = b"\xE8\xA6\x81"     # bytes 字面量（\xNN 十六进制转义）
b3 = b"hello"            # ASCII bytes 字面量
b4 = "你好".bytes()       # 字符串方法 → bytes
```

#### 10.8.2 操作

```al
b = bytes("你好")
<: b.len          # 6（字节数）
<: b[0]           # 228（int，第 0 字节 0xE4）
<: b[0:3]         # bytes 对象（前 3 字节）
<: b.hex()        # "e4bda0"（小写十六进制）
<: b.decode()     # "你好"（UTF-8 解码，默认 replace 模式）
<: str(b)         # "你好"（等价于 b.decode()）
```

| 操作 | 说明 |
|------|------|
| `b.len` | 字节数 |
| `b[i]` | 第 i 字节（`int`，0~255）；越界抛错 |
| `b[a:b:step]` | 字节切片，返回 `bytes`；越界自动截断 |
| `b1 + b2` | 字节拼接，返回新 `bytes`（不允许 bytes 与 str 相加） |
| `b.decode()` / `b.decode("utf-8")` | UTF-8 解码为字符串，无效字节替换为 U+FFFD |
| `b.decode("utf-8", "strict")` | 严格模式，无效字节抛 `ValueError` |
| `b.decode(enc, "ignore")` | 形式上接受 `ignore` 模式，但当前实现与 replace 相同（无效字节替换为 U+FFFD，不丢弃）；不要依赖其"跳过"语义 |
| `b.hex()` | 十六进制字符串（小写） |
| `bytes(x)` | string → bytes（UTF-8 编码）；bytes → bytes（原样） |
| `str(b)` | 等同 `b.decode()` |

> 字节索引返回 `int`（而非字符串）。字符串的下标 `s[i]` 返回字符，字节访问需用 `s.byte(i)` 或 `s.bytes()`。

### 10.9 字符迭代

字符串默认按字符（码点）迭代：

```al
s = "你好"
for ch : s {
    <: ch          # "你"、"好"
}
```

等价写法：

```al
for i : range(s.len) {
    <: s[i]        # 完整字符
}
chars = s.split("")   # 字符列表
```

### 10.10 字节级 API

| API | 说明 |
|-----|------|
| `s.byteLen` | 字节数（UTF-8 编码总长度） |
| `s.byte(i)` | 第 i 字节（`int`，0~255）；越界抛错 |
| `s.bytes()` | 返回 `bytes` 对象（等价 `bytes(s)`） |
| `bytes(s)` | 字符串 → bytes（UTF-8 编码） |

对于纯 ASCII 字符串，`s.len == s.byteLen`，`s.byte(i)` 与 `ord(s[i])` 相等。

---

## 11. 字典/映射

字典是键到值的映射，保留插入序；键可以是任何非容器值，不同类型的键相互独立。

### 11.1 字典创建

使用 `{"key": value}` 语法创建字典：

```al
# Empty dict
d1 = {}

# Dict with entries
d2 = {"a": 1, "b": 2, "c": 3}

# Using dict() intrinsic
d3 = dict("x", 10, "y", 20)
```

字典键保留原始类型。整数、浮点数、布尔值、字符串、`bytes`、类对象与 type 对象均可作为键，不同类型的键相互独立（如 int 1 和 string "1" 是不同的键）；容器类型（list/dict/set）作为键抛 `TypeError`。

字典保持插入序：条目按首次插入的顺序保存。迭代（`for k : d`、`keys()`/`values()`/`items()`）与 `json.stringify` 输出均遵循插入序；对已存在的键赋值只更新值，不改变其位置；删除后重新插入的键排在末尾。

```al
# Heterogeneous keys (int and string are distinct)
d4 = {1: "one", 2: "two"}
<: d4[1]      # "one"
<: d4["1"]    # key not found (string "1" != int 1)
```

### 11.2 字典访问

使用 `d[key]` 语法访问字典值，使用 `d[key] = value` 存储：

```al
d = {"a": 1, "b": 2}
<: d["a"]     # 1

key = "b"
<: d[key]     # 2

d["c"] = 3    # add new entry
d["a"] = 100  # overwrite existing
```

### 11.3 字典 `.len`

`d.len` 返回字典的条目数：

```al
d = {"a": 1, "b": 2, "c": 3}
<: d.len      # 3
```

### 11.4 字典迭代

使用 `d.keys()`、`d.values()`、`d.items()` 进行迭代。字典保持插入序：`keys()`/`values()`/`items()` 及 `for k : d` 均按条目首次插入的顺序产出：

```al
d = {"a": 1, "b": 2, "c": 3}

# Iterate keys
for k : d.keys() {
  <: k
}

# Iterate values
for v : d.values() {
  <: v
}

# Iterate key-value pairs
for pair : d.items() {
  <: pair[0]   # key
  <: pair[1]   # value
}
```

### 11.5 字典方法

#### 11.5.1 put / insert

添加或更新键值对，返回字典本身（支持链式调用）：

```al
d = {"a": 1}
d.put("b", 2).put("c", 3)
<: d.len      # 3

d.insert("d", 4)  # alias for put
```

#### 11.5.2 pop

移除并返回指定键的值。支持默认值参数：

```al
d = {"a": 1, "b": 2}
x = d.pop("a")
<: x          # 1
<: d.len      # 1

y = d.pop("z", 99)  # key not found, return default
<: y          # 99
```

#### 11.5.3 remove

移除指定键的条目，返回字典本身。键不存在时静默跳过（不报错，区别于 list.remove 的抛错）：

```al
d = {"a": 1, "b": 2}
d.remove("a")
<: d.contains("a")  # false
```

#### 11.5.4 clear

清空所有条目，返回字典本身：

```al
d = {"a": 1, "b": 2}
d.clear()
<: d.empty()  # true
```

#### 11.5.5 merge

合并另一个字典到当前字典（就地操作），返回字典本身：

```al
d = {"a": 1}
d.merge({"b": 2, "a": 10})
<: d["a"]     # 10  (overwritten)
<: d["b"]     # 2
```

#### 11.5.6 contains / has

检查键是否存在，返回布尔值：

```al
d = {"a": 1, "b": 2}
<: d.contains("a")  # true
<: d.contains("z")  # false
<: d.has("b")       # true
```

#### 11.5.7 get

获取指定键的值。键不存在时返回默认值或 void：

```al
d = {"a": 1, "b": 2}
<: d.get("a")       # 1
<: d.get("z")       # void
<: d.get("z", 99)   # 99
```

#### 11.5.8 keys

返回所有键的列表（按插入序）：

```al
d = {"a": 1, "b": 2, "c": 3}
k = d.keys()
<: k.len      # 3
```

#### 11.5.9 values

返回所有值的列表：

```al
d = {"a": 1, "b": 2, "c": 3}
v = d.values()
<: v.len      # 3
```

#### 11.5.10 items

返回所有键值对的列表（每个对为 `[key, value]` 列表）：

```al
d = {"a": 1, "b": 2}
i = d.items()
<: i.len      # 2
<: i[0][0]    # "a" (key)
<: i[0][1]    # 1 (value)
```

#### 11.5.11 empty

检查字典是否为空，返回布尔值：

```al
<: {}.empty()       # true
<: {"a":1}.empty()  # false
```

#### 11.5.12 copy

返回浅拷贝字典：

```al
d = {"a": 1, "b": 2}
d2 = d.copy()
d2["c"] = 3
<: d.len      # 2  (original unchanged)
```

#### 11.5.13 slice

`d.slice(keys_list)` 返回包含指定键的新字典；`keys_list` 中不存在的键被静默跳过（不报错）：

```al
d = {"a": 1, "b": 2, "c": 3, "d": 4}
d2 = d.slice(["a", "c"])
<: d2.len     # 2
<: d2["a"]    # 1
<: d2["c"]    # 3
d3 = d.slice(["a", "zz"])   # 只含 "a"，"zz" 不存在被跳过
```

#### 11.5.14 map

`d.map(func)` 对每个键值对调用 `func(key, value)`，返回新字典：

```al
function DoubleVal(k, v) {
  return v * 2
}
d = {"a": 1, "b": 2, "c": 3}
r = d.map(DoubleVal)
<: r["a"]     # 2
<: r["b"]     # 4
```

#### 11.5.15 filter

`d.filter(func)` 对每个键值对调用 `func(key, value)`，保留返回 true 的条目：

```al
function IsEven(k, v) {
  return v % 2 == 0
}
d = {"a": 1, "b": 2, "c": 3, "d": 4}
r = d.filter(IsEven)
<: r.len      # 2
<: r["b"]     # 2
```

#### 11.5.16 reduce

`d.reduce(func[, initial])` 使用 `func(accumulator, key, value)` 累积值：

```al
function SumAll(acc, k, v) {
  return acc + v
}
d = {"a": 1, "b": 2, "c": 3}
<: d.reduce(SumAll, 0)   # 6
<: d.reduce(SumAll, 10)  # 16
```

#### 11.5.17 join

`d.join(sep)` 将所有键用分隔符连接成字符串：

```al
d = {"a": 1, "b": 2, "c": 3}
<: d.join(",")  # "a,b,c" (insertion order)
```

#### 11.5.18 toString

`d.toString()` 返回字典的字符串表示：

```al
d = {"a": 1}
<: d.toString()  # "{a: 1}"
```

---

## 12. 集合

集合是无序的不重复成员容器，支持交/并/差运算；注意 `{}` 字面量是空字典，空集合用 `set()` 创建。

### 12.1 集合创建

使用 `{elem1, elem2, ...}` 语法创建集合（逗号分隔，无冒号）：

```al
# Set with integer elements
s1 = {1, 2, 3}

# Empty set via set() intrinsic ({} is empty dict, not empty set)
s2 = set()

# Using set() intrinsic with args
s3 = set(10, 20, 30)
```

集合元素自动去重，并保留原始类型。整数、浮点数、布尔值、字符串、`bytes`、类对象与 type 对象均可作为集合成员，不同类型的元素相互独立（如 int 1 和 string "1" 是不同的成员）；容器类型作为成员抛 `TypeError`。

```al
# Deduplication (same type)
s4 = {1, 2, 2, 3, 3, 3}
# s4 has 3 members: 1, 2, 3 (deduplicated within same type)

# Int and string "1" are distinct members
s5 = {1, "1"}  # s5 has 2 members (int 1 != string "1")
```

注意：`{}` 表示空字典，不是空集合；空集合用 `set()` 创建。

集合不可 for-in 迭代：`for x : s` 抛 `TypeError`（for-in 仅支持 list/str/bytes/dict/iterator），错误消息指明补救：`sets are not for-in iterable; call s.toList() first`。

字典与集合的区分：`{expr : expr}` 为字典，`{expr, expr}` 为集合。解析器通过第一个元素后是否出现 `:` 来区分。

### 12.2 集合 `.len`

`s.len` 返回集合的元素数：

```al
s = {1, 2, 3}
<: s.len     # 3
```

### 12.3 集合方法

#### 12.3.1 add

添加元素到集合，返回集合本身（支持链式调用）：

```al
s = {1, 2}
s.add(3).add(4)
<: s.len     # 4
```

#### 12.3.2 remove

移除指定元素，返回集合本身。元素不存在时静默跳过（不报错）：

```al
s = {1, 2, 3}
s.remove(2)
<: s.contains(2)  # false
```

#### 12.3.3 pop

移除并返回一个元素（任意顺序）。集合为空抛 `IndexError`：

```al
s = {1, 2, 3}
x = s.pop()
<: s.len     # 2
```

#### 12.3.4 clear

清空所有元素，返回集合本身：

```al
s = {1, 2, 3}
s.clear()
<: s.empty() # true
```

#### 12.3.5 contains / has

检查元素是否存在，返回布尔值：

```al
s = {1, 2, 3}
<: s.contains(1)  # true
<: s.contains(99) # false
<: s.has(2)       # true
```

#### 12.3.6 empty

检查集合是否为空，返回布尔值：

```al
<: set().empty()  # true
<: {1}.empty()    # false
```

#### 12.3.7 copy

返回浅拷贝集合：

```al
s = {1, 2, 3}
s2 = s.copy()
s2.add(4)
<: s.len    # 3 (original unchanged)
```

#### 12.3.8 union

返回两个集合的并集（新集合）：

```al
s1 = {1, 2}
s2 = {2, 3}
s3 = s1.union(s2)
<: s3.len   # 3 (elements: 1, 2, 3)
```

#### 12.3.9 intersection

返回两个集合的交集（新集合）：

```al
s1 = {1, 2, 3}
s2 = {2, 3, 4}
s3 = s1.intersection(s2)
<: s3.len   # 2 (elements: 2, 3)
```

#### 12.3.10 difference

返回两个集合的差集（新集合）：

```al
s1 = {1, 2, 3}
s2 = {2, 3, 4}
s3 = s1.difference(s2)
<: s3.len   # 1 (elements: 1)
```

#### 12.3.11 toList

返回包含所有元素的列表：

```al
s = {1, 2, 3}
l = s.toList()
<: l.len    # 3
```

#### 12.3.12 map

`s.map(func)` 对每个元素调用 `func(elem)`，返回新集合：

```al
function AddPrefix(x) {
  return %"item_{x}"
}
s = {1, 2, 3}
r = s.map(AddPrefix)
<: r.contains("item_1")  # true
```

#### 12.3.13 filter

`s.filter(func)` 保留 func 返回 true 的元素，返回新集合：

```al
function StartsWith1(x) {
  return x[0] == "1"
}
s = {"1", "2", "10", "3"}
r = s.filter(StartsWith1)
<: r.contains("1")   # true
<: r.contains("10")  # true
```

#### 12.3.14 join

`s.join(sep)` 将所有元素用分隔符连接成字符串：

```al
s = {1, 2, 3}
<: s.join(",")  # "1,2,3" (order depends on hash)
```

#### 12.3.15 toString

`s.toString()` 返回集合的字符串表示：

```al
s = {1, 2, 3}
<: s.toString()  # "{1, 2, 3}" (order depends on hash)
```

---

## 13. 模块与包


### 13.1 模块导入

#### 13.1.1 基本导入

```al
import module_name

<: module_name.variable
<: module_name.function(1, 2)
```

#### 13.1.2 目录路径导入

支持从目录结构导入模块，使用 `/` 作为路径分隔符。

基本路径导入：
```al
import utils/math        # 导入 utils/math.al
<: math.pi
<: math.add(1, 2)
```

多级路径导入：
```al
import services/v2/api   # 导入 services/v2/api.al
<: api.BASE_URL
<: api.get("/endpoint")
```

深层路径导入（3 级以上）：
```al
import deep/level1/level2/level3  # 导入 deep/level1/level2/level3.al
<: level3.value
```

父目录导入（`..`）：
```al
import ../math           # 从父目录导入 math.al
import ../../utils       # 从上两级目录导入 utils.al
```

命名规则：
- 目录名和模块名遵循标识符规则：字母、数字、下划线
- 不允许使用 `-`、`.` 或其他特殊字符作为目录名或模块名
- 例如：`utils`、`math_v2` 有效；`my-utils`、`math.v2` 无效

命名空间：
- 导入后的命名空间名为路径的最后一段
- `import utils/math` → 命名空间为 `math`
- `import services/v2/api` → 命名空间为 `api`

命名空间冲突：两个不同路径的模块导入产生相同的命名空间名时不报错，后导入的静默覆盖先导入的绑定（`math.pi` 之后解析到后一个模块）。需要同时使用两个同名模块时，用 `as` 别名区分：
```al
import utils/math as umath
import lib/math as lmath

<: umath.pi  # 使用 utils/math 的 pi
<: lmath.pi  # 使用 lib/math 的 pi
```

相对导入：
在模块内部导入同目录的模块时，可以省略路径：
```al
# 在 utils/math.al 内部
import string      # 首先查找 utils/string.al
```

#### 13.1.3 路径+符号导入

从路径模块导入特定符号：
```al
import utils/math.PI           # 导入 utils/math.al 的 PI 变量
import utils/math.add as addf  # 导入 add 函数并命名为 addf

<: PI             # 直接使用 PI
<: addf(1, 2)     # 直接调用函数
```

符号别名直接绑定值：符号导入的别名直接绑定符号值本身，无需命名空间：
```al
import utils/math.add as my_add
<: my_add(5, 3)   # 直接调用，返回 8
```

#### 13.1.4 导入多模块

```al
import module_a
import module_b

<: module_a.value
<: module_b.value
```

#### 13.1.5 导入别名

使用 `as` 关键字为导入模块指定别名。

```al
import module_test_a as mta

<: mta.PI
<: mta.Add(2, 3)
```

多导入别名：
```al
import module_test_a as a
import module_test_b as b

<: a.PI
<: b.E
```

避免命名冲突：
```al
import module_test_a as mod1
import module_test_b as mod2

<: mod1.PI
<: mod2.E
```

#### 13.1.6 导入特定符号

```al
import module_name.symbol_name
```

#### 13.1.7 导入符号别名

```al
import module_name.symbol_name as alias
```

#### 13.1.8 在函数中导入

```al
function UseImport() {
  import module_test_a
  return module_test_a.Add(1, 2)
}

result = UseImport()  # 3
```

#### 13.1.9 模块变量赋值

导入的模块变量可以通过命名空间进行赋值（跨模块写入）：

```al
import module_test_a

# 读取模块变量（之前已支持）
<: module_test_a.PI       # 3.14159

# 跨模块赋值（新支持）
module_test_a.PI = 2.718
<: module_test_a.PI       # 2.718
```

#### 13.1.10 私有成员访问

以 `_` 开头（包括 `_` 和 `__`）的模块变量、函数为模块私有成员，只能在模块内部访问：

```al
# private_module.al
_secret = "internal data"
__internalId = 7
function _helper() { return _secret }
function __deepCheck() { return __internalId }
function PublicApi() { return _helper() }  # 模块内部访问，允许

# main.al
import private_module
<: private_module.PublicApi()    # 允许：访问公共成员（注意 PascalCase）
# private_module._secret         # 错误：不能访问私有成员 '_secret' of module 'private_module'
# private_module._helper()       # 错误：不能访问私有成员 '_helper' of module 'private_module'
# private_module.__internalId    # 错误：不能访问私有成员 '__internalId' of module 'private_module'
# private_module.__deepCheck()   # 错误：不能访问私有成员 '__deepCheck' of module 'private_module'
```

规则：
- 模块级私有：以 `_` 开头（包括 `__`）的变量和函数只能在定义它的模块内部访问
- 类级私有：以 `_` 开头（包括 `__`）的属性和方法只能在类方法内部访问（可通过 `this._attr` 或直接 `_attr` 访问）
- 从外部访问 `_` 开头的成员会导致编译错误（动态路径上为运行时错误）
- 以 `_` 开头的标识符仍然符合标识符命名规则，但具有访问限制语义
- 模块内部直接访问 `_var`（不加模块前缀）不受限制

#### 13.1.11 模块标识与文件路径去重

每个物理文件（`.al`）在运行时只对应一个模块实例。即使同一个文件被以不同路径名导入，也共享同一命名空间对象：

```al
# 场景：main.al 通过全路径导入，而子模块通过简单名导入
# modules/shared.al 包含一个计数器
# modules/consumer.al: import shared  （从 modules/ 目录解析 shared.al）

# main.al
import modules/shared
import modules/consumer

shared.IncrementCounter()      # counter = 1
consumer.DoIncrement()         # counter = 2（consumer 看到的是同一个 shared）
assert(shared.GetCounter() == 2)  # 通过
```

去重只适用于普通导入：带初始化器参数的导入（`import m(args)`）每次都创建独立的模块实例，模块体重新执行，参数覆盖只对该实例生效，实例之间互不可见。普通导入（无参数）在彼此之间去重共享。需要全局单例语义时，所有导入点保持无参形式。

循环导入是编译错误：`a` 导入 `b`、`b` 又导入 `a` 时编译失败，错误信息打印完整导入链（`circular import detected: Import chain: a -> b -> a`）。模块设计应保持单向依赖。

初始化器参数名不校验：`import m(UNKNOWN=1)` 不报错，未匹配任何模块变量的参数被静默忽略，模块按默认值初始化。

#### 13.1.12 跨模块类实例化

通过模块命名空间可以直接实例化其他模块中定义的类：

```al
# defmod.al
class Box {
  value = 0           # 声明字段（默认值 0）
}

# main.al
import defmod

b = defmod.Box(42)    # 位置参数初始化 value=42
<: b.value            # 42

# 也支持命名参数初始化
b2 = defmod.Box(value=99)
<: b2.value           # 99
```

类初始化器规则：类的可初始化字段来自类体中声明的字段（带默认值的属性）。`Box(42)` 按位置将 42 赋给第一个声明的字段；`Box(value=99)` 按名字赋值。在类内部用 `function Init(...)` 定义的方法只是普通方法，不会作为构造器被自动调用。

也支持导入类符号后直接使用：

```al
import defmod.Box
b = Box(99)
<: b.value  # 99
```

支持别名导入：

```al
import defmod as dm
b = dm.Box(7)
<: b.value  # 7
```

支持赋值后调用：

```al
import defmod
local = defmod.Box
b = local(5)
<: b.value  # 5
```

去重规则：
- 每个 `.al` 模块的规范标识（canonical module id）由物理文件相对入口目录的路径决定（`..` 段编码为 `__alc_parent_dir__`，见 §21.7.2），与导入时书写的名字无关
- 编译器和运行时都使用规范化后的文件路径（`weakly_canonical`）进行去重
- 同一个物理文件的普通导入共享同一份字节码和同一个命名空间；带初始化器参数的导入不参与去重，每次创建独立实例（见 §13.1.11）
- 通过任何一个命名空间的写入都对所有其他共享实例的命名空间可见
- 依赖链中的导入也会被去重（菱形依赖 A→B→C, A→D→C 中的 C 只会实例化一次）
- 深层嵌套目录中的模块（如 `deep/level1/level2/bottom`）也遵循同样的去重规则

注意事项：
- 不同物理文件中名字相同的模块是完全不同的实例
- 去重基于规范化后的实际文件路径，而非导入时使用的字符串名

#### 13.1.13 模块搜索路径

模块导入时的搜索路径按以下顺序构建（`module_loader.cc:45-110`）：

1. 入口脚本目录：入口脚本（命令行传入的主 `.al` 文件）的父目录（在配置的导入路径中优先级最高，由 `SetEntryDirectory` 设置）
2. `AL_MODULE_PATH` 环境变量：若设置，作为额外搜索目录列表插入（见 §19.1）。多路径：POSIX 用 `:` 分隔，Windows 用 `;` 分隔；空条目忽略；各目录按序搜索，首个命中生效
3. 二进制相对路径 `<binDir>/../lib/`：解释器二进制所在目录的上一级 `lib/` 子目录（跨平台：Linux 用 `/proc/self/exe`、macOS 用 `_NSGetExecutablePath`、Windows 用 `GetModuleFileNameA`）
4. 系统路径 `/usr/lib/alang`：系统级安装路径

> 注意：当前导入文件自己的目录在所有配置路径之前搜索：`sub/main.al` 里 `import name` 会优先命中 `sub/name.al`，即使入口目录也存在同名文件。入口目录只是在上述 4 个路径序列中排第一。

搜索过程（`FindModuleFile`，`module_loader.cc:217-238`）：
- 第一步，`.al` 源文件：在当前文件同目录 + 上述 4 个路径中搜索 `<name>.al`
- 第二步，`.alc` 字节码缓存：同样路径中搜索 `<name>.alc` 和 `<dir>/.alc/<name>.alc`
- 第三步，原生模块（`.so`/`.dylib`/`.dll`）：尝试 `lib<name>.<ext>` 和 `<name>.<ext>` 两种命名

搜索说明：
- 路径导入（如 `import utils/math`）先在与导入文件相对的路径中搜索；未命中后与其他导入一样回退到 `importPaths_`（含入口目录、标准库路径等），并无路径导入特判
- 简单名称导入（`import foo`）按上述顺序依次搜索
- 搜索路径与执行程序的当前工作目录（`cwd`）无关
- 字节码缓存文件（`.alc`）的存储目录也遵循入口脚本目录规则，存储在入口脚本所在目录的 `.alc/` 子目录中
- 原生模块通过 `dlopen`（Linux/macOS）或 `LoadLibraryA`（Windows）加载，入口符号为 `LangModuleInit`（见 §21.7）

```al
# 示例：入口脚本 /home/user/project/main.al 中 import helper
# 搜索顺序：
#   1. /home/user/project/helper.al（入口目录）
#   2. $AL_MODULE_PATH 各目录中的 helper.al（若设置；POSIX 冒号/Windows 分号分隔，按序取首个命中）
#   3. <binary_dir>/../lib/helper.al（标准库路径，通常是 output/lib/）
#   4. /usr/lib/alang/helper.al（系统路径）
```

### 13.2 模块初始化器

模块导入时支持使用初始化器覆盖模块变量的默认值。

初始化器规则：
- 仅支持模块导入使用初始化器
- 符号导入不支持初始化器（会报错）
- 路径导入模块可以使用初始化器

```al
import utils/math(level=3)        # OK：模块导入带初始化器
import utils/math.PI(level=3)     # Error：符号导入不支持初始化器
```

#### 13.2.1 无初始化器导入

```al
import module_test_a
<: module_test_a.PI       # 使用模块默认值
<: module_test_a.VERSION  # 使用模块默认值
```

#### 13.2.2 带初始化器导入

```al
import module_test_a(PI=2.718)
<: module_test_a.PI       # 2.718（用户指定）
<: module_test_a.VERSION  # 使用模块默认值
```

#### 13.2.3 多参数初始化器

```al
import module_test_a(PI=3.0, VERSION="2.0")
<: module_test_a.PI       # 3.0
<: module_test_a.VERSION  # "2.0"
```

初始化器括号内的参数分隔符可用 `;` 代替 `,`（二者等价）：

```al
import module_test_a(PI=3.0; VERSION="2.0")   # 与逗号分隔等价
```

模块定义示例（module_test_a.al）：
```al
PI = 3.14159
VERSION = "1.0"

function Add(a, b) {
  return a + b
}

function Multiply(a, b) {
  return a * b
}
```

## 14. 协程与并发

支持轻量级协程（coroutine），用于并发执行和异步 I/O 操作。协程采用协作式调度，通过 `co` 关键字创建。

### 14.1 协程创建

使用 `co Func(args)` 语法创建并启动协程（常见误写：Go 风格的 `go f()`、JS 风格的 `async`/`await`——得到引导性错误 `use 'co f()' to spawn a coroutine`）：

```al
function Add(a, b) {
  return a + b
}

c = co Add(3, 4)   # 创建协程，异步执行 Add(3, 4)
```


```al
function Add(a, b) {
  return a + b
}

c = co Add(3, 4)   # 创建协程，异步执行 Add(3, 4)
```

`co` 接受一个函数调用表达式，立即启动该函数在独立执行栈中运行，并返回一个协程句柄。

无参数协程：
```al
function Fortytwo() {
  return 42
}

c = co Fortytwo()
```

多参数协程：
```al
function Sum3(a, b, c) {
  return a + b + c
}

c = co Sum3(1, 2, 3)
```

匿名函数与 `co { }` 块：

`co` 接受任意求值为函数的调用表达式，闭包变量与内联匿名函数均可：

```al
f = function(v) { return v * 2 }
c1 = co f(21)                      # 闭包变量
c2 = co (function() { return 7 })()  # 内联匿名函数
```

裸匿名函数字面量同样合法：`co function() { body }` 以零参数立即启动该字面量（等价于 `co (function() { body })()`；`function` 的关键字别名 `func`/`def`/`method` 同法可用）。

关键字实参：`co` 调用中，被调方为模块级函数时支持关键字实参（如 `co Sum3(1, c=3, b=2)`），按与普通调用相同的 de-kwargs 契约在编译期静态解析（参数名匹配、重复提供/未知名/默认值填补均与 §6.3 一致）；其余被调形态（方法调用、内建函数包装、编译期不可解析目标）为编译期错误并给出指引（keyword arguments in a co call require a module-level function）。

被调名必须在调用点解析到模块级函数绑定本身：名字被局部变量/参数遮蔽、被外层作用域绑定（闭包捕获）遮蔽，或模块级函数槽在该调用前已被重绑定（赋值/导入/for-in 绑定等）时，静态校验对象与运行期实际启动对象分叉，一律编译期拒绝并给出同族指引（消息中注明具体分叉原因：local or parameter binding / enclosing scope binding / reassigned at module level）。位置实参形态不受影响（运行期槽位即被调者，无静态校验分叉）。另外，`co` 生成协程时在启动点按普通调用契约做元数检查：实参不足时按声明默认值填补，无默认值则在 `co` 表达式处抛 `missing required argument`（§6.3），不再延迟到被调函数体首读参数时以 `variable used before initialization` 呈现。

`co { body }`（协程块）将语句块作为零参数匿名函数启动：块内代码以协程方式运行，
经闭包捕获外围局部变量，`return` 值经句柄 `.result`/`wait` 获取；块内 `yield`
保持协作式调度语义。语法糖等价于 `co (function() { body })()`：

```al
x = 5
h = co {
  print("in coroutine, x=" + str(x))
  return x * 2
}
r = h.result   # 10
```

### 14.2 协程句柄

`co` 返回协程句柄，支持以下属性：

#### 14.2.1 .result（阻塞等待）

`.result` 阻塞等待协程执行完成，并返回其返回值。在等待期间，调度器会以协作式轮转方式执行其他就绪队列中的协程。

```al
c1 = co Add(3, 4)
result = c1.result     # 阻塞等待，result = 7

# 多协程并发
function Task1() { return 1 }
function Task2() { return 2 }
c1 = co Task1()
c2 = co Task2()
r1 = c1.result         # 等待 c1 完成（期间也会执行 c2）
r2 = c2.result         # c2 通常已完成，立即返回
```

故障协程的 `.result` 幂等可重抛：协程内未捕获的异常传播到 `.result` 等待方时，表现为可捕获的 `RuntimeError`（消息形如 `unhandled exception in coroutine: <原始错误>`）。该重抛是幂等的：故障协程的每一次 `.result` 访问（无论是否为首次）都重抛同样的可捕获错误，绝不会把原始异常值当作返回值交给调用方：

```al
function Boom() { throw "kaboom" }
c = co Boom()
try {
  r1 = c.result
} catch e { }          # 第 1 次：可捕获
try {
  r2 = c.result
} catch e { }          # 第 2 次：同样可捕获（幂等重抛）
```

#### 14.2.2 .done（完成检查）

`.done` 返回布尔值，检查协程是否已执行完成。

```al
function LongTask() {
  i = 0
  while i < 1000 { i = i + 1 }   # 占位长任务
  return i
}
c = co LongTask()
<: c.done     # false（大概率尚未完成）
result = c.result
<: c.done     # true（.result 返回时一定已完成）
```

#### 14.2.3 .cancel()（协作取消）

`c.cancel()` 请求取消协程，返回 `bool`：协程仍在运行/等待 → `true`（置取消标志）；
已完成 → `false`。`CancelledError`（`RuntimeError` 子类，消息 `"coroutine cancelled"`）
在协程下一次派发点注入；注入点位于 handler 搜索可见的路径上，协程体内的 `catch`
可以捕获它；未捕获则协程故障，按 14.2.1 的幂等重抛契约传播给观察方。取消延迟
≤ 1 个时间片（生产调度为 2ms 墙上时间预算，无指令数上限，见 §14.3）。

> 注意：上述"协程体 `catch` 可捕获"的保证要求目标协程已经开始执行（至少完成
> 一次 try 帧安装）。若创建后立刻取消、协程尚未获得首次派发，`CancelledError` 在
> try 帧建立之前注入，协程体内的 `catch` 捕获不到，协程直接故障。需要"创建即取消"
> 的模式时，在取消前让出一次（如 `time.sleep(0)`）确保协程已启动。

I/O 停车协程的取消：阻塞等待中的协程（`time.sleep`、`ch.recv()`、网络等待等）被取消时，`CancelledError` 在停车操作的重派发点注入（先于再次停车），等待立即中断，且停车注册的等待者条目被摘除（如 channel 的陈旧 recv 等待者），channel 等资源保持可用：

```al
function Sleeper() {
  try {
    time.sleep(10)
    return "finished"
  } catch e {
    return "cancelled-in-coroutine"
  }
}
c = co Sleeper()
assert(c.cancel() == true)
assert(c.wait(5000) == "cancelled-in-coroutine")
assert(c.cancel() == false)   # 已完成，重复取消返回 false
```

`coScope` 的 fail-fast 与超时取消（14.13.3）基于同一机制（对子协程请求取消）。

#### 14.2.4 .wait([timeoutMs])（带超时等待）

`c.wait()` 等价于阻塞读取 `.result`（完成返回值；故障协程幂等重抛）。`c.wait(timeoutMs)` 为有界等待：超过 `timeoutMs` 毫秒未完成时抛出可捕获的 `TimeoutError`（`RuntimeError` 子类），协程本身继续运行，之后的 `.wait()`/`.result` 仍可正常观察结果。

```al
import time

function Slow() {
  time.sleep(0.05)
  return 42
}

c = co Slow()
assert(c.wait(5000) == 42)

c2 = co Slow()
try {
  c2.wait(1)
} catch e {
  assert(type(e).name == "TimeoutError")
}
assert(c2.wait(5000) == 42)
```

#### 14.2.5 waitAll(list[, timeoutMs])

等待列表中全部协程完成，按入参顺序返回结果列表。任一协程故障时幂等重抛该故障（同 `.result` 契约）；提供 `timeoutMs` 且到期未全部完成时抛 `TimeoutError`，不取消任何目标协程；空列表返回空列表。列表元素必须全部为协程句柄。

#### 14.2.6 waitAny(list[, timeoutMs])

返回第一个完成协程在列表中的索引（int）；同时完成时取登记序最小者；提供 `timeoutMs` 且到期无一完成时抛 `TimeoutError`；空列表抛 `ValueError`；列表元素必须全部为协程句柄。

> 故障协程的处理：故障（uncaught exception）也算"完成"：`waitAny` 返回故障协程的索引，但不消费该故障（不重抛）；调用方需对该句柄显式 `.result` 观察故障（幂等重抛），否则故障保持未观察状态，进程退出时以退出码 1 报告（见 §14.6）。

#### 14.2.7 .state（协程状态查询）

`.state` 返回字符串，指示协程当前状态：

| 返回值 | 对应状态 | 说明 |
|--------|----------|------|
| `"ready"` | CORO_READY | 就绪，等待调度（含时间片预算用完被重新入队的协程） |
| `"running"` | CORO_RUNNING | 正在执行 |
| `"suspended"` | CORO_SUSPENDED | `yield` 显式让出后停泊，等待下次调度（时间片到期不进入此状态） |
| `"waiting"` | CORO_WAITING | I/O 或同步操作等待中（如 `waitGroup.wait()`、stdin 等待输入） |
| `"done"` | CORO_DONE | 执行完成 |

```al
function Fn() { return 42 }
c = co Fn()
s = c.state            # "ready" 或 "running"
assert(s == "ready" || s == "running")
r = c.result
assert(c.state == "done")
```

故障协程的状态表现：协程内未捕获的异常不引入额外状态值，故障协程与正常完成的协程同样报告 `"done"`（`.done == true`）。调用方无法在不触发 `.result` 的前提下区分二者；异常值经 `.result` 传递（见 14.2.1 的幂等重抛契约与 14.6 的无人观察语义）。

### 14.3 调度机制

协程采用协作式轮转调度：

- 每个协程的连续执行以时间片为界。时间片是 2ms 的墙上时间预算（`kCoroSliceTimeBudgetMs`）：切片内不设指令数上限，超时即让出（指令数预算仅保留给 `AL_CO_SCHED_STRESS` 压力模式，见 §19.7）
- 时间片用完后自动让出，将执行权交还给调度器；随 VM 启动的 SysMon 服务线程（见 §19.3.1）另对存活超过 `AL_CO_PREEMPT_MS`（默认 2ms）的切片发送定向抢占信号，切片在下一个节拍检查点（每 64 条指令 / JIT 回边）强制结束。Windows 无信号抢占（POSIX `SIGURG` 专属）：超时切片仅在下一个协作让出点结束，调度粒度相应变粗（详见 §19.3.1 平台差异）
- 调度器按就绪队列顺序轮转执行各协程
- 嵌套回调的截止时间保护：调度器为每个时间片维护 2ms 的墙上时间预算（`kCoroSliceTimeBudgetMs`）。当原生代码回调进 VM 的嵌套执行循环（如 `sorted(arr, cmp)` 的比较器、`map`/`filter` 的回调）超出该预算时，嵌套循环标记截止已超，该协程在下一个时间片立即让出（0 指令切片），保证同批回调之间其它协程仍能获得调度。该保护不中断回调本身：强制中断会把一个伪造的 Void 结果交给原生调用方（与"回调内禁止异步 I/O"契约同理），因此单次超长回调（如对超大列表的一次 `sorted`）期间的饥饿窗口等于该回调自身耗时，属协作式调度的固有边界。截止标志（`sliceDeadlineHit_`/`coroDeadlineBlown_`）只被切片循环条件消费，不会进入指令处理器的中途检查路径；`coroYieldRequested_` 另兼有"原生调用已让出、恢复时重派发本指令"的协议语义（`InstCallMethodImm` 据此抹除插入的栈槽），预置该标志会破坏正常完成的原生调用的操作数栈。
- I/O 操作（如 `time.sleep`、`socket.tcpRecv`、`http.get`）会主动让出协程，等待 I/O 完成后恢复
```al
  # 验证协作式时间片调度
function Loop(n) {
  i = 0
  while i < n {
    i = i + 1
  }
  return i
}

c1 = co Loop(500)
c2 = co Loop(500)
# 两个协程交错执行（按时间片预算切换）
r1 = c1.result
r2 = c2.result
```

### 14.4 嵌套协程

协程内部可以创建新的协程（嵌套 `co`）：`Outer` 本身作为协程启动，在其执行过程中再创建 `Inner` 协程。访问外层协程的 `.result` 时，调度器会先运行内层协程至完成。

```al
function Inner(n) {
  return n * 2
}

function Outer(n) {
  c = co Inner(n + 1)        # 在协程内部创建新的协程
  return c.result + Inner(n)  # 阻塞等待内层协程，再调用普通函数 Inner
}

c = co Outer(10)             # 外层 Outer 也作为协程启动（嵌套的关键）
result = c.result            # 42（Inner(11)=22 + Inner(10)=20）
```

### 14.5 闭包与共享状态

协程可以访问外层作用域的变量和模块级变量：

```al
# 闭包
function MakeTask(factor) {
  function Multiply(x) {
    return x * factor
  }
  return Multiply
}

f = MakeTask(10)
c = co f(5)
<: c.result  # 50
```

注意：返回函数引用时必须与定义名一致（PascalCase），写成 `return multiply`（小写）会触发 "not defined symbol" 编译错误。

```al
# 共享模块级变量（读取无需 extern；写入必须 extern，见 §6.7）
counter = 0

function ReadCounter(n) {
  i = 0
  total = 0
  while i < n {
    total = total + counter   # 读取模块级变量（自动解析，无需 extern）
    i = i + 1
  }
  return total
}

function Increment(n) {
  extern counter              # 写共享变量必须 extern，否则会创建局部同名变量（见 §6.7）
  i = 0
  while i < n {
    counter = counter + 1     # 写共享变量
    i = i + 1
  }
}

c1 = co Increment(100)
c1.result                   # 先等 c1 完成再启动 c2（严格顺序执行）
c2 = co Increment(200)
c2.result
<: counter  # 300
```

共享变量并发写入的注意点：

若两个协程在等待前都已启动（如 `c1 = co Increment(100)` 之后立刻 `c2 = co Increment(200)`），`counter = counter + 1` 的"读-改-写"复合操作并非原子（注意：写入以 `extern counter` 为前提，不带 `extern` 时按 §6.7 会创建局部变量，根本不会写回全局）。协程调度以 2ms 墙上时间预算为切片（生产模式，见 §14.3），切换点可落在 `load counter` 与 `store counter` 之间，导致增量丢失。因此两个 `Increment` 协程并发执行时，最终 `counter` 可能小于 300（非确定值）。如需精确累加，应：

- 在单协程中顺序累加；或
- 用一个协程作为聚合器，其他协程通过 channel/共享队列发送增量；或
- 在循环内 `yield` 让出，使两个协程严格交替执行（仍非原子，但便于推理）

跨协程共享可变状态的一般规则（语言层承诺边界）：

上述非原子性只是无同步并发的最温和后果。语言层不承诺「不同协程并发读写同一可变状态是安全的」。这包括共享对象属性、闭包捕获的局部变量（两个协程经捕获别名共享同一变量槽，如 `for` 循环体中启动的 `co` 共享循环绑定，见 §6.7 捕获语义）、以及共享容器内容。无同步并发读写时，读侧可能观察到撕裂值或过期值，更严重的是可能破坏运行时记账（引用计数）导致崩溃。需要跨协程共享可变状态时，必须使用用户侧同步：`channel`（消息传递，推荐）、`atomic`、或 `mutex`。只读共享（所有协程仅在无写入者时读取）不受此限。

### 14.6 异常传播

协程内部抛出的异常会传播到等待 `.result` 的调用方：

```al
function Risky() {
  x = 10 / 0  # 除零异常
}

c = co Risky()
try {
  c.result
} catch e {
  <: "caught coroutine exception"
}
```

无人观察的故障延迟到进程退出：异常若在有人 `.result` 等待之前于调度点浮出（例如主协程正在 `sleep`/`yield`/等待 I/O，故障协程在此期间失败），VM 在浮出点立即报告该错误（报错位置为协程内的抛出点），但进程继续运行；未被观察的故障不中断其他协程，而是在进程退出时以退出码 1 再次携带原始错误报告。「fire-and-forget + 事后统一处理」的代码必须持有句柄并访问 `.result` 才能观察故障；仅创建协程而不观察其结果时，异常不会中断当前执行，但进程最终以失败退出。只有 `panic()`（见下）是立即终止语义。

#### 14.6.1 panic() 与 recover()

`panic(v)` 是内建函数，抛出带 panic 标志的异常值 `v`，展开语义与普通 `throw` 不同：

- 绕过全部 `catch`：panic 展开时协程内任何 `catch` 子句都不执行（类型过滤 catch 亦然）
- `finally` 照常运行：展开途中逐层执行 `finally` 落地块
- `recover()`：内建函数，仅允许出现在 `finally` 块内（编译期检查）。在 `finally` 中调用时消费在途 panic 并返回其载荷值 `v`；消费后流程恢复为正常（继续执行 `try/finally` 之后的代码）。无在途 panic 时 `recover()` 返回 `void`。`finally` 之外的 `recover()`（含裸引用）为编译错误，panic 的消费语义不能在未定义的位置静默吞掉在途 panic
- 未 recover 的 panic：一路展开至顶层，进程以致命错误终止（等同未处理错误）

```al
function P() {
  try {
    panic("explode")
  } catch e {
    assert(false)          # panic 绕过 catch，此分支不执行
  } finally {
    r = recover()          # 消费在途 panic，返回 "explode"
    assert(r == "explode")
  }
  return "survived"        # 恢复正常流程
}
assert(P() == "survived")

z = recover()              # 无在途 panic → void
```

### 14.7 阻塞型 I/O 的双模式语义（与 socket/http/fs/os/time/pty 模块集成）

标准库的阻塞型函数（网络、文件、进程、休眠等）统一采用双模式（dual-mode）语义：同一个函数，阻塞行为由调用者所在的执行上下文决定，而不由参数或函数名决定。

| 调用上下文 | 行为 |
|---|---|
| 主协程（顶层代码） | 协作式阻塞：挂起主协程，事件循环持续运转（定时器、网络 I/O、其他协程照常调度），本协程在 I/O 完成或超时后自动恢复。效果等同同步阻塞，但不冻结程序其余部分 |
| `co` 协程中 | 挂起让出：挂起发起调用的协程，调度器继续运行其他协程；I/O 完成后该协程自动恢复 |

两个上下文使用同一条底层路径（`CoroBlockWithCleanup` 挂起调用者帧 + 事件循环完成回调 `CoroUnblock` 恢复），因此语义一致性由运行时保证：任何在 `co` 中通过的阻塞调用，在主协程中也必然正确完成，反之亦然。

模式标注。各模块「函数总览」表以「模式」列标注每个函数（标注约定详见 §16.1）：

| 标注 | 含义 |
|---|---|
| `双模式` | 如上表：主协程协作式阻塞 / `co` 中挂起让出，完成后恢复 |
| `同步` | 任意上下文同步阻塞执行至完成，不让出、事件循环不运转（并行运行时下仅阻塞所在 worker） |

双模式函数清单：`fs.readFile`/`readBytes`/`writeFile`/`copyFile`、`os.system`/`popen`/`popenBytes`/`sleep`、`socket.dnsResolve`/`tcpConnect`/`tcpRecv`/`udpRecvFrom`、`http.get`/`post`/`put`/`delete`/`patch`/`head`/`options`（含流式 chunkCb）、`pty.read`/`readBytes`/`wait`、`time.sleep`。

示例：同一函数 `http.get` 的两种写法：

```al
import http

# 写法 1：主协程直接调用（协作式阻塞，效果等同同步）
r = http.get("http://example.com")

# 写法 2：co 中调用（挂起让出，期间其他协程可运行）
c = co http.get("http://example.com")   # 立即返回协程句柄
# ... 主协程可做其他事 ...
result = c.result                        # 需要结果时再阻塞等待
```

服务器句柄示例（`http.server` 同步创建 + `Server.serve()` 双模式阻塞）：

```al
s = http.server("127.0.0.1", 8080, handler)  # 同步：绑定并返回句柄
c = co { s.serve() }                          # 后台服务，主协程继续
# 或主协程直接调用：阻塞至 stop()/进程退出（一行静态服务器）
#   al 'import http http.server("127.0.0.1", 8080, handler).serve()'
```

详细网络 API 见 16.3 socket 模块和 16.4 http 模块；阻塞/同步函数完整清单见 §16.1 模式标注约定。

### 14.8 协程状态

协程在其生命周期中经历以下状态（可通过 `.state` 属性查询，见 14.2.7）：

| 状态 | `.state` 返回值 | 说明 |
|------|-----------------|------|
| `CORO_READY` | `"ready"` | 就绪，等待调度（含时间片到期被重新入队的协程） |
| `CORO_RUNNING` | `"running"` | 正在执行 |
| `CORO_SUSPENDED` | `"suspended"` | `yield` 让出后停泊（时间片到期不进入此状态） |
| `CORO_WAITING` | `"waiting"` | I/O 或同步等待中（如 `tcpRecv`、`waitGroup.wait()`、stdin 等待输入） |
| `CORO_DONE` | `"done"` | 执行完成 |

### 14.9 yield 显式让出

`yield` 是语句（非表达式），让当前协程立即让出剩余时间片，将执行权交还给调度器。其他就绪协程获得执行机会后，当前协程在下一轮调度中恢复执行。

```al
function Worker(id, n) {
  i = 0
  while i < n {
    if i % 10 == 0 { yield }   # 每 10 次迭代让出一次
    i = i + 1
  }
  return id * 1000 + i
}

# 两个协程因 yield 而交错执行
c1 = co Worker(1, 50)
c2 = co Worker(2, 50)
r1 = c1.result   # 1050
r2 = c2.result   # 2050
```

规则：
- `yield` 是语句，不返回值。语法上解析器接受 `x = yield` 这样的写法但不产生绑定，`x` 后续使用报 `NameError`。不要这样写
- `yield` 让出后协程进入 `suspended` 状态（`.state` 返回 `"suspended"`），下一轮调度恢复
- 在主协程（顶层代码）中使用 `yield`，会让出时间片后立即恢复，通常无可见副作用
- 常用于计算密集型循环中，避免阻塞其他协程

#### 14.9.1 生成器函数（`yield expr` 带值）

`yield` 后跟同一行的表达式（`yield expr`）时，该表达式是产出值，外围函数成为
生成器函数（语义分化：裸 `yield` 始终是上面的协作式协程让出，与生成器互斥）：

- 调用生成器函数不执行函数体：返回一个生成器对象（`type` 名 `"generator"`），函数体
  挂起在起点等待逐步驱动。
- `g.next()` / `next(g)`：驱动函数体执行至下一个 `yield expr`，返回该产出值；函数体
  `return`（或自然结束）后，后续 `next()` 抛 `StopIteration`（`Exception` 子类），返回值
  并入异常消息（`"generator exhausted; return value: X"`）。
- `g.iter()` / `iter(g)`：返回可用于迭代的迭代器视图（`g.iter()` 返回
  生成器自身）。
- for-in 消费：`for v : genObj` 与 `for v : iter(genObj)` 均逐步驱动生成器，
  `StopIteration` 终止循环。
- 迭代器组合子：`map`/`filter`/`zip`/`enumerate` 经 `iter(gen)` 接入生成器（与其它
  迭代器源一致）。
- `co` 互斥：`co genFn()` 编译期拒绝（生成器由调用方逐步驱动，不由调度器调度），抛 `TypeError`。
- 参数绑定：调用时的实参在首次 `next()` 之前即已绑定；`this` 绑定对方法生成器同样适用（`obj.genMethod()` 返回的生成器内 `this` 可用）。
- 异常传播：函数体内未捕获异常从 `next()`/迭代处抛出，生成器随后终止（后续 `next()` 同样抛该异常）。
- 阻塞体内合法：生成器体内可执行阻塞 I/O（`time.sleep` 等）；`next()` 驱动期间运转事件循环直至下一产出点。

```al
function CountTo(n) {
  for i : range(n) {
    yield i            # 带值 yield：生成器产出点
  }
  return "done"
}

g = CountTo(3)
assert(g.next() == 0)
assert(g.next() == 1)

sum = 0
for v : CountTo(4) {  # for-in 直接消费生成器
  sum = sum + v
}
assert(sum == 6)

try {
  g.next()            # 已耗尽（上例 g 只产出 0、1）
} catch e : StopIteration {
  # 耗尽；return 值并入异常消息
}
```

### 14.10 waitGroup（协程同步）

`waitGroup` 提供多协程同步机制：内部维护一个计数器，`add` 增加计数、`done` 递减，`wait` 阻塞至计数归零。通过 `waitGroup()` 创建。

```al
function Worker(n, wg) {
  i = 0
  while i < n {
    if i % 20 == 0 { yield }
    i = i + 1
  }
  wg.done()        # 完成后递减计数器
}

wg = waitGroup()   # 创建 WaitGroup（counter=0）
wg.add(1)          # 递增计数器
co Worker(100, wg)
wg.wait()          # 阻塞直到 counter=0
<: "all done"
```

方法：

| 方法 | 说明 |
|------|------|
| `wg.add(n)` | 将计数器增加 n（n 为整数）；负 delta 使计数器降至 0 时唤醒所有等待者；计数器将跌破 0 时抛 `ValueError` |
| `wg.done()` | 将计数器减 1；计数器降至 0 时唤醒所有等待者 |
| `wg.wait([timeoutMs])` | 阻塞当前协程，直到计数器降至 0；若已为 0 则立即返回。带 `timeoutMs` 时到期未归零 → 抛 `TimeoutError`（计时器唤醒，等待者与计数器本身不受影响）；`wait(0)` 为非阻塞探测（未归零即抛）；非 int → `TypeError`，负值 → `ValueError` |

规则：
- `done()` 调用次数超过 `add()` 总和（计数器负值）时抛出运行时错误；`add()` 负 delta 使计数器跌破 0 同样抛出（跨零归零的释放路径不受影响）
- 支持多协程同时等待同一个 `waitGroup`
- 可在部分协程启动后继续 `add()`，实现动态工作添加
- `add()` 传负 delta 使计数器从正数跨到 0（或以下）时，与 `done()` 一样唤醒所有等待者
- 故障与计数器无联动：协程体内未捕获异常使协程进入故障终态时，其尚未执行的 `done()` 不会补发，计数器保持泄漏：无超时的 `wait()` 在计数器永不能归零时即 all-asleep 死锁（由 §19.3 的 quiescent watchdog 上报）。故障本身经句柄可观察（`h.wait()` 重抛故障，见 §13.6）。配对使用 `add()`/`done()` 的协程应以 `try`/`finally` 保护 `done()`（§19.1.5），或对 `wait()` 传超时作为自救手段；事后补一次 `done()` 可将泄漏的计数归还归零（组本身不损坏）

### 14.11 协程限制

当前协程实现的已知限制：

| 限制 | 说明 |
|------|------|
| 共享变量写入非原子 | `counter = counter + 1` 是"读-改-写"复合操作，并发协程可能丢失增量（见 §14.5） |
| 协作式调度 | 无抢占，协程必须主动 `yield`、阻塞 I/O 或在时间片预算耗尽后切换（2ms 墙上时间预算，切片不设指令上限，见 §14.3） |
| Windows 无信号抢占 | 定向抢占（§19.3.1）为 POSIX 专属；Windows 上超时切片只在下一个协作让出点结束，单切片最长占用等于其时间片预算，调度粒度较 POSIX 粗。结果/异常/取消/超时契约不受影响（§14.14） |
| 取消为协作式注入 | `c.cancel()` 在下一次派发点注入 `CancelledError`（延迟 ≤ 1 个时间片，见 14.2.3）；纯计算不让出的协程感知会延迟至下一派发点 |
| 无 `send`/`recv` | 协程句柄仅支持 `.result`/`.done`/`.state`/`.wait`/`.cancel`，不支持消息传递 |
| finally-with-return | `try/finally` 块中 `return` 且有异常活跃时的边缘情况未实现 |
| JIT trace 时间片 | JIT trace 内部循环默认不消费时间片预算，被 trace 的热循环会在单次派发指令内运行至循环自然结束。回边 tick 机制（全局计数器 + 让出 side exit）已实现并经 ARM64/x86_64 SysV/Win64 三架构真机验证，默认开启（`AL_JIT_TICK=0` 可关闭），开启后 trace 热循环照常受调度 |
| `FILE*` 操作同步 | `fs.open()` 返回的文件对象方法（`.read()`/`.write()` 等）是同步的，不 yield（glibc `FILE*` 线程局部性限制） |

---

### 14.12 channel 与 channelSelect

`channel(cap=0)` 创建通道（协程间消息传递）。`cap=0` 为无缓冲（发送与接收必须会合），
`cap > 0` 为 FIFO 缓冲通道。通道值类型名为 `channel`。

| 方法/属性 | 说明 |
|--------|------|
| `ch.send(v)` | 发送值：有等待接收者 → 直接交接；缓冲未满 → 入队；否则挂起当前协程。close 后 send 抛 `ChannelClosedError` |
| `ch.recv()` | 接收：缓冲/等待发送者 → 取值；空且 open → 挂起；close 且排空 → 抛 `ChannelClosedError`。FIFO 保证跨挂起发送者成立：挂起发送者的值先于其之后发送的任何值送达（接收腾出缓冲槽位时，最老挂起发送者的值按 FIFO 转入缓冲区尾部，不会被后到的发送者饿死） |
| `ch.tryRecv()` | 非阻塞接收，返回 `[value, ok]`；ok=false 表示 close 且已排空；永不挂起 |
| `ch.close()` | 关闭：唤醒全部等待者（挂起接收者排空缓冲后抛 `ChannelClosedError`，挂起发送者抛 `ChannelClosedError`）；重复 close 幂等 |
| `ch.len` | 缓冲元素数（属性，只读） |
| `ch.closed` | 是否已关闭（属性，只读） |

`channelSelect(cases[, timeoutMs])`：多路就绪选择。`cases` 为 list，每项 `[ch, "recv"]`
或 `[ch, "send", value]`；返回 `[index, value]`（就绪 case 的下标与值；send case 的
value 为 void）；超时返回 `[-1, void]`。就绪判定按 cases 登记序扫描；无就绪 case 时向
每个 case 通道注册等待者并挂起（会合参与：完成方直接交接并唤醒 select，无轮询）。
带 timeout 时按真实剩余时间挂一个定时器；无 timeout 时不挂任何定时器；全睡态（无
定时器、无 I/O、无运行协程）即 §14.3 的 all-asleep 死锁，由 quiescent-pump watchdog
上报。会合完成不可撤销：已落入 select 条目的交接必然提交：出站完成（send case 被
接收方取走）优先于入站交接（保持轮询模型下 send case 先提交的可观测量），其余按
cases 登记序；未提交的入站值回填通道（最老挂起接收者 → 缓冲 → 合成发送者条目），
不做值丢失。select 不与自身的 case 会合（同通道 recv+send 双 case 需要第三方或缓冲
空间）。

```al
ch = channel(2)
function Producer(ch, n) {
  for i : range(n) {
    ch.send(i)
  }
  ch.close()
}
p = co Producer(ch, 5)
for x : range(5) {
  v = ch.recv()
}
p.wait(5000)
assert(ch.closed)
```

### 14.13 mutex、atomic 与 coScope

`mutex()` / `atomic(v=0)` / `coScope()` 提供临界区、原子运算与结构化并发（并发原语命名
跟随 `waitGroup` 小写风格）。均为对象值，`type().name` 分别为 `"mutex"`/`"atomic"`/
`"coScope"`/`"waitGroup"`（与 §14.12 的 `"channel"`、§14.9.1 的 `"generator"` 同一
命名契约）。

### 14.13.1 mutex()

非重入互斥量，FIFO 所有权转移：`unlock()` 将所有权直接转移给队首等待者（其重派发仅
验证所有权）。

| 方法 | 说明 |
|--------|------|
| `m.lock()` | 加锁；已锁 → 挂起当前协程至获得（主协程调用且会阻塞 → RuntimeError） |
| `m.unlock()` | 解锁；非持有者调用 → RuntimeError |
| `m.tryLock()` | 立即返回 bool，不挂起 |

帧展开释放契约：`lock()` 在其获取帧上登记持有；仅当该帧因异常展开被丢弃时（捕获的 RuntimeError 穿越临界区），其登记的互斥量在展开时自动释放（按 FIFO 转移给队首等待者，无等待者则释放），已死的持有者不会使锁永久无法释放。正常返回不释放：helper 帧内获取的锁按契约可活过该帧（调用者运行临界区并 `unlock()`），返回时释放会使临界区失去保护。

### 14.13.2 atomic(v=0)

int 专用原子单元。单 VM 内实现为普通字段；M:N 迁移映射到 `std::atomic<int64_t>`（文档
预留 acquire/release 语义）。

| 方法 | 说明 |
|--------|------|
| `a.get()` / `a.set(v)` | 原子读/写 |
| `a.add(n)` | 原子加，返回旧值（fetch-add） |
| `a.swap(v)` | 原子交换，返回旧值 |
| `a.cas(old, new)` | 比较交换，返回 bool |

### 14.13.3 coScope()

结构化并发作用域：`run(fn)` 启动子协程（fn 无额外参数，用闭包捕获状态）并登记；`wait([timeoutMs])` join 全部子协程并按 run 顺序返回结果列表。fail-fast：任一子协程故障时取消其余子协程（经与 `c.cancel()` 同一机制，见 14.2.3）并在 wait 处幂等重抛首个故障；超时时取消全部并抛 `TimeoutError`。

### 14.13.4 coroutines()

`coroutines()` 返回当前调度器跟踪的协程句柄列表（不含主协程，不含已完成协程），配合 `.state`/`.done` 用于内省。包含就绪/挂起协程与停车中的协程（channel/mutex/waitGroup/select/sleep/原生 I/O/结果等待上的 WAITING 协程），泄漏协程（永久停车在无唤醒者的原语上）由此可观测。正在执行中的协程可能短暂不在快照内（快照语义，非原子枚举）。并行模式下同时合并调度器队列中的协程。

### 14.14 并行运行时（执行形态与提升语义）

`AL_CO_MN` 选择执行形态（三形态并列，见环境变量表）：single（`0`，单执行器）、lazy（`1`/未设，默认）、eager（`2`，启动即满配）。`AL_CO_MAXPROCS` 是池上限（executor 总数，含主线程；未设/0 = 硬件核数）。

lazy 提升语义（默认形态）：运行时以单执行器起步；首次协程创建（`co` 指令族与 `coScope.run(fn)`，语言中仅有的两个协程创建入口，全部收敛到同一运行时函数）在静默点将执行器数提升至上限 N。提升的健全性依据：提升前世界只有主线程一个 ALang 执行者，创建入口必然在主线程切片内执行，因此提升点对调度器是可证静默的；`totalWorkers_` 的增长在调度器互斥锁下发布，与 barrier quorum 算术原子串行：提升瞬间已挂起的 GC 轮次只是等待新 worker 到达各自的循环顶部，无需任何特殊处理。提升单向（并行后不降级）；`AL_CO_MAXPROCS=1` 时提升为空操作。

并行语义边界（eager 形态自始适用；lazy 形态自提升起适用，两者的并行运行时是同一段代码）：协程在 N 个线程间执行：主线程作为协调者（事件循环、I/O 完成回调、补充执行），N-1 个 worker 在共享 GC 堆上并行执行协程切片。语义契约：

- 调度透明性：协程结果/异常/取消/超时契约（14.2、14.6）在并行模式下不变；故障经 `.result` 幂等重抛，无人观察的故障在观察前不终止进程（进程退出时仍按未处理错误处理）。
- 同步原语线程安全：channel/mutex/atomic/waitGroup/coScope 内部已串行化；`atomic` 映射为真正的原子运算。跨协程数据竞争仍是用户责任（§14.5）：运行时容器（list/dict/set/对象属性）的并发读写即未定义行为。
- 模块级变量：extern 读写的可见性经模块命名空间属性同步（主协程在 slice 边界与等待点刷新）；"读-改-写"复合操作仍非原子（§14.5），需要 mutex/atomic 仲裁。
- GC：并行模式下回收在 safepoint（所有执行线程到达协程边界）执行，暂停上界为一个时间片；原生线程的引用计数释放在 sweep 期间延迟合并。
- v1 限制：原生模块调用在 worker 间粗粒度串行（共享 API 结构的每调用字段）；stdin 读取（`input()`/`readLine()`/`>:`）在非主协程中会停车等待（stdin 就绪前协程挂起，不忙等）；阻塞 I/O 的生成器体仅可在主协程驱动；协程对象属性容器的并发读写未定义（见上）。

---

**第三部分 · 标准库**

---

## 15. 内置函数

内置函数是无需导入即可调用的全局能力：类型查询与转换、容器与迭代辅助、I/O、动态求值，以及图（Graph）计算。

### 15.1 type() 内置函数

`type(x)` 返回一个类型描述符（`SlotTypeType`），用于运行时类型检查：

```al
t = type(42)
<: t.name          # "int"

<: type("hello").name  # "str"
<: type(b"hi").name    # "bytes"
<: type([1,2,3]).name  # "list"
<: type({1,2,3}).name  # "set"
<: type({"a":1}).name  # "dict"
<: type(true).name     # "bool"

# 用户类实例返回其类名（与异常一致，见 §8.3.1）
class Point {
  x = 10
}
p = Point()
<: type(p).name      # "Point"
<: type(Point).name  # "class"（类对象本身）

# 类型比较
if type(x) == type(42) {
  <: "x is an int"
}
```

### 15.2 内置函数

内置函数（intrinsics）无需 `import` 即可全局使用。所有内置函数在类型/参数错误时抛 `TypeError`；特定错误（如 `assert` 失败）抛对应异常子类。文件打开不设内建别名：统一 `import fs` 后使用 `fs.open(...)`（裸 `open(...)` 报引导性 `NameError`）。

##### 函数总览

| 分类 | 函数 | 签名 | 说明 |
| --- | --- | --- | --- |
| 类型转换 | `bool(x)` | `(any) -> bool` | 转布尔；0/0.0/空字符串/空 bytes/void/空容器 → `false`，其余 `true` |
| 类型转换 | `int(x)` | `(any) -> int` | 转 int；float 截断、bool→0/1、str 严格解析：仅识别单个整数字面量：`0x`/`0b`/`0o` 前缀按对应进制，其余按十进制（`"0755"`→755，无隐式八进制）；尾部垃圾/非法数字/未知前缀形态抛 `ValueError`（容许首尾空白）；数值超出 `[-2^63, 2^63-1]`（任何进制）统一抛 `ValueError`（strtol ERANGE 语义，不环绕） |
| 类型转换 | `float(x)` | `(any) -> float` | 转 float；int/bool 直接转，str 严格解析：单个浮点字面量（十进制/科学计数，含 `inf`/`nan`，容许首尾空白）；尾部垃圾/残缺形态抛 `ValueError`；**数值边界**：下溢（如 `"1e-400"`）按 IEEE 754 语义解析为 `0.0`、次正规数（如 `"1e-323"`）正常解析（strtod 语义），上溢（如 `"1e309"`）抛 `ValueError`（与 §2.2 源码字面量拒绝越界幅度一致） |
| 类型转换 | `str(x)` | `(any) -> str` | 转 str（内置 `ToString()`；bytes 按 UTF-8 解码，无效字节替换 U+FFFD） |
| 类型转换 | `bytes(x)` | `(str\|bytes) -> bytes` | str 按 UTF-8 编码为 bytes；bytes 原样返回 |
| 类型转换 | `void()` | `() -> void` | 返回 void 值（用于显式赋空、无约束类型注解） |
| 类型转换 | `fstr(...)` | `(...any) -> str` | 拼接所有参数的 `ToString()`（不做 `{...}` 插值，插值用 `%"..."` 字面量） |
| 类型转换 | `tensor(list)` | `(list) -> tensor` | 从 list 构造张量（仅 RUN_TENSOR 构建，见 §15.4） |
| 类型转换 | `tensor(a)` | `(ndarray) -> tensor` | 从 ndarray 构造张量（`array` 模块的 ndarray，见 §16.6；仅 RUN_TENSOR 构建，见 §15.4） |
| 集合构造 | `list(...)` | `(...any) -> list` | 从参数构造 list |
| 集合构造 | `dict(k, v, ...)` | `(any, any...) -> dict` | 键值对构造 dict（参数数量必须为偶数，否则 `TypeError`） |
| 集合构造 | `set(...)` | `(...any) -> set` | 从参数构造 set（自动去重） |
| 弱引用 | `weakref(x)` | `(obj\|str\|bytes) -> weakref` | 弱引用（不持有引用计数，见 §15.5）；目标必须为对象/字符串/bytes，否则 `TypeError` |
| 弱引用 | `WeakKeyDict()` / `WeakValueDict()` / `WeakDict()` / `WeakSet()` | `() -> 容器` | 弱容器（键/值/双端/成员弱持有，见 §15.5）；不收参数 |
| 类型与属性 | `type(x)` | `(any) -> TypeDesc` | 返回类型描述符；`.name` 取类型名 |
| 类型与属性 | `isinstance(x, t)` | `(any, TypeDesc) -> bool` | 判断 `x` 是否为 `t` 或其子类的实例 |
| 类型与属性 | `hasattr(obj, name)` | `(any, str) -> bool` | 判断对象是否具有指定属性 |
| 类型与属性 | `getattr(obj, name, default)` | `(any, str[, any]) -> any` | 取属性值；两参形态属性不存在时抛 `AttributeError`，三参形态返回 `default`；外部访问 `_` 私有成员抛 `AttributeError`（带 default 形态返 `default`，不泄露） |
| 类型与属性 | `setattr(obj, name, val)` | `(any, str, any) -> void` | 设置对象属性；外部写 `_` 私有成员抛 `AttributeError` |
| 类型与属性 | `delattr(obj, name)` | `(any, str) -> void` | 删除对象属性；外部删 `_` 私有成员抛 `AttributeError` |
| 类型与属性 | `callable(x)` | `(any) -> bool` | 判断是否可调用（function/class） |
| 类型与属性 | `dir(obj)` | `(any) -> list[str]` | 列出对象的所有属性名；外部枚举不含 `_` 私有名 |
| 类型与属性 | `vars(obj)` | `(any) -> dict` | 返回对象属性字典；外部枚举不含 `_` 私有名 |
| 数值 | `abs(x)` | `(int\|float) -> int\|float` | 绝对值（类型保持） |
| 数值 | `min(*args)` / `min(arr)` | `(...num) -> num` 或 `(list) -> num` | 取最小值（变参或单 list 参数；int+int→int，混合→float） |
| 数值 | `max(*args)` / `max(arr)` | `(...num) -> num` 或 `(list) -> num` | 取最大值（参数形式与类型规则同 `min`） |
| 数值 | `sum(arr, start)` | `(list[, num=0]) -> num` | 求和（从 `start` 起累加） |
| 数值 | `hash(x)` | `(any) -> int` | 返回哈希值（dict/set 内部使用） |
| 数值 | `id(x)` | `(any) -> int` | 返回对象唯一标识（地址或指针） |
| 数值 | `hex(n)` | `(int) -> str` | 转十六进制字符串（如 `"0xff"`） |
| 数值 | `oct(n)` | `(int) -> str` | 转八进制字符串（如 `"0o17"`） |
| 数值 | `bin(n)` | `(int) -> str` | 转二进制字符串（如 `"0b1010"`） |
| 迭代 | `len(x)` | `(any) -> int` | 长度（str 码点数、bytes 字节数、容器元素数；与 `.len` 属性等价） |
| 迭代 | `range(n)` / `range(s, e[, step])` | `(int[, int[, int]]) -> list` | 生成整数列表（半开区间；step=0 抛 `ValueError`） |
| 迭代 | `iter(x)` | `(any) -> iterator` | 获取迭代器 |
| 迭代 | `next(it)` | `(iterator) -> any` | 取下一元素；迭代器耗尽抛 `StopIteration` |
| 迭代 | `enumerate(arr, start)` | `(list[, int=0]) -> iterator` | 迭代 yield `[索引, 元素]` 对 |
| 迭代 | `zip(*arrs)` | `(...list) -> iterator` | 按位组合多个 list，yield 元组（list） |
| 迭代 | `map(fn, *arrs)` | `(function, ...list) -> iterator` | 对各 list 对应元素应用 `fn`，yield 结果（与 `arr.map` 方法并存） |
| 迭代 | `filter(fn, arr)` | `(function, list) -> iterator` | 迭代 yield `fn` 返真的元素 |
| 迭代 | `sorted(arr, key, reverse)` | `(list[, function[, bool=false]]) -> list` | 返回新排序列表（不修改原列表） |
| 迭代 | `reversed(arr)` | `(list) -> iterator` | 反向迭代器（非 in-place；与 `arr.reverse()` 不同） |
| 迭代 | `any(x)` | `(any) -> bool` | `list`：任一元素为真返 `true`（空 list 返 `false`）；非 list 值按 truthiness 返回 |
| 迭代 | `all(x)` | `(any) -> bool` | `list`：所有元素为真返 `true`（空 list 返 `true`）；非 list 值按 truthiness 返回 |
| I/O | `print(...)` | `(...any) -> void` | 变参输出到 stdout（参数间以空格分隔，不换行） |
| I/O | `println(...)` | `(...any) -> void` | 同 `print` 但末尾换行 |
| I/O | `eprint(...)` | `(...any) -> void` | 变参输出到 stderr |
| I/O | `readLine(prompt)` | `([str]) -> str\|void` | 读取一行输入（支持提示符）；结果**保留行尾终止符**（`\n` 或 `\r\n`；无终止符的末尾片段原样返回）；EOF 返 void |
| I/O | `input(prompt)` | `([str]) -> any` | 读取一行输入并**自动推断类型**（带引号→str、数字→int/float、否则 str）；EOF 返 void |
| I/O | `readRaw(n)` | `(int) -> str\|void` | 从 stdin 读取 n 字节；EOF 返 void。每次调用恰好返回已达字节数，单字节读取永不返回空串，也不丢失已消费字节；结果串可含原始字节（语义见 §10.1 原始字节规则） |
| I/O | `setRawMode(b)` | `(bool) -> void` | 启用/禁用终端 raw 模式；启用时清除行规程输入翻译位（cfmakeraw 输入集：ICRNL/INLCR/IGNCR/IXON 等）与 `ICANON`/`ECHO`/`ISIG`，按键字节原样可达（Enter=CR `0x0d` 不被改写为 LF）；非 tty stdin 为 no-op |
| I/O | `feedInput(s)` | `(str\|void) -> void` | 预置输入到输入队列；传 `void` **关闭输入流**（EOF：`readRaw`/`readLine`/`input` 返 void，类型槽 `>:x` 抛 `EOFError`）；传 `""` 为空数据项（读取器不可见，非 EOF） |
| I/O | `format(x, spec)` | `(any, str) -> str` | 按格式说明符格式化值（如 `format(3.14, ".2f")` → `"3.14"`） |
| 控制流 | `exit(code)` | `(int=0) -> void` | 抛 `SystemExit` 终止进程（可被 try/catch，允许清理后重抛） |
| 控制流 | `registerExitHandler(fn)` | `(function) -> void` | 注册进程退出钩子（三类退出路径上按注册逆序 LIFO 运行） |
| 控制流 | `assert(cond, msg)` | `(any[, str]) -> void` | 断言（truthy 检查：falsy 值失败，不要求真布尔值）；失败抛 `AssertionError`（默认消息 `assertion failed, got <value>`） |
| 控制流 | `eval(code, globals, locals)` | `(str[, dict[, dict]]) -> any` | 动态求值表达式（globals/locals 为独立沙箱，不影响调用作用域；代码编译失败抛可捕获 `RuntimeError`，见 §15.2 eval 详述） |
| 控制流 | `exec(code, globals, locals)` | `(str[, dict[, dict]]) -> void` | 动态执行代码（沙箱语义同 `eval`） |
| 控制流 | `waitGroup()` | `() -> waitGroup` | 创建 WaitGroup 同步原语（见 §14.10） |
| 字符 | `chr(n)` | `(int) -> str` | Unicode 码点 → UTF-8 字符串（0–0x10FFFF；越界抛 `ValueError`） |
| 字符 | `ord(s)` | `(str) -> int` | 首字符 → Unicode 码点 |
| 字符串表示 | `repr(x)` | `(any) -> str` | 返回明确表示（字符串加引号等） |

---

##### 类型转换函数

| 函数 | 签名 | 行为 |
|---|---|---|
| `bool(x)` | `(any) -> bool` | 0/0.0/空字符串/空 bytes/void/空容器 → `false`；其余 `true` |
| `int(x)` | `(any) -> int` | float 截断；bool→0/1；str 严格解析（整数字面量：`0x`/`0b`/`0o` 前缀定进制，否则十进制（`"0755"` 解析为 755，无隐式八进制）；仅容许首尾空白）；尾部垃圾、非法数字、未知前缀形态（如 `"12abc"`、`"0z1"`、`"0x"`）抛 `ValueError`；数值超出 `[-2^63, 2^63-1]`（任何进制）统一抛 `ValueError`（不环绕） |
| `float(x)` | `(any) -> float` | int→float；bool→0.0/1.0；str 严格解析（单浮点字面量，含 `inf`/`nan`，容许首尾空白；尾部垃圾抛 `ValueError`）；下溢（`"1e-400"`）→`0.0`、次正规数正常解析（strtod 语义），上溢（`"1e309"`）抛 `ValueError` |
| `str(x)` | `(any) -> str` | 内置 `ToString()`；bytes → UTF-8 解码（无效字节替换 U+FFFD） |
| `bytes(x)` | `(str\|bytes) -> bytes` | str→UTF-8 编码；bytes 原样返回 |
| `void()` | `() -> void` | 返回 void（用于显式赋空、无约束类型注解） |
| `fstr(...)` | `(...any) -> str` | 拼接所有参数的 `ToString()`（不做 `{...}` 插值；插值用 `%"..."` 字面量见 §2.4） |
| `tensor(list)` | `(list) -> tensor` | 从 list 构造张量（仅 RUN_TENSOR 构建，见 §15.4） |
| `tensor(a)` | `(ndarray) -> tensor` | 从 ndarray 构造张量（`a` 为 `array` 模块的 ndarray，见 §16.6；仅 RUN_TENSOR 构建，见 §15.4） |

array ↔ list 互转（`array` 为 `array` 模块的 ndarray，完整 API 见 §16.6）：

| 函数/方法 | 签名 | 说明 |
|---|---|---|
| `array.ndarray(list)` | `(list) -> ndarray` | list → array（需 `import array`；元素转 `float64`） |
| `a.toList()` | `() -> list` | array → list（返回嵌套 list，元素为 `float`） |

异常：`TypeError`（参数类型/数量不匹配）；`ValueError`（`int`/`float` 字符串解析失败）

用例：
```al
<: bool(0)           # false
<: bool([])          # false (空容器)
<: bool("x")         # true
<: int(3.7)          # 3 (截断)
<: int("0x1F")       # 31 (hex)
<: int("017")        # 17 (十进制；隐式八进制已移除，八进制用 0o 前缀)
<: float("2.5")      # 2.5
<: str(42)           # "42"
<: bytes("hi")       # b"hi"
<: bytes(b"x")       # b"x" (原样)
```

##### 集合构造函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `list(...)` | `(...any) -> list` | 从参数构造 list |
| `dict(k, v, ...)` | `(any, any...) -> dict` | 键值对构造 dict（参数数量必须为偶数） |
| `set(...)` | `(...any) -> set` | 从参数构造 set（自动去重） |

异常：
- `dict` 奇数参数：`TypeError`
- `dict`/`set` 不支持的键/元素类型（如嵌套 list）：`TypeError`

##### 类型与属性函数

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `type(x)` | `(any) -> TypeDesc` | 类型描述符；`.name` 返类型名 |
| `isinstance(x, t)` | `(any, TypeDesc) -> bool` | `type(x)` 是否 `t` 或其子类 |
| `hasattr(obj, name)` | `(any, str) -> bool` | 对象是否有属性 |
| `getattr(obj, name, default)` | `(any, str[, any]) -> any` | 取属性；两参形态不存在抛 `AttributeError`，三参形态返回 `default` |
| `setattr(obj, name, val)` | `(any, str, any) -> void` | 设置属性（外部写 `_` 私有成员抛 `AttributeError`） |
| `delattr(obj, name)` | `(any, str) -> void` | 删除属性（外部删 `_` 私有成员抛 `AttributeError`） |
| `callable(x)` | `(any) -> bool` | 是否可调用（function/class） |
| `dir(obj)` | `(any) -> list[str]` | 列出对象属性名（外部枚举剔除 `_` 私有名） |
| `vars(obj)` | `(any) -> dict` | 返回对象属性 dict（外部枚举剔除 `_` 私有名） |

用例：
```al
<: type(42).name             # "int"
<: isinstance(42, int)       # true (假设 int 是类型)
<: isinstance("x", str)     # true
<: hasattr(obj, "name")     # true if obj.name exists
v = getattr(obj, "name", "default")
setattr(obj, "age", 30)
<: callable(SomeFunc)       # true
```

##### 数值函数

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `abs(x)` | `(int\|float) -> int\|float` | 绝对值；类型保持 |
| `min(*args)` / `min(arr)` | `(...num) -> num` 或 `(list) -> num` | 变参或单 list；int+int→int，混合→float |
| `max(*args)` / `max(arr)` | `(...num) -> num` 或 `(list) -> num` | 同 `min` |
| `sum(arr, start)` | `(list[, num=0]) -> num` | 求和 |
| `hash(x)` | `(any) -> int` | 哈希值（用于 dict/set 内部） |
| `id(x)` | `(any) -> int` | 对象唯一标识（地址或指针） |
| `hex(n)` | `(int) -> str` | 十六进制（`"0xff"`） |
| `oct(n)` | `(int) -> str` | 八进制（`"0o17"`） |
| `bin(n)` | `(int) -> str` | 二进制（`"0b1010"`） |

行为：
- `min`/`max` 支持变参与 `min(arr)` 形式
- `abs` 保持原行为

##### 迭代函数

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `len(x)` | `(any) -> int` | 长度（str 码点数、bytes 字节数、容器元素数） |
| `range(n)` / `range(s, e[, step])` | `(int[, int[, int]]) -> list` | 整数列表 |
| `iter(x)` | `(any) -> iterator` | 取迭代器 |
| `next(it)` | `(iterator) -> any` | 取下一元素；耗尽抛 `StopIteration` |
| `enumerate(arr, start)` | `(list[, int=0]) -> iterator` | yield `[i, v]` |
| `zip(*arrs)` | `(...list) -> iterator` | yield 多 list 元组（list） |
| `map(fn, *arrs)` | `(function, ...list) -> iterator` | 全局 map（与 `arr.map` 方法并存） |
| `filter(fn, arr)` | `(function, list) -> iterator` | 全局 filter |
| `sorted(arr, key, reverse)` | `(list[, function[, bool=false]]) -> list` | 返回新排序列表（不改原） |
| `reversed(arr)` | `(list) -> iterator` | 反向迭代器（与 `arr.reverse()` in-place 不同） |
| `any(x)` | `(any) -> bool` | `list`：任一元素为真返 `true`（空 list 返 `false`）；非 list 值按 truthiness 返回；参数数量非 1 抛 `TypeError` |
| `all(x)` | `(any) -> bool` | `list`：所有元素为真返 `true`（空 list 返 `true`）；非 list 值按 truthiness 返回；参数数量非 1 抛 `TypeError` |

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `StopIteration` | `next` 迭代器耗尽 |
| `ValueError` | `range` step=0 |

用例：
```al
<: len("hello")              # 5 (codepoints)
<: len([1,2,3])              # 3
<: range(5)                  # [0, 1, 2, 3, 4]
<: range(0, 10, 2)           # [0, 2, 4, 6, 8]

for pair : enumerate(["a", "b", "c"]) {
  <: pair[0] + ": " + pair[1]  # "0: a", "1: b", "2: c"
}

for items : zip([1, 2], ["a", "b"]) {
  <: items  # [1, "a"], [2, "b"]
}

squared = list(map(function(x) { return x*x }, [1,2,3]))
<: squared  # [1, 4, 9]

evens = list(filter(function(x) { return x % 2 == 0 }, [1,2,3,4]))
<: evens  # [2, 4]

<: sorted([3, 1, 2])         # [1, 2, 3] (新 list)
<: sorted([3, 1, 2], reverse=true)  # [3, 2, 1]
```

##### I/O 函数

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `print(...)` | `(...any) -> void` | 变参输出到 stdout；参数间以空格分隔，不换行 |
| `println(...)` | `(...any) -> void` | print + 换行 |
| `eprint(...)` | `(...any) -> void` | 输出到 stderr |
| `readLine(prompt)` | `([str]) -> str\|void` | 支持 prompt 参数；**保留行尾终止符**（`\n`/`\r\n`）；EOF 返 void |
| `input(prompt)` | `([str]) -> any` | **自动推断类型**（带引号→str、数字→int/float、否则 str）；EOF 返 void；支持 prompt 参数 |
| `readRaw(n)` | `(int) -> str\|void` | 读 n 字节；EOF 返 void；单字节读取永不返回空串、不丢字节，结果可含原始字节（§10.1） |
| `setRawMode(b)` | `(bool) -> void` | 启用/禁用终端 raw 模式；启用时清除行规程输入翻译位（cfmakeraw 输入集：ICRNL/INLCR/IGNCR/IXON 等）与 `ICANON`/`ECHO`/`ISIG`，按键字节原样可达（Enter=CR `0x0d` 不被改写为 LF）；非 tty stdin 为 no-op |
| `feedInput(s)` | `(str\|void) -> void` | 预置输入到队列；`void` 关闭输入流（EOF），`""` 为不可见的空数据项 |
| `format(x, spec)` | `(any, str) -> str` | 格式化（如 `format(3.14, ".2f")` → `"3.14"`） |

行为：
- `print` 接受变参，参数间以空格分隔；不支持关键字参数
- `input` 自动推断类型（带引号→str、数字→int/float、否则 str；EOF 返 void）
- `readLine` 支持 prompt 参数（打印提示符再读取）

用例：
```al
print("hello", "world")       # "hello world"
println("line")                # "line\n"
eprint("error msg")           # to stderr

name = input("Enter name: ")  # 非数字输入返 str
age = input("Enter age: ")    # 数字输入自动推断为 int

<: format(3.14159, ".2f")    # "3.14"
```

> `open` 不是内置函数，直接调用报 `NameError`（`open() is not a builtin; import fs and use fs.open(...)`）。文件操作统一走 `fs.open(...)`（见 §16.7）。

##### 控制流函数

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `exit(code)` | `(int=0) -> void` | 抛 `SystemExit`（而非 `std::exit`）；未捕获则终止进程 |
| `registerExitHandler(fn)` | `(function) -> void` | 注册进程退出钩子：主模块正常返回、`exit()`/`sys.exit()`、未捕获异常三类退出路径都会先运行已注册钩子；每个钩子限 2 秒墙钟（门控模式，超时截断并报 stderr，见 §20）；门控模式下注册默认拒绝（`--allow-exit-handler` 授予） |
| `assert(cond, msg)` | `(any[, str]) -> void` | truthy 检查：接受任意值（不要求真布尔值），falsy 值失败；失败抛 `AssertionError`（默认消息 `assertion failed, got <value>`，含源位置 `^~~~` 跨度，可被 `try/catch` 捕获） |
| `eval(code, globals, locals)` | `(str[, dict[, dict]]) -> any` | 动态求值；`globals`/`locals` 是独立沙箱，修改不影响调用作用域；代码编译失败抛可捕获的 `RuntimeError`（消息前缀 `eval: syntax error:`，位置指向调用点；编译器同时输出带 caret 的定位诊断），运行期错误按正常异常抛出 |
| `exec(code, globals, locals)` | `(str[, dict[, dict]]) -> void` | 动态执行；同 `eval` 沙箱语义与编译失败行为 |
| `waitGroup()` | `() -> waitGroup` | WaitGroup 同步原语（见 §14.10） |

异常：

| 异常 | 触发条件 |
|---|---|
| `SystemExit` | `exit` 调用 |
| `AssertionError` | `assert` 失败（`cond` falsy） |
| `TypeError` | 参数类型不匹配（含 `registerExitHandler` 非函数参数） |

注意：`eval`/`exec` 的编译失败抛可捕获的 `RuntimeError`（`exec` 消息前缀 `exec: syntax error:`；编译器先输出带 caret 的定位诊断，但不会整体 exit），与其运行期错误一致按正常异常抛出（如求值 `1/0` 抛 `ZeroDivisionError`）。动态代码的语法笔误因此不会静默降级为 void 返回值。

行为：
- `exit` 抛 `SystemExit`，允许 try/finally 清理
- `assert` 接受任意值（不要求 `SlotBool`）
- `assert` 失败抛 `AssertionError`
- `registerExitHandler(fn)`：`fn` 必须是函数，否则抛 `TypeError`

用例：
```al
assert(x > 0)                  # truthy 检查
assert(x > 0, "x must be positive")

try {
  doWork()
  exit(0)
} catch e : SystemExit {
  cleanup()
  throw  # 传播退出码
}
```

##### 退出钩子（registerExitHandler）

`registerExitHandler(fn)` 注册进程退出钩子，在以下三类退出路径上以注册逆序（LIFO）运行：

1. 主模块正常返回（`Run()` 正常结束）
2. `exit(code)` / `sys.exit(code)` 抛出且未捕获 `SystemExit`
3. 主模块抛出的未捕获异常（等价于 exit code 1，如 `EXIT_FAILURE`）

语义：

- 每个钩子运行于独立子协程，故内部可以 `await` 协程/网络等（与主协程隔离）。
- 钩子可读取主模块全局变量（运行于全局变量镜像上），文档/测试约定钩子不得再写全局。
- 钩子返回值和抛出的异常均被吞掉（抛错打印 `exit handler '<name>' raised: <err>` 到 stderr 后继续运行后续钩子）。
- 钩子注册过多或重复注册同一函数会按序多次运行。

```al
function FlushLogs() { log.flush() }
function CloseHandles() { db.close() }
registerExitHandler(FlushLogs)
registerExitHandler(CloseHandles)   # 先跑 CloseHandles，再跑 FlushLogs
```

##### 字符函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `chr(n)` | `(int) -> str` | Unicode 码点 → UTF-8 字符串（0–0x10FFFF；越界抛 `ValueError`） |
| `ord(s)` | `(str) -> int` | 首字符 → Unicode 码点；首字节不能开始完整合法 UTF-8 序列时返回 U+FFFD (65533) |

用例：
```al
<: chr(65)          # "A"
<: chr(0x4E2D)      # "中"
<: ord("A")         # 65
<: ord("中")         # 20013
```

> ord 与原始字节：`readRaw` 结果可能携带非法 UTF-8 字节（见 §10.1 字符级语义的原始字节规则）。对这样的字符串 `ord()` 返回 U+FFFD (65533)，且不会越界读取；需要还原字节值时用 `s.byte(0)`。

##### 字符串表示函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `repr(x)` | `(any) -> str` | 明确表示（字符串加引号等） |

用例：
```al
<: repr("hello")    # "\"hello\"" (含引号)
<: repr(42)          # "42"
<: repr([1, 2, 3])   # "[1, 2, 3]"
```

字符串转义规则（`repr` 的字符串结果必须是可重新解析的字面量）：
- `"` / `\` / `\n` / `\t` / `\r` 按常规转义；
- 可打印码位（U+0020–U+007E 与 U+00A0 及以上，含中文、emoji）原样保留；
- C0 控制字符与 DEL（U+007F）转义为 `\xNN`，C1 控制字符（U+0080–U+009F）转义为 `\uXXXX`；
- 非法 UTF-8 字节逐字节转义为 `\xNN`（`repr` 输出永远是合法 UTF-8 且可重新解析）；
- 嵌入 NUL 不截断（`repr(chr(0) + "a")` 为 `"\"\\x00a\""`）。

---

注意：`len(x)` 函数与 `.len` 属性功能相同。字符串、列表、字典、集合同时支持 `len(x)` 函数形式和 `x.len` 属性形式（`arr.len`、`str.len`、`d.len`、`s.len`）。

snake_case 拒绝：所有内置方法名为 camelCase（如 `.toString()`、`.startsWith()`、`.rfind()`）。VM 在分发方法时显式拒绝 snake_case 写法，并给出指引错误。例如 `arr.to_string()` 报错 `'to_string' is incorrect, use 'toString'`；`str.startswith("x")` 报错 `'startswith' is incorrect, use 'startsWith'`；`s.to_list()` 报错 `'to_list' is incorrect, use 'toList'`。添加内置方法时必须同时加入对应的 snake_case 拒绝检查。

以下特性涵盖未在前文单独章节出现的内置功能。

### 15.3 其他内置特性

~ 运算符（列表反转）：
```al
arr = [1, 2, 3]
result = ~arr        # [3, 2, 1]（等同于 arr.reverse()，但返回新列表）
```

### 15.4 图（Graph）计算

支持神经网络图计算，使用 `graph` 关键字定义计算图。

张量图运行时是可选项：仅 `ENABLE_RUN_TENSOR=on`（`build.sh -r`）配置的构建才包含它。默认构建下，调用图或 `tensor()` 内建会抛出干净的运行时错误（"tensor graph runtime is disabled in this build (rebuild with ENABLE_RUN_TENSOR=on)"）。

#### 15.4.1 图定义

基本图：
```al
graph simple_net(x) {
  y = x * 2
  return y
}
```

多参数图：
```al
graph multi_param_net(a, b, c) {
  result = a + b + c
  return result
}
```

返回输入：
```al
graph identity(x) {
  return x
}
```

#### 15.4.2 张量运算

使用 `ops.*` 进行张量运算。

基本运算：
```al
graph net(x, y) {
  z = ops.add(x, y)
  return z
}
```

链式运算：
```al
graph deep_net(x) {
  a = ops.relu(x)
  b = ops.matmul(a, x)
  c = ops.gelu(b)
  return c
}
```

#### 15.4.3 支持的运算（41 种）

| 运算 | 说明 |
|------|------|
| `ops.add` / `ops.sub` / `ops.mul` / `ops.div` | 逐元素算术运算 |
| `ops.matmul` / `ops.batch_matmul` | 矩阵乘法（含批量） |
| `ops.neg` / `ops.square` | 取反 / 平方 |
| `ops.relu` / `ops.gelu` / `ops.silu` / `ops.sigmoid` | 激活函数 |
| `ops.norm` / `ops.rmsnorm` / `ops.add_rmsnorm` | 归一化（含融合运算） |
| `ops.softmax` | Softmax |
| `ops.cast` | 类型转换 |
| `ops.concat` / `ops.split_with_size` | 拼接 / 分割 |
| `ops.reshape` / `ops.reshape_ext` / `ops.expand_dims` / `ops.tile` / `ops.transpose` | 形状操作 |
| `ops.gather` | 元素收集 |
| `ops.reduce_mean` / `ops.cumsum_ext` | 归约 / 累加和 |
| `ops.rsqrt` | 平方根倒数 |
| `ops.not_equal` | 不等比较 |
| `ops.shape` / `ops.strided_slice` | 形状查询 / 步长切片 |
| `ops.apply_rotary_pos_emb` | 旋转位置编码 |
| `ops.reshape_and_cache` / `ops.update_state` / `ops.load` / `ops.depend` | KV 缓存与状态管理 |
| `ops.flash_attention_score` / `ops.paged_attention` | 注意力计算 |
| `ops.make_tuple` / `ops.tuple_getitem` | 元组操作 |
| `ops.return` | 图返回值 |

#### 15.4.4 嵌套图

> 未支持（编译期拒绝）：图定义嵌套图、以及在外层图中调用另一图，均报指导性编译错误（图执行器的嵌套上下文未接入，历史版本此形态直接崩溃）。修复前请将子图提升为顶层独立 `graph` 定义。

```al
# 当前版本不可用（编译期拒绝）：
# graph outer(x) {
#   graph inner(y) {
#     return y * 2
#   }
#   return inner(x)
# }

# 替代写法：内层图提升到顶层
graph inner(y) {
  return y * 2
}
graph outer(x) {
  return inner(x)
}
```

### 15.5 弱引用

弱引用让程序观察一个值而不阻止其回收。ALang 提供三种形态：`weakref()` 内置、四类弱容器、类体 `weak` 属性（见 §7.1.2）。三者共用同一注册表协议（见 §21.5）：目标被最后一个强引用释放时同步清除全部弱侧，此后所有弱读取得 void；驻留（interned）字符串永生，弱侧永不失效。

weakref(x)：对对象/字符串/bytes 建立弱引用；`wr.get()` 目标存活则返回目标本身（带正常引用语义），已死则返回 void。

```al
wr = weakref(obj)
o = wr.get()      # 存活：等价于 obj
obj = void        # 最后强引用消失
o = wr.get()      # void
```

弱容器：存储侧弱持有的 dict/set 变体，读写作与普通 dict/set 一致；死亡的弱侧条目在访问与 `len()` 时惰性清除，`iter()` 以存活条目快照迭代。

| 构造 | 弱侧 | 强侧 |
| --- | --- | --- |
| `WeakKeyDict()` | 键 | 值 |
| `WeakValueDict()` | 值 | 键 |
| `WeakDict()` | 键与值 | 无 |
| `WeakSet()` | 成员 | 无 |

```al
d = WeakValueDict()
d["cache"] = big     # 值弱持有
big = void           # 键 "cache" 仍被容器强持有
# 值死亡后条目随之失效：len() 与访问时清除
```

弱侧约束：`WeakKeyDict` 与 `WeakDict` 的键必须为对象（弱侧按对象身份匹配，传入标量抛 `TypeError`）；`WeakValueDict` 的值与 `WeakSet` 的成员接受标量，标量条目按永久强持有处理。弱容器不阻止其弱侧值的回收，因此适合缓存/观察者表等生命周期跟随外部强引用的结构；值的生命周期仍由容器外的强引用决定。

## 16. 标准库模块

标准库分两类：原生模块（C/C++ 编写的 `.so` 动态库，运行时经 `dlopen` 加载，随解释器一同安装）与内置源码模块（ALang 源码随库分发，见 16.18）。两者都用 `import` 导入，经 `模块名.函数()` 调用，有独立命名空间，这一点与内置函数（无需导入直接可用）不同。

原生模块清单：re、socket、http、math、array、fs、path、time、os、json、pty、sys、debug、signal、codec；源码模块：logging。

### 16.1 模块通用约定

以下约定适用于本节所有原生模块，除非在具体接口规格中另行说明。

异常分类体系

所有原生模块函数在错误时抛出对应异常子类（而非静默返回 `void`/`false`/`""`/空 list/`-1`）。完整异常层次见 §8.3。各模块接口规格中明确给出每个函数可能抛出的异常类型与触发条件。

类型过滤 catch 语法

用户可使用 `catch e : ExceptionType` 做类型过滤捕获（语义见 §8.1.5）。常见模式：

```al
import fs

try {
  content = fs.readFile("/etc/shadow")
} catch e : FileNotFoundError {
  # 仅捕获 FileNotFoundError（OSError 子类）
  <: "文件不存在: " + e.path
} catch e : PermissionError {
  # 仅捕获 PermissionError（OSError 子类）
  <: "权限不足: " + e.message
} catch e : OSError {
  # 兜底所有 OSError（FileNotFoundError/PermissionError 已被上面捕获）
  <: "其他 IO 错误: " + e.message
}
```

返回值约定例外

以下函数不遵循"错误必抛"规则：
- 布尔检查类（`fs.exists`、`fs.isDir`、`fs.isFile`、`fs.isLink`、`path.isAbsolute`、`pty.poll`）：返回 `bool`，不抛异常
- 显式查询类（`os.getEnv(name, default)`）：变量不存在时返回 `default`（默认 `void`），不抛异常
- 对端关闭语义类（`socket.tcpRecv` 对端关闭返回空字符串 `""`）

路径解析约定

fs 模块中接收路径参数的函数（除 `fs.realpath` 外）自动应用以下解析（由内部 `ResolvePath` 完成）：

1. 展开 `~` 与 `~user` 为 `$HOME`（POSIX）或 `$USERPROFILE`（Windows）
2. 词法归一化 `.` 与 `..` 段
3. 对存在的路径组件解析符号链接（`weakly_canonical`）；对不存在的路径组件仅词法归一化
4. 相对路径基于 `os.getCwd()` 解析为绝对路径

> 注意：`ResolvePath` 仅存在于 fs 模块。`fs.realpath` 不应用上述解析：它不展开 `~`（`fs.realpath("~/x")` 返 `"$cwd/~/x"`，用户须先调 `path.expandUser`），但解析符号链接与相对路径。`path` 模块除 `path.resolve` 外均为纯词法操作，不访问文件系统；`path.resolve` 需要获取当前工作目录（`os.getCwd()`），因此不是纯词法。

协程感知约定

阻塞型 I/O 函数的行为取决于调用上下文：

- 在 `co` 协程上下文中：自动让出协程，I/O 完成后恢复执行（不阻塞事件循环）
- 在主上下文（非 `co`）调用：同步阻塞，I/O 完成后直接返回

模式标注约定（下文各模块「函数总览」表的「模式」列统一使用；语义详解见 §14.7）：

| 标注 | 主协程（顶层代码） | `co` 协程中 |
|---|---|---|
| `双模式` | 协作式阻塞至完成（或超时抛错），期间事件循环照常运转 | 挂起让出，完成后自动恢复；其余协程照常调度 |
| `同步` | 同步阻塞执行至完成（不挂起、事件循环不运转，期间其余协程不调度） | 同步阻塞执行至完成，不让出（阻塞所在执行线程；并行运行时下仅阻塞该 worker） |

阻塞型函数清单（`双模式`）：
- `fs.readFile`、`fs.readBytes`、`fs.writeFile`、`fs.copyFile`
- `os.system`、`os.popen`、`os.popenBytes`、`os.sleep`
- `socket.dnsResolve`、`socket.tcpConnect`、`socket.tcpRecv`、`socket.udpRecvFrom`
- `http.get`/`post`/`put`/`delete`/`patch`/`head`/`options`（含 `http.post` 流式 chunkCb）
- `pty.read`、`pty.readBytes`
- `time.sleep`

同步操作（不让出协程，`同步`）：`fs.writeBytes`/`appendFile`/`removeFile`/`removeTree`/`copyTree`/`rename`/`mkDir`/`removeDir`/`listDir`/`scanDir`/`walk`/`exists`/`isDir`/`isFile`/`isLink`/`size`/`stat`/`realpath`/`chmod`/`touch`/`open`、`socket.tcpListen`/`tcpSend`/`tcpClose`/`udpBind`/`udpSendTo`/`udpClose`、`http.staticFile`（及 SSE 流句柄方法 `stream.write`/`stream.end`）、`pty.spawn`/`write`/`poll`/`pid`/`kill`/`close`/`setSize`/`getSize`、`os.getEnv`/`setEnv`/`unsetEnv`/`getCwd`/`chDir`/`uname`/`pid`/`ppid`/`getTermSize`/`isatty`/`consoleOwned`/`uid`/`gid`/`hostname`/`chmod`/`kill`、`time.time*`/`now`/`strftime`/`localTime`/`gmTime`/`clock`/`monotonic*`。

类型转换约定

所有模块函数严格类型检查：

- 参数类型不符一律抛 `TypeError`（已知例外：`http` 模块的超时参数（`timeout`/`connectTimeout`）传入非数值时静默使用默认值，不抛错）
- 参数数量不符一律抛 `TypeError`
- 数值参数允许 `int` 自动转 `float`，但 `bool` 不视作 `int`（`bool` 参数不能传给期望 `int` 的参数）
- 路径参数必须是 `str`，不接受 `bytes`
- 数值溢出不检测（如端口参数超出 int32 范围时被静默截断，不抛 `OverflowError`）

跨平台一致性

所有原生模块在 Linux/macOS/Windows 三平台行为一致；平台差异在接口规格中显式标注（如 `os.uid()` 仅 POSIX 支持，Windows 调用抛 `OSError`）。

接口规格格式说明

每个接口的详细规格按以下结构给出：

- 签名：`(param1: type, param2: type = default) -> ReturnType`
- 参数表：参数名、类型、是否必填、默认值、用途说明
- 返回值：类型与含义
- 异常表：触发的异常类型、触发条件、附加属性
- 边界情形：特殊输入的处理
- 用例：带注释的 `.al` 代码示例


内建原生模块：`gc`（§17.3）不经文件系统探测：`import gc` 由 VM 直接绑定内建实现（`sys.modules` 可见，加载面与普通原生模块一致）。

### 16.2 re 模块（正则表达式）

`re` 模块提供正则表达式支持。正则编译时启用 UTF 模式，模式与文本均按 Unicode 码点处理：`.` 匹配单个码点，所有偏移量（`m.start`/`m.end`/`m.span`）均为码点索引（非字节偏移）。注意：`\d`/`\w`/`\s` 等字符类默认仅匹配 ASCII：`\d` 不匹配阿拉伯-印度数字、`\w` 不匹配 CJK 等非 ASCII 文字；如需 Unicode 字符类语义需显式用字符类表达。

导入方式：
```al
import re
```

##### 标志常量

| 常量 | 别名 | 值 | 说明 |
|---|---|---|---|
| `re.I` | `re.IGNORECASE` | 1 | 忽略大小写 |
| `re.M` | `re.MULTILINE` | 2 | `^`/`$` 匹配行首尾 |
| `re.S` | `re.DOTALL` | 4 | `.` 匹配换行 |
| `re.A` | `re.ASCII` | 8 | ASCII 模式（no-op，ASCII 是默认） |
| `re.X` | `re.VERBOSE` | 16 | 允许模式中空白与 `#` 注释 |

标志通过加法组合：`re.I + re.M + re.S`（或按位或 `re.I | re.M | re.S`）。

##### 模块级函数总览

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `re.match(pattern, text[, flags])` | `(str, str[, int]) -> Match\|void` | 从字符串开头锚定匹配；成功返 Match 对象，无匹配返 `void` |
| `re.fullMatch(pattern, text[, flags])` | `(str, str[, int]) -> Match\|void` | 匹配整个字符串；成功返 Match 对象，无匹配返 `void` |
| `re.search(pattern, text[, flags])` | `(str, str[, int]) -> Match\|void` | 在字符串任意位置搜索首个匹配；成功返 Match 对象，无匹配返 `void` |
| `re.findAll(pattern, text[, flags])` | `(str, str[, int]) -> list` | 返回所有匹配：无捕获组时为 `list[str]`，有捕获组时为 `list[list[str]]` |
| `re.findIter(pattern, text[, flags])` | `(str, str[, int]) -> iterator` | 返回 Match 迭代器，每次 yield 一个 Match 对象；无匹配立即结束 |
| `re.sub(pattern, repl, text[, flags])` | `(str, str, str[, int]) -> str` | 全局替换匹配项（repl 支持 `$1` 反向引用）；返替换后的 str，无匹配返原 text |
| `re.subn(pattern, repl, text[, flags])` | `(str, str, str[, int]) -> [str, int]` | 同 `sub`，但返回 `[替换后字符串, 替换次数]` |
| `re.split(pattern, text[, flags])` | `(str, str[, int]) -> list` | 按模式分割文本为 `list[str]`；捕获组包含在结果中 |
| `re.compile(pattern[, flags])` | `(str[, int]) -> RegexObject` | 预编译模式为 RegexObject（flags 保留），供多次匹配复用；编译失败抛 `RegexError` |
| `re.escape(string)` | `(str) -> str` | 转义字符串中所有正则特殊字符，使其可安全用作字面模式 |
| `re.purge()` | `() -> void` | 清空正则编译缓存（释放内存） |

---

##### `re.match(pattern, text[, flags])` / `re.fullMatch` / `re.search`

签名：
- `re.match(pattern: str, text: str, flags: int = 0) -> Match | void` — 锚定在字符串开头
- `re.fullMatch(pattern: str, text: str, flags: int = 0) -> Match | void` — 匹配整个字符串
- `re.search(pattern: str, text: str, flags: int = 0) -> Match | void` — 搜索任意位置

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `pattern` | str | 是 | — | 正则模式 |
| `text` | str | 是 | — | 待匹配文本 |
| `flags` | int | 否 | `0` | 标志组合（见标志常量表） |

返回值：
- 匹配成功：`Match` 对象（方法表见本节下方"Match 对象"小节）
- 无匹配：`void`

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `RegexError` | 模式编译失败（如 `(unclosed`） | `.position` `.pattern` `.errorCode` |

行为：
- 模式编译失败抛 `RegexError`
- `re.match("", "hello")` 返 Match 对象，`m.group()` 返 `""`
- 类型错误抛 `TypeError`

用例：
```al
import re

# 用例 1：基础匹配
m = re.match("hello", "hello world")
if m != void {
  <: m.group()          # "hello"
}

# 用例 2：fullMatch 整串匹配
m = re.fullMatch("hello", "hello world")  # void（未匹配整串）
m = re.fullMatch("hello", "hello")         # Match

# 用例 3：search 任意位置
m = re.search("world", "hello world")
<: m.group()            # "world"

# 用例 4：flags 生效
m = re.search("hello", "HELLO WORLD", re.I)  # Match（忽略大小写）

# 用例 5：编译错误抛 RegexError
try {
  re.match("(unclosed", "text")
} catch e : RegexError {
  <: "模式错误位置 " + str(e.position) + ": " + e.message
}
```

##### `re.findAll(pattern, text[, flags])` / `re.findIter`

签名：
- `re.findAll(pattern: str, text: str, flags: int = 0) -> list` — 返回所有匹配字符串列表
- `re.findIter(pattern: str, text: str, flags: int = 0) -> iterator` — 返回 Match 迭代器

返回值：
- `findAll` 无捕获组：`list[str]`（每项为全匹配字符串）
- `findAll` 有捕获组：`list[list[str]]`（每项为组列表）
- `findIter`：迭代器，每次 yield 一个 `Match` 对象

异常：同 `re.match`

边界情形：
- 零长度匹配：自增偏移避免无限循环
- 无匹配：`findAll` 返 `[]`；`findIter` 立即结束

用例：
```al
import re

# findAll 无组
<: re.findAll("\\d+", "a1b2c3")  # ["1", "2", "3"]

# findAll 有组
<: re.findAll("(\\w+)=(\\d+)", "a=1 b=2")
# [["a", "1"], ["b", "2"]]

# findAll 中未匹配的可选组返回空字符串（区别于 m.group(2) 返回 void）
<: re.findAll("(a)(b)?(c)", "ac")
# [["a", "", "c"]]

# findIter 迭代
for m : re.findIter("\\d+", "a1b2c3") {
  <: m.group()  # "1", "2", "3"
}
```

##### `re.sub(pattern, repl, text[, flags])` / `re.subn`

签名：
- `re.sub(pattern: str, replacement: str, text: str, flags: int = 0) -> str` — 全局替换
- `re.subn(pattern: str, replacement: str, text: str, flags: int = 0) -> [str, int]` — 返回 `[结果, 替换次数]`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `pattern` | str | 是 | — | 正则模式 |
| `replacement` | str | 是 | — | 替换字符串（支持 `$1`/`$2` 反向引用） |
| `text` | str | 是 | — | 输入文本 |
| `flags` | int | 否 | `0` | 标志组合 |

返回值：
- `sub`：替换后的 `str`；无匹配返原 `text`
- `subn`：`[str, int]` 列表（替换后字符串 + 替换次数）

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `RegexError` | 模式编译失败；替换字符串含非法反向引用（如 `(\9)` 无对应组） | `.position`（编译错为码点偏移，替换错为 `-1`） `.pattern` `.errorCode` |

行为：
- `flags` 参数生效（按标志组合解释模式与替换）
- 模式编译失败抛 `RegexError`
- 输出缓冲按需增长（两遍替换）：替换结果超出输入尺寸任意倍数都不会截断
- 替换过程错误（非法反向引用等）抛 `RegexError`，不静默返回原文

反向引用：`replacement` 支持 `$1`/`$2`/... 引用捕获组。

用例：
```al
import re

# 用例 1：基础替换
<: re.sub("world", "earth", "hello world")  # "hello earth"

# 用例 2：反向引用
<: re.sub("(\\w+)", "[$1]", "a b c")  # "[a] [b] [c]"

# 用例 3：flags 生效
<: re.sub("hello", "hi", "Hello HELLO hello", re.I)  # "hi hi hi" (3 replacements)

# 用例 4：subn 返回替换次数
result = re.subn("\\d", "X", "a1b2c3")
<: result[0]           # "aXbXcX"
<: result[1]           # 3
```

##### `re.split(pattern, text[, flags])`

签名：`(pattern: str, text: str, flags: int = 0) -> list`

返回值：`list[str]` — 分割后的片段列表

行为：按模式分割文本；捕获组包含在结果中；未匹配组跳过。末尾分隔符产生空字符串元素（如 `re.split(",", ",a,b,")` 返 `["", "a", "b", ""]`）；空模式按字符分割（如 `re.split("", "abc")` 返 `["", "a", "b", "c", ""]`）。

异常：同 `re.match`

用例：
```al
import re

<: re.split("\\s+", "a b   c")         # ["a", "b", "c"]
<: re.split("(,)", "a,b,c")            # ["a", ",", "b", ",", "c"] (含捕获组)
<: re.split("x", "axbxc")              # ["a", "b", "c"]
<: re.split("x", "abc")                # ["abc"] (无匹配)
```

##### `re.compile(pattern[, flags])`

签名：`(pattern: str, flags: int = 0) -> RegexObject`

返回值：`RegexObject` 对象，含与模块级对应的方法

行为：
- flags 保留到 RegexObject，`re.compile("hello", re.I).match("HELLO")` 正确返 Match
- 编译失败抛 `RegexError`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `RegexError` | 模式编译失败 |

用例：
```al
import re

r = re.compile("world", re.I)  # flags 保留
m = r.search("HELLO WORLD")
<: m.group()                   # "WORLD" (case-insensitive)

<: r.pattern                   # "world"
<: r.flags                     # 1 (re.I)
```

##### `re.escape(string)`

签名：`(string: str) -> str`

返回值：转义字符串中所有非字母数字字符（`[A-Za-z0-9_]` 之外全部加反斜杠），结果可安全用作字面模式

用例：
```al
import re

literal = re.escape("a.b*c+d")
<: literal  # "a\\.b\\*c\\+d"

# 用转义串作为字面模式
parts = re.split(re.escape("."), "file.txt.tar.gz")
<: parts  # ["file", "txt", "tar", "gz"]
```

##### `re.purge()`

签名：`() -> void`

行为：清空正则编译缓存（释放内存）

---

##### Match 对象方法

`re.match`/`fullMatch`/`search`/`findIter` 返回的 Match 对象支持以下方法：

| 方法 | 签名 |
| --- | --- |
| `m.group([idx])` | `([int=0]) -> str\|void` |
| `m.groups(default)` | `([any=void]) -> list` |
| `m.start([idx])` | `([int=0]) -> int` |
| `m.end([idx])` | `([int=0]) -> int` |
| `m.span([idx])` | `([int=0]) -> [int, int]` |
| `m.groupDict()` | `() -> dict` |
| `m.re` | `RegexObject`（仅当该 Match 来自 `re.compile()` 对象；模块级 `re.match(...)` 等直接调用的 Match 无此属性） |
| `m.string` | `str` |

##### `m.group([idx=0])`

签名：`(idx: int = 0) -> str | void`

参数：`idx` 捕获组编号，默认 `0`（全匹配）

返回值：
- 匹配的组：`str`
- 空匹配（零长度）：`""`
- 未匹配的可选组：`void`

用例：
```al
import re

m = re.match("hello", "hello world")
<: m.group()            # "hello"
<: m.group(0)           # "hello"

# 空模式匹配
m = re.match("", "abc")
<: m.group()            # ""

# 可选未匹配组返 void
m = re.search("(a)(b)?(c)", "ac")
<: m.group(1)           # "a"
<: m.group(2)           # void (optional unmatched)
<: m.group(3)           # "c"
```

##### `m.groups(default=void)`

签名：`(default: any = void) -> list`

返回值：所有捕获组列表（不含 group 0），未匹配组返 `void`

用例：
```al
import re
m = re.search("(a)(b)?(c)", "ac")
<: m.groups()           # ["a", void, "c"]
<: m.groups("default")  # ["a", "default", "c"] (使用 default 替换 void)
```

##### `m.start([idx])` / `m.end([idx])` / `m.span([idx])`

签名：
- `m.start(idx: int = 0) -> int` — 起始码点偏移
- `m.end(idx: int = 0) -> int` — 结束码点偏移
- `m.span(idx: int = 0) -> [int, int]` — `[start, end]`

返回值：码点索引（非字节偏移）；未匹配组返 `-1`/`[-1, -1]`

##### `m.groupDict()` / `m.re` / `m.string`

签名：
- `m.groupDict() -> dict` — 命名组字典（暂用数字键）
- `m.re` 属性 — 返回编译此 Match 的 RegexObject（仅 `re.compile()` 对象产生的 Match 具有；模块级函数直接调用的 Match 无此属性）
- `m.string` 属性 — 返回被匹配的原字符串

---

##### RegexObject 方法

`re.compile()` 返回的 RegexObject 支持与模块级函数对应的方法：

| 方法 | 签名 | 说明 |
|---|---|---|
| `r.match(text)` | `(str) -> Match\|void` | 同 `re.match(r.pattern, text, r.flags)` |
| `r.fullMatch(text)` | `(str) -> Match\|void` | 同 `re.fullMatch(...)` |
| `r.search(text)` | `(str) -> Match\|void` | 同 `re.search(...)` |
| `r.findAll(text)` | `(str) -> list` | 同 `re.findAll(...)` |
| `r.findIter(text)` | `(str) -> iterator` | 同 `re.findIter(...)` |
| `r.sub(replacement, text)` | `(str, str) -> str` | **注意参数顺序**：先 replacement 后 text |
| `r.split(text)` | `(str) -> list` | 同 `re.split(...)` |
| `r.pattern` | 属性 | 模式字符串 |
| `r.flags` | 属性 | 编译时 flags |

用例：
```al
import re

r = re.compile("(\\w+)@(\\w+)", re.I)
m = r.search("USER@EXAMPLE")
<: m.group(1)           # "USER"
<: m.group(2)           # "EXAMPLE"

<: r.sub("[$1]", "a@b c@d")  # "[a] [c]"
<: r.split(",")               # 按模式分割
<: r.pattern                  # "(\\w+)@(\\w+)"
<: r.flags                    # 1 (re.I)
```

### 16.3 socket 模块（TCP/UDP/DNS）

`socket` 模块提供跨平台的协程异步 I/O 功能（Linux/macOS/Windows），底层使用 `lang::EventLoop`（epoll/kqueue/WSAPoll）。所有阻塞型 I/O 操作通过 `WatchFd`/`CoroBlock` 机制实现非阻塞。客户端函数（`dnsResolve`/`tcpConnect`/`tcpRecv`/`tcpRecvBytes`/`tcpAccept`/`udpRecvFrom`）为双模式：主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛错），`co` 中调用时挂起该协程、完成后自动恢复；`tcpListen`/`tcpSend`/`tcpClose`/`udpBind`/`udpSendTo`/`udpClose` 为同步函数，可在任意上下文调用。

导入方式：
```al
import socket
```

##### 函数总览

| 函数 | 签名 | 模式 | 说明 |
| --- | --- | --- | --- |
| `socket.dnsResolve(host)` | `(str) -> str` | 双模式 | 将主机名解析为 IPv4 点分十进制字符串；IPv4 字面值直接返回 |
| `socket.tcpListen(host, port[, manual])` | `(str, int[, bool]) -> obj` | 同步 | 创建 TCP 监听套接字（非阻塞，注册事件循环），返监听句柄对象；`manual=true` 关闭内置回显，连接等待 `tcpAccept` |
| `socket.tcpAccept(listener[, timeout])` | `(obj[, num]) -> obj` | 双模式 | 从 `manual=true` 监听句柄接受一个连接（可设超时），返连接对象（与 `tcpConnect` 返回值同构）；对端连接先到时从待接队列立即取回 |
| `socket.tcpConnect(host, port[, timeout])` | `(str, int[, num]) -> obj` | 双模式 | 建立 TCP 连接（可设超时），返连接对象供后续收发使用 |
| `socket.tcpSend(conn, data)` | `(obj, str|bytes) -> int` | 同步 | 通过连接发送数据，返实际发送字节数（部分发送/缓冲满返实际值或 0，不抛错）；str/bytes 均按长度发送（含 NUL） |
| `socket.tcpRecv(conn[, timeout])` | `(obj[, num]) -> str` | 双模式 | 从连接接收数据（单次最多 4096 字节的部分读）；对端关闭返 `""` |
| `socket.tcpRecvBytes(conn[, maxBytes][, timeout])` | `(obj[, int][, num]) -> bytes` | 双模式 | 字节保真接收（单次最多 maxBytes 字节，默认 4096，上限 1MB）；对端关闭返空 bytes |
| `socket.tcpClose(conn)` | `(obj) -> void` | 同步 | 关闭连接并释放资源；对已关闭连接重复关闭为幂等空操作 |
| `socket.udpBind(host, port)` | `(str, int) -> obj` | 同步 | 创建并绑定 UDP 套接字，返套接字句柄对象 |
| `socket.udpSendTo(handle, data, host, port)` | `(obj, str, str, int) -> int` | 同步 | 向指定地址发送 UDP 数据报，返实际发送字节数 |
| `socket.udpRecvFrom(handle[, timeout])` | `(obj[, num]) -> dict` | 双模式 | 接收 UDP 数据报，返 `{data, host, port}` 字典（含发送方地址） |
| `socket.udpClose(handle)` | `(obj) -> void` | 同步 | 关闭 UDP 套接字（或 `tcpListen` 监听句柄）并释放资源；重复关闭为幂等空操作，关闭后使用句柄抛类型化错误 |

##### 句柄生命周期（原生资源与 GC）

`tcpListen`/`udpBind` 返回的句柄是 GC 可追踪的容器对象（`type(h).name == "dict"`），内部以 `__ctx__` 属性持有原生 `SocketContext`（不可直接访问），与 `tcpConnect` 返回的连接对象同构。句柄不是裸 `ptr`，原生资源始终挂在 GC 对象上，由以下三条路径保证释放：

1. 显式关闭：`udpClose(handle)` 立即 `UnwatchFd` + 关闭 fd + 释放原生上下文，并清除容器内部的 `__ctx__`、置 `__closed__` 标记。重复关闭为幂等空操作（不抛错）。
2. UDP 句柄的 GC 回收：`udpBind` 句柄注册了 `__finalize`：句柄对象失去最后引用后被 GC 回收时，经 `__finalize` 自动关闭 fd 并释放资源（句柄是操作套接字的唯一入口，句柄不可达即资源可释放）。
3. 退出扫除：进程/VM 关停（含 `exit()` 异常退出路径）时，仍存活（或已丢弃但未关闭）的句柄经终化扫除统一释放：UDP 句柄经 `__finalize`，`tcpListen` 监听句柄经模块级注册表扫除。持有句柄至退出不泄漏（fd 关闭、原生内存释放）。

监听句柄的 fire-and-forget 契约：`tcpListen` 句柄没有 GC finalizer（关闭不与回收挂钩），SPEC 允许以裸表达式创建监听后丢弃句柄，监听器在后台持续工作（内置回显服务）。为此监听容器被登记在 socket 模块命名空间的内部注册表中（保持 GC 可达，永不中途回收），其释放只发生在「显式 `udpClose`」或「VM 关停扫除」两个时机。

关闭后使用：对已关闭句柄调用 `udpSendTo` 抛 `OSError`、调用 `udpRecvFrom` 抛 `TypeError`（不再是裸 ptr 时代的未定义行为）。将非句柄对象（普通 dict、int 等）传入 `udpSendTo`/`udpRecvFrom`/`udpClose` 抛 `TypeError`。

---

##### `socket.dnsResolve(host)`

签名：`(host: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `host` | str | 是 | 主机名或 IPv4 字面值 |

返回值：`str` — IPv4 点分十进制字符串

协程要求：双模式。主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛出）；`co` 中调用时挂起该协程、完成后自动恢复，期间其余协程照常调度

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `DnsError` | DNS 解析失败（host 不存在或无 A 记录） | — |

边界情形：
- IPv4 字面输入（如 `"127.0.0.1"`）：直接返回原值，不走 DNS 查询
- IPv6 主机名：不支持（仅 AF_INET），抛 `DnsError`
- 空字符串 host：抛 `DnsError`

用例：
```al
import socket

# 协程内 DNS 解析
function ResolveHost(name) {
  ip = socket.dnsResolve(name)
  return ip
}

c = co ResolveHost("example.com")
<: c.result  # "93.184.216.34" (示例)

# DNS 失败抛异常
function BadResolve() {
  try {
    return socket.dnsResolve("nonexistent.invalid")
  } catch e : DnsError {
    return "DNS 失败"
  }
}

c = co BadResolve()
<: c.result  # "DNS 失败"
```

##### `socket.tcpListen(host, port[, manual])`

签名：`(host: str, port: int, manual: bool = false) -> obj`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `host` | str | 是 | 绑定地址（如 `"0.0.0.0"`/`"127.0.0.1"`）；解析失败回退 `INADDR_ANY` |
| `port` | int | 是 | TCP 端口（1-65535） |
| `manual` | bool | 否 | `true` 关闭内置回显服务，改为手动 accept 模式（连接排队等待 `tcpAccept`）；缺省 `false` |

返回值：`obj` — 监听句柄容器对象（内部持有原生监听套接字；`type(h).name == "dict"`）。关闭监听使用 `socket.udpClose(handle)`。句柄无 GC finalizer：丢弃句柄不影响监听（fire-and-forget，见「句柄生命周期」）；显式关闭或 VM 关停扫除时释放。

协程要求：同步函数，可在主上下文调用

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `OSError` | `bind` 失败（端口已占用） | EADDRINUSE |
| `OSError` | `listen` 失败 | — |
| `OSError` | 事件循环注册监听 fd 失败 | — |
| `PermissionError` | `bind` 到特权端口（<1024）且无权限 | EACCES |

行为：
- 设置 `SO_REUSEADDR`，允许快速重绑定
- 套接字设为非阻塞，注册到事件循环 `LANG_EVENT_READ`
- 回显服务（缺省）：接受的客户端连接会原样回显收到的数据（内置，无法覆盖）
- 手动 accept 模式（`manual=true`）：不启动回显；接受的连接进入容量 16 的待接队列等待 `tcpAccept`，队列溢出的连接被关闭（拒绝）。手动模式下必须用 `tcpAccept` 取连接；在回显句柄上调用 `tcpAccept` 抛 `TypeError`
- 监听容器登记进模块级注册表（GC 可达），保证「创建后丢弃句柄」的监听器持续工作；fd 与原生上下文由显式 `udpClose` 或退出扫除释放。手动监听器被关闭时，待接队列中的连接一并关闭
- 接受的连接（两种模式）均默认开启 `TCP_NODELAY`（禁用 Nagle，避免请求-响应模式与延迟 ACK 交互产生数十毫秒级停顿）

平台差异：Windows 的 `SO_REUSEADDR` 允许对同一端口重复绑定（语义较 POSIX 宽松），因此 `EADDRINUSE` 的 `OSError` 保证仅在 Linux/macOS 上成立；Windows 上端口被其它进程占用时可能成功返回，须以实际行为为准。

用例：
```al
import socket

# 形态一：持有句柄，用后显式关闭（推荐）
srv = socket.tcpListen("127.0.0.1", 8080)
# ... 接受连接并回显 ...
socket.udpClose(srv)   # 关闭监听；重复关闭为幂等空操作
socket.udpClose(srv)   # 幂等 no-op，不抛错

# 形态二：fire-and-forget——裸表达式创建后丢弃句柄，监听持续工作
socket.tcpListen("127.0.0.1", 8081)
# 即使此后 GC 多轮回收，8081 仍在监听并回显；进程退出时由退出扫除释放

# 形态三：手动 accept——自定义协议服务器的监听侧
srv2 = socket.tcpListen("127.0.0.1", 8082, manual=true)
conn = socket.tcpAccept(srv2, 10)   # 阻塞等待或从待接队列取回（见下节）
socket.udpClose(srv2)
```

##### `socket.tcpAccept(listener[, timeout])`

签名：`(listener: obj, timeout: num = void) -> obj`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `listener` | obj | 是 | `tcpListen(host, port, manual=true)` 返回的监听句柄；回显句柄不接受 accept |
| `timeout` | num | 否 | 超时秒数（支持小数）；缺省 `void` 表示无限等待 |

返回值：`obj` — 连接对象（与 `socket.tcpConnect` 返回值同构，供 `tcpSend`/`tcpRecv`/`tcpClose` 使用）

协程要求：双模式。主协程调用时协作式阻塞至有连接（或超时抛错）；`co` 中调用时挂起该协程，连接到达/超时/监听关闭时自动恢复

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（§16.1 通用约定）；`listener` 不是 `tcpListen` 句柄；句柄是回显监听（未开 `manual`） |
| `TimeoutError` | 超时窗口内无连接（携带 `.timeoutSec` 扩展属性） |
| `ConnectionError` | 监听句柄已关闭；等待期间监听被 `udpClose` 关闭 |

行为：
- 先从待接队列取回先到的连接（不丢失：客户端在 `tcpAccept` 调用前连接，连接进入队列等待取回）；队列空则挂起等待
- 超时返回失败后监听器继续工作：窗口期内到达的连接仍进入待接队列，下一次 `tcpAccept` 立即取回
- 等待期间监听被 `udpClose`：挂起的 accept 被唤醒并抛 `ConnectionError`
- 接受的连接默认开启 `TCP_NODELAY`（同 `tcpConnect`）
- 对已关闭的监听句柄调用抛 `ConnectionError`（与 `udpClose` 幂等关闭语义衔接）

用例：
```al
import socket
import time

srv = socket.tcpListen("127.0.0.1", 9000, manual=true)

# 主协程直接阻塞等待（双模式）
conn = socket.tcpAccept(srv, 10)          # 10 秒超时
data = socket.tcpRecv(conn, 5)
socket.tcpSend(conn, "reply")
socket.tcpClose(conn)

# 连接先到不丢：客户端先连、服务端后 accept
function Client() {
    c = socket.tcpConnect("127.0.0.1", 9000)
    socket.tcpSend(c, "early")
    socket.tcpRecv(c, 5)
    socket.tcpClose(c)
}
cl = co Client()
time.sleep(0.2)                # 客户端连接已进入待接队列
conn2 = socket.tcpAccept(srv)  # 立即从队列取回，不挂起
socket.tcpRecv(conn2, 5)
socket.tcpSend(conn2, "ok")
socket.tcpClose(conn2)
cl.result

socket.udpClose(srv)
```

##### `socket.tcpConnect(host, port[, timeout])`

签名：`(host: str, port: int, timeout: num = void) -> obj`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `host` | str | 是 | — | 远端主机名或 IPv4 |
| `port` | int | 是 | — | 远端端口 |
| `timeout` | num | 否 | `void`（系统默认） | 连接超时秒数 |

返回值：`obj` — 连接对象（含 `__ctx__` 内部指针，不可直接访问；通过 `socket.tcpSend`/`tcpRecv` 等使用）

协程要求：双模式。主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛出）；`co` 中调用时挂起该协程、完成后自动恢复，期间其余协程照常调度

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `DnsError` | 主机名解析失败 | — |
| `ConnectionRefusedError` | 连接被拒绝 | `.peerHost` `.peerPort` |
| `TimeoutError` | 连接超时 | `.timeoutSec` |
| `OSError` | 其他系统错误 | — |

用例：
```al
import socket

function HttpGet(host, port, path) {
  conn = socket.tcpConnect(host, port, timeout=10)
  data = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\n\r\n"
  socket.tcpSend(conn, data)
  response = socket.tcpRecv(conn)
  socket.tcpClose(conn)
  return response
}

c = co HttpGet("example.com", 80, "/")
<: c.result

# 错误处理
function SafeConnect(host, port) {
  try {
    return socket.tcpConnect(host, port)
  } catch e : ConnectionRefusedError {
    return "连接被拒绝"
  } catch e : TimeoutError {
    return "连接超时"
  } catch e : DnsError {
    return "DNS 失败"
  }
}
```

##### `socket.tcpSend(conn, data)`

签名：`(conn: obj, data: str|bytes) -> int`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `conn` | obj | 是 | `tcpConnect`/`tcpAccept` 返回的连接对象 |
| `data` | str\|bytes | 是 | 待发送数据；`str` 按 C 字符串长度发送，`bytes` 按长度发送（原始字节含 `\0` 完整上送） |

返回值：`int` — 实际发送字节数

协程要求：同步函数

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（含 `data` 非 str） |
| `BrokenPipeError` | 对端已关闭连接；或对 `tcpClose` 后的连接对象发送 |
| `OSError` | 其他发送错误（附 `.errno`） |

边界情形：
- 空数据（空字符串或空 bytes）：返 `0`
- `bytes` 数据按长度发送，`\0` 字节不截断（与 `tcpRecvBytes` 配对实现二进制协议）
- 部分发送：返实际字节数（不抛异常，调用方需重试剩余部分）
- 非阻塞发送缓冲已满：返 `0`（本次发送 0 字节，调用方重试）
- 类型错误抛 `TypeError`

##### `socket.tcpRecv(conn[, timeout])`

签名：`(conn: obj, timeout: num = void) -> str`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `conn` | obj | 是 | — | 连接对象 |
| `timeout` | num | 否 | `void`（无限等待） | 接收超时秒数 |

返回值：`str`
- 数据到达：返回接收到的字符串（每次最多 4096 字节，部分读，调用方需循环）
- 对端正常关闭：返 `""`（空字符串）
- 已 `tcpClose` 后再调用：返 `void`（幂等，不报错；`""` 仅表示对端关闭）

协程要求：双模式。主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛出）；`co` 中调用时挂起该协程、完成后自动恢复，期间其余协程照常调度

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `TimeoutError` | `timeout` 设置且超时 | `.timeoutSec` |
| `ConnectionResetError` | 连接被对端重置 | — |
| `OSError` | 其他接收错误 | — |

用例：
```al
import socket

# 完整接收循环
function RecvAll(conn) {
  result = ""
  while true {
  chunk = socket.tcpRecv(conn, timeout=5)
    if chunk == "" {
      break  # 对端关闭
    }
    result = result + chunk
  }
  return result
}
```

##### `socket.tcpRecvBytes(conn[, maxBytes][, timeout])`

签名：`(conn: obj, maxBytes: int = 4096, timeout: num = void) -> bytes`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `conn` | obj | 是 | — | 连接对象（`tcpConnect`/`tcpAccept` 返回） |
| `maxBytes` | int | 否 | `4096` | 单次读取上限（1 ≤ maxBytes ≤ 1048576）；更大传输需循环调用 |
| `timeout` | num | 否 | `void`（无限等待） | 接收超时秒数 |

返回值：`bytes`
- 数据到达：返回接收到的字节序列（部分读，取当前已到达字节，最多 `maxBytes`；调用方循环）
- 对端正常关闭：返空 bytes（`len == 0`）
- 已 `tcpClose` 后再调用：返 `void`（幂等，不报错；空 bytes 仅表示对端关闭）

协程要求：双模式。主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛出）；`co` 中调用时挂起该协程、完成后自动恢复，期间其余协程照常调度

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配；`maxBytes` 越界（[1, 1048576] 之外） | — |
| `TimeoutError` | `timeout` 设置且超时 | `.timeoutSec` |
| `ConnectionResetError` | 连接被对端重置 | — |
| `OSError` | 其他接收错误 | — |

行为：
- 字节保真：载荷按原始字节交付（bytes 类型），`\0` 与非 UTF-8 字节均不改动，二进制协议（如带长度字段的帧、掩码键）可直接解析
- 单次调用读取当前已到达的字节（POSIX `recv` 语义），不等待凑满 `maxBytes`
- 与 `socket.tcpSend(c, bytes)` 配对使用时，`\0` 字节全程保真往返

用例：
```al
import socket

srv = socket.tcpListen("127.0.0.1", 9000, manual=true)
conn = socket.tcpAccept(srv, 10)

# 二进制帧头（长度字段含 \0 字节）按原始字节读取
header = socket.tcpRecvBytes(conn, 8, 5)
payloadLen = header[0]          # bytes 下标返回 int（0-255）

# 大传输循环（单次上限 1MB）
total = b""
while true {
  chunk = socket.tcpRecvBytes(conn, 1048576, 5)
  if chunk.len == 0 {
    break
  }
  total = total + chunk
}

socket.tcpClose(conn)
socket.udpClose(srv)
```

##### `socket.tcpClose(conn)`

签名：`(conn: obj) -> void`

行为：关闭连接 fd，释放 `SocketContext`，清除 `conn.__ctx__`。对已关闭的连接重复关闭为幂等空操作。

协程要求：同步函数

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（§16.1 通用约定）；或 `conn` 不是 `tcpConnect` 返回的连接对象（如普通 dict；连接对象关闭后内部标记 `__closed__`，重复关闭走幂等路径） |

##### `socket.udpBind(host, port)`

签名：`(host: str, port: int) -> obj`

返回值：`obj` — UDP 套接字句柄容器对象（`type(h).name == "dict"`）。句柄注册了 `__finalize`：句柄被 GC 回收时自动关闭 fd 并释放资源（见「句柄生命周期」）。

协程要求：同步函数

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `OSError` | `bind` 失败（端口占用） | EADDRINUSE |
| `PermissionError` | `bind` 到特权端口且无权限 | EACCES |

用例：
```al
import socket

u = socket.udpBind("127.0.0.1", 9000)
r = socket.udpSendTo(u, "hi", "127.0.0.1", 9000)   # 自发自收
pkt = socket.udpRecvFrom(u, 2.0)                    # {data, host, port}
socket.udpClose(u)                                  # 显式关闭；重复关闭幂等
```

##### `socket.udpSendTo(handle, data, host, port)`

签名：`(handle: obj, data: str, host: str, port: int) -> int`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `handle` | obj | 是 | `udpBind` 返回的句柄容器对象 |

返回值：`int` — 实际发送字节数

协程要求：同步函数

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配（§16.1 通用约定）；或 `handle` 不是 `udpBind` 返回的句柄对象（如普通 dict） | — |
| `DnsError` | `host` 解析失败 | — |
| `OSError` | 发送失败；或对已 `udpClose` 的句柄发送 | `.errno`（发送失败时） |

##### `socket.udpRecvFrom(handle[, timeout])`

签名：`(handle: obj, timeout: num = void) -> dict`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `handle` | obj | 是 | — | `udpBind` 返回的句柄容器对象 |
| `timeout` | num | 否 | `void`（无限等待） | 超时秒数 |

返回值：`dict` — 含以下字段：

| 字段 | 类型 | 说明 |
|---|---|---|
| `data` | str | 接收到的数据报 |
| `host` | str | 发送方 IPv4 |
| `port` | int | 发送方端口 |

协程要求：双模式。主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛出）；`co` 中调用时挂起该协程、完成后自动恢复，期间其余协程照常调度

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配；或 `handle` 不是有效的 UDP 句柄（非句柄对象，或已 `udpClose`） | — |
| `TimeoutError` | `timeout` 设置且超时 | `.timeoutSec` |
| `OSError` | 接收失败（附 `.errno`） | — |

行为：
- 返回 `dict {data, host, port}`（占用 `data` 字段及发送方 `host`/`port`）
- 支持 `timeout` 参数；`timeout` 缺省为 `void`（无限等待）
- 套接字句柄长生命周期：两次 `udpRecvFrom` 之间到达的数据报停留在套接字缓冲区，下次调用读取

##### `socket.udpClose(handle)`

签名：`(handle: obj) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `handle` | obj | 是 | `udpBind` 返回的 UDP 句柄，或 `tcpListen` 返回的监听句柄 |

行为：关闭 UDP 套接字（或 `tcpListen` 返回的监听句柄）并释放原生资源（事件循环反注册 + 关闭 fd + 释放内部上下文），同时取消该句柄上挂起的接收超时定时器。句柄容器在关闭后失效：重复关闭为幂等空操作（不抛错）；对已关闭句柄的后续 `udpSendTo`/`udpRecvFrom` 调用抛类型化错误（见各函数异常表）。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（§16.1 通用约定）；或 `handle` 不是 `udpBind`/`tcpListen` 返回的句柄对象 |

用例：
```al
import socket

u = socket.udpBind("127.0.0.1", 9001)
socket.udpClose(u)
socket.udpClose(u)      # 幂等 no-op

srv = socket.tcpListen("127.0.0.1", 9002)
socket.udpClose(srv)    # 监听句柄同样用 udpClose 关闭
socket.udpClose(srv)    # 幂等 no-op

socket.udpClose(42)     # TypeError：非句柄对象
```

### 16.4 http 模块（HTTP 客户端/服务器）

`http` 模块提供 HTTP 客户端和服务器功能，使用 `lang::EventLoop` 驱动事件循环。`http://` 与 `https://` URL 均透明支持（内建 TLS）。TLS 证书校验默认开启：`https://` 请求验证服务器证书链与主机名（信任库默认取系统 CA）；校验失败抛 `VerifyError`（MRO 父类 `ConnectionError`/`OSError`，附 `.peerHost`/`.peerPort`）。所有请求动词支持 `verify`（bool，默认 true，显式关闭校验需自负安全责任）与 `caBundle`（str，CA 证书束路径，显式信任私签证书）关键字参数。客户端请求函数为双模式：在主协程（顶层代码）调用时协作式阻塞直到完成；在 `co` 协程中调用时挂起该协程让出调度，完成后自动恢复。服务器以句柄形态工作：`http.server(host, port, handler)` 同步创建并绑定、立即返回句柄；`Server.serve()` 双模式：阻塞至 `Server.stop()` 或进程退出；`Server.stop()` 同步发起优雅停服。服务端 TLS：`http.server(host, port, handler, cert=..., key=...)` 提供证书/私钥后，该端口仅以 https 监听（证书/私钥必须成对提供）。请求由独立的每请求协程处理。每个请求字典携带该请求专属的 SSE 流句柄（`req["stream"]`，见下文）；`http.staticFile` 与流句柄方法（`stream.write`/`stream.end`）为同步函数，可在任意上下文调用。

日志开关：`http` 模块的传输层日志由环境变量 `AL_HTTP_LOG` 控制（整数日志级别，`0`=VERBOSE…`5`=FATAL）。设置后启用并写入当前目录 `libhttp.YYYYMMDD.log`；未设置则默认禁用。详情见 §19.3。

导入方式：
```al
import http
```

##### 客户端函数总览

| 函数 | 签名 | 模式 | 说明 |
| --- | --- | --- | --- |
| `http.get(url[, timeout[, connectTimeout]])` | `(str[, num[, num]]) -> Response` | 双模式 | 发送 GET 请求，返 Response 对象（任何状态码都返 Response；不支持 `headers`/`body` 参数） |
| `http.post(url, body, headers, chunkCb, timeout, connectTimeout)` | `(str, str[, dict[, fn[, num[, num]]]]) -> Response` | 双模式 | 发送 POST 请求（支持 `chunkCb` 流式回调），返 Response 对象 |
| `http.put(url, body, headers, timeout, connectTimeout)` | `(str, str[, dict[, num[, num]]]) -> Response` | 双模式 | 发送 PUT 请求，返 Response 对象 |
| `http.delete(url, headers, timeout, connectTimeout)` | `(str[, dict[, num[, num]]]) -> Response` | 双模式 | 发送 DELETE 请求，返 Response 对象 |
| `http.patch(url, body, headers, timeout, connectTimeout)` | `(str, str[, dict[, num[, num]]]) -> Response` | 双模式 | 发送 PATCH 请求，返 Response 对象 |
| `http.head(url, headers, timeout, connectTimeout)` | `(str[, dict[, num[, num]]]) -> Response` | 双模式 | 发送 HEAD 请求，返 Response 对象 |
| `http.options(url, headers, timeout, connectTimeout)` | `(str[, dict[, num[, num]]]) -> Response` | 双模式 | 发送 OPTIONS 请求，返 Response 对象 |

流式 `chunkCb` 亦为双模式：主协程中每个数据块到达时恢复调用、随后再次挂起等待下一块。

##### Response 对象

所有客户端函数返回 `Response` 对象：

| 属性/方法 | 类型 | 说明 |
|---|---|---|
| `.body` | str | 响应体字符串（UTF-8 解码；非 UTF-8 响应可能含 U+FFFD 替换字符） |
| `.status` | int | HTTP 状态码（如 `200`、`404`、`500`） |
| `.headers` | dict[str,str] | 响应头字典 |
| `.contentType` | str | Content-Type 响应头 |
| `.ok` | bool | 状态码在 200-299 范围 |
| `.bytes()` | bytes | 二进制响应体原始字节（独立于 `.body` 的 UTF-8 解码；保留原始字节序列，适用于图片/音视频等非文本响应） |
| `.json()` | any | 解析 `body` 为 JSON，失败抛 `JSONDecodeError`。**依赖 `json` 模块**：脚本须先 `import json`，否则返回 `void`（不解析、不报错） |

---

##### `http.get(url, timeout=5, connectTimeout=5)`

签名：`(url: str, timeout: num = 5, connectTimeout: num = 5) -> Response`

参数（均为关键字参数，与位置参数等价）：

| 参数 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `url` | str | 必填 | 目标 URL（含 scheme） |

> 注意：`http.get` 当前不接受 `headers`/`body` 参数（`headers` 仅 POST/PUT/PATCH/DELETE/HEAD/OPTIONS 支持，`body` 仅 POST/PUT/PATCH 支持）；传入会报 `TypeError: native function has no parameter named 'headers'`。

通用参数表（适用于各客户端函数中存在的参数）：

| 参数 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `body` | str | 必填（POST/PUT/PATCH） | 请求体 |
| `headers` | dict | `void` | 请求头字典（str→str，其他类型条目被跳过；`http.get` 不支持此参数） |
| `chunkCb` | fn | `void` | 仅 `http.post`：流式回调 `chunkCb(chunk: str) -> bool`，返 `false` 中止流 |
| `timeout` | num（秒） | `5` | 总/读超时；流式请求为两次收块间的空闲超时；LLM 流式应显式传大值如 `600` |
| `connectTimeout` | num（秒） | `5` | TCP 连接阶段超时；超过 `timeout` 时以 `timeout` 为准 |

返回值：`Response` 对象（任何 HTTP 状态码都返 Response，包括 4xx/5xx）

协程要求：双模式。主协程（顶层代码）直接调用时协作式阻塞至完成（或超时抛出）；`co` 中调用时挂起该协程、完成后自动恢复，期间其余协程照常调度

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `DnsError` | URL 主机名解析失败 | — |
| `ConnectionRefusedError` | 连接被拒绝 | `.peerHost` `.peerPort` |
| `VerifyError` | TLS 证书校验失败（自签/过期/主机名不匹配；`verify=false` 可显式关闭） | `.peerHost` `.peerPort` |
| `TimeoutError` | 请求超时 | `.timeoutSec` |
| `OSError` | 其他网络错误（TLS 失败、协议错误、连接重置等） | `.errno` |

- 返回 `Response` 对象，调用方用 `.status`/`.ok`/`.body` 区分成功与失败
- 失败时抛对应异常
- 状态码非 200 不视为错误（4xx/5xx 仍返 Response，调用方检查 `.ok`）

用例：
```al
import http

# 用例 1：基础 GET
function Fetch(url) {
  resp = http.get(url, timeout=10)
  if resp.ok {
    return resp.body
  }
  return "error " + resp.status
}

c = co Fetch("https://example.com")
<: c.result

# 用例 2：异常分类捕获
function SafeFetch(url) {
  try {
    return http.get(url)
  } catch e : DnsError {
    return "DNS 失败"
  } catch e : ConnectionRefusedError {
    return "连接拒绝"
  } catch e : TimeoutError {
    return "超时"
  }
}

# 用例 3：响应 JSON 解析
function GetJSON(url) {
  resp = http.get(url)
  return resp.json()  # 自动解析 body 为 dict/list
}
```

##### `http.post(url, body, headers=void, chunkCb=void, timeout=5, connectTimeout=5)`

签名：见客户端函数总览

`chunkCb` 流式约定：
- 签名：`chunkCb(chunk: str) -> bool`
- 每次数据块到达时调用，可实时处理（如 LLM token 流）
- 返 `true`：继续接收
- 返 `false`：立即中止流，`http.post` 返 `Response`（`body` 为已接收的部分）
- 抛异常：流被中止，异常向上传播
- 流式 `timeout` 为两次收块间的空闲超时（非整体超时）

用例：
```al
import http

# 用例 1：基础 POST
function PostData(url, payload) {
  resp = http.post(url, payload, headers={"Content-Type": "application/json"})
  return resp.body
}

# 用例 2：流式响应（LLM 场景）
function StreamLLM(url) {
  chunks = []
  resp = http.post(url, body="", chunkCb=function(c) {
    chunks.append(c)
    return true
  }, timeout=600)
  return chunks
}

c = co StreamLLM("https://api.openai.com/v1/chat/completions")
```

##### `http.put` / `http.delete` / `http.patch` / `http.head` / `http.options`

签名与 `http.get`/`http.post` 类似（依 HTTP 方法是否有 body 决定）：

| 函数 | 必填参数 | 可选参数 |
|---|---|---|
| `http.put` | `url` `body` | `headers` `timeout` `connectTimeout` |
| `http.patch` | `url` `body` | 同上 |
| `http.delete` | `url` | `headers` `timeout` `connectTimeout` |
| `http.head` | `url` | 同上（HTTP 规范中 HEAD 响应无 body，`.body` 通常为 `""`） |
| `http.options` | `url` | 同上 |

均返 `Response` 对象，异常同 `http.get`。

---

##### HTTP 服务器函数总览

| 接口 | 签名 | 模式 | 说明 |
| --- | --- | --- | --- |
| `http.server(host, port, handler[, cert, key])` | `(str, int, function[, str, str]) -> Server` | 同步 | 创建并绑定 HTTP 服务器，**立即返回句柄**；提供 `cert`+`key` 时该端口仅以 https 监听；绑定失败同步抛 `OSError` |
| `Server.serve()` | `() -> void` | 双模式 | 阻塞至服务器停止（`stop()` 或进程退出），返回 void |
| `Server.stop()` | `() -> void` | 同步 | 发起优雅停服并立即返回（幂等） |
| `http.staticFile(req, rootDir)` | `(dict, str) -> dict` | 同步 | 静态文件响应助手（供 handler 调用，见下） |

##### `req["stream"]`（每请求专属的 SSE 流句柄）

每个请求字典携带 `stream` 键：绑定到该请求连接的原生句柄，含两个方法：

| 方法 | 签名 | 说明 |
|---|---|---|
| `stream.write(data)` | `(str) -> void` | 向连接写一个 SSE 事件（立即发送，调用侧不缓冲） |
| `stream.end()` | `() -> void` | 结束流并关闭连接 |

生命周期：
- handler 通过返回 `{stream: true, contentType?}` 激活流。在该返回被应用之前发出的写（写协程可能先运行）按请求顺序缓冲，激活时按序冲刷；激活前的 `end()` 在缓冲写之后重放。
- `end()` 之后（或请求已用普通响应应答后），任何后续 `write` 抛 `OSError`（`"stream already ended"`）；再次 `end()` 为幂等 no-op。
- 多流并发：每个请求拥有自己的句柄，无全局状态，互不干扰。
- `Server.stop()` 强制结束该服务器所有仍活跃的流，避免阻塞优雅排空；与停机竞争的写抛 `OSError`。
- 以普通 body 应答的请求上的流写同样被拒绝（流从未被激活）。

##### `http.server(host, port, handler[, cert, key])`

签名：`(host: str, port: int, handler: function[, cert: str, key: str]) -> Server`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `host` | str | 是 | 绑定地址（如 `"127.0.0.1"`） |
| `port` | int | 是 | 绑定端口 |
| `handler` | function | 是 | 请求处理函数（见「请求字典结构」与「Handler 返回值」） |
| `cert` | str | 否 | TLS 证书（PEM）；提供时该端口仅以 https 监听 |
| `key` | str | 否 | TLS 私钥（PEM）；必须与 `cert` 成对提供（否则 `TypeError`） |

行为：同步创建并绑定服务器，成功后立即返回 `Server` 句柄。绑定失败（端口占用等）同步抛 `OSError`，错误在构造点暴露，而非服务启动后。服务器创建后即可接受请求；是否开始"停车等待"由 `Server.serve()` 决定。

Server 句柄：Object，带两个方法：`serve()`（双模式）与 `stop()`（同步）。句柄被丢弃不会销毁服务器，服务器存活到 `stop()` 或进程退出。

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型不匹配 / 缺参 / `cert` 与 `key` 只提供其一 | — |
| `OSError` | 绑定失败（端口已占用等）或证书/私钥加载失败 | EADDRINUSE |

##### `Server.serve()`

签名：`() -> void`，双模式。

| 调用上下文 | 行为 |
|---|---|
| 主协程（顶层代码） | 阻塞至服务器停止，返回 void；其后代码在停止前不执行。单行静态服务器 `al 'import http http.server("127.0.0.1",8080,handler).serve()'` 依赖此语义 |
| `co` 协程中 | 挂起 serve 协程，服务器后台运行；主协程与其余协程照常调度。`stop()` 后 serve 协程恢复一次、结果为 void |

完成路径：唯一的进程内完成信号是 `Server.stop()`。永不调用 `stop()` 的服务器永不完成，serve 调用阻塞至进程退出（永挂起退化态，与 `fs.readFile` 读一个永不关闭的管道同构，不需要类别特例）。

执行模型：每个到达的请求由独立的 handler 子协程处理（handler 可使用一切双模式 I/O 而不阻塞其他请求）；serve 协程本身不参与请求处理，只等待停止。

异常：

| 异常 | 触发条件 |
|---|---|
| `RuntimeError` | 同一服务器已有 `serve()` 在等待 |
| `TypeError` | 对非 Server 对象调用 |

边界：对已停止的服务器调用 `serve()` 立即返回 void。

##### `Server.stop()`

签名：`() -> void`，同步、幂等、非阻塞。

行为：发起优雅停服后立即返回。具体行为如下：
1. 停止接受新连接（新请求收到 503）；
2. 强制结束该服务器所有仍活跃的 SSE 流（每个请求拥有自己的流句柄；与停机竞争的写抛 `OSError`）；
3. 在途 handler 子协程继续执行至响应写完（排空）；
4. 排空完成后关闭监听（端口释放，可立即重绑），`serve()` 恢复并返回 void。

在途请求排空是异步推进的：`stop()` 自身不等待；需要等待排空完成时，等待对应 `serve()` 的完成（句柄 `.wait()` / `.result`）。对从未 `serve()` 的服务器 `stop()` 即纯销毁。任意协程（含 handler 自身）均可调用。

边界：重复 `stop()` 为 no-op；已停止后 `serve()` 返回 void。

##### `http.staticFile(req, rootDir)`

签名：`(req: dict, rootDir: str) -> dict`，同步。静态文件服务助手：在 handler 中调用并返回其结果即实现静态服务：

```al
s = http.server("127.0.0.1", 8080, function(req) {
    return http.staticFile(req, "/var/www")
}).serve()   # 主协程阻塞至进程退出
```

| 行为 | 说明 |
|---|---|
| 解析 | `req.path` 去掉 query、URL 解码、词法规范化（拒绝 `..` 越界，穿越请求一律 404，绝不服务 rootDir 之外的文件） |
| 目录 | 解析到目录时尝试 `index.html`（无则 404，不生成列表） |
| MIME | 按扩展名猜测（html/css/js/json/png/jpg/gif/svg/ico/txt/xml/pdf/wasm/woff/mp3/mp4…），未知为 `application/octet-stream` |
| 返回 | `{status: 200, body: <文件内容>, contentType: <MIME>}` 或 `{status: 404, body: "Not Found", contentType: "text/plain"}` |

Handler 配方（旧数据模式的 handler 实现（数据入参模式已移除）：

```al
# 路由字典（原 arg=dict 模式；GET/HEAD/DELETE/OPTIONS 应答静态文本，
# POST/PUT/PATCH 回显请求体并附加 X-Test 头——与旧实现契约一致）
function RouteHandler(routes) {
    return function(req) {
        if routes.has(req["path"]) {
            m = req["method"]
            if m == "POST" || m == "PUT" || m == "PATCH" {
                result = req["body"]
                xt = req["headers"].get("X-Test", "")
                if xt != "" {
                    result = result + "|X-Test:" + xt
                }
                return result
            }
            return routes[req["path"]]
        }
        return {"status": 404, "body": "Not Found"}
    }
}
s = http.server("127.0.0.1", 8080, RouteHandler({"/hello": "Hello!"}))

# 默认应答（原 arg=void 模式）
s = http.server("127.0.0.1", 8080, function(req) {
    return "Hello from ALang HTTP Server\n"
})
```

易误解澄清：

| 误读 | 事实 |
|---|---|
| 「serve 会阻塞整个程序/事件循环」 | 只阻塞调用者协程。`co { s.serve() }` 之后主协程与其他协程照常运行，请求照常处理 |
| 「句柄丢弃后服务器就停了」 | 不会。服务器存活到 `stop()` 或进程退出；`stop()` 才是唯一的进程内停服方式 |
| 「stop() 会等到排空完成才返回」 | 不会。`stop()` 立即返回；排空异步推进，完成以 `serve()` 返回 void 为准 |
| 「服务器可以重入 serve/多次等待」 | 不能。同一服务器同时只允许一个 `serve()` 等待者 |

所有请求支持 7 种 HTTP 方法：GET、POST、PUT、DELETE、PATCH、HEAD、OPTIONS。

##### 请求字典结构（handler 模式）

handler 函数接收的 `req` 字典：

| 键 | 类型 | 说明 |
|---|---|---|
| `method` | str | HTTP 方法（`"GET"`/`"POST"`/...） |
| `path` | str | 请求路径（如 `"/hello"`） |
| `body` | str | 请求体（无则 `""`） |
| `headers` | dict[str,str] | 请求头字典 |
| `stream` | 流句柄 | 每请求专属的 SSE 流句柄（`write`/`end` 方法，见上文）；handler 未返回 `{stream: true}` 时保持惰性 |

##### Handler 返回值

| 返回类型 | 效果 |
|---|---|
| `str` | 状态码 200，`Content-Type: text/plain`，返回字符串作为响应体 |
| `dict` | 可含 `body`/`status`/`contentType`/`stream` 字段 |
| `void` | 状态码 204，无响应体 |
| `false`（bool） | 状态码 204，随后**优雅停止服务**（`serve()` 返回） |

dict 字段：

| 字段 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `body` | str | `""` | 响应体 |
| `status` | int | `200` | 状态码 |
| `contentType` | str | `"text/plain"` | Content-Type |
| `stream` | bool \| int | `false` | `true` 启动 SSE 流 |
| `stop` | bool | `false` | `true` 应答后优雅停止服务（等价 handler 返回 `false`） |

---

##### 综合示例

```al
import http
import time

# 用例 1：Handler 模式（后台服务）
function HandleRequest(req) {
  if req["method"] == "GET" && req["path"] == "/hello" {
    return "Hello from ALang!"
  }
  return {"status": 404, "body": "Not Found"}
}

s = http.server("127.0.0.1", 8080, HandleRequest)
c = co { s.serve() }
time.sleep(2)  # 让服务器跑一会（进程退出时服务器随之销毁）
s.stop()       # 优雅停服：serve 协程以 void 完成
```

```al
# 用例 2：SSE 流式响应——handler 持有每请求流句柄并派生写协程
# （写可先于 {stream:true} 返回被应用；激活时按序重放）
function HandleSSE(req) {
  st = req["stream"]
  co {
    for i : range(5) {
      st.write("data: event " + i + "\n\n")
      time.sleep(0.5)
    }
    st.end()
  }
  return {"stream": true}
}

s = http.server("127.0.0.1", 8081, HandleSSE)
co { s.serve() }
```

```al
# 用例 3：路由字典配方（co 后台）+ 客户端验证
function RouteHandler(routes) {
  return function(req) {
    if routes.has(req["path"]) { return routes[req["path"]] }
    return {"status": 404, "body": "Not Found"}
  }
}
s = http.server("127.0.0.1", 8082, RouteHandler({"/hello": "Hello!"}))
co { s.serve() }
time.sleep(0.2)
resp = http.get("http://127.0.0.1:8082/hello")
assert(resp.body == "Hello!")
s.stop()
```

```al
# 用例 4：静态文件服务 + 一行服务器
# 脚本方式（后台）：
s = http.server("0.0.0.0", 3000, function(req) {
  return http.staticFile(req, "/var/www")
})
co { s.serve() }
# ... 主协程继续做其他事；s.stop() 或进程退出停止服务

# 命令行一行静态服务器（主协程阻塞，Ctrl-C 退出）：
#   al 'import http http.server("127.0.0.1", 8080, function(req) {
#         return http.staticFile(req, "/var/www")
#       }).serve()'
```

停止语义示例：

```al
s = http.server("127.0.0.1", 8083, handler)
c = co { s.serve() }
time.sleep(1)
s.stop()                # 立即返回；排空异步推进
c.wait(5000)            # void——serve 协程在排空完成后完成
http.server("127.0.0.1", 8083, handler)  # 端口已释放，可立即重绑
```

### 16.5 math 模块（数学）

`math` 模块提供数学函数和常量，底层使用 libm（C 标准数学库）。所有函数接受 `int|float` 参数（自动转换为 `double`）；多数函数返回 `float`，但 `min`/`max`/`clamp`/`sum`/`prod` 两参皆 `int` 时保持 `int`，`sign`/`gcd`/`lcm` 返回 `int`，`is*` 谓词返回 `bool`（详见下方函数表）。`bool` 参数不视作 `int`，传 `bool` 抛 `TypeError`。

导入方式：
```al
import math
```

##### 常量

| 常量 | 类型 | 值 | 说明 |
|---|---|---|---|
| `math.pi` | float | 3.141592653589793 | π |
| `math.e` | float | 2.718281828459045 | 自然常数 e |
| `math.inf` | float | +∞ | 正无穷 |
| `math.nan` | float | NaN | 非数值（`nan != nan`） |

##### 函数总览

| 分类 | 函数 | 签名 | 说明 |
| --- | --- | --- | --- |
| 基础（21 个） | `math.sqrt(x)` | `(num) -> float` | 平方根；负数输入抛 `DomainError` |
| 基础（21 个） | `math.pow(x, y)` | `(num, num) -> float` | 幂运算 `x^y`（`0^0=1`）；负底数分数指数抛 `DomainError`，溢出抛 `OverflowError` |
| 基础（21 个） | `math.sin(x)` | `(num) -> float` | 正弦（弧度） |
| 基础（21 个） | `math.cos(x)` | `(num) -> float` | 余弦（弧度） |
| 基础（21 个） | `math.tan(x)` | `(num) -> float` | 正切（弧度） |
| 基础（21 个） | `math.asin(x)` | `(num) -> float` | 反正弦；域 `[-1, 1]`，越界抛 `DomainError` |
| 基础（21 个） | `math.acos(x)` | `(num) -> float` | 反余弦；域 `[-1, 1]`，越界抛 `DomainError` |
| 基础（21 个） | `math.atan(x)` | `(num) -> float` | 反正切 |
| 基础（21 个） | `math.atan2(y, x)` | `(num, num) -> float` | 二参数反正切（依据符号判断象限） |
| 基础（21 个） | `math.exp(x)` | `(num) -> float` | 计算 `e^x`；溢出抛 `OverflowError` |
| 基础（21 个） | `math.log(x)` | `(num) -> float` | 自然对数；`log(0)` 返 `-inf`（不抛），负数抛 `DomainError` |
| 基础（21 个） | `math.log2(x)` | `(num) -> float` | 以 2 为底对数；边界行为同 `log` |
| 基础（21 个） | `math.log10(x)` | `(num) -> float` | 以 10 为底对数；边界行为同 `log` |
| 基础（21 个） | `math.ceil(x)` | `(num) -> float` | 向上取整（返 float） |
| 基础（21 个） | `math.floor(x)` | `(num) -> float` | 向下取整（返 float） |
| 基础（21 个） | `math.round(x)` | `(num) -> float` | 四舍五入（**round half away from zero**，C `round()`，非 banker's） |
| 基础（21 个） | `math.trunc(x)` | `(num) -> float` | 向零截断小数部分 |
| 基础（21 个） | `math.fabs(x)` | `(num) -> float` | 绝对值 |
| 基础（21 个） | `math.random()` | `() -> float` | 返回 `[0.0, 1.0)` 随机浮点数 |
| 基础（21 个） | `math.min(a, b)` | `(num, num) -> int\|float` | 两数取小；两参皆 `int` 返 `int`，混合或皆 `float` 返 `float` |
| 基础（21 个） | `math.max(a, b)` | `(num, num) -> int\|float` | 两数取大；类型规则同 `min` |
| 分类检查 | `math.isinf(x)` | `(num) -> bool` | 判断是否为正负无穷 |
| 分类检查 | `math.isnan(x)` | `(num) -> bool` | 判断是否为 NaN |
| 分类检查 | `math.isfinite(x)` | `(num) -> bool` | 判断是否为有限数（非 inf 且非 nan） |
| 双曲 | `math.sinh(x)` | `(num) -> float` | 双曲正弦 |
| 双曲 | `math.cosh(x)` | `(num) -> float` | 双曲余弦 |
| 双曲 | `math.tanh(x)` | `(num) -> float` | 双曲正切 |
| 双曲 | `math.asinh(x)` | `(num) -> float` | 反双曲正弦 |
| 双曲 | `math.acosh(x)` | `(num) -> float` | 反双曲余弦；域 `[1, +∞)`，越界抛 `DomainError` |
| 双曲 | `math.atanh(x)` | `(num) -> float` | 反双曲正切；域 `(-1, 1)`，越界抛 `DomainError` |
| 工具 | `math.hypot(*coords)` | `(...num) -> float` | 欧几里得范数 `sqrt(sum(x_i^2))`（变参） |
| 工具 | `math.copysign(x, y)` | `(num, num) -> float` | 取 x 的绝对值与 y 的符号组成浮点数 |
| 工具 | `math.fmod(x, y)` | `(num, num) -> float` | 浮点取模（C `fmod`，结果与 `x` 同号） |
| 工具 | `math.gcd(*ints)` | `(...int) -> int` | 最大公约数（变参；参数为 0 抛 `ValueError`） |
| 工具 | `math.lcm(*ints)` | `(...int) -> int` | 最小公倍数（变参；参数为 0 抛 `ValueError`） |
| 工具 | `math.degrees(x)` | `(num) -> float` | 弧度 → 度（`x * 180 / pi`） |
| 工具 | `math.radians(x)` | `(num) -> float` | 度 → 弧度（`x * pi / 180`） |
| 工具 | `math.cbrt(x)` | `(num) -> float` | 立方根（接受负数，`cbrt(-8) = -2`） |
| 工具 | `math.sign(x)` | `(num) -> int` | 符号函数：`-1`/`0`/`1` |
| 工具 | `math.clamp(x, lo, hi)` | `(num, num, num) -> num` | 将 `x` 限制在 `[lo, hi]` 范围内（`lo > hi` 抛 `ValueError`） |
| 统计 | `math.sum(arr)` | `(list[num]) -> num` | 列表求和；空 list 返 `0` |
| 统计 | `math.prod(arr)` | `(list[num]) -> num` | 列表连乘；空 list 返 `1` |
| 统计 | `math.mean(arr)` | `(list[num]) -> float` | 算术平均（空 list 抛 `ValueError`） |
| 统计 | `math.variance(arr)` | `(list[num]) -> float` | 总体方差（空 list 抛 `ValueError`） |
| 统计 | `math.stddev(arr)` | `(list[num]) -> float` | 总体标准差（`sqrt(variance)`） |
| 统计 | `math.median(arr)` | `(list[num]) -> float` | 中位数（排序后取中间；偶数个取中间两数平均） |
| 特殊 | `math.ldexp(x, i)` | `(num, int) -> float` | 计算 `x * 2^i`；溢出抛 `OverflowError` |
| 特殊 | `math.frexp(x)` | `(num) -> [float, int]` | 分解为 `[mantissa, exponent]`（`x = mantissa * 2^exponent`，mantissa ∈ [0.5, 1)） |
| 特殊 | `math.modf(x)` | `(num) -> [float, float]` | 分解为 `[小数部分, 整数部分]`（均带符号） |
| 特殊 | `math.erf(x)` | `(num) -> float` | 误差函数 |
| 特殊 | `math.erfc(x)` | `(num) -> float` | 互补误差函数（`1 - erf(x)`） |
| 特殊 | `math.tgamma(x)` | `(num) -> float` | Gamma 函数 |
| 特殊 | `math.lgamma(x)` | `(num) -> float` | Gamma 函数的自然对数 |
| 随机 | `math.seed(n)` | `(int) -> void` | 用 `n` 初始化 mt19937 随机数生成器，使后续 `random()` 序列可复现 |

---

##### 基础函数

签名与返回值：

| 函数 | 签名 | 行为 |
|---|---|---|
| `math.sqrt(x)` | `(num) -> float` | 平方根；`sqrt(-1)` 抛 `DomainError` |
| `math.pow(x, y)` | `(num, num) -> float` | `x^y`；`0^0=1`；负底数分数指数抛 `DomainError`；溢出抛 `OverflowError` |
| `math.sin(x)` | `(num) -> float` | 正弦（弧度） |
| `math.cos(x)` | `(num) -> float` | 余弦（弧度） |
| `math.tan(x)` | `(num) -> float` | 正切（弧度）；接近 `pi/2` 时返大数 |
| `math.asin(x)` | `(num) -> float` | 反正弦；域 `[-1, 1]`；越界抛 `DomainError` |
| `math.acos(x)` | `(num) -> float` | 反余弦；域 `[-1, 1]`；越界抛 `DomainError` |
| `math.atan(x)` | `(num) -> float` | 反正切 |
| `math.atan2(y, x)` | `(num, num) -> float` | 二参数反正切（用象限） |
| `math.exp(x)` | `(num) -> float` | `e^x`；溢出抛 `OverflowError` |
| `math.log(x)` | `(num) -> float` | 自然对数；`log(0)` 返 `-inf`（不抛）；`log(-1)` 抛 `DomainError` |
| `math.log2(x)` | `(num) -> float` | 以 2 为底；同 `log` 边界 |
| `math.log10(x)` | `(num) -> float` | 以 10 为底；同 `log` 边界 |
| `math.ceil(x)` | `(num) -> float` | 向上取整（返 float） |
| `math.floor(x)` | `(num) -> float` | 向下取整（返 float） |
| `math.round(x)` | `(num) -> float` | 四舍五入（**round half away from zero**，C `round()`，非 banker's） |
| `math.trunc(x)` | `(num) -> float` | 截断小数部分（向零） |
| `math.fabs(x)` | `(num) -> float` | 绝对值 |
| `math.random()` | `() -> float` | `[0.0, 1.0)` 随机浮点 |
| `math.min(a, b)` | `(num, num) -> int\|float` | 两参皆 `int` 返 `int`；混合或皆 `float` 返 `float` |
| `math.max(a, b)` | `(num, num) -> int\|float` | 同 `min` |

通用异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（含传 `bool`/`str`/`list` 等）或参数数量不匹配 |
| `DomainError` | 数学域错误（`sqrt(-1)`、`log(-1)`、`asin(2)` 等） |
| `OverflowError` | 数值溢出（`pow` 溢出、`exp` 溢出等） |

行为：
- 类型错误抛 `TypeError`（非数值参数不被静默当作 `0.0`）
- `sqrt(-1)`、`log(-1)`、`asin(2)` 等抛 `DomainError`
- `log(0)` 返 `-inf`（业界惯例，不抛）
- `pow` 溢出抛 `OverflowError`
- `bool` 参数不视作 `int`

用例：
```al
import math

# 基础运算
<: math.sqrt(16)          # 4.0
<: math.pow(2, 10)        # 1024.0
<: math.pi                # 3.141592653589793
<: math.ceil(3.2)         # 4.0
<: math.floor(3.8)        # 3.0
<: math.round(2.5)        # 3.0 (round half away from zero)
<: math.round(-2.5)       # -3.0
<: math.trunc(-3.8)       # -3.0
<: math.fabs(-5)          # 5.0

# 三角函数
<: math.sin(0)            # 0.0
<: math.cos(0)            # 1.0
<: math.tan(math.pi / 4)  # ~1.0

# 对数
<: math.log(math.e)       # 1.0
<: math.log2(8)           # 3.0
<: math.log10(100)        # 2.0
<: math.log(0)            # -inf (not throws)
<: math.exp(1)            # 2.718281828459045

# DomainError
try {
  math.sqrt(-1)
} catch e : DomainError {
  <: "负数不能开平方"
}

# TypeError (bool 不视作 int)
try {
  math.sqrt(true)
} catch e : TypeError {
  <: "参数必须是 num"
}

# 随机数
r = math.random()
assert(r >= 0.0 && r < 1.0)

# min/max 类型保持
<: math.min(3, 7)         # 3 (int)
<: math.min(3.5, 7)       # 3.5 (float, 混合类型)
<: math.max(3.0, 7.0)     # 7.0 (float)
```

##### 分类检查函数

| 函数 | 签名 | 行为 |
|---|---|---|
| `math.isinf(x)` | `(num) -> bool` | 是否为正负无穷 |
| `math.isnan(x)` | `(num) -> bool` | 是否为 NaN |
| `math.isfinite(x)` | `(num) -> bool` | 是否为有限数（非 inf 且非 nan） |

用例：
```al
import math

assert(math.isinf(math.inf) == true)
assert(math.isinf(1.0) == false)
assert(math.isnan(math.nan) == true)
assert(math.isnan(1.0) == false)
assert(math.isfinite(1.0) == true)
assert(math.isfinite(math.inf) == false)
assert(math.isfinite(math.nan) == false)
```

##### 双曲函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `math.sinh(x)` | `(num) -> float` | 双曲正弦 |
| `math.cosh(x)` | `(num) -> float` | 双曲余弦 |
| `math.tanh(x)` | `(num) -> float` | 双曲正切 |
| `math.asinh(x)` | `(num) -> float` | 反双曲正弦 |
| `math.acosh(x)` | `(num) -> float` | 反双曲余弦；域 `[1, +∞)`，越界抛 `DomainError` |
| `math.atanh(x)` | `(num) -> float` | 反双曲正切；域 `(-1, 1)`，越界抛 `DomainError` |

用例：
```al
import math
<: math.sinh(0)       # 0.0
<: math.cosh(0)       # 1.0
<: math.tanh(0)       # 0.0
<: math.asinh(0)      # 0.0
```

##### 工具函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `math.hypot(*coords)` | `(...num) -> float` | 欧几里得范数 `sqrt(sum(x_i^2))` |
| `math.copysign(x, y)` | `(num, num) -> float` | 取 `|x|` 与 `y` 的符号 |
| `math.fmod(x, y)` | `(num, num) -> float` | 浮点取模（C `fmod`，结果与 `x` 同号） |
| `math.gcd(*ints)` | `(...int) -> int` | 最大公约数 |
| `math.lcm(*ints)` | `(...int) -> int` | 最小公倍数 |
| `math.degrees(x)` | `(num) -> float` | 弧度 → 度（`x * 180 / pi`） |
| `math.radians(x)` | `(num) -> float` | 度 → 弧度（`x * pi / 180`） |
| `math.cbrt(x)` | `(num) -> float` | 立方根（接受负数，`cbrt(-8) = -2`） |
| `math.sign(x)` | `(num) -> int` | 符号函数：`-1`/`0`/`1` |
| `math.clamp(x, lo, hi)` | `(num, num, num) -> num` | 限制 `x` 在 `[lo, hi]` 范围内 |

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `gcd`/`lcm` 参数为 0；`clamp` 的 `lo > hi` |

用例：
```al
import math

# hypot: 计算二维距离
<: math.hypot(3, 4)        # 5.0
<: math.hypot(1, 1, 1)     # 1.7320508... (三维)

# copysign
<: math.copysign(3, -1)    # -3.0
<: math.copysign(-3, 1)   # 3.0

# fmod
<: math.fmod(10.5, 3)     # 1.5 (与 10.5 同号)
<: math.fmod(-10, 3)      # -1.0

# gcd / lcm
<: math.gcd(12, 18)        # 6
<: math.gcd(12, 18, 24)   # 6 (变参)
<: math.lcm(4, 6)          # 12

# degrees / radians
<: math.degrees(math.pi)   # 180.0
<: math.radians(180)       # 3.141592653589793

# cbrt
<: math.cbrt(27)           # 3.0
<: math.cbrt(-8)           # -2.0 (接受负数，与 sqrt 不同)

# sign
<: math.sign(-5)           # -1
<: math.sign(0)            # 0
<: math.sign(3.14)         # 1

# clamp
<: math.clamp(15, 0, 10)   # 10
<: math.clamp(-5, 0, 10)   # 0
<: math.clamp(5, 0, 10)    # 5
```

##### 统计函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `math.sum(arr)` | `(list[num]) -> num` | 求和；空 list 返 `0` |
| `math.prod(arr)` | `(list[num]) -> num` | 连乘；空 list 返 `1` |
| `math.mean(arr)` | `(list[num]) -> float` | 算术平均 |
| `math.variance(arr)` | `(list[num]) -> float` | 总体方差 |
| `math.stddev(arr)` | `(list[num]) -> float` | 总体标准差（`sqrt(variance)`） |
| `math.median(arr)` | `(list[num]) -> float` | 中位数（排序后取中间） |

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数不是 list 或元素非 num |
| `ValueError` | `mean`/`variance`/`stddev`/`median` 的 list 为空 |

用例：
```al
import math

nums = [1, 2, 3, 4, 5]
<: math.sum(nums)          # 15
<: math.prod(nums)         # 120
<: math.mean(nums)         # 3.0
<: math.variance(nums)      # 2.0
<: math.stddev(nums)        # 1.4142135...
<: math.median(nums)       # 3.0
<: math.median([1, 2, 3, 4])  # 2.5 (偶数个取中间两个的平均)

<: math.sum([])             # 0
<: math.prod([])            # 1
```

##### 特殊函数

| 函数 | 签名 | 说明 |
|---|---|---|
| `math.ldexp(x, i)` | `(num, int) -> float` | `x * 2^i`；溢出抛 `OverflowError` |
| `math.frexp(x)` | `(num) -> [float, int]` | 分解为 `[mantissa, exponent]`，`x = mantissa * 2^exponent`，`mantissa ∈ [0.5, 1)` |
| `math.modf(x)` | `(num) -> [float, float]` | 分解为 `[小数部分, 整数部分]`（均带符号） |
| `math.erf(x)` | `(num) -> float` | 误差函数 |
| `math.erfc(x)` | `(num) -> float` | 互补误差函数（`1 - erf(x)`） |
| `math.tgamma(x)` | `(num) -> float` | Gamma 函数 |
| `math.lgamma(x)` | `(num) -> float` | Gamma 函数的自然对数 |

用例：
```al
import math

# ldexp / frexp
<: math.ldexp(0.5, 3)       # 4.0 (0.5 * 2^3)
parts = math.frexp(8.0)     # [0.5, 4] (8 = 0.5 * 2^4)
<: parts[0]                  # 0.5
<: parts[1]                  # 4

# modf
parts = math.modf(-3.7)     # [-0.7, -3.0]
<: parts[0]                  # -0.7
<: parts[1]                  # -3.0

# erf / erfc
<: math.erf(0)               # 0.0
<: math.erf(math.inf)        # 1.0
<: math.erfc(0)              # 1.0

# tgamma / lgamma
<: math.tgamma(5)            # 24.0 (4!)
<: math.lgamma(5)            # ~3.178 (ln(24))
```

##### `math.seed(n)`

签名：`(n: int) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `n` | int | 是 | 随机数种子 |

行为：用 `n` 初始化 mt19937 随机数生成器，使后续 `math.random()` 序列确定可复现。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数非 int 或数量不匹配 |

用例：
```al
import math

math.seed(42)
r1 = math.random()
r2 = math.random()

math.seed(42)  # 重置相同种子
assert(math.random() == r1)
assert(math.random() == r2)
```

### 16.6 array 模块（数组 / 矩阵）

`array` 模块提供 ndarray（N 维数组）对象，支持 1D 向量与 2D 矩阵的构造、逐元素运算、广播、归约与线性代数操作。底层使用 C++ 存储 float64 数据（row-major），所有数值在构造时转换为 `float64`，`.dtype` 恒为 `"float64"`。

仅支持 1D 与 2D：3D+ 输入会被拒绝（抛 `ValueError`）。如需 3D+ 张量请用 `tensor` 类型（见 §15.4）。

因 ALang 不支持运算符重载，所有运算通过方法调用完成（如 `a.matmul(b)`）。

导入方式：
```al
import array
```

##### 模块级函数总览

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `array.ndarray(list)` | `(list) -> ndarray` | 从（嵌套）list 构造 1D 向量或 2D 矩阵，元素统一转 `float64` |
| `array.zeros(r[, c])` | `(int[, int]) -> ndarray` | 创建全 0 数组；省略 `c` 为 1D 向量，提供 `c` 为 r×c 矩阵 |
| `array.ones(r[, c])` | `(int[, int]) -> ndarray` | 创建全 1 数组；形状规则同 `zeros` |
| `array.eye(n)` | `(int) -> ndarray` | 创建 n×n 单位矩阵（对角线 1.0，其余 0.0） |
| `array.arange(stop)` / `(start, stop[, step])` | `(num[, num[, num]]) -> ndarray` | 按步长生成半开区间 `[start, stop)` 的等差 1D 数组（step 可为负） |
| `array.zerosLike(a)` | `(ndarray) -> ndarray` | 创建与 `a` 同形状的全 0 数组 |
| `array.onesLike(a)` | `(ndarray) -> ndarray` | 创建与 `a` 同形状的全 1 数组 |
| `array.linspace(start, stop, num)` | `(num, num[, int=50]) -> ndarray` | 在 `[start, stop]` 生成 `num` 个等距样本（包含两端） |
| `array.diag(list \| ndarray)` | `(list\|ndarray) -> ndarray` | 用输入元素作对角线构造 2D 方阵（其余元素为 0） |
| `array.full(shape, val)` | `(int\|list, num) -> ndarray` | 创建用 `val` 填充的数组（shape 为 int 或 `[r, c]`） |
| `array.identity(n)` | `(int) -> ndarray` | `eye(n)` 的别名（n×n 单位矩阵） |
| `array.fromBytes(bytes, dtype)` | `(bytes[, str="float64"]) -> ndarray` | 将原始字节按 little-endian float64 解释为 1D 数组（字节数须为 8 的倍数；dtype 为非 str 值时静默按默认 `float64` 处理，不报错） |

---

##### `array.ndarray(list)`

签名：`(list: list) -> ndarray`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `list` | list | 是 | （嵌套）列表；1D 列表 → 向量，2D 列表 → 矩阵 |

返回值：`ndarray` — 1D 或 2D 数组，元素转换为 `float64`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数非 list |
| `ValueError` | 实参数量不匹配（含缺参）；非 rectangular 2D 输入；混合 1D/2D；非数值元素；3D+ 输入；空 list |

边界情形：
- 1D：`[1, 2, 3]` → shape `[3]`
- 2D：`[[1, 2], [3, 4]]` → shape `[2, 2]`
- 混合 int/float：自动转 `float64`
- 单元素 1D：`[42]` → shape `[1]`
- 1×1 2D：`[[42]]` → shape `[1, 1]`
- 3D+ 输入：`[[[1,2]]]` 抛 `ValueError`（内部 list 被视为非数值元素）

用例：
```al
import array

# 1D 向量
v = array.ndarray([1, 2, 3, 4])
assert(v.shape[0] == 4 && v.ndim == 1)

# 2D 矩阵
m = array.ndarray([[1, 2, 3], [4, 5, 6]])
assert(m.shape[0] == 2 && m.shape[1] == 3 && m.ndim == 2)

# 混合 int/float
mix = array.ndarray([1, 2.5, 3])
assert(mix.toList()[1] == 2.5)

# 非矩形抛 ValueError
try {
  array.ndarray([[1, 2], [3]])
} catch e : ValueError {
  <: "非矩形"
}
```

##### `array.zeros(r[, c])` / `array.ones(r[, c])` / `array.full(shape, val)`

签名：
- `array.zeros(r: int, c: int = void) -> ndarray` — 全零数组
- `array.ones(r: int, c: int = void) -> ndarray` — 全一数组
- `array.full(shape: int|list, val: num) -> ndarray` — 用 `val` 填充

参数：

| 函数 | 参数 | 说明 |
|---|---|---|
| `zeros` / `ones` | `r` (int, 必填) | 行数（2D）或长度（1D） |
| `zeros` / `ones` | `c` (int, 可选) | 列数；省略 → 1D 向量 |
| `full` | `shape` (int 或 `[r, c]`) | 形状 |
| `full` | `val` (num, 必填) | 填充值 |

返回值：`ndarray`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `r <= 0` 或 `c <= 0` |

用例：
```al
import array

a = array.zeros(5)              # 1D, shape [5], all 0.0
b = array.zeros(2, 3)           # 2D, shape [2, 3]
c = array.ones(4)               # 1D, shape [4], all 1.0
d = array.full(3, 7.5)          # 1D, shape [3], all 7.5
e = array.full([2, 2], -1)      # 2D, shape [2, 2], all -1.0
```

##### `array.eye(n)` / `array.identity(n)`

签名：
- `array.eye(n: int) -> ndarray` — n×n 单位矩阵
- `array.identity(n: int) -> ndarray` — `eye(n)` 别名

返回值：2D ndarray，对角线为 1.0，其余为 0.0

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数非 int |
| `ValueError` | 实参数量不匹配（含缺参）；`n <= 0` |

用例：
```al
import array
I = array.eye(3)
# [[1, 0, 0],
#  [0, 1, 0],
#  [0, 0, 1]]
```

##### `array.arange(stop)` / `(start, stop[, step])`

签名：
- `array.arange(stop: num) -> ndarray` — `[0, stop)`
- `array.arange(start: num, stop: num) -> ndarray` — `[start, stop)`
- `array.arange(start: num, stop: num, step: num) -> ndarray` — 按步长

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `start` | num | 否 | `0` | 起始值 |
| `stop` | num | 是 | — | 结束值（**不包含**） |
| `step` | num | 否 | `1` | 步长；可为负 |

返回值：1D ndarray，元素 `start + i*step`，`i ∈ [0, count)`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `step == 0` |

行为：
- 半开区间：`array.arange(10, 0, -3)` 返回 `[10, 7, 4, 1]`（4 元素），包含边界值 `1`
- `step > 0` 与 `stop <= start`：返空数组
- `step < 0` 与 `stop >= start`：返空数组

用例：
```al
import array

<: array.arange(5).toList()              # [0, 1, 2, 3, 4]
<: array.arange(1, 7).toList()          # [1, 2, 3, 4, 5, 6]
<: array.arange(0, 10, 2).toList()       # [0, 2, 4, 6, 8]
<: array.arange(5, 1, -2).toList()       # [5, 3]
<: array.arange(10, 0, -3).toList()      # [10, 7, 4, 1] (fix bug)
<: array.arange(0.0, 1.0, 0.25).toList()  # [0.0, 0.25, 0.5, 0.75]
```

##### `array.linspace(start, stop, num=50)`

签名：`(start: num, stop: num, num: int = 50) -> ndarray`

返回值：1D ndarray，`num` 个等距样本，包含 `start` 与 `stop` 两端

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `num < 1` |

用例：
```al
import array
<: array.linspace(0, 1, 5).toList()   # [0.0, 0.25, 0.5, 0.75, 1.0]
<: array.linspace(-1, 1, 3).toList()  # [-1.0, 0.0, 1.0]
```

##### `array.diag(list|ndarray)`

签名：`(input: list|ndarray) -> ndarray`

返回值：2D 方阵，对角线为输入元素，其余为 0

用例：
```al
import array
d = array.diag([1, 2, 3])
# [[1, 0, 0],
#  [0, 2, 0],
#  [0, 0, 3]]
```

##### `array.zerosLike(a)` / `array.onesLike(a)`

签名：
- `array.zerosLike(a: ndarray) -> ndarray` — 同形状全零
- `array.onesLike(a: ndarray) -> ndarray` — 同形状全一

异常：`TypeError`（参数非 ndarray）

##### `array.fromBytes(bytes, dtype="float64")`

签名：`(data: bytes, dtype: str = "float64") -> ndarray`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `data` | bytes | 是 | — | 原始字节 |
| `dtype` | str | 否 | `"float64"` | 仅支持 `"float64"`（其他值抛 `ValueError`） |

返回值：1D ndarray，字节按 little-endian float64 解释

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `dtype` 非 `"float64"`；字节数非 8 的倍数 |

---

##### ndarray 属性

| 属性 | 类型 | 说明 |
|---|---|---|
| `.shape` | `list[int]` | 形状；向量 `[n]`，矩阵 `[r, c]` |
| `.ndim` | `int` | 维度数（1 或 2，无 3D+） |
| `.size` | `int` | 元素总数（`r*c` 或 `n`） |
| `.dtype` | `str` | 恒为 `"float64"` |
| `.T` | `ndarray` | `transpose()` 属性别名 |

##### ndarray 方法总览

| 方法 | 签名 |
| --- | --- |
| `a.toList()` | `() -> list` |
| `a.matmul(b)` | `(ndarray) -> ndarray\|float` |
| `a.dot(b)` | `(ndarray) -> ndarray\|float` |
| `a.transpose()` | `() -> ndarray` |
| `a.inverse()` | `() -> ndarray` |
| `a.det()` | `() -> float` |
| `a.add/sub/mul/div(x)` | `(num\|ndarray) -> ndarray` |
| `a.sum/mean/max/min()` | `() -> float` |
| `a.abs/sqrt()` | `() -> ndarray` |
| `a.reshape(r, c)` | `(int, int) -> ndarray` |
| `a.norm(p)` | `([num=2]) -> float` |
| `a.trace()` | `() -> float` |
| `a.fill(val)` | `(num) -> void` |
| `a.flatten()` | `() -> ndarray` |
| `a.copy()` | `() -> ndarray` |
| `a.at(i[, j])` | `(int[, int]) -> float` |
| `a.set(i[, j], val)` | `(int[, int], num) -> void` |
| `a.row(i)` | `(int) -> ndarray` |
| `a.col(j)` | `(int) -> ndarray` |
| `a.apply(fn)` | `(function) -> ndarray` |

---

##### `a.toList()` / `a.copy()` / `a.flatten()` / `a.fill(val)`

签名：
- `a.toList() -> list` — 转（嵌套）list，元素为 float
- `a.copy() -> ndarray` — 深拷贝
- `a.flatten() -> ndarray` — 摊平为 1D（行优先）
- `a.fill(val: num) -> void` — 原地填充

用例：
```al
import array
m = array.ndarray([[1, 2], [3, 4]])
<: m.toList()             # [[1.0, 2.0], [3.0, 4.0]]
c = m.copy()
m.fill(0)
<: m.toList()             # [[0.0, 0.0], [0.0, 0.0]]
<: c.toList()             # [[1.0, 2.0], [3.0, 4.0]] (不受影响)
<: m.flatten().toList()   # [0.0, 0.0, 0.0, 0.0]
```

##### `a.matmul(b)` / `a.dot(b)`

签名：`(b: ndarray) -> ndarray | float`

返回值（依形状组合）：

| `a` 形状 | `b` 形状 | 返回类型 | 说明 |
|---|---|---|---|
| `(n,)` | `(n,)` | `float` | 标量点积 |
| `(m, n)` | `(n, p)` | `ndarray [m, p]` | 矩阵乘 |
| `(m, n)` | `(n,)` | `ndarray [m]` | 矩阵-向量 |
| `(n,)` | `(n, p)` | `ndarray [p]` | 向量-矩阵 |

`dot` 与 `matmul` 行为完全一致。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数非 ndarray |
| `ValueError` | 内维不匹配；1D 长度不匹配；不支持的形状组合 |

用例：
```al
import array

# 矩阵乘
a = array.ndarray([[1, 2, 3, 4, 5],
                   [6, 7, 8, 9, 10],
                   [11, 12, 13, 14, 15],
                   [16, 17, 18, 19, 20]])
b = array.ndarray([[1, 2, 3, 4],
                   [2, 3, 4, 5],
                   [3, 4, 5, 6],
                   [4, 5, 6, 7],
                   [5, 6, 7, 8]])
c = a.matmul(b)  # shape [4, 4]
assert(c.shape[0] == 4 && c.shape[1] == 4)
assert(c.toList()[0][0] == 55)

# 向量点积
v1 = array.ndarray([1, 2, 3])
v2 = array.ndarray([4, 5, 6])
<: v1.dot(v2)  # 32.0 (1*4 + 2*5 + 3*6)
```

##### `a.transpose()` / `a.T`

签名：`a.transpose() -> ndarray`

返回值：
- 1D：返副本（同形状）
- 2D：返转置矩阵 shape `[c, r]`

`.T` 是 `transpose()` 的属性别名。

##### `a.inverse()` / `a.det()`

签名：
- `a.inverse() -> ndarray` — 方阵求逆（Gauss-Jordan，带部分主元）
- `a.det() -> float` — 行列式（高斯消元，带部分主元）

异常：

| 异常 | 触发条件 |
|---|---|
| `ValueError` | 非方阵；空矩阵 |
| `ArithmeticError` | 奇异矩阵求逆（`inverse`）；`det` 奇异返 `0.0`（不抛） |

用例：
```al
import array

m = array.ndarray([[4, 7], [2, 6]])
inv = m.inverse()
det = m.det()
<: det                       # 10.0 (4*6 - 7*2)

# 奇异矩阵
singular = array.ndarray([[1, 2], [2, 4]])
try {
  singular.inverse()
} catch e : ArithmeticError {
  <: "奇异矩阵不可逆"
}
<: singular.det()           # 0.0 (不抛)
```

##### `a.add/sub/mul/div(x)` — 逐元素运算与广播

签名：`a.add(x: num | ndarray) -> ndarray` （sub/mul/div 同）

参数：`x` 可为标量（num）或 ndarray

广播规则（有限）：
- 标量与任意形状：✓
- 2D `(m, n)` 与 1D `(n,)`：行广播 ✓（每行加向量）
- 1D `(n,)` 与 1D `(n,)`：✓
- 2D `(m, n)` 与 2D `(m, n)`：✓
- 1D `(m,)` 与 2D `(m, n)`：✗（无列广播）
- 不支持 NumPy 完整广播规则

返回值：新 ndarray（不修改原数组）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | 形状不匹配（且不满足广播规则） |
| `ArithmeticError` | `div` 除以零 |

用例：
```al
import array

a = array.ndarray([[1, 2], [3, 4]])
b = array.ndarray([10, 20])

<: a.add(1).toList()         # [[2, 3], [4, 5]] (标量)
<: a.add(b).toList()         # [[11, 22], [13, 24]] (行广播)
<: a.mul(2).toList()         # [[2, 4], [6, 8]]
<: a.sub(b).toList()         # [[-9, -18], [-7, -16]]
```

##### `a.sum/mean/max/min()` — 归约

签名：`() -> float`

返回值：所有元素的归约值（float）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | ndarray 无效 |
| `ValueError` | `mean`/`max`/`min` 的 ndarray 为空 |

边界情形：
- `sum` 空 ndarray 返 `0.0`
- `max`/`min`/`mean` 空 ndarray 抛 `ValueError`

##### `a.abs()` / `a.sqrt()` — 逐元素一元运算

签名：`() -> ndarray`

行为：
- `abs`：逐元素 `fabs`
- `sqrt`：逐元素 `sqrt`；负数返 nan（不抛）

##### `a.reshape(r, c)`

签名：`(r: int, c: int) -> ndarray`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `r` | int | 是 | 行数；`-1` 自动推断 |
| `c` | int | 是 | 列数；`-1` 自动推断 |

返回值：新 ndarray（不修改原数组），shape `[r, c]`

行为：
- `r == 1` 或 `c == 1` 时结果塌缩为 1D（`reshape(6, 1)` 返回 shape `[6]`）；其余情况返回 2D
- `r` 与 `c` 不可同时为 `-1`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `r` 与 `c` 同时为 `-1`；`r*c != size`；推断失败 |

用例：
```al
import array

a = array.arange(6)
m = a.reshape(2, 3)
<: m.shape                  # [2, 3]
m2 = a.reshape(-1, 2)        # 自动推断 r=3
<: m2.shape                  # [3, 2]
m3 = a.reshape(3, -1)        # 自动推断 c=2
<: m3.shape                  # [3, 2]
```

##### `a.norm(p=2)` / `a.trace()`

签名：
- `a.norm(p: num = 2) -> float` — Lp 范数（`sqrt(sum(x_i^p))` for p≥1）
- `a.trace() -> float` — 矩阵迹（对角线元素和）

异常：

| 异常 | 触发条件 |
|---|---|
| `ValueError` | `trace` 的矩阵非方阵；`norm` 的 `p < 1` |

用例：
```al
import array

v = array.ndarray([3, 4])
<: v.norm(2)                 # 5.0 (欧几里得范数)
<: v.norm(1)                 # 7.0 (L1 范数)

m = array.ndarray([[1, 2], [3, 4]])
<: m.trace()                 # 5.0 (1 + 4)
```

##### `a.at(i[, j])` / `a.set(i[, j], val)` / `a.row(i)` / `a.col(j)` / `a.apply(fn)`

签名：
- `a.at(i: int[, j: int]) -> float` — 元素访问（1D 单参，2D 双参）
- `a.set(i: int[, j: int], val: num) -> void` — 元素赋值
- `a.row(i: int) -> ndarray` — 取第 `i` 行（1D）
- `a.col(j: int) -> ndarray` — 取第 `j` 列（1D）
- `a.apply(fn: function) -> ndarray` — 逐元素应用函数 `fn(x) -> num`；`fn` 必须返 `num` 类型，非 num 返值抛 `TypeError`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配；`apply` 的 `fn` 非 function |
| `ValueError` | 索引越界 |

用例：
```al
import array

m = array.ndarray([[1, 2, 3], [4, 5, 6]])
<: m.at(0, 1)                # 2.0
m.set(1, 2, 99)
<: m.at(1, 2)                # 99.0

row = m.row(0)               # [1.0, 2.0, 3.0]
col = m.col(1)               # [2.0, 5.0]

squared = m.apply(function(x) { return x * x })
<: squared.toList()          # [[1.0, 4.0, 9.0], [16.0, 25.0, 36.0]]
```

### 16.7 fs 模块（文件系统）

`fs` 模块提供文件 I/O 和路径操作功能。所有路径参数自动应用 §16.1 路径解析约定。阻塞型 I/O 函数（`readFile`/`readBytes`/`writeFile`/`copyFile`）为双模式：`co` 协程上下文中自动让出（后台线程执行 I/O），主协程同步阻塞；其余函数为同步函数。模块函数失败时一律抛 `OSError` 子类或 `TypeError`/`ValueError`，而非静默返回 `void`/`false`/`""`。

导入方式：
```al
import fs
```

模块级函数总览：

| 函数 | 签名 | 模式 | 说明 |
| --- | --- | --- | --- |
| `fs.open(path, mode)` | `(str, str) -> FileObj` | 同步 | 打开文件返 FileObj（fopen 风格 mode；文本模式读写 str，二进制模式读写 bytes） |
| `fs.readFile(path)` | `(str) -> str` | 双模式 | 读取整个文件为 str（UTF-8 严格校验，自动剥离 BOM） |
| `fs.readBytes(path)` | `(str) -> bytes` | 双模式 | 读取整个文件为原始 bytes（不做 UTF-8 解码） |
| `fs.writeFile(path, content)` | `(str, str\|bytes) -> void` | 双模式 | 覆盖写入 str/bytes（mode `"w"`；父目录不存在抛 `FileNotFoundError`） |
| `fs.writeBytes(path, data)` | `(str, bytes) -> void` | 同步 | 以二进制模式写入 bytes（与接受 bytes 的 `writeFile` 等价） |
| `fs.appendFile(path, content)` | `(str, str\|bytes) -> void` | 同步 | 追加写入 str/bytes（mode `"a"`，保留原内容） |
| `fs.exists(path)` | `(str) -> bool` | 同步 | 路径是否存在（跟随符号链接；不抛异常，不存在返 `false`） |
| `fs.isDir(path)` | `(str) -> bool` | 同步 | 是否为目录（跟随符号链接；不抛异常） |
| `fs.isFile(path)` | `(str) -> bool` | 同步 | 是否为普通文件（跟随符号链接；不抛异常） |
| `fs.isLink(path)` | `(str) -> bool` | 同步 | 是否为符号链接本身（lstat 不跟随；破损链接返 `true`） |
| `fs.removeFile(path)` | `(str) -> void` | 同步 | 删除文件或符号链接本身；目录路径抛 `IsADirectoryError` |
| `fs.removeTree(path)` | `(str) -> void` | 同步 | 递归删除文件或整个目录树（含非空目录） |
| `fs.rename(old, new)` | `(str, str) -> void` | 同步 | 原子重命名（POSIX 语义；目标已存在则覆盖；跨设备抛 `OSError`） |
| `fs.copyFile(src, dst, preserveMeta)` | `(str, str[, bool]) -> void` | 双模式 | 复制单个文件（目标已存在则覆盖；`preserveMeta=true` 应用源的 mode 与 atime/mtime，POSIX 上 xattr 尽力复制；默认 `false` 仅复制内容） |
| `fs.copyTree(src, dst)` | `(str, str) -> void` | 同步 | 递归复制目录树（目标须不存在或为空目录） |
| `fs.mkDir(path, recursive, existOk, mode)` | `(str[, bool[, bool[, int]]]) -> void` | 同步 | 创建目录；`recursive` 递归创建中间目录，`existOk` 已存在不抛，`mode` 设置每个新建目录的权限位（默认 `0o755`，受 umask 影响；Windows 忽略） |
| `fs.removeDir(path)` | `(str) -> void` | 同步 | 删除**空**目录；非空抛 `OSError`(ENOTEMPTY) |
| `fs.listDir(path)` | `(str) -> list[str]` | 同步 | 列出目录条目名（仅 basename，排除 `.`/`..`，顺序未定义） |
| `fs.walk(path)` | `(str) -> iterator` | 同步 | 惰性自顶向下遍历目录树，每次 yield `[dirPath, dirs, files]` |
| `fs.size(path)` | `(str) -> int` | 同步 | 返回文件大小（字节）；目录返 `-1`（避免 inode 大小误导） |
| `fs.scanDir(path)` | `(str) -> list[dict]` | 同步 | 列出目录条目为 dict（含 name/isDir/isFile/isLink/hidden/size，单次遍历高效） |
| `fs.stat(path)` | `(str) -> dict` | 同步 | 返回文件元数据 dict（size/mode/mtime/ctime/atime 等，跟随符号链接） |
| `fs.realpath(path)` | `(str) -> str` | 同步 | 解析为绝对路径（归一化 `.`/`..`，解析存在组件的符号链接；不展开 `~`） |
| `fs.chmod(path, mode)` | `(str, int) -> void` | 同步 | 修改权限位（POSIX `chmod(2)`；Windows 不支持，抛 `OSError`） |
| `fs.isWritable(path)` | `(str) -> bool` | 同步 | 当前进程是否可写该路径（POSIX `access(W_OK)`；Windows 按只读属性位；不存在返 `false` 不抛） |
| `fs.touch(path)` | `(str) -> void` | 同步 | 不存在则创建空文件，存在则更新 mtime/atime |

---

##### `fs.open(path, mode)`

签名：`(path: str, mode: str) -> FileObj`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径，自动展开 `~` 与解析符号链接 |
| `mode` | str | 是 | fopen 风格模式字符串，见下表 |

mode 取值：

| mode | 行为 | 已存在文件 | 不存在文件 |
|---|---|---|---|
| `"r"` / `"rb"` | 只读（文本/二进制） | 打开 | 抛 `FileNotFoundError` |
| `"w"` / `"wb"` | 只写，截断 | 截断为空 | 创建 |
| `"a"` / `"ab"` | 追加写 | 保留内容，写入定位到末尾 | 创建 |
| `"r+"` / `"r+b"` | 读写 | 打开 | 抛 `FileNotFoundError` |
| `"w+"` / `"w+b"` | 读写，截断 | 截断 | 创建 |
| `"a+"` / `"a+b"` | 读追加写 | 保留 | 创建 |
| `"x"` / `"xb"` | 独占创建写 | 抛 `FileExistsError` | 创建 |
| `"x+"` / `"x+b"` | 独占创建读写 | 抛 `FileExistsError` | 创建 |

`"b"` 后缀决定 `read`/`write` 的返回/接受类型：
- 文本模式（无 `"b"`）：`read` 返 `str`（UTF-8 严格校验），`write` 接受 `str`
- 二进制模式（含 `"b"`）：`read` 返 `bytes`，`write` 接受 `bytes` 或 `str`（`str` 自动 UTF-8 编码）

POSIX 上 `"b"` 字符被系统忽略，但 ALang 层根据 `"b"` 决定返回类型语义。

返回值：`FileObj` 对象，支持下文"FileObj 方法"小节所列方法。

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `ValueError` | `mode` 字符串非法（如 `"q"`、`"xy"`） | — |
| `FileNotFoundError` | 路径不存在（mode 为 `"r"`/`"r+"`） | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `FileExistsError` | 文件已存在（mode 为 `"x"`/`"x+"`） | EEXIST |
| `IsADirectoryError` | 路径是目录 | EISDIR |

边界情形：
- 打开目录用 `"r"` 抛 `IsADirectoryError`（ALang 主动校验，不依赖 fopen 错误）
- 同一路径可被多次打开，各自维护独立 FILE* 与位置
- 路径中间组件不存在（如 `/no-such-dir/file`）抛 `FileNotFoundError`

用例：
```al
import fs

# 用例 1：基本文本读写
f = fs.open("/tmp/hello.txt", "w")
f.write("hello, world")
f.close()

f = fs.open("/tmp/hello.txt", "r")
<: f.read()              # "hello, world"
f.close()

# 用例 2：二进制模式
b = fs.open("/tmp/data.bin", "wb")
b.writeBytes(b"\x00\xFF\x42")
b.close()
b = fs.open("/tmp/data.bin", "rb")
raw = b.readBytes()
assert(raw.len == 3 && raw[1] == 255)
b.close()

# 用例 3：独占创建
try {
  fs.open("/tmp/exists.txt", "x")
} catch e : FileExistsError {
  <: "文件已存在: " + e.path
}

# 用例 4：异常分类捕获
try {
  fs.open("/etc/shadow", "r")
} catch e : PermissionError {
  <: "权限不足"
} catch e : FileNotFoundError {
  <: "文件不存在"
}
```

##### `fs.readFile(path)`

签名：`(path: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径 |

返回值：`str` — 文件全部内容（UTF-8 字符级字符串，`len` 为码点数）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 文件不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `IsADirectoryError` | 路径是目录 | EISDIR |
| `ValueError` | 文件含非法 UTF-8 字节（`.position` 标明出错偏移） | — |

边界情形：
- 空文件返回 `""`
- 多字节 UTF-8 内容正确解码，`len` 为码点数（非字节数）
- 文件含 BOM 头自动剥离

用例：
```al
import fs

# 用例 1：基础读取
fs.writeFile("/tmp/greet.txt", "你好，世界")
content = fs.readFile("/tmp/greet.txt")
<: content              # "你好，世界"
<: content.len           # 6（码点数）

# 用例 2：非法 UTF-8 抛 ValueError
fs.writeBytes("/tmp/bad.bin", b"\xFF\xFE")
try {
  fs.readFile("/tmp/bad.bin")
} catch e : ValueError {
  <: "非法 UTF-8 字节位置: " + str(e.position)  # 0
}

# 用例 3：文件不存在分类捕获
try {
  fs.readFile("/no/such/file")
} catch e : FileNotFoundError {
  <: "文件不存在: " + e.path
}
```

##### `fs.readBytes(path)`

签名：`(path: str) -> bytes`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径 |

返回值：`bytes` — 文件全部原始字节（不做 UTF-8 解码）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 文件不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `IsADirectoryError` | 路径是目录 | EISDIR |

边界情形：
- 空文件返回 `bytes`（`len == 0`）
- 二进制内容（如 `b"\xFF\xFE"`）原样返回
- 用 `.decode()` 转 `str`：默认 replace 模式不抛错（无效字节替换为 U+FFFD）；需严格校验时用 `.decode("utf-8", "strict")`（非法 UTF-8 抛 `ValueError`，见 §10.8.2）

用例：
```al
import fs

fs.writeBytes("/tmp/data.bin", b"\x00\xFF\x42")
raw = fs.readBytes("/tmp/data.bin")
assert(raw.len == 3)
assert(raw[0] == 0 && raw[1] == 255 && raw[2] == 66)

# bytes 转 str（合法 UTF-8 时）
text = raw.decode()
```

##### `fs.writeFile(path, content)` / `fs.writeBytes(path, data)` / `fs.appendFile(path, content)`

签名：
- `fs.writeFile(path: str, content: str|bytes) -> void` — 覆盖写入（mode `"w"`）
- `fs.writeBytes(path: str, data: bytes) -> void` — 强制 bytes 写入（mode `"wb"`，与 `writeFile` 接受 bytes 时等价）
- `fs.appendFile(path: str, content: str|bytes) -> void` — 追加写入（mode `"a"`）

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 目标路径，自动解析 |
| `content` / `data` | str \| bytes | 是 | 写入内容；`str` 自动 UTF-8 编码，`bytes` 原样写入 |

返回值：`void`（失败时抛异常）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 父目录不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `IsADirectoryError` | 目标路径是目录 | EISDIR |
| `OSError` | 其他系统错误（如磁盘满） | — |

边界情形：
- `writeFile` 已存在文件被覆盖；`appendFile` 保留原内容追加
- 空字符串 `""` → 创建/覆盖为空文件
- 嵌入 NUL 字节的 `str`（如 `"a\0b"`）正确写入 3 字节
- `writeFile` 与 `appendFile` 内部以指定模式打开、写入、关闭，自动刷新

用例：
```al
import fs

# 用例 1：覆盖与追加
fs.writeFile("/tmp/log.txt", "line1\n")
fs.appendFile("/tmp/log.txt", "line2\n")
<: fs.readFile("/tmp/log.txt")  # "line1\nline2\n"

fs.writeFile("/tmp/log.txt", "reset")  # 覆盖
<: fs.readFile("/tmp/log.txt")  # "reset"

# 用例 2：写入 bytes
fs.writeBytes("/tmp/data.bin", b"\x00\xFF")

# 用例 3：父目录不存在抛 FileNotFoundError
try {
  fs.writeFile("/no/such/dir/file.txt", "x")
} catch e : FileNotFoundError {
  <: "父目录不存在"
}
```

##### `fs.exists(path)` / `fs.isDir(path)` / `fs.isFile(path)` / `fs.isLink(path)`

签名：
- `fs.exists(path: str) -> bool` — 路径是否存在（跟随符号链接）
- `fs.isDir(path: str) -> bool` — 是否为目录（跟随符号链接）
- `fs.isFile(path: str) -> bool` — 是否为普通文件（跟随符号链接）
- `fs.isLink(path: str) -> bool` — 是否为符号链接本身（不跟随，用 `lstat`）

返回值：`bool` — 不抛异常（即使路径不存在也返回 `false`）；仅参数类型错误抛 `TypeError`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |

边界情形：
- `fs.exists`/`fs.isDir`/`fs.isFile` 跟随符号链接：链接指向的目标决定结果
- `fs.isLink` 不跟随：仅判断路径本身是否为符号链接
- 破损的符号链接：`exists` 返 `false`，`isLink` 返 `true`
- `fs.exists("")` 返 `false`

用例：
```al
import fs

fs.writeFile("/tmp/x.txt", "hi")
assert(fs.exists("/tmp/x.txt") == true)
assert(fs.isFile("/tmp/x.txt") == true)
assert(fs.isDir("/tmp/x.txt") == false)
assert(fs.isLink("/tmp/x.txt") == false)

# 创建符号链接（POSIX，借 os.system）
os.system("ln -s /tmp/x.txt /tmp/link.txt")
assert(fs.isLink("/tmp/link.txt") == true)
assert(fs.isFile("/tmp/link.txt") == true)  # 跟随链接

# 不存在路径
assert(fs.exists("/no/such/path") == false)
```

##### `fs.removeFile(path)` / `fs.removeTree(path)`

签名：
- `fs.removeFile(path: str) -> void` — 删除文件（不删目录，目录抛 `IsADirectoryError`）
- `fs.removeTree(path: str) -> void` — 递归删除文件或目录树

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 目标路径 |

返回值：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 路径不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `FileInUseError` | 文件被其他句柄占用（Windows 共享/锁冲突；close 后可重试） | EACCES |
| `IsADirectoryError` | `fs.removeFile` 收到目录路径 | EISDIR |
| `OSError` | 其他系统错误 | — |

边界情形：
- `fs.removeFile` 仅删文件与符号链接本身；目录路径抛 `IsADirectoryError`
- `fs.removeTree` 递归删除任意目录树，包括非空目录
- 删除符号链接：`fs.removeFile` 删除链接本身（不删目标）

用例：
```al
import fs

# 用例 1：删除文件
fs.writeFile("/tmp/trash.txt", "x")
fs.removeFile("/tmp/trash.txt")
assert(fs.exists("/tmp/trash.txt") == false)

# 用例 2：fs.removeFile 拒绝删目录
fs.mkDir("/tmp/trashdir")
try {
  fs.removeFile("/tmp/trashdir")  # 抛 IsADirectoryError
} catch e : IsADirectoryError {
  <: "请用 fs.removeTree 删目录"
}

# 用例 3：递归删除目录树
fs.mkDir("/tmp/tree/a/b/c", recursive=true)
fs.writeFile("/tmp/tree/a/b/c/file.txt", "deep")
fs.removeTree("/tmp/tree")
assert(fs.exists("/tmp/tree") == false)
```

##### `fs.rename(old, new)`

签名：`(old: str, new: str) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `old` | str | 是 | 源路径 |
| `new` | str | 是 | 目标路径 |

返回值：`void`

行为：调用 POSIX `rename(2)` / Windows `_wrename`，原子操作。

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 源路径不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `FileInUseError` | 目标（或源）被其他句柄占用（Windows 共享/锁冲突；close 后可重试） | EACCES |
| `FileExistsError` | 目标已存在且不允许覆盖（Windows 平台目录场景） | EEXIST |
| `OSError` | 跨设备重命名（`EXDEV`）等 | EXDEV |

边界情形：
- 文件重命名：目标已存在则原子覆盖（POSIX 语义）
- 目录重命名：目标须为空目录或不存在的目录（POSIX 限制）
- 跨文件系统：抛 `OSError`(`EXDEV`)；用户须改用 `fs.copyFile` + `fs.removeFile`
- `old == new`：no-op，返回 `void`

用例：
```al
import fs

fs.writeFile("/tmp/a.txt", "content")
fs.rename("/tmp/a.txt", "/tmp/b.txt")
assert(fs.exists("/tmp/a.txt") == false)
assert(fs.exists("/tmp/b.txt") == true)

# 跨设备重命名抛 OSError
try {
  fs.rename("/tmp/file", "/other-fs/file")
} catch e : OSError {
  if e.errno == 18 {  # EXDEV
    <: "跨设备，改用 copy + remove"
  }
}
```

##### `fs.copyFile(src, dst)` / `fs.copyTree(src, dst)`

签名：
- `fs.copyFile(src: str, dst: str, preserveMeta: bool = false) -> void` — 复制单个文件（覆盖目标）
- `fs.copyTree(src: str, dst: str) -> void` — 递归复制目录树

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `src` | str | 是 | — | 源路径 |
| `dst` | str | 是 | — | 目标路径（`copy` 文件会被覆盖；`copyTree` 须不存在或为空目录） |
| `preserveMeta` | bool | 否 | `false` | `true` 时把源的元数据应用到副本：保留权限位与 atime/mtime（必须成功，失败抛 `OSError`）；POSIX 扩展属性尽力复制、失败不影响调用；Windows 仅保留 mtime（无 POSIX 权限位，与 `fs.chmod` 一致）并跳过 xattr。`false`（默认）保持普通复制行为：新时间戳与默认权限 |

返回值：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配（含 `preserveMeta` 非 bool） | — |
| `FileNotFoundError` | 源路径不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |
| `IsADirectoryError` | `fs.copyFile` 源是目录（应改用 `copyTree`） | EISDIR |
| `FileExistsError` | `fs.copyTree` 目标已存在且非空 | EEXIST |
| `OSError` | 其他系统错误 | — |

边界情形：
- `fs.copyFile` 不传 `preserveMeta` 时仅复制文件内容：目标获得新时间戳与默认权限
- `fs.copyFile` 传 `preserveMeta=true` 时应用源的 mode 与 atime/mtime（POSIX 上 xattr 尽力复制）
- `fs.copyTree` 不接受 `preserveMeta`；始终只复制内容
- `fs.copyFile` 目标已存在则覆盖
- `fs.copyTree` 递归复制目录与文件，保留目录结构；目标已存在非空目录抛 `FileExistsError`
- 大文件按 4KB 块流式复制

用例：
```al
import fs

# 用例 1：复制文件
fs.writeFile("/tmp/src.txt", "data")
fs.copyFile("/tmp/src.txt", "/tmp/dst.txt")
assert(fs.readFile("/tmp/dst.txt") == "data")

# 用例 1b：保留元数据复制（mode + mtime/atime）
fs.chmod("/tmp/src.txt", 0o600)
fs.copyFile("/tmp/src.txt", "/tmp/dst2.txt", preserveMeta=true)
assert((fs.stat("/tmp/dst2.txt")["mode"] & 0o7777) == 0o600)

# 用例 2：源是目录抛 IsADirectoryError
fs.mkDir("/tmp/srcdir")
try {
  fs.copyFile("/tmp/srcdir", "/tmp/dstdir")
} catch e : IsADirectoryError {
  fs.copyTree("/tmp/srcdir", "/tmp/dstdir")
}

# 用例 3：递归复制目录树
fs.mkDir("/tmp/tree/sub", recursive=true)
fs.writeFile("/tmp/tree/sub/file.txt", "deep")
fs.copyTree("/tmp/tree", "/tmp/tree-copy")
assert(fs.readFile("/tmp/tree-copy/sub/file.txt") == "deep")
```

##### `fs.mkDir(path, recursive=false, existOk=false, mode=0o755)`

签名：`(path: str, recursive: bool = false, existOk: bool = false, mode: int = 0o755) -> void`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `path` | str | 是 | — | 目录路径 |
| `recursive` | bool | 否 | `false` | `true` 时递归创建所有缺失的中间目录 |
| `existOk` | bool | 否 | `false` | `true` 时已存在不抛异常；`false` 时已存在抛 `FileExistsError` |
| `mode` | int | 否 | `0o755` | 本次调用创建的**每个**目录的权限位（叶子目录以及 `recursive=true` 时的全部中间层级）；仍受进程 umask 过滤（`mkdir(2)`）；取值范围 `0..0o7777` |

返回值：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配（含 `mode` 非 int） | — |
| `ValueError` | `mode` 超出范围（不在 `0..0o7777`） | — |
| `FileNotFoundError` | 父目录不存在且 `recursive=false` | ENOENT |
| `FileExistsError` | 目录已存在且 `existOk=false` | EEXIST |
| `PermissionError` | 权限不足 | EACCES |
| `NotADirectoryError` | 路径中间组件是文件 | ENOTDIR |

边界情形：
- 不传 `mode` 时，创建权限为 `0777 & ~umask`（受进程 umask 影响，典型为 `0755`）
- `mode` 受进程 umask 过滤：实际权限为 `mode & ~umask`
- `recursive=true` 自动创建所有缺失的中间目录，且每个目录都用 `mode`
- `recursive=true, existOk=true` 是最常用的安全创建模式
- Windows 接受 `mode` 但忽略之（无 POSIX 权限位），与 `fs.chmod` 一致

用例：
```al
import fs

# 用例 1：递归创建
fs.mkDir("/tmp/a/b/c", recursive=true, existOk=true)

# 用例 2：默认参数
fs.mkDir("/tmp/single")  # 父目录 /tmp 必须存在；已存在抛 FileExistsError
fs.mkDir("/tmp/single", existOk=true)  # 已存在不抛

# 用例 3：父目录不存在
try {
  fs.mkDir("/tmp/no/x/y")  # /tmp/no 不存在
} catch e : FileNotFoundError {
  <: "父目录不存在，请用 recursive=true"
}

# 用例 4：自定义权限（仅属主可访问，应用到每个创建的层级）
fs.mkDir("/tmp/private/x", recursive=true, mode=0o700)
```

##### `fs.removeDir(path)`

签名：`(path: str) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 目录路径 |

返回值：`void`

行为：仅删除空目录；非空目录抛 `OSError`(`ENOTEMPTY`)。

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 目录不存在 | ENOENT |
| `NotADirectoryError` | 路径是文件 | ENOTDIR |
| `PermissionError` | 权限不足 | EACCES |

注意：`path` 本身可 `stat` 但无法打开迭代时（目录可 stat 仅需父链执行权限；打开迭代需对目录自身的读权限，权限位为 0 或平台权限框架拒绝时触发），同样按上表抛出异常，绝不静默返回空列表。空列表仅表示目录真实为空。信号中断（EINTR）属瞬时打断而非失败：打开与迭代按 POSIX 语义有限次立即重试，重试耗尽才按上表分类抛出。
| `NotADirectoryError` | 路径是文件（不是目录） | ENOTDIR |
| `OSError` | 目录非空 | ENOTEMPTY |

边界情形：
- 目录含隐藏文件也算非空（抛 `OSError`）
- 删除符号链接：`fs.removeDir` 失败（POSIX `rmdir` 不接受符号链接）；改用 `fs.removeFile`

用例：
```al
import fs

fs.mkDir("/tmp/emptydir")
fs.removeDir("/tmp/emptydir")

# 非空目录抛 OSError
fs.mkDir("/tmp/nonempty")
fs.writeFile("/tmp/nonempty/file.txt", "x")
try {
  fs.removeDir("/tmp/nonempty")
} catch e : OSError {
  if e.errno == 39 {  # ENOTEMPTY
    fs.removeTree("/tmp/nonempty")
  }
}
```

##### `fs.listDir(path)`

签名：`(path: str) -> list[str]`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 目录路径 |

返回值：`list[str]` — 条目名列表（仅 basename，非完整路径）；排除 `"."` 与 `".."`；顺序未定义（如需排序请用 `arr.sort()`）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 目录不存在 | ENOENT |
| `NotADirectoryError` | 路径是文件 | ENOTDIR |
| `PermissionError` | 权限不足 | EACCES |

边界情形：
- 隐藏文件（以 `.` 开头）正常返回
- 空目录返回 `[]`
- 符号链接作为条目返回（链接本身的名字）
- Windows 用 `FindFirstFileW`/`FindNextFileW`，UTF-16 转 UTF-8

用例：
```al
import fs

fs.mkDir("/tmp/listdir")
fs.writeFile("/tmp/listdir/a.txt", "1")
fs.writeFile("/tmp/listdir/b.txt", "2")

entries = fs.listDir("/tmp/listdir")
# entries 可能是 ["a.txt", "b.txt"]（顺序未定义）
assert(entries.len == 2)
assert(entries.contains("a.txt"))

# 排序使用
sorted = entries
sorted.sort()
assert(sorted[0] == "a.txt")

# 文件路径而非目录抛 NotADirectoryError
try {
  fs.listDir("/tmp/listdir/a.txt")
} catch e : NotADirectoryError {
  <: "不是目录"
}
```

##### `fs.scanDir(path)`

签名：`(path: str) -> list[dict]`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 目录路径 |

返回值：`list[dict]` — 每项含以下字段（单次系统调用获取，避免用户循环 `stat`）：

| 字段 | 类型 | 说明 |
|---|---|---|
| `name` | str | 条目名（basename，不含路径） |
| `isDir` | bool | 是否为目录 |
| `isFile` | bool | 是否为普通文件 |
| `isLink` | bool | 是否为符号链接（不跟随） |
| `hidden` | bool | 平台隐藏属性。Windows 取 `FILE_ATTRIBUTE_HIDDEN`（逐条 `GetFileAttributesW`）；POSIX 恒 `false` |
| `size` | int | 文件大小（字节）；目录返 `-1` |

与 `fs.listDir` 的区别：
- `fs.listDir` 返 `list[str]`（仅名字，无类型信息）
- `fs.scanDir` 返 `list[dict]`（含类型与大小，单次遍历高效）
- 两者都不排序（如需排序请 `.sort()`）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 目录不存在 | ENOENT |
| `NotADirectoryError` | 路径是文件 | ENOTDIR |
| `PermissionError` | 权限不足 | EACCES |

用例：
```al
import fs

# 用例 1：区分文件与目录
entries = fs.scanDir("/tmp")
for entry : entries {
  if entry["isDir"] {
    <: "[DIR]  " + entry["name"]
  } else {
    <: "[FILE] " + entry["name"] + " (" + str(entry["size"]) + " bytes)"
  }
}

# 用例 2：仅列出文件
files = []
for entry : fs.scanDir("/tmp") {
  if entry["isFile"] {
    files.append(entry["name"])
  }
}
files.sort()
<: files
```

##### `fs.walk(path)`

签名：`(path: str) -> iterator`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 根目录路径 |

返回值：迭代器，每次 yield 一个 `list`：`[dirPath: str, dirs: list[str], files: list[str]]`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 根目录不存在 | ENOENT |
| `NotADirectoryError` | 路径是文件 | ENOTDIR |
| `PermissionError` | 根目录无读取/进入权限 | EACCES |
| `OSError` | 其他 I/O 错误（如 stat 与打开之间目录被删除的竞态） | — |

边界情形：
- 默认自顶向下遍历（top-down）：先 yield 父目录（根目录恰好产出一次），再 yield 子目录
- 空目录合法：仅 yield 根目录一项 `[root, [], []]`，随后迭代结束，不抛异常
- 惰性：条目在 for-in 每轮推进时按需产生；`break` 后剩余目录永不遍历
- 同步遍历：不自动让出协程；超大目录树建议在独立协程中使用或控制遍历规模
- 不可读的子树被跳过；根目录不可读/不存在/是文件则按异常表抛出
- 子目录的 `dirs` 列表为只读快照，不可通过修改该列表来控制遍历（如需过滤子目录，请在循环体内跳过）

用例：
```al
import fs

fs.mkDir("/tmp/walk/a/b", recursive=true)
fs.writeFile("/tmp/walk/root.txt", "1")
fs.writeFile("/tmp/walk/a/file.txt", "2")
fs.writeFile("/tmp/walk/a/b/deep.txt", "3")

for entry : fs.walk("/tmp/walk") {
  dirPath = entry[0]
  dirs = entry[1]
  files = entry[2]
  <: dirPath + " dirs=" + str(dirs.len) + " files=" + str(files.len)
}
# 输出：
# /tmp/walk dirs=1 files=1
# /tmp/walk/a dirs=1 files=1
# /tmp/walk/a/b dirs=0 files=1
```

##### `fs.size(path)`

签名：`(path: str) -> int`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径（跟随符号链接） |

返回值：`int` — 文件大小（字节数）；目录返回 `-1`（目录 inode 大小无意义，故显式返 -1 而非 inode 大小，避免误导）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 路径不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |

边界情形：
- 跟随符号链接：返回目标文件的大小
- 目录返回 `-1`（避免 inode 大小误导）
- 空文件返回 `0`
- 大文件（>2GB）正确返回（int64）

用例：
```al
import fs

fs.writeFile("/tmp/size.txt", "hello")
assert(fs.size("/tmp/size.txt") == 5)

fs.mkDir("/tmp/sizedir")
assert(fs.size("/tmp/sizedir") == -1)

try {
  fs.size("/no/such")
} catch e : FileNotFoundError {
  <: "不存在"
}
```

##### `fs.stat(path)`

签名：`(path: str) -> dict`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径（跟随符号链接） |

返回值：`dict` — 包含以下字段：

| 字段 | 类型 | 说明 |
|---|---|---|
| `size` | int | 文件大小（字节）；目录返回 `-1` |
| `isDir` | bool | 是否为目录 |
| `isFile` | bool | 是否为普通文件 |
| `isLink` | bool | 是否为符号链接（对**原始路径**做 `lstat` 判定，不跟随；符号链接返回 `true`，普通文件返回 `false`） |
| `hidden` | bool | 平台隐藏属性。Windows 取 `FILE_ATTRIBUTE_HIDDEN`；POSIX 恒 `false`（`.` 前缀是应用层惯例，非文件系统属性） |
| `system` | bool | 平台系统属性。Windows 取 `FILE_ATTRIBUTE_SYSTEM`；POSIX 恒 `false` |
| `mode` | int | 完整 `st_mode`（含文件类型位，如普通文件 `0o100644`；纯权限位需 `mode & 0o777`）；Windows 简化 |
| `mtime` | float | 最后修改时间（Unix 秒，含小数） |
| `ctime` | float | 创建/状态变更时间（Unix 秒）。Windows 由 Win32 `ftCreationTime` 填充（MSVCRT stat 不携带该值）；POSIX 为 `stat(2)` 的 `st_ctime` |
| `atime` | float | 最后访问时间（Unix 秒）。Windows 由 Win32 `ftLastAccessTime` 填充；POSIX 为 `st_atime` |

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 路径不存在 | ENOENT |
| `PermissionError` | 权限不足 | EACCES |

用例：
```al
import fs

fs.writeFile("/tmp/stat.txt", "hello")
info = fs.stat("/tmp/stat.txt")
assert(info.size == 5)
assert(info.isFile == true)
assert(info.isDir == false)
assert(info.mtime > 0)
assert(info.mode > 0)
```

##### `fs.realpath(path)`

签名：`(path: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 路径（不自动展开 `~`，由 `path.expandUser` 负责） |

返回值：`str` — 解析后的绝对路径；调用 `std::filesystem::weakly_canonical`

行为：
- 词法归一化 `.` 与 `..`
- 解析存在的路径组件的符号链接
- 相对路径基于 `os.getCwd()` 解析
- 不存在的路径返回词法归一化后的绝对路径

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |

边界情形：
- macOS 上 `fs.realpath("/tmp")` 返 `"/private/tmp"`（解析符号链接）
- `fs.realpath("nonexistent")` 返绝对路径 `"$cwd/nonexistent"`（不抛异常）
- 不展开 `~`：`fs.realpath("~/x")` 返 `"$cwd/~/x"`（用户须先调 `path.expandUser`）

用例：
```al
import fs
import path

# 用例 1：解析符号链接
<: fs.realpath("/tmp")  # macOS: "/private/tmp"

# 用例 2：展开 ~ 需配合 path.expandUser
expanded = path.expandUser("~/notes.txt")
<: fs.realpath(expanded)  # "/Users/you/notes.txt"

# 用例 3：相对路径解析为绝对
<: fs.realpath("a/b/../c")  # "$cwd/a/c"

# 用例 4：路径不存在不抛异常
<: fs.realpath("/no/such/path/x")  # "/no/such/path/x"
```

##### `fs.chmod(path, mode)`

签名：`(path: str, mode: int) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径 |
| `mode` | int | 是 | 权限位（POSIX 八进制，如 `0o755`） |

返回值：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 路径不存在 | ENOENT |
| `PermissionError` | 权限不足（非 root 改属主等） | EACCES |
| `OSError` | Windows 不支持或路径不当 | — |

边界情形：
- POSIX：`mode` 直接传给 `chmod(2)`
- Windows：不支持，调用直接抛 `OSError`

用例：
```al
import fs

fs.writeFile("/tmp/perm.txt", "x")
fs.chmod("/tmp/perm.txt", 0o600)  # 仅属主读写
fs.chmod("/tmp/perm.txt", 0o755)  # 属主全权限，其他读写执行
```

##### `fs.isWritable(path)`

签名：`(path: str) -> bool`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件或目录路径 |

返回值：`bool` — 当前进程是否可写该路径；不抛异常（路径不存在也返回 `false`）；仅参数类型错误抛 `TypeError`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |

边界情形：
- POSIX：`access(W_OK)` 判定，反映当前进程的有效 uid/gid（属主/组/其他写位中命中即写）；root 用户即使无写位也可写
- Windows：无 `access(2)` 等价物，按只读属性位判定：`FILE_ATTRIBUTE_READONLY` 清除即可写
- 路径不存在：返回 `false`（与 `isDir`/`isFile` 谓词族一致，不抛）
- 目录：判定的是"能否在该目录内创建/删除条目"（POSIX 需目录写位 + 执行位）
- ACL / 只读挂载等超出 mode/属性位的机制不在判定范围（返回值可能与实际写入能力不一致）

用例：
```al
import fs

fs.writeFile("/tmp/w.txt", "x")
assert(fs.isWritable("/tmp/w.txt") == true)
fs.chmod("/tmp/w.txt", 0o444)
assert(fs.isWritable("/tmp/w.txt") == false)  # root 除外
fs.chmod("/tmp/w.txt", 0o644)
assert(fs.isWritable("/tmp/w.txt") == true)

# 不存在路径
assert(fs.isWritable("/no/such/path") == false)
```

##### `fs.touch(path)`

签名：`(path: str) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径 |

返回值：`void`

行为：路径不存在则创建空文件；路径存在则更新 mtime/atime 为当前时间。

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `PermissionError` | 父目录无写权限 | EACCES |
| `OSError` | 其他系统错误 | — |

用例：
```al
import fs

fs.touch("/tmp/touched.txt")
assert(fs.exists("/tmp/touched.txt") == true)
assert(fs.size("/tmp/touched.txt") == 0)
```

---

##### FileObj 方法

`fs.open(path, mode)` 返回的 `FileObj` 对象支持以下方法：

| 方法 | 签名 |
| --- | --- |
| `f.read([size])` | `([int]) -> str\|bytes` |
| `f.readBytes([size])` | `([int]) -> bytes` |
| `f.write(data)` | `(str\|bytes) -> int` |
| `f.writeBytes(data)` | `(bytes\|str) -> int` |
| `f.close()` | `() -> void` |
| `f.seek(offset, whence)` | `(int, int=0) -> int` |
| `f.tell()` | `() -> int` |
| `f.readLine([keepNewline])` | `([bool=true]) -> str\|void` |
| `f.readLines([keepNewline])` | `([bool=true]) -> list[str]` |
| `f.flush()` | `() -> void` |
| `f.truncate([size])` | `([int]) -> void` |
| `f.iter()` | `() -> iterator` |
| `f.fileno()` | `() -> int` |

##### `f.read([size])` / `f.readBytes([size])`

签名：
- `f.read(size: int = void) -> str | bytes` — 文本模式返 `str`，二进制模式返 `bytes`
- `f.readBytes(size: int = void) -> bytes` — 总是返 `bytes`（不论模式）

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `size` | int | 否 | `void` | 读取字节数；省略或 `void` 表示从当前位置读到 EOF |

返回值：
- 文本模式 `f.read()`：`str`（UTF-8 严格校验，非法字节抛 `ValueError`）
- 二进制模式 `f.read()` / `f.readBytes()`：`bytes`
- 文件已关闭：抛 `OSError`(`EBADF`)
- `size > 剩余字节`：返回剩余内容（不补齐、不抛错）
- `size <= 0`：抛 `ValueError`（`file.read: size must be positive`，含 `0`）

行为：
- 无参 `f.read()` 从当前位置读到 EOF
- `f.read()` 在 EOF 时返回 `""`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |
| `ValueError` | `size < 0`；文本模式含非法 UTF-8 字节 |
| `OSError` | 文件已关闭（`EBADF`） |

用例：
```al
import fs

# 用例 1：文本模式
fs.writeFile("/tmp/r.txt", "hello world")
f = fs.open("/tmp/r.txt", "r")
<: f.read(5)    # "hello"（位置=5）
<: f.tell()     # 5
<: f.read()     # " world"（从位置5读到EOF）
<: f.read()     # "" （EOF）
f.close()

# 用例 2：二进制模式
fs.writeBytes("/tmp/r.bin", b"\x00\xFF\x42")
b = fs.open("/tmp/r.bin", "rb")
raw = b.readBytes(2)
assert(raw.len == 2 && raw[1] == 255)
b.close()

# 用例 3：size<0 抛 ValueError
f = fs.open("/tmp/r.txt", "r")
try {
  f.read(-1)
} catch e : ValueError {
  <: "size 不能为负"
}
f.close()
```

##### `f.write(data)` / `f.writeBytes(data)`

签名：
- `f.write(data: str|bytes) -> int` — 文本模式接受 `str`，二进制模式接受 `bytes`/`str`
- `f.writeBytes(data: bytes|str) -> int` — 接受 `bytes` 或 `str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `data` | str \| bytes | 是 | 写入数据；`str` 自动 UTF-8 编码 |

返回值：`int` — 实际写入字节数（部分写返回实际数，不返 0）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配（如文本模式传 `bytes`） |
| `OSError` | 文件已关闭、写入失败（如磁盘满） |

行为：
- 接受 `bytes` 与 `str`（依 mode）
- `bytes` 逐字节完整写入（可含 NUL）；`str` 按其字节串长度写入，嵌入 NUL 的 `str` 被截断到首个 `\0`（二进制内容请用 `bytes`）
- 部分写返回实际字节数

用例：
```al
import fs

# 用例 1：文本模式只接受 str
f = fs.open("/tmp/w.txt", "w")
assert(f.write("hello") == 5)
try {
  f.write(b"\x00")  # TypeError
} catch e : TypeError {
  <: "文本模式不接受 bytes"
}
f.close()

# 用例 2：二进制模式接受 bytes/str
b = fs.open("/tmp/w.bin", "wb")
assert(b.writeBytes(b"\x00\xFF") == 2)
assert(b.write("AB") == 2)  # str 自动 UTF-8 编码
b.close()

# 用例 3：追加模式
a = fs.open("/tmp/a.txt", "a")
a.write("line1\n")
a.write("line2\n")
a.close()
```

##### `f.close()` / `f.flush()` / `f.truncate([size])`

签名：
- `f.close() -> void` — 关闭文件并释放资源；幂等
- `f.flush() -> void` — 刷新缓冲区（确保数据写入 OS）
- `f.truncate(size: int = void) -> void` — 截断文件；`size` 省略时截到当前位置

返回值：`void`

异常：

| 异常 | 触发条件 |
|---|---|
| `OSError` | `flush`/`truncate` 失败（如已关闭） |
| `TypeError` | `truncate` 的 `size` 非 `int` |
| `ValueError` | `truncate` 的 `size < 0` |

用例：
```al
import fs

f = fs.open("/tmp/x.txt", "w")
f.write("hello")
f.flush()           # 立即刷入磁盘
f.truncate(3)       # 截断为 3 字节
f.close()

# 幂等 close
f.close()
f.close()  # 不抛异常

# truncate 到当前位置
f = fs.open("/tmp/y.txt", "r+")
f.write("abcdef")
f.truncate()        # 截到位置6（已写6字节）
f.close()
```

##### `f.seek(offset, whence=0)` / `f.tell()`

签名：
- `f.seek(offset: int, whence: int = 0) -> int` — 设置位置，返回新位置
- `f.tell() -> int` — 返回当前位置

whence 取值：

| whence | 含义 |
|---|---|
| `0`（默认） | `SEEK_SET` — 从文件开头 |
| `1` | `SEEK_CUR` — 从当前位置 |
| `2` | `SEEK_END` — 从文件末尾 |

返回值：
- `seek`：返回新位置（int，从文件开头的字节偏移）
- `tell`：返回当前位置（int）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |
| `ValueError` | `whence` 不在 0/1/2；`whence=0` 时 `offset < 0` |
| `OSError` | 文件已关闭 |

边界情形：
- `f.seek(0, 0)` 重置到开头
- `f.seek(0, 2)` 定位到末尾（用于获取文件大小：先 `seek(0,2)` 再 `tell()`）
- `f.seek(-3, 1)` 向后移 3 字节（`whence=1`/`2` 允许负 offset）
- `f.seek(1000000, 0)` 超过 EOF：定位成功（POSIX 允许 sparse 文件）

用例：
```al
import fs

f = fs.open("/tmp/x.txt", "r")
f.seek(5)             # whence 默认 0
assert(f.tell() == 5)
f.seek(2, 1)          # 从当前位置前进 2
assert(f.tell() == 7)
f.seek(0, 2)          # 定位到末尾
endPos = f.tell()
f.seek(-3, 2)          # 从末尾后退 3
assert(f.tell() == endPos - 3)
f.close()

# whence 非法抛 ValueError
f = fs.open("/tmp/x.txt", "r")
try {
  f.seek(0, 99)
} catch e : ValueError {
  <: "whence 必须是 0/1/2"
}
f.close()
```

##### `f.readLine([keepNewline=true])` / `f.readLines([keepNewline=true])`

签名：
- `f.readLine(keepNewline: bool = true) -> str | void` — 读取一行
- `f.readLines(keepNewline: bool = true) -> list[str]` — 读取所有行

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `keepNewline` | bool | 否 | `true` | `true` 保留末尾 `\n`（`\r\n` 也保留完整）；`false` 剥离末尾换行 |

返回值：
- `readLine`：返 `str`（保留行尾终止符，与队列/直接读取两条内部路径统一）；EOF 返 `void`（与原行为一致）
- `readLines`：返 `list[str]`；空文件返 `[]`

行为：
- UTF-8 严格校验
- 默认保留末尾 `\n`/`\r\n`
- 单行长度无上限（动态增长缓冲，超长行一次完整返回）
- `readLine` 多次调用直到返 `void` 表示读完

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |
| `ValueError` | 行内容含非法 UTF-8 字节 |
| `OSError` | 文件已关闭 |

用例：
```al
import fs

fs.writeFile("/tmp/lines.txt", "line1\nline2\nline3")
f = fs.open("/tmp/lines.txt", "r")

# 默认保留 \n
<: f.readLine()       # "line1\n"
<: f.readLine()       # "line2\n"
<: f.readLine()       # "line3"（无末尾 \n）
<: f.readLine()       # void（EOF）
f.close()

# 剥离末尾换行
f = fs.open("/tmp/lines.txt", "r")
<: f.readLine(keepNewline=false)  # "line1"
lines = f.readLines(keepNewline=false)
# ["line2", "line3"]
f.close()
```

##### `f.iter()` / `f.fileno()`

签名：
- `f.iter() -> iterator` — 返回行迭代器，支持 `for line : f.iter() { ... }`
- `f.fileno() -> int` — 返回底层文件描述符（POSIX fd 或 Windows HANDLE 转换的 int）

返回值：
- `iter`：每次 yield 一行（`str`，含 `\n`）；快照语义，调用时从当前位置读取至 EOF 的全部行，
  迭代期间对文件的后续写入不影响迭代内容；文件必须处于打开状态，否则抛 `OSError`
- `fileno`：`int` 文件描述符

用例：
```al
import fs

# 用例 1：行迭代
fs.writeFile("/tmp/iter.txt", "a\nb\nc\n")
f = fs.open("/tmp/iter.txt", "r")
for line : f.iter() {
  <: line.chomp()  # chomp 移除末尾 \n（如有）
}
f.close()

# 用例 2：获取 fd
f = fs.open("/tmp/x.txt", "r")
fd = f.fileno()
<: fd  # 整数文件描述符（供底层系统接口使用；注意 os.kill 接收的是 pid 而非 fd）
f.close()
```

### 16.8 path 模块（路径操作）

`path` 模块提供路径操作（拼接、归一化、解析）。除 `path.resolve`（需 `getcwd`）与 `path.expandUser`（需 `getenv`）外，其余函数均为纯词法操作，不访问文件系统（不做 `lstat`/`stat`/`realpath` 等系统调用）。跨平台兼容，自动处理 Windows `\` 与 POSIX `/` 分隔符。底层基于 C++17 `std::filesystem::path`。

导入方式：
```al
import path
```

##### 常量

| 常量 | 类型 | 值 | 说明 |
|---|---|---|---|
| `path.sep` | str | 恒 `"/"` | 路径分隔符（跨平台恒为 `/`，path 模块所有函数返回值统一使用正斜杠；需要 OS 原生分隔符时用 `path.fromSlash`） |
| `path.delimiter` | str | POSIX `":"`，Windows `";"` | PATH 环境变量分隔符 |

##### 函数总览

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `path.join(...)` | `(...str) -> str` | 用分隔符依次拼接路径，返回值统一正斜杠；中段出现绝对路径则重置累计 |
| `path.normalize(p)` | `(str) -> str` | 词法归一化：折叠 `.`/`..`、合并连续分隔符、去末尾分隔符 |
| `path.resolve(...)` | `(...str) -> str` | 拼接并归一化为绝对路径（无绝对参数时基于 cwd；不展开 `~`、不解析符号链接） |
| `path.relative(from, to)` | `(str, str) -> str` | 计算从 `from` 到 `to` 的相对路径；同路径返 `"."` |
| `path.dirName(p)` | `(str) -> str` | 返回目录部分（最后一个分隔符之前）；无目录部分返 `""` |
| `path.baseName(p[, ext])` | `(str[, str]) -> str` | 返回文件名部分；提供 `ext` 且精确后缀匹配时剥离该后缀 |
| `path.extName(p)` | `(str) -> str` | 返回扩展名（含前导 `.`；无扩展返 `""`） |
| `path.parse(p)` | `(str) -> dict` | 解析路径为 dict（`root`/`dir`/`base`/`name`/`ext` 五键） |
| `path.format(parts)` | `(dict) -> str` | 由 `path.parse` 风格的 dict 重建路径（`base` 优先于 `name`+`ext`） |
| `path.isAbsolute(p)` | `(str) -> bool` | 判断是否为绝对路径（Windows 需带盘符） |
| `path.toSlash(p)` | `(str) -> str` | OS 原生分隔符转 POSIX `/`（POSIX 上无操作） |
| `path.fromSlash(p)` | `(str) -> str` | POSIX `/` 转 OS 原生分隔符（POSIX 上无操作） |
| `path.expandUser(p)` | `(str) -> str` | 展开开头的 `~`/`~user` 为用户主目录（路径中段的 `~` 不展开） |
| `path.commonPath(...)` | `(...str) -> str` | 返回 2 个及以上路径的最长公共路径前缀（无公共前缀返 `""`） |
| `path.sameFile(a, b)` | `(str, str) -> bool` | 判断两路径是否指向同一文件（`weakly_canonical` 比较，访问文件系统） |
| `path.isLink(p)` | `(str) -> bool` | 判断路径本身是否为符号链接（lstat 不跟随；破损链接返 `true`） |

---

##### `path.join(...args)`

签名：`(...args: str) -> str`

参数：变参，1 个或多个字符串组件。

返回值：`str` — 拼接后的路径（统一使用正斜杠 `/`，跨平台一致）

行为：用 `std::filesystem::path::operator/=` 依次拼接。中段若出现绝对路径，则重置累计并从该绝对路径开始拼接（POSIX 语义）。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（非 str）或参数数量为 0 |
| `ValueError` | 任意参数为空字符串 |

边界情形：
- 单参数：归一化为正斜杠后返回
- 绝对路径在中段：`path.join("a", "/b", "c")` → `"/b/c"`
- `..` 与 `.` 段不归一化（用 `path.normalize`）

用例：
```al
import path

# 用例 1：基本拼接
<: path.join("usr", "local", "bin")  # "usr/local/bin"

# 用例 2：绝对路径重置
<: path.join("a", "/b", "c")         # "/b/c"

# 用例 3：单参数原样返回
<: path.join("/usr/local/bin")       # "/usr/local/bin"

# 用例 4：Windows 上返回值同样使用正斜杠
<: path.join("Users", "test")        # Windows: "Users/test"（需原生分隔符时用 path.fromSlash）
```

##### `path.normalize(p)`

签名：`(p: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `p` | str | 是 | 路径字符串 |

返回值：`str` — 归一化后的路径（统一正斜杠）

行为：调用 `std::filesystem::path::lexically_normal()`，折叠 `.` 与 `..` 段，合并多个连续分隔符，去除末尾分隔符（除根路径外）。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |

边界情形：
- `path.normalize("a/./b/../c")` → `"a/c"`
- `path.normalize("a//b///c")` → `"a/b/c"`
- `path.normalize("../a/b")` → `"../a/b"`（保留前导 `..`）
- `path.normalize("/a/../../b")` → `"/b"`（`..` 超过根目录被丢弃）
- `path.normalize("")` → `"."`

用例：
```al
import path

<: path.normalize("usr//lib/../bin")   # "usr/bin"
<: path.normalize("/a/./b/../c/")       # "/a/c"
<: path.normalize("../a/b")             # "../a/b"
```

##### `path.resolve(...args)`

签名：`(...args: str) -> str`

参数：变参，0 个或多个字符串。0 参数时返回当前工作目录。

返回值：`str` — 绝对路径（统一正斜杠）

行为：
1. 从右向左扫描参数，遇到第一个绝对路径作为基准；之前的参数丢弃
2. 若无绝对路径参数，前缀 `os.getCwd()` 作为基准
3. 词法归一化（`lexically_normal()`），剥离末尾分隔符（除根路径）
4. 不展开 `~`（用 `path.expandUser`）、不解析符号链接（用 `fs.realpath`）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |

边界情形：
- `path.resolve()` 返回当前工作目录
- `path.resolve("/usr/local", "../bin")` → `"/usr/bin"`
- `path.resolve("/a/b", "/c/d")` → `"/c/d"`（最后一个绝对路径胜出）
- `path.resolve("relative", "path")` → `"$CWD/relative/path"`

用例：
```al
import path
import os

# 用例 1：基于绝对路径
<: path.resolve("/usr/local", "../bin")  # "/usr/bin"

# 用例 2：基于 cwd
<: path.resolve("relative", "path")  # "$CWD/relative/path"

# 用例 3：无参数返回 cwd
<: path.resolve()  # 等同 os.getCwd()

# 用例 4：多绝对路径，最后一个胜出
<: path.resolve("/a/b", "/c/d", "e")  # "/c/d/e"
```

##### `path.relative(from, to)`

签名：`(from: str, to: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `from` | str | 是 | 基准路径 |
| `to` | str | 是 | 目标路径 |

返回值：`str` — 从 `from` 到 `to` 的相对路径；若在不同根（如 Windows 不同盘符）返回 `to` 本身。

行为：调用 `std::filesystem::path::lexically_relative()`。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |

边界情形：
- 同路径：`path.relative("/a/b", "/a/b")` → `"."`
- 子目录：`path.relative("/usr/local", "/usr/local/bin")` → `"bin"`
- 父目录：`path.relative("/usr/local/bin", "/usr/local")` → `".."`
- 不同根（POSIX 总是同根 `/`）：`path.relative("/a/b", "/c/d")` → `"../../c/d"`

用例：
```al
import path

<: path.relative("/usr/local/bin", "/usr/local/lib")  # "../lib"
<: path.relative("/a/b", "/a/b")                       # "."
<: path.relative("/a/b", "/a/b/c")                     # "c"
```

##### `path.dirName(p)`

签名：`(p: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `p` | str | 是 | 路径 |

返回值：`str` — 目录部分（最后一个分隔符之前）

行为：调用 `std::filesystem::path::parent_path()`。

异常：`TypeError`（参数错误）

边界情形：
- `path.dirName("/usr/local/bin/al")` → `"/usr/local/bin"`
- `path.dirName("filename.txt")` → `""`（无目录部分）
- `path.dirName("/")` → `"/"`（根路径的父是自身）
- 末尾分隔符：`path.dirName("/usr/local/")` → `"/usr/local"`（剥离末尾分隔符后取 parent）

用例：
```al
import path
<: path.dirName("/usr/local/bin/al")  # "/usr/local/bin"
<: path.dirName("file.txt")          # ""
<: path.dirName("/")                 # "/"
```

##### `path.baseName(p[, ext])`

签名：`(p: str, ext: str = void) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `p` | str | 是 | 路径 |
| `ext` | str | 否 | 要剥离的扩展名（**大小写敏感**的精确后缀匹配） |

返回值：`str` — 文件名部分（最后一个分隔符之后）

行为：调用 `std::filesystem::path::filename()`；若 `ext` 提供且文件名以 `ext` 结尾，则剥离该后缀。

异常：`TypeError`（参数错误）

边界情形：
- `path.baseName("/usr/local/bin/al")` → `"al"`
- `path.baseName("/usr/local/file.txt", ".txt")` → `"file"`
- 不匹配 ext：`path.baseName("/x/file.txt", ".md")` → `"file.txt"`
- 隐藏文件：`path.baseName("/home/.bashrc")` → `".bashrc"`
- 根路径：`path.baseName("/")` → `""`
- 空字符串 ext：返回完整 basename（视为不剥离）

用例：
```al
import path
<: path.baseName("/usr/local/bin/al")          # "al"
<: path.baseName("/usr/local/file.txt", ".txt")  # "file"
<: path.baseName("/home/.bashrc")                # ".bashrc"
<: path.baseName("archive.tar.gz", ".gz")        # "archive.tar"
```

##### `path.extName(p)`

签名：`(p: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `p` | str | 是 | 路径 |

返回值：`str` — 扩展名（含前导 `.`，无扩展时返回 `""`）

行为：调用 `std::filesystem::path::extension()`，返回最后一个 `.` 之后的字符串（含 `.`）。

异常：`TypeError`（参数错误）

边界情形：
- `path.extName("file.txt")` → `".txt"`
- `path.extName("archive.tar.gz")` → `".gz"`（仅最后一段）
- `path.extName("Makefile")` → `""`（无扩展）
- `path.extName(".bashrc")` → `""`（隐藏文件无扩展）
- `path.extName("file.")` → `"."`（末尾点视为空扩展）
- `path.extName("a.b.c")` → `".c"`

用例：
```al
import path
<: path.extName("file.txt")          # ".txt"
<: path.extName("archive.tar.gz")    # ".gz"
<: path.extName("Makefile")          # ""
<: path.extName(".bashrc")           # ""
```

##### `path.parse(p)`

签名：`(p: str) -> dict`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `p` | str | 是 | 路径 |

返回值：`dict` — 含以下键：

| 键 | 类型 | 说明 |
|---|---|---|
| `root` | str | 根部分（POSIX `"/"`，Windows `"C:\\"`，相对路径为 `""`） |
| `dir` | str | 目录部分（父目录路径；绝对路径时以 root 开头，末尾分隔符去除） |
| `base` | str | 文件名（含扩展名） |
| `name` | str | 文件名（不含扩展名） |
| `ext` | str | 扩展名（含前导 `.`） |

行为：组合 `root_path`/`parent_path`/`filename`/`stem`/`extension`。

异常：`TypeError`（参数错误）

用例：
```al
import path

parts = path.parse("/usr/local/bin/al")
# parts == {"root": "/", "dir": "/usr/local/bin", "base": "al", "name": "al", "ext": ""}

parts = path.parse("dir/file.txt")
# parts == {"root": "", "dir": "dir", "base": "file.txt", "name": "file", "ext": ".txt"}

parts = path.parse("archive.tar.gz")
# parts.base == "archive.tar.gz", parts.name == "archive.tar", parts.ext == ".gz"
```

##### `path.format(parts)`

签名：`(parts: dict) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `parts` | dict | 是 | `path.parse` 返回的 dict 或部分字段 |

返回值：`str` — 重建后的路径

行为（字段优先级）：
1. 若 `base` 字段非空：使用 `dir + sep + base`（`dir` 空则只用 `base`）
2. 否则：用 `name + ext` 拼成 `base`，再前缀 `dir`
3. `root` 字段被忽略（`dir` 已包含 root 部分）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数不是 dict 或数量不匹配 |
| `ValueError` | dict 字段类型不正确 |

边界情形：
- 空字段被合理跳过
- `base` 优先于 `name + ext`

用例：
```al
import path

# 用例 1：用 name + ext 重建
<: path.format({"dir": "/usr/local/bin", "name": "al", "ext": ".al"})
# "/usr/local/bin/al.al"

# 用例 2：用 base 优先重建
<: path.format({"dir": "/usr/local/bin", "base": "al"})
# "/usr/local/bin/al"

# 用例 3：仅文件名
<: path.format({"base": "file.txt"})
# "file.txt"
```

##### `path.isAbsolute(p)`

签名：`(p: str) -> bool`

返回值：`bool` — 是否为绝对路径

行为：调用 `std::filesystem::path::is_absolute()`。

异常：`TypeError`（参数错误）

边界情形：
- POSIX：`path.isAbsolute("/usr/local")` → `true`
- POSIX：`path.isAbsolute("relative/path")` → `false`
- Windows：`path.isAbsolute("C:\\Users")` → `true`
- Windows：`path.isAbsolute("/usr/local")` 在 Windows 上为 `false`（需带盘符）
- `path.isAbsolute("")` → `false`

用例：
```al
import path
<: path.isAbsolute("/usr/local")  # true (POSIX)
<: path.isAbsolute("relative")   # false
<: path.isAbsolute("")            # false
```

##### `path.toSlash(p)` / `path.fromSlash(p)`

签名：
- `path.toSlash(p: str) -> str` — OS 原生分隔符 → POSIX `/`
- `path.fromSlash(p: str) -> str` — POSIX `/` → OS 原生分隔符

行为：
- `toSlash`：在 Windows 上把 `\` 替换为 `/`；POSIX 上无操作（POSIX 路径已用 `/`）
- `fromSlash`：在 Windows 上把 `/` 替换为 `\`；POSIX 上无操作

异常：`TypeError`（参数错误）

用例：
```al
import path

# POSIX 上无操作
<: path.toSlash("/usr/local/bin")     # "/usr/local/bin"
<: path.fromSlash("/usr/local/bin")  # "/usr/local/bin"

# Windows 上转换
# path.toSlash("C:\\Users\\test")    # "C:/Users/test"
# path.fromSlash("C:/Users/test")    # "C:\\Users\\test"
```

##### `path.expandUser(p)`

签名：`(p: str) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `p` | str | 是 | 路径，可能以 `~` 或 `~user` 开头 |

返回值：`str` — 展开后的路径

行为（纯词法，仅用 `getenv`，不访问文件系统）：
1. 若 `p` 不以 `~` 开头：原样返回
2. 若 `p` 是 `~` 或 `~/...`：`getenv("HOME")`（POSIX）或 `getenv("USERPROFILE")`（Windows 上的回退值）
3. 若 `p` 是 `~user/...`：POSIX 用 `getpwnam(user)` 查询；Windows 不支持
4. `~` 在路径中段不展开（如 `/usr/~user/x`）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数不是 `str` |
| `OSError` | `~` 开头但无法确定主目录（`HOME`/`USERPROFILE` 未设置）；`~user` 用户不存在；Windows 上使用 `~user` |

边界情形：
- `HOME` 与 `USERPROFILE` 都未设置：`~/file.txt` 抛 `OSError`（不做静默透传）
- `~user` 仅 POSIX 支持（用户不存在抛 `OSError`）；Windows 上抛 `OSError`

用例：
```al
import path

# POSIX
<: path.expandUser("~/documents/file.txt")  # "/home/user/documents/file.txt"
<: path.expandUser("~")                     # "/home/user"
<: path.expandUser("/usr/local/bin")        # "/usr/local/bin" (无 ~)

# 不展开路径中段的 ~
<: path.expandUser("/usr/~user/file")       # "/usr/~user/file"
```

##### `path.commonPath(...args)`

签名：`(...args: str) -> str`

参数：变参，2 个或多个路径字符串。

返回值：`str` — 所有参数共享的最长公共路径前缀

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配或数量 < 2 |

边界情形：
- 无公共前缀返回 `""`
- 一个路径是另一个的前缀：返回前者

用例：
```al
import path

<: path.commonPath("/usr/local/bin", "/usr/local/lib", "/usr/local/share")
# "/usr/local"

<: path.commonPath("/a/b", "/c/d")
# "" (无公共前缀)

<: path.commonPath("/usr/local", "/usr/local/bin")
# "/usr/local"
```

##### `path.sameFile(a, b)`

签名：`(a: str, b: str) -> bool`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `a` | str | 是 | 路径 1 |
| `b` | str | 是 | 路径 2 |

返回值：`bool` — 两路径是否指向同一文件（基于 `weakly_canonical` 比较）

行为：分别对两路径调用 `std::filesystem::weakly_canonical()` 后比较结果相等。访问文件系统：规范化过程会解析路径中存在的符号链接部分；任一路径无法规范化（如父目录不存在）时返回 `false`，不抛异常。

异常：`TypeError`（参数错误）

用例：
```al
import path

assert(path.sameFile("/usr/local/bin", "/usr/local/bin/../bin") == true)
assert(path.sameFile("/usr/local/bin", "/usr/local/lib") == false)
```

##### `path.isLink(p)`

签名：`(p: str) -> bool`

返回值：`bool` — 路径本身是否为符号链接（基于 `lstat`，不跟随）

行为：调用 `std::filesystem::is_symlink()`（等价 `lstat`）判断路径本身是否为符号链接。破损的符号链接同样返回 `true`；路径不存在返回 `false`，不抛异常。

> 注意：`path.isLink(p)` 与 `fs.isLink(p)` 语义一致（`lstat`，不跟随）；`fs.exists` 对破损符号链接返回 `false` 而 `isLink` 返回 `true`。

异常：`TypeError`（参数错误）

用例：
```al
import path

# POSIX 符号链接判断（lstat，不跟随）
<: path.isLink("/usr/local/symlink")

# 破损的符号链接（指向不存在的目标）同样返回 true
<: path.isLink("/tmp/broken_link")
```

---

##### `path.resolve` 与 `fs.realpath` 对比

| 操作 | `path.resolve` | `fs.realpath` |
|---|---|---|
| 展开 `~` | **不**展开 | **不**展开 |
| 解析符号链接 | **不**解析 | **解析**（调用 OS `realpath`） |
| 解析相对路径 | 通过 `os.getCwd()` | 通过 `os.getCwd()` |
| 性能 | 快（纯词法） | 慢（系统调用） |

推荐组合用法：

```al
import path
import fs

# 1) 词法解析（高性能，无 I/O）
absPath = path.resolve(path.expandUser("~/file.txt"))

# 2) 物理解析（低性能，含符号链接与 cwd 解析）
realPath = fs.realpath(path.expandUser("~/file.txt"))
```

### 16.9 time 模块（时间）

`time` 模块提供时间戳、日期格式化和休眠功能。墙钟时间（`time`/`timeMs`/`timeNs`/`now`）基于 `std::chrono::system_clock`，单调时钟（`clock`/`monotonic*`）基于 `std::chrono::steady_clock`，适合测量时间间隔（不受系统时钟调整影响）。`sleep` 在 `co` 协程上下文中自动让出，主上下文同步阻塞。

导入方式：
```al
import time
```

##### 函数总览

| 函数 | 签名 | 模式 | 说明 |
| --- | --- | --- | --- |
| `time.time()` | `() -> float` | 同步 | Unix epoch 起的秒数（`system_clock` 墙钟，浮点；非单调） |
| `time.timeMs()` | `() -> int` | 同步 | Unix epoch 起的毫秒数（int64） |
| `time.timeNs()` | `() -> int` | 同步 | Unix epoch 起的纳秒数（int64，精确计数） |
| `time.sleep(delay)` | `(int\|float) -> void` | 双模式 | 休眠指定秒数（支持小数）；`co` 中自动让出，主上下文同步阻塞 |
| `time.strftime(format, timestamp)` | `(str, int\|float) -> str` | 同步 | 按 strftime 格式串将时间戳格式化为本地时区时间字符串 |
| `time.localTime(timestamp)` | `(int\|float) -> dict` | 同步 | 时间戳转本地时区时间字典（year/month/day/hour/min/sec/wday/yday/isdst） |
| `time.gmTime(timestamp)` | `(int\|float) -> dict` | 同步 | 时间戳转 UTC 时间字典（字段同 `localTime`） |
| `time.clock()` | `() -> float` | 同步 | 单调时钟秒数（`steady_clock`，不受系统时钟调整影响，适合计时） |
| `time.monotonic()` | `() -> float` | 同步 | `clock` 的别名（单调时钟秒数） |
| `time.monotonicMs()` | `() -> int` | 同步 | 单调时钟毫秒数（int64） |
| `time.monotonicNs()` | `() -> int` | 同步 | 单调时钟纳秒数（int64，精确计数） |
| `time.now()` | `() -> dict` | 同步 | 返回 `{"sec": int, "nsec": int}` 高精度墙钟字典 |

---

##### `time.time()` / `time.timeMs()` / `time.timeNs()` / `time.now()`

签名：
- `time.time() -> float` — Unix epoch 起的秒数（`system_clock`，浮点）
- `time.timeMs() -> int` — Unix epoch 起的毫秒数（int64）
- `time.timeNs() -> int` — Unix epoch 起的纳秒数（int64）
- `time.now() -> dict` — 返 `{"sec": int, "nsec": int}` 高精度墙钟

返回值：
- `time`：`float`（精度通常为纳秒，受 `system_clock` 分辨率限制）
- `timeMs`：`int`（int64，约支持到 year 292 million）
- `timeNs`：`int`（int64，精确纳秒计数；超出内联 Int47 范围的部分由 VM 自动堆装箱，见 §21.3）
- `now`：`dict`，`sec` 为 Unix 秒（int），`nsec` 为纳秒部分（int，0-999999999）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 传入任何参数（签名无参数） |

边界情形：
- 墙钟非单调：NTP 调整可能使 `time` 倒退；测量时间间隔请用 `clock`/`monotonic*`
- `timeNs` 返 int：epoch 纳秒 ~1.7e18 超出内联 Int47 范围，但 VM 的堆装箱 int64 可精确表示（若需纳秒拆分请用 `now`，`{"sec": int, "nsec": int}`）
- 三者一致：`timeMs ≈ time * 1000`，`timeNs ≈ timeMs * 1_000_000`

用例：
```al
import time

ts = time.time()
<: ts                       # 1700000000.0（示例）
<: time.timeMs()            # 1700000000123
<: time.timeNs()            # 1700000000123456789（int，精确）

n = time.now()
<: n.sec                    # 1700000000
<: n.nsec                   # 123456789
```

##### `time.sleep(delay)`

签名：`(delay: int|float) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `delay` | int \| float | 是 | 休眠时长，**单位统一为秒**（支持小数，如 `0.5` 表示 500 毫秒） |

返回值：`void`

行为：
- 主上下文：调用 `std::this_thread::sleep_for` 同步阻塞
- `co` 协程上下文：注册事件循环定时器（如果可用）或 dispatch 到线程池，自动让出
- `int` 与 `float` 均表示秒；`time.sleep(1)` 休眠 1 秒

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（非 int/float）或参数数量不匹配 |
| `ValueError` | `delay < 0` |

边界情形：
- `time.sleep(0)` 与 `time.sleep(0.0)`：立即返回（不让出协程）
- `time.sleep(1)`：休眠 1 秒
- `time.sleep(0.5)`：休眠 0.5 秒（500 毫秒）
- `time.sleep(100)`：休眠 100 秒
- 极大值在协程模式下自动用线程池 fallback

用例：
```al
import time

time.sleep(1)      # 1 秒（int，统一秒单位）
time.sleep(0.5)    # 0.5 秒（500 毫秒）
time.sleep(0)      # 立即返回

# 负数抛 ValueError
try {
  time.sleep(-1)
} catch e : ValueError {
  <: "delay 不能为负"
}

# 非数值抛 TypeError
try {
  time.sleep("hello")
} catch e : TypeError {
  <: "delay 必须是 int 或 float"
}
```

##### `time.strftime(format, timestamp)`

签名：`(format: str, timestamp: int|float) -> str`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `format` | str | 是 | C99/POSIX `strftime` 格式字符串 |
| `timestamp` | int \| float | 是 | Unix 时间戳 |

返回值：`str` — 格式化后的时间字符串（本地时区，输出长度不受限）

支持的常用 directives：

| Directive | 说明 |
|---|---|
| `%Y` | 4 位年份 |
| `%m` | 2 位月份（01-12） |
| `%d` | 2 位日期（01-31） |
| `%H` | 2 位小时（00-23，24 小时制） |
| `%M` | 2 位分钟（00-59） |
| `%S` | 2 位秒（00-60，60 为闰秒） |
| `%A` | 完整星期名（如 `"Monday"`） |
| `%a` | 缩写星期名（如 `"Mon"`） |
| `%B` | 完整月份名（如 `"January"`） |
| `%b` | 缩写月份名（如 `"Jan"`） |
| `%j` | 年内天数（001-366） |
| `%w` | 星期（0-6，0=周日） |
| `%y` | 2 位年份（00-99） |
| `%p` | AM/PM |
| `%I` | 12 小时制小时（01-12） |
| `%Z` | 时区名 |
| `%z` | 时区偏移 |
| `%%` | 字面 `%` |

其他 directives 由平台 C 库支持。字面文本（非 `%` 段）原样保留。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（如 `format` 非 str）或参数数量不匹配 |
| `ValueError` | `timestamp` 超出平台 `time_t`/`tm` 表示范围（转换失败时抛出，不返垃圾值） |

空 `format` 合法，返回 `""`（不抛异常）。

边界情形：
- 输出长度：不受限：内部缓冲动态扩容（自 256 字节起递增，上限 1 MiB；病态超长格式超过上限时返回 `""`，不抛异常）
- 负时间戳（pre-1970）：依赖平台 libc，多数现代 libc 支持
- `timestamp` 为 int：内部转换为 `time_t`

用例：
```al
import time

ts = time.time()
<: time.strftime("%Y-%m-%d %H:%M:%S", ts)  # "2024-01-15 10:30:45"
<: time.strftime("%A, %B %d", ts)            # "Monday, January 15"
<: time.strftime("%Y%m%dT%H%M%S", 0)         # epoch 对应本地时间

# int 时间戳
<: time.strftime("%Y", 1700000000)           # "2023"
```

##### `time.localTime(timestamp)` / `time.gmTime(timestamp)`

签名：
- `time.localTime(timestamp: int|float) -> dict` — 转换为本地时区时间字典
- `time.gmTime(timestamp: int|float) -> dict` — 转换为 UTC 时间字典

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `timestamp` | int \| float | 是 | Unix 时间戳 |

返回值：`dict` 含以下字段：

| 字段 | 类型 | 范围 | 说明 |
|---|---|---|---|
| `year` | int | 1900+ | 年（`tm_year + 1900`） |
| `month` | int | 1-12 | 月（`tm_mon + 1`，1=Jan） |
| `day` | int | 1-31 | 日 |
| `hour` | int | 0-23 | 时 |
| `min` | int | 0-59 | 分 |
| `sec` | int | 0-60 | 秒（60 为闰秒） |
| `wday` | int | 0-6 | 星期（0=周日） |
| `yday` | int | 0-365 | 年内天数（0=Jan 1） |
| `isdst` | int | -1/0/1 | 夏令时标志（-1=未知，0=否，1=是） |

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配或参数数量不匹配 |
| `ValueError` | `timestamp` 超出平台 `time_t`/`tm` 表示范围（转换失败时抛出，不返垃圾值） |

边界情形：
- `time.gmTime(0.0)` 对应 `1970-01-01 00:00:00 UTC`（`wday=4` Thursday，`yday=0`）
- `time.localTime(0.0)` 时区相关：UTC+8 对应 `1970-01-01 08:00:00`
- 负时间戳：依赖平台 libc
- 极大时间戳：32 位 `time_t` 在 2038 年溢出（64 位无问题）

用例：
```al
import time

ts = time.time()
d = time.localTime(ts)
<: d.year                    # 2024
<: d.month                   # 1
<: d.hour                    # 10

utc = time.gmTime(ts)
<: utc.hour                  # UTC 小时

# int 时间戳
<: time.gmTime(0).year       # 1970
```

##### `time.clock()` / `time.monotonic()` / `time.monotonicMs()` / `time.monotonicNs()`

签名：
- `time.clock() -> float` — 单调时钟秒数（`steady_clock`，浮点）
- `time.monotonic() -> float` — `clock` 别名
- `time.monotonicMs() -> int` — 单调时钟毫秒（int64）
- `time.monotonicNs() -> int` — 单调时钟纳秒（int64）

返回值：
- `clock`/`monotonic`：`float`（秒，从系统启动或某个未指定起点；始终 ≥ 0，单调递增）
- `monotonicMs`：`int`（毫秒）
- `monotonicNs`：`int`（int64 纳秒，精确计数；运行超过约 38 小时后超出内联 Int47 范围，由 VM 自动堆装箱，见 §21.3）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 传入任何参数（签名无参数） |

边界情形：
- 单调时钟不受 NTP/系统时钟调整影响，适合测量时间间隔
- 起点为系统启动时间（impl-defined by `steady_clock`），不可跨进程比较
- 三者一致：`monotonicNs ≈ monotonicMs * 1_000_000 ≈ monotonic * 1e9`

用例：
```al
import time

# 测量代码执行时间
start = time.clock()
# ... 执行一些操作 ...
elapsed = time.clock() - start
<: "耗时: " + str(elapsed) + " 秒"

# 高精度计时
startNs = time.monotonicNs()
# ... 操作 ...
endNs = time.monotonicNs()
<: "耗时: " + str(endNs - startNs) + " 纳秒"
```

### 16.10 os 模块（操作系统）

`os` 模块提供操作系统交互功能（环境变量、进程、命令执行等）。阻塞型函数（`system`/`popen`/`popenBytes`/`sleep` 及 `spawn` 句柄的 `write`/`wait`）为双模式：`co` 协程上下文中自动让出（后台线程执行），主协程同步阻塞；同步元数据函数（`getCwd`/`uname`/`pid`/`ppid`/`getTermSize`/`uid`/`gid`/`hostname`/`kill` 等）不让出。模块函数失败时抛 `OSError` 子类或 `TypeError`/`ValueError`/`ProcessError`。

导入方式：
```al
import os
```

##### 函数总览

| 函数 | 签名 | 模式 | 说明 |
| --- | --- | --- | --- |
| `os.getEnv(name, default)` | `(str[, any]) -> str\|any` | 同步 | 读取环境变量；不存在返 `default`（默认 `void`），空值与未设置可区分 |
| `os.setEnv(name, value)` | `(str, str) -> void` | 同步 | 设置环境变量（覆盖已存在值） |
| `os.unsetEnv(name)` | `(str) -> void` | 同步 | 删除环境变量（变量不存在亦返回成功） |
| `os.system(cmd)` | `(str) -> int` | 双模式 | 执行 shell 命令，返退出码（信号终止返 `128+signal`；空命令返 0） |
| `os.popen(cmd, mode)` | `(str, str="r") -> str` | 双模式 | 执行命令并返 stdout 文本（UTF-8 严格解码；输出全量读入内存） |
| `os.popenBytes(cmd, mode)` | `(str, str="r") -> bytes` | 双模式 | 执行命令并返 stdout 原始字节（不做 UTF-8 校验） |
| `os.spawn(argv)` | `([str]) -> SpawnPipe` | 同步 | 以 stdin/stdout 管道 spawn 子进程，返回句柄（协议 IPC 原语；全平台：POSIX pipe/fork/execvp，Windows CreateProcess + 匿名管道） |
| `os.getCwd()` | `() -> str` | 同步 | 获取当前工作目录（绝对路径） |
| `os.chDir(path)` | `(str) -> void` | 同步 | 切换当前工作目录（立即影响后续相对路径解析） |
| `os.uname()` | `() -> dict` | 同步 | 返回系统信息 dict（sysname/nodename/release/version/machine） |
| `os.pid()` | `() -> int` | 同步 | 返回当前进程 ID |
| `os.ppid()` | `() -> int` | 同步 | 返回父进程 ID |
| `os.getTermSize()` | `() -> dict` | 同步 | 返回终端尺寸 dict `{cols, rows}`；非 TTY 抛 `OSError` |
| `os.isatty([fd])` | `([int]) -> bool` | 同步 | fd 是否为终端（fd 默认 0 = stdin）。从不抛 OSError：关闭/越界 fd 返回 false；负数 fd 抛 `ValueError`，非 int 抛 `TypeError` |
| `os.consoleOwned()` | `() -> bool` | 同步 | Windows：控制台是否为本进程新建（双击 console 子系统可执行文件的场景；`GetConsoleProcessList` 恰 1 项）；POSIX 恒 false（无控制台归属概念） |
| `os.uid()` | `() -> int` | 同步 | 返回当前用户 ID（仅 POSIX；Windows 抛 `OSError`） |
| `os.gid()` | `() -> int` | 同步 | 返回当前组 ID（仅 POSIX；Windows 抛 `OSError`） |
| `os.chmod(path, mode)` | `(str, int) -> void` | 同步 | 修改文件权限位（与 `fs.chmod` 等价） |
| `os.kill(pid, signal)` | `(int, int=15) -> void` | 同步 | 向进程发送信号（默认 SIGTERM；信号 0 检测存在；Windows 不支持） |
| `os.sleep(seconds)` | `(num) -> void` | 双模式 | 休眠指定秒数（等同 `time.sleep`，`co` 中自动让出） |
| `os.hostname()` | `() -> str` | 同步 | 返回主机名（网络名，非 FQDN） |

---

##### `os.getEnv(name, default=void)`

签名：`(name: str, default: any = void) -> str | any`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `name` | str | 是 | — | 环境变量名 |
| `default` | any | 否 | `void` | 变量不存在时返回的值；可为任意类型 |

返回值：
- 变量存在：返回 `str` 值
- 变量不存在：返回 `default`（默认 `void`）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | `name` 非 str 或参数数量不匹配 |

边界情形：
- 未设置变量返 `default` 参数（而非 `""`）
- 空字符串变量值与未设置可区分：前者返回 `""`，后者返回 `default`
- `name` 为空字符串：POSIX `getenv("")` 返 `void`（视为未设置）

用例：
```al
import os

# 用例 1：基础读取
os.setEnv("MY_VAR", "hello")
<: os.getEnv("MY_VAR")           # "hello"

# 用例 2：变量不存在时返回 default
<: os.getEnv("NONEXISTENT", "fallback")  # "fallback"
<: os.getEnv("NONEXISTENT")              # void

# 用例 3：区分空字符串与未设置
os.setEnv("EMPTY_VAR", "")
if os.getEnv("EMPTY_VAR", "_sentinel_") == "" {
  <: "变量存在但为空"
}
```

##### `os.setEnv(name, value)` / `os.unsetEnv(name)`

签名：
- `os.setEnv(name: str, value: str) -> void` — 设置（覆盖已存在值）
- `os.unsetEnv(name: str) -> void` — 删除环境变量

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `name` | str | 是 | 变量名（不能为空字符串） |
| `value` | str | 是 | 变量值（`setEnv`） |

返回值：`void`（失败时抛异常）

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `ValueError` | `name` 为空字符串 | — |
| `OSError` | 系统调用失败 | EINVAL 等 |

边界情形：
- `setEnv` 覆盖已存在值（POSIX `overwrite=1`）
- `setEnv(name, "")` POSIX 上设置为空字符串值；Windows 上等同于 `unsetEnv`（平台差异）
- `unsetEnv` 对不存在的变量：POSIX 返成功（POSIX 语义），Windows 也返成功

用例：
```al
import os

os.setEnv("DEBUG", "true")
os.setEnv("DEBUG", "false")  # 覆盖
<: os.getEnv("DEBUG")        # "false"

os.unsetEnv("DEBUG")
<: os.getEnv("DEBUG", "unset")  # "unset"
```

##### `os.system(cmd)`

签名：`(cmd: str) -> int`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `cmd` | str | 是 | shell 命令字符串（POSIX 经 `/bin/sh -c`，Windows 经 `cmd.exe /c`） |

返回值：`int` — 退出码（0-255）；信号终止返 `128 + signal`（POSIX）；空命令返 `0`

行为：
- POSIX 上用 `WEXITSTATUS` 解码 `system()` 返回的状态字（返回 0-255 退出码，而非原始 `wait` 状态字，如退出码 1 返 1）
- 信号终止：返回 `128 + signal`（如 SIGTERM=15 → 143，SIGKILL=9 → 137）
- 在 `co` 中自动让出（dispatch 到后台线程，避免阻塞事件循环）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | `cmd` 非 str 或参数数量不匹配 |
| `OSError` | `system()` 调用本身失败（如 fork 失败） |

边界情形：
- 空字符串命令：`os.system("")` → `0`（shell 执行空命令成功）
- 不存在的命令：shell 返 127
- 子进程被信号终止：`128 + signal`

用例：
```al
import os

# 用例 1：成功执行
code = os.system("true")
assert(code == 0)

# 用例 2：失败执行
code = os.system("false")
assert(code == 1)  # 正确返回 1

# 用例 3：不存在命令
code = os.system("nonexistent_cmd_xyz")
assert(code == 127)  # shell 约定

# 用例 4：信号终止（POSIX）
code = os.system("kill -9 $$")  # 自杀
# 返回 137（128 + 9）
```

##### `os.popen(cmd, mode="r")` / `os.popenBytes(cmd, mode="r")`

签名：
- `os.popen(cmd: str, mode: str = "r") -> str` — 返回 stdout 内容（UTF-8 严格解码）
- `os.popenBytes(cmd: str, mode: str = "r") -> bytes` — 返回 stdout 原始字节

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `cmd` | str | 是 | — | shell 命令 |
| `mode` | str | 否 | `"r"` | popen 模式，仅接受 `"r"`/`"w"`（管道本就按字节传输；其他模式串如 `"rb"`/`"wb"` 报引导性 ValueError，二进制数据直接用 `popenBytes`） |

返回值：
- `popen`：`str`（命令的 stdout，UTF-8 字符级）
- `popenBytes`：`bytes`（命令的 stdout 原始字节，不做 UTF-8 校验）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型或数量不匹配 |
| `ValueError` | `mode` 不在 `["r", "w", "rb", "wb"]` 中 |
| `ProcessError` | 进程**启动失败**（spawn 失败，含 `.exitCode`/`.cmd` 字段）；子进程非零退出或信号终止**不**抛错（stdout 照常返回，见下方边界情形） |
| `ValueError` | `popen` 输出含非法 UTF-8 字节（含 `.position`；流式读取场景下 `.position` 恒为 `-1`） |

边界情形：
- 命令不存在：shell 返非零退出码，stderr 输出"command not found"；stdout 为空 → `popen` 返 `""`
- Windows 引号契约：命令串经 `cmd /c` 展开，而 `cmd /c` 会对首尾引号做剥除处理，以带引号路径开头的命令串（如 `"C:\Program Files\app.exe" --flag "value"`）必须整体再包一对引号才能完整传递；`popen`/`popenBytes`/`system` 的实现层已自动归一（首 token 带引号时外包一对引号，对已双引号包裹的命令幂等），POSIX `/bin/sh -c` 语义不受影响。结构化参数（免 shell 引号转义）优先用 `os.spawn(argv)`，其 argv 数组通道不经 cmd 展开
- 二进制输出（如 `printf '\377'`）：`popen` 抛 `ValueError`，用 `popenBytes` 获取原始字节
- 多行输出：保留换行符
- 子进程 stdout 全量读取到内存后返回（无大小上限，极大输出可能耗尽内存；如需流式处理请用 `pty.spawn`）
- 在 `co` 中自动让出

用例：
```al
import os

# 用例 1：基础读取
output = os.popen("echo hello", "r")
<: output  # "hello\n"

# 用例 2：多行
output = os.popen("printf 'a\\nb\\nc'", "r")
<: output  # "a\nb\nc"

# 用例 3：UTF-8 输出
output = os.popen("echo 你好", "r")
<: output  # "你好\n"

# 用例 4：二进制输出用 popenBytes
raw = os.popenBytes("printf '\\377'", "r")
assert(raw.len == 1 && raw[0] == 255)

# 用例 5：非法 mode 抛 ValueError
try {
  os.popen("echo hi", "q")
} catch e : ValueError {
  <: "mode 非法"
}
```

##### `os.spawn(argv)` — 双向子进程管道

签名：
- `os.spawn(argv: [str]) -> SpawnPipe` — 以独立 stdin/stdout 管道启动子进程，返回句柄对象。面向协议 IPC（JSON-RPC over stdio 等长驻会话）；与 `popen` 的一次性全量语义互补。

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `argv` | [str] | 是 | 非空程序与参数数组（不经 shell 解析，`execvp` 直启） |

句柄方法：

| 方法 | 签名 | 模式 | 语义 |
|---|---|---|---|
| `write(s)` | `(str) -> void` | 双模式 | 全量写入子进程 stdin（管道满时阻塞；`co` 中让出）；子进程已退出抛 `OSError`（EPIPE 显式化，运行时忽略 SIGPIPE）。注意：字符串在首个 NUL 字节处截断 |
| `writeBytes(b)` | `(bytes) -> void` | 双模式 | 全量写入原始字节（含 NUL，协议二进制帧用） |
| `read()` | `() -> str` | 同步 | **非阻塞**排空 stdout，无新数据返 `""`；UTF-8 宽松解码（协议分帧可劈开多字节序列，替换 U+FFFD 而非抛错） |
| `readBytes()` | `() -> bytes` | 同步 | 非阻塞排空 stdout 原始字节（字节精确分帧用） |
| `closeStdin()` | `() -> void` | 同步 | 关闭写侧（子进程 stdin EOF） |
| `exited()` | `() -> bool` | 同步 | `waitpid(WNOHANG)` 探测，结果缓存 |
| `exitCode()` | `() -> int\|void` | 同步 | 已退出返退出码（信号终止 `128+signal`），未退出返 `void` |
| `wait()` | `() -> int` | 双模式 | 阻塞收尸并返退出码；随后句柄 fds 关闭 |
| `pid()` | `() -> int` | 同步 | 子进程 ID |

边界情形：
- stdout 在 `read()` 到 EOF（read 返 0）后自动关闭 fd，后续 `read()` 恒 `""`；EOF 与"暂无数据"用 `exited()` 区分。
- 句柄被 GC 收集时若子进程仍在运行：SIGTERM + 1s 宽限 + SIGKILL 收尸（不留僵尸），与 `pty` 句柄同契约。
- stderr 不重定向（透传终端）。
- 子进程非零退出不在 `write/read` 抛错（读侧以 EOF 呈现）；`wait()` 返回码承载退出状态。

平台：全平台一致。POSIX 走 `pipe`/`fork`/`execvp`/`poll`；Windows 走 `CreateProcessW` + 双匿名管道（`PeekNamedPipe` 非阻塞读、`WaitForSingleObject`/`TerminateProcess` 收尸，句柄经 `MakePtr` 存储），stderr 均透传父进程，句柄 GC 收尸契约一致（SIGTERM 宽限 ↔ TerminateProcess）。

用例：
```al
import os
import time

p = os.spawn(["/bin/sh", "-c", "while IFS= read -r l; do echo \"got:$l\"; done"])
p.write("ping\n")
resp = ""
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline && !resp.contains("got:ping") {
    s = p.read()
    if s != "" {
        resp += s
    }
    time.sleep(0.01)
}
p.closeStdin()
code = p.wait()   # 0
```

##### `os.getCwd()` / `os.chDir(path)`

签名：
- `os.getCwd() -> str` — 获取当前工作目录（绝对路径）
- `os.chDir(path: str) -> void` — 切换工作目录

参数（`chDir`）：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 目标目录路径（绝对或相对） |

返回值：
- `getCwd`：`str`（绝对路径，POSIX `/abs/path`，Windows `C:\abs\path`）
- `chDir`：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | `chDir` 路径不存在（`chDir`） | ENOENT |
| `NotADirectoryError` | `chDir` 路径是文件 | ENOTDIR |
| `PermissionError` | 权限不足 | EACCES |
| `OSError` | `getCwd` 失败（路径超长或被删除） | — |

边界情形：
- `getCwd` 始终返回绝对路径（解析符号链接）
- `chDir` 后立即影响 `getCwd`、相对路径解析（含 `fs.realpath` 与 `path.resolve`）
- 路径超长（> 4095 字符）：`getCwd` 抛 `OSError`
- CWD 被外部删除：`getCwd` 抛 `OSError`

用例：
```al
import os

<: os.getCwd()  # 当前目录
os.chDir("/tmp")
<: os.getCwd()  # "/tmp"

# 错误处理
try {
  os.chDir("/no/such/dir")
} catch e : FileNotFoundError {
  <: "目录不存在"
} catch e : NotADirectoryError {
  <: "路径是文件"
}
```

##### `os.uname()`

签名：`() -> dict`

返回值：`dict` 含以下字段：

| 字段 | 类型 | POSIX | Windows |
|---|---|---|---|
| `sysname` | str | `utsname.sysname`（如 `"Linux"`/`"Darwin"`） | 硬编码 `"Windows"` |
| `nodename` | str | `utsname.nodename`（主机名） | `GetComputerNameW` 转 UTF-8 |
| `release` | str | `utsname.release`（内核版本） | `"N.N"`（如 `"10.0"`） |
| `version` | str | `utsname.version`（内核构建字符串） | `dwBuildNumber` 字符串 |
| `machine` | str | `utsname.machine`（如 `"x86_64"`/`"arm64"`） | 处理器架构（`x86_64`/`x86`/`aarch64`/`arm`/`"unknown"`） |

异常：无（本函数不抛异常；签名无参数。POSIX 上 `uname()` 系统调用失败时返回空 dict `{}`，见边界情形）

边界情形：
- POSIX 上 `uname()` 失败：返回空 dict `{}`（无字段）
- Windows 上 `GetVersionExW` 失败：`release` 与 `version` 为 `""`（其他字段仍填充）
- Windows 版本谎言：Windows 8+ 上可能因版本谎言报告不准确

用例：
```al
import os

info = os.uname()
<: info.sysname   # "Linux" / "Darwin" / "Windows"
<: info.machine   # "x86_64" / "arm64"
<: info.nodename  # 主机名
```

##### `os.pid()` / `os.ppid()`

签名：
- `os.pid() -> int` — 当前进程 ID
- `os.ppid() -> int` — 父进程 ID

返回值：`int`（POSIX 上始终 > 0；Windows 获取失败时回退 `-1`）

异常：

| 异常 | 触发条件 |
|---|---|
| 无 | 始终成功 |

行为：
- `os.ppid()` 在 Windows 上返真实父 PID（通过 `NtQueryInformationProcess` 或快照 API 获取）

边界情形：
- POSIX：`getpid()`/`getppid()` 始终 > 0
- 父进程死亡：POSIX 上进程被 reparent 到 init（PID 1），`ppid` 变为 1
- Windows：返真实值；如果父进程已退出，可能返 PID 1 或孤儿进程 PID

用例：
```al
import os

<: os.pid()    # 当前进程 PID（如 12345）
<: os.ppid()   # 父进程 PID（如 1）
```

##### `os.getTermSize()`

签名：`() -> dict`

返回值：`dict` 含 `cols` (int) 与 `rows` (int)

| 字段 | 类型 | 说明 |
|---|---|---|
| `cols` | int | 终端列数 |
| `rows` | int | 终端行数 |

行为：
- POSIX：`ioctl(STDOUT_FILENO, TIOCGWINSZ)`
- Windows：`GetConsoleScreenBufferInfo`

异常：

| 异常 | 触发条件 |
|---|---|
| `OSError` | 尺寸查询失败（非 TTY、重定向到文件/管道、分离进程等） |

边界情形：
- 非 TTY（stdout 重定向到文件/管道）：抛 `OSError`（不伪造默认尺寸）
- 分离进程/服务：抛 `OSError`
- 窗口尺寸变化后下次调用反映新值（POSIX 实时查询；Windows 返最近一次设置的尺寸）

用例：
```al
import os

term = os.getTermSize()
<: "cols=" + str(term.cols) + " rows=" + str(term.rows)
# 终端窗口尺寸（如 120x40）；stdout 非 TTY 时上面的调用直接抛 OSError，不会返回默认尺寸
```

##### `os.isatty([fd])`

签名：`([int]) -> bool`

返回值：`bool` — fd 是否为终端

行为：
- POSIX：`isatty(fd)`
- Windows：`_isatty(fd)`
- fd 默认 0（stdin），作为启动介质判定的"用户附着"信号（`getTermSize` 探的是 stdout，stdout 重定向时不能误判）
- 从不抛 `OSError`：关闭、越界或与终端无关的 fd 一律返回 `false`

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | fd 非 int，或参数多于 1 个 |
| `ValueError` | fd 为负数 |

用例：
```al
import os

if os.isatty() {
    <: "attached to a terminal (stdin)"
}
<: os.isatty(1)   # stdout 是否为终端
<: os.isatty(9999)   # false（关闭/越界 fd 不是错误）
```

##### `os.consoleOwned()`

签名：`() -> bool`

返回值：`bool` — 当前进程的控制台是否为本进程新建

行为：
- Windows：`GetConsoleProcessList` 恰返回 1 项（即本进程）时返回 `true`：资源管理器双击 console 子系统可执行文件时系统为其新建控制台；继承自 cmd/powershell 的控制台含 shell 进程（≥2 项）；无控制台为 0 项，均返回 `false`
- POSIX：恒 `false`，双击启动的可执行文件根本没有控制终端（该事实由 `os.isatty` 报告），无"控制台归属"概念

用途：单文件打包产物的启动介质判定：双击（新建控制台）应进图形介质，命令行（继承控制台）应进终端介质。

用例：
```al
import os

if os.consoleOwned() {
    <: "console allocated for this process (double-click launch)"
}
```

##### `os.uid()` / `os.gid()`

签名：
- `os.uid() -> int` — 当前用户 ID（POSIX）
- `os.gid() -> int` — 当前组 ID（POSIX）

返回值：`int`（POSIX 始终 ≥ 0；root 用户 uid=0）

异常：

| 异常 | 触发条件 |
|---|---|
| `OSError` | Windows 不支持（抛 `OSError`，`.errno` 设为 `ENOSYS` 或类似） |

边界情形：
- POSIX：直接调用 `getuid()`/`getgid()`
- Windows：抛 `OSError`（无 uid/gid 概念）；用户可用 `os.uname().machine` 或 `os.getEnv("USERNAME")` 替代

用例：
```al
import os

# POSIX
<: os.uid()  # 1000（普通用户）或 0（root）

# Windows 抛异常
try {
  os.uid()
} catch e : OSError {
  <: "Windows 不支持 uid"
}
```

##### `os.chmod(path, mode)`

签名：`(path: str, mode: int) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `path` | str | 是 | 文件路径 |
| `mode` | int | 是 | 权限位（POSIX 八进制，如 `0o755`） |

返回值：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `FileNotFoundError` | 路径不存在 | ENOENT |
| `PermissionError` | 非 root 改属主等 | EACCES |
| `OSError` | Windows 不支持或路径不当 | — |

边界情形：
- POSIX：`mode` 直接传给 `chmod(2)`
- Windows：不支持，调用直接抛 `OSError`
- 与 `fs.chmod` 等价（同底层实现）

用例：
```al
import os

os.chmod("/tmp/script.sh", 0o755)  # 属主全权限，其他读写执行
os.chmod("/tmp/secret.txt", 0o600)  # 仅属主读写
```

##### `os.kill(pid, signal=15)`

签名：`(pid: int, signal: int = 15) -> void`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `pid` | int | 是 | — | 目标进程 ID |
| `signal` | int | 否 | `15`（SIGTERM） | 信号编号（POSIX 标准信号） |

返回值：`void`

异常：

| 异常 | 触发条件 | errno |
|---|---|---|
| `TypeError` | 参数类型或数量不匹配 | — |
| `ValueError` | `pid` 为负数（除 `-1` 广播外） | — |
| `PermissionError` | 权限不足（非属主且非 root） | EPERM |
| `FileNotFoundError` | 进程不存在 | ESRCH |
| `OSError` | 其他系统错误；Windows 不支持用户信号 | — |

边界情形：
- POSIX：调用 `kill(2)`；信号 0 用于检测进程存在（不实际发信号）
- Windows：抛 `OSError`（Windows 无 POSIX 信号概念；用 `pty.kill` 或 `os.system("taskkill /PID " + str(pid))` 替代）
- 常用信号：`1` SIGHUP、`9` SIGKILL、`15` SIGTERM、`2` SIGINT

用例：
```al
import os

# 用例 1：发送 SIGTERM
os.kill(12345, 15)  # 默认 SIGTERM

# 用例 2：检测进程存在
try {
  os.kill(12345, 0)  # 信号 0 检测存在
  <: "进程存在"
} catch e : FileNotFoundError {
  <: "进程不存在"
}

# 用例 3：Windows 不支持
try {
  os.kill(12345, 9)
} catch e : OSError {
  <: "Windows 不支持 kill"
}
```

##### `os.sleep(seconds)`

签名：`(seconds: num) -> void`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `seconds` | int \| float | 是 | 休眠秒数（支持小数） |

返回值：`void`

行为：休眠 `seconds` 秒。与 `time.sleep` 行为近似，但不是对它的调用（镜像实现），协程路径存在可观测分歧：`co` 中毫秒时长直接截断（无舍入，`time.sleep` 会四舍五入并保证极短休眠至少 1ms）、`os.sleep(0)` 无"立即返回不让出"短路、协程中超 ~49.7 天的时长无线程池 fallback（uint32 毫秒计时器回绕，如 `os.sleep(1e8)` 实际约 14 天）。在 `co` 协程中自动让出。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |
| `ValueError` | `seconds < 0` |

用例：
```al
import os

os.sleep(0.5)   # 休眠 0.5 秒
os.sleep(2)     # 休眠 2 秒
```

##### `os.hostname()`

签名：`() -> str`

返回值：`str` — 主机名（网络名，非 FQDN）

行为：
- POSIX：调用 `gethostname()`
- Windows：`GetComputerNameW` 转 UTF-8

异常：

| 异常 | 触发条件 |
|---|---|
| `OSError` | 系统调用失败 |

用例：
```al
import os

<: os.hostname()  # "myserver" 或 "MacBook-Pro"
```

### 16.11 json 模块（JSON / JSONC）

`json` 模块提供 JSON 解析和序列化功能。

`parse` / `loads` 默认按 JSONC（JSON with Comments，VSCode/Microsoft 生态的事实标准）解析，
即接受 `jsonc=true` 的输入；显式 `jsonc=false` 时退回标准 JSON。

导入方式：
```al
import json
```

##### 函数总览

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `json.parse(text, jsonc)` | `(str[, bool=true]) -> any` | 解析 JSON/JSONC 文本为 ALang 值（默认按 JSONC：接受注释与尾逗号） |
| `json.stringify(value, indent, sortKeys)` | `(any[, int\|void[, bool]]) -> str` | 序列化为 JSON 字符串（`indent` 控制缩进，`sortKeys` 对 dict 键排序） |
| `json.loads` | `(str[, bool=true]) -> any` | `parse` 的别名（行为完全等同） |
| `json.dumps` | `(any[, int\|void[, bool]]) -> str` | `stringify` 的别名（行为完全等同） |
| `json.scan(text)` | `(str) -> dict` | 扫描 JSONC 文本为携带文本区间的结构树（注释/格式保留编辑的基础） |
| `json.locate(text, path)` | `(str, list) -> dict` | 定位 `path` 处值在原文中的文本区间 |
| `json.edit(text, edits)` | `(str, list) -> str` | 按 `[start, end)` 区间批量替换（降序应用，禁止重叠/越界） |
| `json.modify(text, ops)` | `(str, list) -> str` | 语义化编辑（`set`/`add`/`remove`），保留未触碰区域的注释与格式 |

---

##### `json.parse(text, jsonc=true)`

签名：`(text: str, jsonc: bool = true) -> any`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `text` | str | 是 | — | JSON / JSONC 文本 |
| `jsonc` | bool | 否 | `true` | `true`：按 JSONC 解析（含注释、尾逗号）；`false`：标准 JSON |

返回值：`any` — 解析后的值，类型映射见下表：

| JSON 类型 | ALang 类型 | 说明 |
|---|---|---|
| object `{...}` | dict | 空 `{}` → 空 dict |
| array `[...]` | list | 空 `[]` → 空 list |
| 纯整数字面量 | int | int64 范围内的整数字面量为 int；**超过 2^53 的整数字面量按原始数字文本精确还原**（雪花 ID 等 round-trip 无损） |
| 带小数/指数字面量 | float | 字面量含 `.` 或指数即为 float，即使数值为整数（`1.0`、`2e2` → float）；超出 int64 范围的值为 float（`1e999` → `+inf`） |
| string | str | 含转义解码 |
| `true`/`false` | bool | |
| `null` | void | |

> 顶层标量也支持：`json.parse("5")` → `int 5`；`json.parse("true")` → `bool true`；`json.parse("\"hi\"")` → `str "hi"`。

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配 | — |
| `JSONDecodeError` | `jsonc=false` 且文本非法（消息带位置：`parse: invalid JSON at position N (line L, column C)`） | `.position` `.line` `.col` `.doc` |
| `JSONDecodeError` | `NaN`/`Infinity` 字面量（标准 JSON 禁止） | 同上 |
| `JSONDecodeError` | `jsonc=true` 仍无法解析（消息同样带位置） | 同上 |

边界情形：
- `jsonc=false`（标准 JSON）：拒绝 尾逗号（`{"a":1,}`）、注释、`NaN`、`Infinity`、单引号字符串、尾随非空白数据（`{"x":1} extra` 抛 `JSONDecodeError`）
- `jsonc=true`（默认，JSONC）：接受 `//` 行注释、`/* */` 块注释、尾逗号、尾随非空白数据；仍拒绝 `NaN`/`Infinity`、单引号字符串（JSONC 同 JSON，不允许单引号；单引号是 JSON5 的特性）
- 顶层标量（`5`、`true`、`"hi"`、`null`）返对应标量类型
- 空字符串抛 `JSONDecodeError`
- 非字符串参数（`json.parse(42)`）抛 `TypeError`
- 文本后跟尾随空白（空格/制表符/换行）合法

用例：
```al
import json

# 用例 1：基础解析
data = json.parse("{\"name\": \"Alice\", \"age\": 30}")
<: data.name         # "Alice"
<: data.age          # 30 (int)

# 用例 2：类型映射
<: type(json.parse("42")).name       # "int"
<: type(json.parse("3.14")).name     # "float"
<: type(json.parse("true")).name     # "bool"
<: type(json.parse("null")).name     # "void"
<: type(json.parse("[1,2]")).name    # "list"
<: type(json.parse("{}")).name       # "dict"

# 用例 3：标准 JSON 模式（jsonc=false）拒绝尾逗号
try {
  json.parse("{\"a\": 1,}", jsonc=false)  # 抛 JSONDecodeError
} catch e : JSONDecodeError {
  <: "位置 " + str(e.position) + ": " + e.message
}

# 用例 4：默认 JSONC 模式容忍尾逗号与注释
text = "{\n  // comment\n  \"a\": 1, /* inline */\n  \"b\": 2,\n}"
data = json.parse(text)
assert(data.a == 1 && data.b == 2)

# 用例 5：NaN/Infinity 始终拒绝
try {
  json.parse("NaN")
} catch e : JSONDecodeError {
  <: "NaN 不被支持"
}
```

##### `json.stringify(value, indent=void, sortKeys=false)`

签名：`(value: any, indent: int|void = void, sortKeys: bool = false) -> str`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `value` | any | 是 | — | 待序列化的值 |
| `indent` | int \| void | 否 | `void` | 缩进空格数；`void` 或 `0` = 紧凑无空白；`N>0` = N 空格缩进 |
| `sortKeys` | bool | 否 | `false` | `true` 时按键名字典序排序 |

返回值：`str` — JSON 字符串

ALang → JSON 类型映射：

| ALang 类型 | JSON 输出 | 说明 |
|---|---|---|
| bool | `true` / `false` | |
| int | number | 整数无 `.0` |
| float | number | **整数浮点带 `.0`**（`1.0` → `"1.0"`，`-0.0` → `"-0.0"`）；非整数浮点用最短往返表示（`0.1` → `"0.1"`） |
| str | string | 转义处理 |
| void | `null` | |
| list | array | 嵌套递归 |
| dict | object | 空 `{}` → `"{}"` |
| set | array | 元素顺序未定义 |
| bytes | `null` | 不支持序列化 |
| tensor | `null` | 不支持 |
| function | `null` | 不支持（**顶层**传 function 抛 `TypeError`） |

dict 键强制转 str：str 键原样，int 键按 `%lld` 格式化，float 按 float 的数字规则（`1.0` → `"1.0"`，非整数用最短往返表示），其他类型（bool/void/object）该条目被跳过。

模块命名空间与类实例没有 JSON 表示：顶层传入抛 `TypeError`（不接受伪装成 `{}` 的静默降级）；嵌套出现时序列化为空对象 `{}`（不跳过该键/元素）。

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配；`indent` 非 `int`/`void`；`sortKeys` 非 `bool`；缺 `value`；顶层值为模块命名空间/类实例/function 等不可序列化形态 |
| `ValueError` | 容器循环引用（自包含的 list/dict） |

边界情形：
- 空字典 `json.stringify({})` → `"{}"`
- 空列表 `json.stringify([])` → `"[]"`
- 浮点类型 round-trip 保真：`json.stringify(1.0)` → `"1.0"`，`json.parse("1.0")` → `1.0`（float）；非有限浮点 → `null`
- 嵌套结构递归处理
- `indent=2` 输出多行带缩进；`indent=0` 或 `void` 输出紧凑
- `sortKeys=true` 对 dict 键字典序排序（不影响 list 元素顺序）；默认（`sortKeys=false`）按 dict 的插入序输出键

用例：
```al
import json

# 用例 1：紧凑输出
obj = {"x": 1, "y": [2, 3]}
<: json.stringify(obj)                  # {"x":1,"y":[2,3]}

# 用例 2：缩进输出
<: json.stringify(obj, indent=2)
# {
#   "x": 1,
#   "y": [
#     2,
#     3
#   ]
# }

# 用例 3：键排序
data = {"b": 1, "a": 2, "c": 3}
<: json.stringify(data, void, true)     # {"a":2,"b":1,"c":3}

# 用例 4：空 dict
<: json.stringify({})                   # "{}"

# 用例 5：round-trip
data = {"name": "Alice", "tags": ["a", "b"]}
restored = json.parse(json.stringify(data))
assert(restored.name == "Alice")
assert(restored.tags[0] == "a")
```

##### `json.loads` / `json.dumps`

- `json.loads(text, jsonc=true)` — `parse` 的别名
- `json.dumps(value, indent=void, sortKeys=false)` — `stringify` 的别名

行为完全等同主函数，仅提供别名。

用例：
```al
import json

data = json.loads("[1, 2, 3]")
assert(data[0] == 1)

text = json.dumps({"a": 1})
<: text  # {"a":1}
```

---

##### `json.scan` / `json.locate` / `json.edit` / `json.modify`（文本级编辑）

这组原语以原始文本为真相源做文本级编辑：`parse`/`stringify` 是"纯数据"语义（注释与
排版丢弃），而 scan/locate/edit/modify 只改动被编辑的区间，未触碰区域的注释、键序、
缩进、空行逐字节保留。典型用途是程序化保存手写配置文件（如 `config.json` 中用户
注释不被覆写）。所有偏移量均为 codepoint 索引（与 ALang 字符串索引一致，非字节）。

扫描器按 JSONC 语法工作：接受 `//` 行注释、`/* */` 块注释与尾逗号；字符串内的 `//`
不会误判为注释；重复键不报错但标记 `"unsafe": true`；嵌套深度上限 64。

##### `json.scan(text)`

签名：`(text: str) -> dict`

将 JSONC 文本扫描为结构树，每个节点携带文本区间：

| 节点 kind | 字段 |
|---|---|
| `"object"` | `open`/`close`（`{`/`}` 位置）、`entries`（列表）、`unsafe`（仅重复键时存在，`true`） |
| `"array"` | `open`/`close`、`items`（列表） |
| `"value"` | `start`/`end`（标量词素区间，含引号） |
| 所有节点 | `kind`、`triviaStart`（前导注释/空白起点） |

- `entries[i]`：`key`（解码后的键字符串）、`keyStart`（键 opening quote 位置）、
  `triviaStart`（成员前导 trivia 起点，own-line 注释归属该成员，注释随键删除的依据）、
  `val`（值节点）、`comma`（成员后逗号位置，无则 `-1`，尾逗号记录在最后一个成员上）
- `items[i]`：`triviaStart`、`val`、`comma`
- 根节点额外含 `"indentUnit"`：文档主导缩进单位（`"  "` / `"    "` / `"\t"`；
  无缩进行为 `""`，即紧凑文档）
- 同行注释（`{"a": 1, // 尾随}` 中 `// 尾随`）是前一个 token 的 trailing trivia，
  不归属下一个成员的 `triviaStart`

```al
import json

s = json.scan('{\n  // header\n  "a": 1, // tail\n}')
<: s.entries[0].key          # "a"
<: s.entries[0].triviaStart  # 1（own-line 注释归属成员）
<: s.indentUnit              # "  "
```

##### `json.locate(text, path)`

签名：`(text: str, path: list) -> dict`

`path` 为键（解码字符串）与数组下标（int）交替的列表（如 `["a", "b", 0]`），空列表定位根。
返回 `{"kind", "triviaStart", "start", "end"}`（容器节点的 `start`/`end` 即 `open` 到
`close+1`）。成员的 `triviaStart` 与 `json.scan` 的 `entries[i].triviaStart` 语义一致
（含 own-line 注释）。路径不存在/类型不匹配抛 `JsonEditError`。

##### `json.edit(text, edits)`

签名：`(text: str, edits: list) -> str`

`edits` 为 `{"start": int, "end": int, "text": str}` 列表，把每个 `[start, end)` 区间
替换为 `text`（`start == end` 为插入，`text == ""` 为删除）。编辑按位置排序后从后往前
应用，输入顺序无关；区间重叠或越界抛 `JsonEditError`。

```al
import json

t = '{"model": "gpt4", "n": 1}'
r = json.edit(t, [{"start": 10, "end": 16, "text": "\"claude\""}])
<: r  # {"model": "claude", "n": 1}
```

##### `json.modify(text, ops)`

签名：`(text: str, ops: list) -> str`

按序应用一组语义化编辑操作，返回新文本。每个 op 为 dict：

| op | 字段 | 行为 |
|---|---|---|
| `"set"` | `path`、`value` | 标量原位替换（两侧空白/尾注释不动）；容器或"标量位换容器"按被替换值的原有排版整体重渲染（多行容器按文档缩进单位重排，单行容器保持单行） |
| `"add"` | `path`（父容器）、`key`（object 必填）、`value` | 尾部追加：逗号补齐（含复用已有尾逗号）、缩进与 `": "` 从容器自身排版推断；空容器在 `close` 前插入（多行容器展开为首行成员） |
| `"remove"` | `path` | 删除成员：前导 own-line 注释随键删除、移除成员自身的逗号、删除末成员时修复前驱悬挂逗号 |

排版保留规则：文档缩进单位自动探测（2 空格 / 4 空格 / tab）；CRLF 文档的新增行保持
CRLF；紧凑文档产出紧凑风格。仅被 `set` 整体替换的容器内部按统一缩进重排，其余行不变。

错误：任一 op 失败抛 `JsonEditError`（消息带 op 序号与路径）；`ops` 元素非 dict /
缺 `op` 字段抛 `TypeError`；重复键文档拒绝修改（`unsafe` → `JsonEditError`），调用方
应回退全量 `stringify`。

```al
import json

t = '{\n  // 用户注释\n  "model": "gpt4",\n  "n": 1\n}'
r = json.modify(t, [{"op": "set", "path": ["model"], "value": "claude"}])
<: r.find("// 用户注释") > 0  # true — 注释保留
```

### 16.12 pty 模块（伪终端）

`pty` 模块提供跨平台伪终端（pseudo-terminal）功能，用于驱动交互式终端程序，支持字符级输入模拟、超时读取和终端尺寸调整。`read`/`readBytes` 为双模式（主协程同步阻塞至超时；`co` 中 dispatch 到线程池并让出，数据到达或超时后恢复），其余方法为同步函数。

- Linux / macOS：基于 POSIX `forkpty()`，创建 master/slave PTY 对
- Windows：基于 ConPTY（`CreatePseudoConsole`，要求 Windows 10 1809+ build 17763）

两个平台行为一致：
- `wait()` 返子进程退出码（成功为 0）
- POSIX 上信号终止返 `128 + 信号编号`（如 SIGKILL=9 → 137）
- Windows 上信号概念不存在，返进程退出码
- 子进程已被 `kill()`/`close()`/之前的 `wait()` 回收后返 `-1`
- `read()`/`poll()`/`kill()`/`close()` 语义跨平台一致

导入方式：
```al
import pty
```

##### 模块级函数

| 函数 | 签名 | 模式 |
| --- | --- | --- |
| `pty.spawn(argv, rows, cols)` | `(list[str], int=24, int=80) -> object` | 同步 |

##### `pty.spawn(argv, rows=24, cols=80)`

签名：`(argv: list[str], rows: int = 24, cols: int = 80) -> object`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `argv` | list[str] | 是 | — | 命令及参数列表（**非空**，全为 str） |
| `rows` | int | 否 | `24` | 终端行数 |
| `cols` | int | 否 | `80` | 终端列数 |

返回值：PTY 对象，支持下文"PTY 对象方法"小节所列方法

协程要求：同步函数（可在主上下文调用）

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `TypeError` | 参数类型不匹配（`argv` 非 list、含非 str 元素、为空） | — |
| `OSError` | `forkpty` 失败（POSIX） | — |
| `OSError` | `CreatePseudoConsole` 失败（Windows，ConPTY 不可用） | — |
| `OSError` | `CreatePipe`/`CreateProcess` 失败（Windows） | — |

Windows 限制：
- `argv` 必须是真实可执行程序（`cmd.exe`/`powershell.exe`/`python.exe` 等）
- shell 内建命令（如 `echo`）不能直接 spawn，需用 `["cmd.exe", "/c", "echo", "hello"]`
- 启动后约 1 秒延迟（ConPTY DA1 查询响应 worker 线程）

用例：
```al
import pty
import time

# 用例 1：运行 echo 命令（POSIX）
p = pty.spawn(["echo", "hello world"], 24, 80)
output = p.read(2000)
<: output  # "hello world\r\n"
code = p.wait()  # 0
p.close()

# 用例 2：交互式 PTY
p2 = pty.spawn(["bash"], 40, 120)
p2.write("echo hello\n")
time.sleep(0.1)  # 等待子进程输出（单位为秒）
result = p2.read(1000)
<: result

# 用例 3：Windows 内建命令（需 cmd.exe 包装）
# p3 = pty.spawn(["cmd.exe", "/c", "echo", "hello"], 24, 80)

# 用例 4：参数错误抛 TypeError
try {
  pty.spawn([])
} catch e : TypeError {
  <: "argv 不能为空"
}
```

---

##### PTY 对象方法

| 方法 | 签名 | 模式 |
| --- | --- | --- |
| `pty:write(data)` | `(str\|bytes) -> int` | 双模式 |
| `pty:read(timeoutMs)` | `(int=1000) -> str` | 双模式 |
| `pty:readBytes(timeoutMs)` | `(int=1000) -> bytes` | 双模式（三平台均注册） |
| `pty:poll()` | `() -> bool` | 同步 |
| `pty:pid()` | `() -> int` | 同步 |
| `pty:wait()` | `() -> int` | 双模式 |
| `pty:kill()` | `() -> void` | 同步 |
| `pty:close()` | `() -> void` | 同步 |
| `pty:setSize(rows, cols)` | `(int, int) -> void` | 同步 |
| `pty:getSize()` | `() -> dict` | 同步 |
| `pty:fileno()` | `() -> int` | 同步（**仅 POSIX 注册**；Windows 调用报未知方法） |

##### `pty:write(data)`

签名：`(data: str|bytes) -> int`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `data` | str \| bytes | 是 | 写入数据；`str` 自动 UTF-8 编码 |

返回值：`int` — 实际写入字节数

协程要求：
- 主上下文：同步阻塞
- `co` 中：dispatch 到线程池并让出

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配（非 str/bytes）或数量不匹配 |
| `OSError` | PTY 已关闭或写入失败 |

行为：
- 返回写入字节数
- 接受 `str` 与 `bytes`
- 类型错误抛 `TypeError`
- 写入失败抛 `OSError`

边界情形：
- 长度按 字节 计算：`str` 以 UTF-8 编码后整体写入（如 `"中"` → 3 字节），多字节 UTF-8（含 CJK）逐字节写入不会丢失（已验证 `pty:write` 对整串与逐字符两种写法均按字节完整写入，见 `tests/pty/test_pty_cjk_write.al`）
- `write()` 系统调用可能部分写入；内部循环直至全部字节发送完毕，写入失败或返回 0 抛 `OSError`
- `co` 中调用时写入排空在阻塞线程池上进行，调用协程挂起等待完成，子进程不读取 stdin 导致 master fd 缓冲写满时，阻塞只影响该协程，VM 线程与其余协程（定时器等）照常调度
- 空串写入为 no-op

##### `pty:read(timeoutMs=1000)` / `pty:readBytes(timeoutMs=1000)`

签名：
- `pty:read(timeoutMs: int = 1000) -> str`
- `pty:readBytes(timeoutMs: int = 1000) -> bytes`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `timeoutMs` | int | 否 | `1000` | 超时毫秒；`< 0` 无限等待；`0` 仅 poll |

返回值：
- `read`：`str` — 当前可读数据（单次最多 65536 字节，`co` 协程路径上限 65535；部分读）；超时返 `""`
- `readBytes`：`bytes` — 原始字节

协程要求：
- 主上下文：同步阻塞
- `co` 中：dispatch 到线程池并让出

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数非 int |
| `OSError` | PTY 已关闭、`poll` 失败、内存分配失败 |

边界情形：
- 子进程退出后 read：POSIX 上 `read` 返 EOF（`""`）；Windows 上管道断裂也返 `""`（不抛）
- 单次最多 65536 字节（`co` 协程路径上限 65535）；超量需循环读取
- 超时无数据返 `""`

##### `pty:poll()` / `pty:pid()` / `pty:wait()`

签名：
- `pty:poll() -> bool` — 子进程是否仍在运行
- `pty:pid() -> int` — 子进程 PID（已回收为 `-1`）
- `pty:wait() -> int` — 等待子进程退出并回收，返退出码

返回值：
- `poll`：`true` 仍在运行；`false` 已退出或已回收
- `pid`：始终返 `int`（PID 或 `-1`）
- `wait`：POSIX 正常退出返 `WEXITSTATUS`（0-255）；信号终止返 `128 + signal`；Windows 返进程退出码；已回收返 `-1`

协程要求：`poll`/`pid` 为同步函数。`wait` 为双模式：主协程（或 finalizer/embedder 上下文）中与其它同步方法一样阻塞调用线程；在 `co` 中泊车调用协程，把排空-回收窗口放到后台线程执行，期间事件循环与其他协程正常运行。泊车期间子进程仍可被 `kill`/`close`，回收会拿到结果，wait 正常返回。子进程熬过完整排空窗口时，恢复路径保留有限的挂断处理作为最后保障（通常毫秒级；忽略挂断的僵死子进程至多 3 秒）。

异常：无（不抛异常）

注意：`wait` 一次性：首次调用回收子进程，后续调用返回 `-1`。可用 `poll()` 先探测退出状态再等待。

##### `pty:kill()` / `pty:close()`

签名：
- `pty:kill() -> void` — 终止子进程
- `pty:close() -> void` — 终止子进程并释放资源

行为：
- POSIX `kill`：先 SIGTERM，2s 后 SIGKILL；如仍卡住关闭 master fd 强制 hangup
- Windows `kill`：先 Ctrl+C（`0x03`），2s 后 `TerminateProcess`
- `close`：调用 `kill` 后关闭所有 handle

协程要求：同步函数

异常：无（幂等，已回收后调用是 no-op）

##### `pty:setSize(rows, cols)` / `pty:getSize()` / `pty:fileno()`

签名：
- `pty:setSize(rows: int, cols: int) -> void`
- `pty:getSize() -> dict` — 返 `{"rows": int, "cols": int}`
- `pty:fileno() -> int` — 返回 master fd（仅 POSIX 注册此方法；Windows 上未注册，调用报未知方法错误）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | `setSize` 参数类型不匹配 |
| `OSError` | PTY 已关闭；`setSize` 的 `ioctl`/`ResizePseudoConsole` 失败 |

边界情形：
- POSIX `getSize`：实时查询内核 `ioctl(TIOCGWINSZ)`
- Windows `getSize`：返最近一次 `setSize` 设置的值（不查询实时尺寸）

### 16.13 sys 模块（系统与调试钩子）

`sys` 模块提供系统级信息访问和执行追踪钩子（trace hook）功能。`sys.setTrace()` 可安装回调函数，在函数调用、行执行、函数返回和异常抛出时触发，用于调试、性能分析和代码覆盖率等场景。未安装时零开销（VM 检查 `traceActive_` 布尔，CPU 预测器始终走"不执行"分支）。

导入方式：
```al
import sys
```

##### 模块属性

| 属性 | 类型 | 说明 |
| --- | --- | --- |
| `sys.version` | str | 语言版本号（如 `"v0.1"`） |
| `sys.platform` | str | 平台标识：POSIX Linux 返 `"linux"`；macOS 返 `"darwin"`；Windows 返 `"windows"` |
| `sys.argv` | list | 命令行参数原始列表（详见 §16.14） |
| `sys.opts` | dict | 命令行命名选项字典（详见 §16.14） |
| `sys.executable` | str | 解释器可执行文件绝对路径 |
| `sys.path` | list | 模块搜索路径列表（含 stdlib 路径） |

##### 模块级函数

| 函数 | 签名 |
| --- | --- |
| `sys.setTrace(func)` | `(function) -> void` |
| `sys.clearTrace()` | `() -> void` |
| `sys.exit(code)` | `(int=0) -> void` |
| `sys.frame(depth)` | `(int=0) -> dict\|void` |
| `sys.modules()` | `() -> list[str]` |
| `sys.processMemory(pid)` | `(int) -> dict` |

---

##### `sys.setTrace(func)` / `sys.clearTrace()`

签名：
- `sys.setTrace(func: function) -> void` — 安装追踪钩子
- `sys.clearTrace() -> void` — 清除追踪钩子

追踪钩子签名：`function traceFunc(frame: dict, event: str, arg: any) -> void | function`

frame dict 字段：

| 键 | 类型 | 说明 |
|---|---|---|
| `filename` | str | 当前源文件路径 |
| `lineno` | int | 当前行号 |
| `colStart` | int | 当前列起始偏移 |
| `codeName` | str | 函数/模块/类名称 |
| `codeType` | str | `"function"` / `"module"` / `"class"` / `"block"` / `"graph"` |

event 类型：

| event | 触发时机 | arg 含义 |
|---|---|---|
| `"call"` | 函数即将被调用 | 函数名字符串 |
| `"line"` | 即将执行新行 | void |
| `"return"` | 函数即将返回 | 返回值 |
| `"exception"` | 异常被抛出 | 异常值 |

回调返回值规则：
- 返 `void`：保持当前钩子
- 返 function：替换为新的局部钩子（仅对该帧生效的局部追踪器）
- 抛异常：自动清除钩子

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | `setTrace` 参数非 function |

性能：未安装时零开销。

用例：
```al
import sys

function MyTrace(frame, event, arg) {
  <: event + " @ line " + str(frame["lineno"]) + " in " + frame["codeName"]
  return void
}

sys.setTrace(MyTrace)

function Add(a, b) {
  return a + b
}

r = Add(3, 4)
<: "Result: " + r

sys.clearTrace()
```

##### `sys.exit(code=0)`

签名：`(code: int = 0) -> void`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `code` | int | 否 | `0` | 退出码；非 int 默认 `0` |

行为：
- 抛 `SystemExit` 异常（而非调用 `std::exit`），允许 `try/finally` 清理资源
- 未捕获时终止进程并返退出码 `code`
- 可被 `catch e : SystemExit` 捕获

异常：

| 异常 | 触发条件 | 附加字段 |
|---|---|---|
| `SystemExit` | 总是抛出 | `.code` |

用例：
```al
import sys

function Cleanup() {
  <: "释放资源"
}

try {
  doWork()
  sys.exit(0)
} catch e : SystemExit {
  Cleanup()
  throw  # 重抛以传播退出码
}
```

##### `sys.frame(depth=0)`

签名：`(depth: int = 0) -> dict | void`

参数：

| 参数 | 类型 | 必填 | 默认值 | 说明 |
|---|---|---|---|---|
| `depth` | int | 否 | `0` | 向上回溯层数；`0`=调用者自身；`1`=调用者的调用者 |

返回值：`dict`（depth ≥ 栈深时返栈底帧；depth < 0 时返 `void`）

frame dict 字段：

| 键 | 类型 | 说明 |
|---|---|---|
| `filename` | str | 源文件完整路径 |
| `lineno` | int | 当前行号 |
| `codeName` | str | 函数/模块/类名称（模块层为脚本文件名） |
| `codeType` | str | `"function"` / `"module"` / `"class"` / `"block"` / `"graph"` |
| `locals` | dict | 当前帧局部变量（变量名→值） |

depth 语义：
- `depth=0`：返回调用 `sys.frame()` 的函数的帧
- `depth=1`：返回调用者的调用者
- `depth >= 栈深度`：返栈底（最顶层模块帧）
- `depth < 0`：返 `void`

异常：`TypeError`（参数非 int）

用例：
```al
import sys

function Inner() {
  f0 = sys.frame(0)  # Inner 自身的帧
  f1 = sys.frame(1)  # Outer 的帧
  f2 = sys.frame(2)  # 模块层帧
  return f1["codeName"]
}

function Outer() {
  return Inner()
}

name = Outer()
assert(name == "Outer")

# 访问 locals
function ShowLocals() {
  x = 42
  y = "hello"
  f = sys.frame(0)
  assert(f["locals"]["x"] == 42)
  assert(f["locals"]["y"] == "hello")
}
ShowLocals()
```

##### `sys.modules()`

签名：`() -> list[str]`

返回值：`list[str]` — 已加载模块名列表

用例：
```al
import sys
mods = sys.modules()
assert(mods.contains("sys"))
```

---

##### `sys.processMemory(pid)`

签名：`(pid: int) -> dict`

返回值：`dict` — 进程当前内存足迹（KB）：
- `rssKb`：常驻集合（Linux VmRSS / macOS proc_pidinfo 驻留页 / Windows WorkingSetSize）
- `dataKb`：私有数据段（Linux VmData；macOS/Windows 不暴露，恒为 0）
- `sizeKb`：总虚拟大小（Linux VmSize；macOS/Windows 不暴露，恒为 0）

异常：`TypeError`（参数非 int 或 pid 非正）、`OSError`（进程不存在或无权查询）。

用例：
```al
import os
import sys
m = sys.processMemory(os.pid())
assert(m.rssKb > 0)
```

---

### 16.14 命令行参数（sys.argv 与 sys.opts）

ALang 程序可通过命令行启动参数传入配置信息，在程序内通过 `sys.argv`（原始参数列表）和 `sys.opts`（命名选项字典）访问，提供两种互补的数据视角。

##### 16.14.1 程序调用语法

```bash
al [解释器选项] script.al [脚本选项...]
al [解释器选项] --code "代码字符串" [脚本选项...]
al [解释器选项] script.al -- [脚本选项...]   # 显式分隔符
```

参数转发规则：

| 规则 | 说明 |
|------|------|
| 解释器选项前置 | 解释器选项（如 `-l`、`-p`、`-c`、`--bytecode-cache` 等）必须位于脚本文件名之前 |
| 脚本文件名作为分界 | 脚本文件名是天然的参数边界：其后的所有参数自动转发给脚本程序 |
| `--` 显式分隔符 | 可用于明确标记解释器选项与脚本选项的分界（主要用于 `--code` 模式或边界情况） |
| 未知选项前置报错 | 解释器选项之前出现的未知 `--flag` 被视为解释器错误（argp 拒绝），有助于捕获拼写错误 |
| 选项后置则转发 | 脚本文件名之后出现的 `--flag` 参数自动作为脚本选项转发，不被解释器解析 |

示例：

```bash
# 常用形式：脚本文件名后直接传递命名选项
al script.al --log lama.log --output out.json

# 解释器选项在脚本文件名之前
al -l script.al --verbose
# -l 是解释器选项（打印词法分析结果），--verbose 是脚本选项

# 裸位置参数
al script.al arg1 arg2

# --code 模式需用 -- 分隔符
al --code "print(sys.argv)" -- --log test.log

# 紧跟脚本文件名的 -- 由 CLI 层消费（不出现在 argv）；脚本参数中段的 -- 才会保留
al script.al -- --output result.json   # argv = ["script.al", "--output", "result.json"]
al script.al a -- b                    # argv = ["script.al", "a", "--", "b"]（中段保留）
```

##### 16.14.2 sys.argv（原始参数列表）

`sys.argv` 是一个 `list`，包含所有传递给脚本程序的原始命令行参数，不做任何结构化解析。

| 规则 | 说明 |
|------|------|
| argv[0] | 脚本文件的**规范化绝对路径**（入口处经 `fs::canonical` 处理，非命令行原文） |
| argv[1..] | 脚本文件名之后的所有参数，保持原始顺序和形式 |
| 无脚本选项 | argv 仅包含 argv[0]（脚本文件名） |
| `--` 分隔符 | 解释器区的 `--`（紧邻脚本参数起点的分隔符，如 `--code` 模式中）由 CLI 层消费、不出现在 argv；脚本参数**中段**的 `--` 原样保留在 argv（`sys.opts` 解析时跳过，见下节） |

示例：

```bash
cd /work && al script.al --log lama.log --output out.json pos_arg
```

```al
import sys
# sys.argv = ["/work/script.al", "--log", "lama.log", "--output", "out.json", "pos_arg"]
assert(sys.argv[0] == "/work/script.al")  # argv[0] 是规范化绝对路径
assert(sys.argv[1] == "--log")
assert(sys.argv.len == 6)
```

##### 16.14.3 sys.opts（命名选项字典）

`sys.opts` 是一个 `dict`，从命令行参数中自动解析 `--key value` 和 `--key=value` 形式的命名选项。提供结构化的选项访问方式，与 `sys.argv` 的原始列表互补。

仅解析双横线（`--`）长选项格式。 单横线（`-x`）短选项和裸位置参数不参与 `sys.opts` 解析，仅在 `sys.argv` 中保留。

解析规则：

| 输入格式 | 解析结果 | 说明 |
|----------|----------|------|
| `--key value` | `{key: "value"}`（str） | value 为紧跟的下一个参数，且该参数不以 `-` 开头 |
| `--key=value` | `{key: "value"}`（str） | 等号语法，value 为 `=` 之后的所有内容 |
| `--flag` | `{flag: true}`（bool） | 布尔标志：后续参数以 `-` 开头或不存在后续参数 |
| `--key -3` | `{key: true}`（bool） | 下一个参数以 `-` 开头 → 视为布尔标志；负数请用 `--key=-3` |
| `--` | 不进入字典 | 裸分隔符，跳过 |
| `-x value` | 不进入字典 | 单横线选项仅在 argv 中保留 |
| `pos_arg` | 不进入字典 | 裸位置参数仅在 argv 中保留 |

键名提取： 去除参数的 `--` 前缀作为键名。`--key=value` 格式在 `=` 处分割。

值确定规则（按优先级）：

1. 参数含 `=`（`--key=value`）：值为 `=` 之后的所有内容，类型为 `str`
2. 参数不含 `=`，且下一个参数不以 `-` 开头：下一个参数为值，类型为 `str`；该参数跳过
3. 参数不含 `=`，且下一个参数以 `-` 开头或无后续参数：值为 `true`，类型为 `bool`

重复键名： 同一个 `--key` 多次出现时，字典中保留最后一次的值。

示例：

```bash
al script.al --log lama.log --output out.json --verbose --count=10
```

```al
import sys
# sys.argv = ["script.al", "--log", "lama.log", "--output", "out.json", "--verbose", "--count=10"]
# sys.opts = {"log": "lama.log", "output": "out.json", "verbose": true, "count": "10"}

assert(sys.opts["log"] == "lama.log")
assert(sys.opts["output"] == "out.json")
assert(sys.opts["verbose"] == true)
assert(sys.opts["count"] == "10")
assert(sys.opts.len == 4)
```

布尔选项检查：

```al
import sys
if sys.opts.contains("verbose") {
    <: "verbose mode enabled"
}
```

负数值传递：

```bash
# 错误：--offset -5 会将 -5 视为新选项而非值
al script.al --offset -5
# sys.opts = {"offset": true}  # -5 以 - 开头，视为布尔标志

# 正确：使用等号语法传递负数
al script.al --offset=-5
# sys.opts = {"offset": "-5"}  # 等号语法，值为字符串 "-5"
```

---

### 16.15 debug 模块（交互式调试器）

`debug` 模块提供交互式调试功能。支持断点设置、逐步执行、帧栈检查和表达式求值等调试操作。断点路径自动 canonicalize（`std::filesystem::weakly_canonical`）。

导入方式：
```al
import debug
```

##### 函数总览

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `debug.breakPoint(filename, lineno)` | `(str, int) -> void` | 设置断点（路径自动 canonicalize；同一位置重复设置去重） |
| `debug.clearBreakPoint(filename, lineno)` | `(str, int) -> void` | 清除指定断点（不存在则 no-op） |
| `debug.clearAllBreakPoints()` | `() -> void` | 清除所有断点 |
| `debug.breakPoints()` | `() -> list[dict]` | 列出所有断点（每项含 `file`/`lineno` 键） |
| `debug.where()` | `() -> list[dict]` | 返回当前帧栈列表（索引 0 为最内层，每项含 filename/lineno/codeName/locals 等） |
| `debug.step()` | `() -> void` | 单步进入：每行暂停（一次性触发） |
| `debug.next()` | `() -> void` | 单步跳过：仅同帧深度或更浅处暂停（一次性触发） |
| `debug.continueExec()` | `() -> void` | 继续执行直到下一断点 |
| `debug.printExpr(expr)` | `(str) -> any` | 在暂停帧上下文中求值表达式并返回结果（复杂表达式动态编译执行） |
| `debug.setHook(func)` | `(function) -> void` | 设置调试回调（eventType 为 `"breakPoint"`/`"step"`） |
| `debug.getHook()` | `() -> function\|void` | 获取当前调试回调；未设置返 `void` |
| `debug.locals(frameDepth)` | `(int=0) -> dict` | 返回指定帧深度的局部变量 dict（0 为当前帧） |
| `debug.runUntilBreak()` | `() -> void` | 继续执行直到下一断点或步进触发（同 `continueExec`） |

---

##### `debug.breakPoint(filename, lineno)` / `debug.clearBreakPoint` / `debug.clearAllBreakPoints` / `debug.breakPoints`

签名：
- `debug.breakPoint(filename: str, lineno: int) -> void` — 设置断点
- `debug.clearBreakPoint(filename: str, lineno: int) -> void` — 清除断点（不存在则 no-op）
- `debug.clearAllBreakPoints() -> void` — 清除所有断点
- `debug.breakPoints() -> list[dict]` — 列出所有断点

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `filename` | str | 是 | 源文件路径（自动 canonicalize：相对路径基于 cwd 解析、解析符号链接） |
| `lineno` | int | 是 | 行号 |

返回值：
- `breakPoints`：`list[dict]`，每项含 `{"file": str, "lineno": int}`（注意键名是 `file` 非 `filename`）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数类型不匹配 |

行为：
- `breakPoints()` 返回的 list 可安全 for-in 遍历
- 同一 `(file, lineno)` 重复设置：no-op（去重）

用例：
```al
import debug

debug.breakPoint("target.al", 5)
debug.breakPoint("/abs/path/target.al", 10)  # 自动 canonicalize

# 遍历断点（可安全 for-in）
for bp : debug.breakPoints() {
  <: bp["file"] + ":" + str(bp["lineno"])
}

debug.clearBreakPoint("target.al", 5)
debug.clearAllBreakPoints()
```

##### `debug.where()` / `debug.locals(frameDepth=0)`

签名：
- `debug.where() -> list[dict]` — 当前帧栈列表（栈顶在内层，索引 0 = innermost）
- `debug.locals(frameDepth: int = 0) -> dict` — 指定帧的 locals

返回值：
- `where`：`list[dict]`，每项 frame dict 含 `filename`/`lineno`/`codeName`/`codeType`/`locals`
- `locals`：`dict`（变量名→值）

行为：
- `where()` 返回的 list 可安全 for-in

异常：`TypeError`（`locals` 参数非 int）

用例：
```al
import debug

function Inner() {
  x = 42
  frames = debug.where()
  for f : frames {  # 可安全遍历
    <: f["codeName"] + " @ " + str(f["lineno"])
  }
  locals0 = debug.locals(0)  # Inner 自身
  assert(locals0["x"] == 42)
}

function Outer() {
  return Inner()
}

Outer()
```

##### `debug.step()` / `debug.next()` / `debug.continueExec()` / `debug.runUntilBreak()`

签名：
- `debug.step() -> void` — step into（每行暂停）
- `debug.next() -> void` — step over（仅同帧深度或更浅暂停）
- `debug.continueExec() -> void` — 继续直到下一断点
- `debug.runUntilBreak() -> void` — 继续直到下一断点或步进触发（同 `continueExec`）

行为：均为一次性触发（触发一次后 `debugStepMode_` 重置为 0）。

异常：无

##### `debug.printExpr(expr)`

签名：`(expr: str) -> any`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `expr` | str | 是 | 表达式字符串 |

返回值：在暂停帧上下文中求值的结果

行为：
- 简单标识符：直接查 frame 局部变量
- 复杂表达式：编译并执行（编译错误抛 `ValueError`）；表达式运行时错误（如 `1/0`、`arr[99]`）原样传播（不吞异常）

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | 参数非 str |
| `ValueError` | 表达式语法错误 |

行为：
- 未定义变量返 `void`
- 语法错误抛 `ValueError`

用例：
```al
import debug

# 假设 OnDebug 是已注册的调试 hook
function OnDebug(eventType, filename, lineno) {
  x = debug.printExpr("x")         # 简单标识符
  sum = debug.printExpr("x + 8")   # 复杂表达式
  <: "x=" + str(x) + " sum=" + str(sum)
  debug.continueExec()
}
```

##### `debug.setHook(func)` / `debug.getHook()`

签名：
- `debug.setHook(func: function) -> void` — 设置调试回调
- `debug.getHook() -> function | void` — 获取当前回调

Hook 回调签名：`function hook(eventType: str, filename: str, lineno: int) -> void`

eventType 取值：

| 值 | 触发条件 |
|---|---|
| `"breakPoint"` | 命中断点 |
| `"step"` | 步进触发 |

异常：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | `setHook` 参数非 function |

注意：debug hook 与 `sys.setTrace` 的 trace hook 不同：
- trace hook 签名：`(frame, event, arg)`，触发事件为 `"call"`/`"line"`/`"return"`/`"exception"`
- debug hook 签名：`(eventType, filename, lineno)`，触发事件为 `"breakPoint"`/`"step"`

用例：
```al
import debug

# 设置断点
debug.breakPoint("target.al", 5)

# 定义调试回调
function OnDebug(eventType, filename, lineno) {
  <: "[" + eventType + "] " + filename + ":" + str(lineno)
  frames = debug.where()
  <: "Frame depth: " + str(frames.len)
  # 检查变量
  val = debug.printExpr("importantVar")
  <: "importantVar = " + str(val)
  debug.continueExec()
}

debug.setHook(OnDebug)

# 验证 hook
hook = debug.getHook()
assert(hook != void)
```

---

##### 调试机制说明

激活条件（`UpdateDebugActive`）：调试检查仅在以下条件全部满足时激活：
1. NOT 当前已暂停（`debugPaused_ == false`）
2. 已安装 `debugCallback_`
3. 至少一个断点 OR `debugStepMode_ != 0`

未安装 hook 时，`breakPoint()` 调用仅填充断点表，不触发检查。

检查时机：VM 在每条指令的行号变化时（同 trace hook 的 `"line"` 事件）调 `CheckDebugBreak()`。

回调期间可重入安全：`debugPaused_ = true` 在回调期间设置，防止重入触发。

---

### 16.16 signal 模块（信号事件）

协程友好的异步信号等待。POSIX/macOS/Linux 通过 `sigaction(SA_RESTART)` + 自管道 + 守护观察线程实现；Windows 通过 `SetConsoleCtrlHandler` 实现（`SIGINT`→`CTRL_C_EVENT`，`SIGBREAK`→`CTRL_BREAK_EVENT`），`SIGWINCH` 为 Windows 合成信号：有模块注册 resize 回调时，VM 事件循环为控制台输入源开启 `ENABLE_WINDOW_INPUT` 并在每轮轮询中截获 `WINDOW_BUFFER_SIZE_EVENT`（stdin 路径与事件循环轮询两条路径都会消费该记录并转发给注册回调），进同一 pending/投递机制。信号到达时观察线程只做两件事：置每信号一个的 pending 原子标志，并把投递回调投递到 VM 事件循环线程执行；所有等待者列表操作与 `CoroUnblock` 都只在 VM 线程发生。

##### 函数

| 函数 | 签名 | 语义 |
|---|---|---|
| enableSignals | `enableSignals(names: list) -> void` | 按名启用一组信号（并集语义；重复启用无副作用）。首次启用某信号时安装 OS handler。 |
| disableSignals | `disableSignals(names: list) -> void` | 停用信号：清 pending，并使该信号上所有已停车的 `waitSignal` 以 `false` 失败返回。已安装的 handler 不卸载（进程生命周期内有效）。 |
| waitSignal | `waitSignal(name: str[, timeoutMs: int]) -> bool` | 等待一个已启用信号。`timeoutMs > 0` 限时等待；`timeoutMs == 0` 非阻塞探测 pending；`timeoutMs < 0`（缺省）无限等待。命中返回 `true`，超时返回 `false`。 |
| number | `number(name: str) -> int` | 返回信号在当前平台的编号（POSIX 与 Windows 编号不同，不要硬编码）。未知名称抛 `ValueError`。 |
| names | `names() -> list` | 返回当前平台全部**可等待**信号名列表（含平台差异：Linux 有 `SIGSTKFLT`/`SIGPWR`，macOS 有 `SIGINFO`；macOS 的 `SIGEMT` 为运行时保留，不可等待，不在列表中）。 |

> 命名约束：signal 模块全部函数遵循 §24.5 的模块函数 camelCase 约定。

##### 覆盖范围

- 信号名接受 `"SIGWINCH"` 或省略前缀的 `"WINCH"` 两种写法。
- 不可等待（`enableSignals`/`waitSignal` 一律抛 `ValueError`）：
  - `SIGKILL` / `SIGSTOP`（内核不可捕获、不可阻塞）；
  - 同步崩溃类 `SIGILL` / `SIGTRAP` / `SIGABRT`（含别名 `SIGIOT`）/ `SIGBUS` / `SIGFPE` / `SIGSEGV` / `SIGSYS`（含别名 `SIGUNUSED`）保持默认的进程终止/转储语义。
  - `SIGURG`（POSIX）为运行时保留信号：SysMon 异步抢占与 GC 安全点挂起都会向 VM 自有线程发送 `SIGURG`（§19.3.1），用户态永远存在"已到达"噪声，且启用它会替换 VM 已安装的 handler。`number()` 可解析编号，`enableSignals`/`waitSignal` 抛 `ValueError`，`names()` 不含它。
  - `SIGEMT`（macOS）同 `SIGURG` 处理：`number()` 可解析，`enableSignals`/`waitSignal` 抛 `ValueError`，`names()` 不含。
- 其余标准信号（POSIX + BSD/SYSV 别名 `SIGCLD`/`SIGPOLL`）全部可等待；个别别名是否定义随平台而定，可用 `try` 检测。
- Windows 平台：`SIGINT`/`SIGBREAK`/`SIGWINCH` 可等待；Windows 名称表中的其余信号（`SIGABRT`/`SIGFPE`/`SIGILL`/`SIGSEGV`/`SIGTERM`）`number()` 可解析编号，但 `enableSignals`/`waitSignal` 抛 `ValueError`；表中不存在的名称（如 `SIGUSR1`、`SIGKILL`）`number()` 同样抛 `ValueError`。窗口关闭/注销/关机事件不在本模块覆盖内。`SIGWINCH` 在 Windows 无内核信号对应，编号固定为 28（与 Linux 对齐）；事件源是终端窗口尺寸变化产生的 `WINDOW_BUFFER_SIZE_EVENT` 控制台记录（真实控制台与 ConPTY 下均经控制台输入缓冲到达），连续 resize 由 pending 标志合并。

##### 错误

| 场景 | 错误 |
|---|---|
| 未知信号名 / 列表含非字符串元素 | `ValueError` / `TypeError` |
| 不可等待信号（KILL/STOP/崩溃类/平台不支持） | `ValueError` |
| 未启用就 `waitSignal` | `ValueError` |
| 观察线程启动或 handler 安装失败 | `OSError` |

##### 合并（coalescing）与 pending 语义

- 每信号仅一个 pending 原子标志：信号重复到达时合并为一次投递（不排队、不计数）。
- 保留：信号到达时若无等待者，pending 标志保留；之后的下一次 `waitSignal`（含 `timeoutMs=0` 探测）立即消费并返回 `true`。
- 一次投递唤醒该信号上的全部等待者，然后清零 pending。
- 不同信号相互独立：`SIGUSR2` 的到达不会唤醒等待 `SIGUSR1` 的协程。

##### 阻塞行为

- 协程内：`waitSignal` 停车当前协程（不阻塞 VM）；由事件循环定时器实现超时，投递回调或定时器（均在 VM 线程）恢复协程。同一信号可挂起任意多个等待者。
- 顶层（非协程）：阻塞调用线程直至信号到达或超时（同顶层 `time.sleep` 语义）；期间 VM 其他协程不会推进。无限等待需在等待前安排好投递方（如先 `os.system("sleep 0.3 && kill -28 <pid>")`）。

##### 示例

```alang
import signal
import os

signal.enableSignals(["SIGWINCH"])

# 在协程中等待（不阻塞主流程）
function OnResize() {
    return signal.waitSignal("SIGWINCH", -1)
}
w = co OnResize()

# 自投递闭环（编号永远通过 number() 解析，勿硬编码）
os.kill(os.pid(), signal.number("SIGWINCH"))
assert(w.result == true)

# 合并语义：两次 kill 只消费一次
os.kill(os.pid(), signal.number("SIGWINCH"))
os.kill(os.pid(), signal.number("SIGWINCH"))
assert(signal.waitSignal("SIGWINCH", 1000) == true)
assert(signal.waitSignal("SIGWINCH", 0) == false)

# 顶层非阻塞探测
signal.enableSignals(["SIGHUP"])
assert(signal.waitSignal("SIGHUP", 0) == false)
```

---

### 16.17 codec 模块（字符集转码）

`codec` 是原生模块，提供非 UTF-8 字符集与字符串之间的双向转码。内置的 `bytes.decode` 仅支持 UTF-8（SPEC §10.8）；`codec` 补齐 UTF-16 与单字节/多字节编码族，服务"按指定编码读写文件"类场景。命名空间 `codec`，`import codec` 导入。

| API | 签名 | 说明 |
|---|---|---|
| `codec.decode(b, name)` | `(bytes, str) -> str` | 将字节序列按 `name` 编码解码为字符串；无效序列按替换语义处理 |
| `codec.encode(s, name)` | `(str, str) -> bytes` | 将字符串编码为 `name` 编码的字节序列；不可映射码位按替换语义处理 |
| `codec.names()` | `() -> list[str]` | 支持的编码名列表：`["utf-8", "utf-16le", "utf-16be", "latin-1", "gb18030"]` |

替换（replace）语义（唯一错误策略，无 strict 模式；需要严格校验的调用方先用 `bytes.decode("utf-8", "strict")` 探测有效性）：

- 解码：无法构成合法序列的字节位置各产生一个 U+FFFD（UTF-8 侧与 `bytes.decode` 的 replace 行为逐字节一致）。
- 编码：不可映射的码位：UTF-16/GB18030 编码为 U+FFFD 的对应形式；latin-1 无 U+FFFD 形式，编码为 `'?'`（0x3F）。
- 孤立代理项（lone surrogate）视为一个码位：解码/编码各产生一个替换（U+FFFD），不与其后字节重新组合。

各编码语义：

| 编码 | 解码 | 编码 |
|---|---|---|
| `utf-8` / `utf8` | 与 `bytes.decode("utf-8")`（replace）一致：拒绝超长编码、代理区编码、> U+10FFFF | 标准 UTF-8 |
| `utf-16le` / `utf-16be` | 每单元 2 字节；代理对合成增补平面码位；BOM 字节**作为数据处理**（不剥离、不生成）；末尾悬挂半单元 → U+FFFD | 增补平面拆代理对；BOM 不自动写入 |
| `latin-1` | 字节 ↔ 码位一一对应（0-255） | 码位 ≤ U+00FF 直写，否则 `'?'` |
| `gb18030` | 单字节 ASCII + 0x80（U+20AC 欧元）+ 双字节 GBK 区 + 四字节线性区（含全部增补平面）；无效序列按位置替换 | **最短形式**优先：ASCII 单字节 → 0x80 欧元 → 双字节 GBK → 四字节线性区 |

GB18030 映射表：映射数据由 `modules/codec/gen_gb18030_tables.al` 从宿主权威实现（完整覆盖增补平面的 Python gb18030 codec）的转储生成，产出 `modules/codec/gb18030_tables.h` 入库；生成器头部记载转储的制作方法。四字节线性空间与 Unicode 码位的对应（含增补平面从 U+10000 起、线性索引 189000 起的整段连续区）遵循 GB18030 规范映射。

错误语义：

| 异常 | 触发条件 |
|---|---|
| `TypeError` | `decode` 首参非 bytes / `encode` 首参非 str / name 非 str / 参数个数不符 |
| `ValueError` | `name` 不是 `codec.names()` 中的编码名 |

平台说明：`decode` 结果经 `MakeString` 返回（NUL 结尾语义，与 `fs.readFile` 相同），解码文本中包含 U+0000 时在该处截断；需要字节级保真的二进制数据请使用 `fs.readBytes`。

用例：

```al
import codec

assert(codec.decode(b"\xd6\xd0\xce\xc4", "gb18030") == "中文")
assert(codec.encode("中文", "gb18030").hex() == "d6d0cec4")   # 最短形式（双字节）
assert(codec.decode(b"\xff\xfe*\x00", "utf-16le") == chr(0xFEFF) + "*")  # BOM 是数据
assert(codec.decode(b"\x95\x32\x82\x36", "gb18030") == chr(0x20000))

# 以指定编码读文件（宿主侧典型流：readBytes + decode）
raw = fs.readBytes("/tmp/data.txt")
text = codec.decode(raw, "gb18030")

# 以指定编码写文件
fs.writeBytes("/tmp/out.txt", codec.encode(text, "gb18030"))
```

---

### 16.18 内置源码模块（stdlib）

内置源码模块是以 ALang 语言本身编写的标准库模块，编译为 `.alc` 字节码后打包到 `output/lib/` 目录中。与原生 `.so` 模块不同，内置源码模块使用 ALang 语言实现，通过 `import module_name` 导入后与原生模块行为一致，用户无需关心模块的实现方式。

导入方式和命名空间访问方式与原生模块相同：
```al
import logging
logging.warning("message")
```

#### 16.18.1 logging 模块（日志输出）

`logging` 模块是 ALang 的内置源码 stdlib 模块（用 `.al` 语言实现，编译为 `.alc` 字节码打包到 `output/lib/`），提供分级日志输出功能。支持 debug、info、warning、error、critical 五个级别，支持日志器层级命名、日志传播、多种输出目标（终端、文件、循环文件、网络等）。API 为精简形态：仅覆盖级别、层级命名、传播与常用 handler，未含过滤器等高级设施。

导入方式：
```al
import logging
```

##### 日志级别常量

| 常量 | 值 | 说明 |
|------|------|------|
| `logging.NOTSET` | `0` | 未设置（继承父日志器级别） |
| `logging.DEBUG` | `10` | 调试级别 |
| `logging.INFO` | `20` | 信息级别 |
| `logging.WARNING` | `30` | 警告级别（默认） |
| `logging.ERROR` | `40` | 错误级别 |
| `logging.CRITICAL` | `50` | 严重级别 |

##### 模块级函数总览

| 函数 | 签名 | 说明 |
| --- | --- | --- |
| `logging.getLogger(name)` | `(str) -> Logger` | 获取指定名称的 Logger（同名返同一实例；`""` 为根日志器；点号分层自动创建父日志器） |
| `logging.getLevelName(level)` | `(int) -> str` | 级别数值 → 级别名（`10` → `"DEBUG"`；未知返 `"Level N"`） |
| `logging.addLevelName(level, name)` | `(int, str) -> void` | 注册/覆盖级别名 |
| `logging.basicConfig(level, fmt, style, filename, filemode, stream)` | `(int, str, str, str, str, str) -> void` | 一次性配置根日志器（级别 → 格式组 → 输出组） |
| `logging.debug(msg)` | `(str) -> void` | 以 DEBUG 级别记录到根日志器（自动捕获调用者位置） |
| `logging.info(msg)` | `(str) -> void` | 以 INFO 级别记录到根日志器（自动捕获调用者位置） |
| `logging.warning(msg)` | `(str) -> void` | 以 WARNING 级别记录到根日志器（自动捕获调用者位置） |
| `logging.error(msg)` | `(str) -> void` | 以 ERROR 级别记录到根日志器（自动捕获调用者位置） |
| `logging.critical(msg)` | `(str) -> void` | 以 CRITICAL 级别记录到根日志器（自动捕获调用者位置） |
| `logging.levelName(level)` | `(int) -> str` | `getLevelName` 的别名 |
| `logging.formatMessage(name, level, message)` | `(str, int, str) -> str` | 按默认格式生成 `"[name] LEVELNAME: message"` |
| `logging.shutdown()` | `() -> void` | 关闭所有已注册日志器的全部 handler 并释放资源（建议进程退出前调用） |
| `logging.lastResort` | `_Handler` 属性 | 默认的后备 StreamHandler 实例（logger 链上无任何 handler 挂载时使用） |

##### 工厂函数总览

所有工厂函数零参数返回未配置实例，需调 `.config()` 或 `.set()` 配置。`StreamHandler` 额外支持在构造时传入可选的 `stream`：

| 函数 | 返回类 | 说明 |
|------|-----------|------|
| `logging.Formatter()` | `_Formatter` | 格式化器 |
| `logging.StreamHandler(stream = void)` | `_StreamHandler` | 流处理器；`stream` 取 `"stdout"`/`"stderr"`（void/`""` → stderr）；`.config("stdout")` 可重配 |
| `logging.FileHandler()` | `_FileHandler` | 文件处理器 |
| `logging.NullHandler()` | `_NullHandler` | 丢弃处理器（测试用） |
| `logging.RotatingFileHandler()` | `_RotatingFileHandler` | 按大小循环 |
| `logging.TimedRotatingFileHandler()` | `_TimedRotatingFileHandler` | 按时间循环 |
| `logging.HTTPHandler()` | `_HTTPHandler` | HTTP POST 处理器 |
| `logging.SocketHandler()` | `_SocketHandler` | TCP socket 处理器 |

> 内部类命名约定：所有处理器与格式化器类以下划线 `_` 开头（如 `_StreamHandler`），表示内部实现类。下划线类/函数仅模块内可见，下划线成员仅类方法内可见；工厂函数返回的实例一律经 `.config()`/`.set()` 方法配置。

---

##### `logging.getLogger(name)`

签名：`(name: str) -> Logger`

参数：

| 参数 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `name` | str | 是 | 日志器名称；支持点号分层（`"a.b.c"`，自动创建父）；空字符串 `""` 返根日志器 |

返回值：`Logger` 对象（首次获取时创建，之后同名返同一实例）

异常：`TypeError`（参数类型不匹配）

用例：
```al
import logging

logger = logging.getLogger("app")
dbLogger = logging.getLogger("app.db")  # 自动创建父 "app" 与 "app.db"
rootLogger = logging.getLogger("")       # 根日志器
```

##### `logging.basicConfig(level, fmt, style, filename, filemode, stream)`

签名：`(level: int, fmt: str = void, style: str = "%", filename: str = void, filemode: str = "a", stream: str = void) -> void`

参数（位置参数或关键字参数；顺序按"必填 → 格式组 → 输出组"分组）：

| 位置 | 参数 | 类型 | 默认值 | 说明 |
|---|---|---|---|---|
| 1 | `level` | int | 必填 | 根日志器级别 |
| 2 | `fmt` | str | `void` | 格式字符串（void 用默认 `[name] LEVELNAME: message`） |
| 3 | `style` | str | `"%"` | 格式样式（`"%"`/`"{"`/`"$"`；仅 `fmt` 非 void 时生效） |
| 4 | `filename` | str | `void` | 文件路径（void → 控制台）；按 strftime 日期模式解释，见 `_FileHandler` |
| 5 | `filemode` | str | `"a"` | 文件模式（`"w"`/`"a"`；仅 `filename` 非 void 时生效） |
| 6 | `stream` | str | `void` | 控制台目标（`"stdout"`/`"stderr"`；void/`""` → stderr）；与 `filename` 互斥 |

行为：
- 获取根日志器（`getLogger("")`）
- 如 `level != void`，调用 `root.setLevel(level)`
- 总是 `clearHandlers()` 后添加一个新处理器：
  - `filename != void` → `FileHandler`，用 `(filename, filemode)` 配置
  - 否则 → `StreamHandler(stream)`
- 如 `fmt != void`，创建 `Formatter` 并 `.set(fmt, void, style)`，附加到 handler

异常：`TypeError`（参数类型不匹配）；`filename` 与 `stream` 同时给出时抛 `ValueError`（stream 是文件的替代，不能叠加）

用例：
```al
import logging

# 默认：控制台 handler 写 stderr
logging.basicConfig(logging.ERROR)

# 位置参数：级别 → 格式 → 输出
logging.basicConfig(logging.DEBUG, "%(levelname)s: %(message)s")
logging.basicConfig(logging.INFO, "%(message)s", "%", "/tmp/app.log", "a")
logging.basicConfig(logging.INFO, void, void, void, void, "stdout")

# 关键字形式
logging.basicConfig(level=logging.INFO, fmt="%(levelname)s: %(message)s", stream="stderr")
```

##### `logging.debug(msg)` / `info` / `warning` / `error` / `critical`

签名：`(msg: str) -> void`

行为：调用根日志器的对应级别方法；用 `sys.frame(1)` 捕获调用者位置

##### `logging.getLevelName(level)` / `addLevelName(level, name)`

签名：
- `logging.getLevelName(level: int) -> str` — 返级别名（`10` → `"DEBUG"`；未知返 `"Level N"`）
- `logging.addLevelName(level: int, name: str) -> void` — 注册/覆盖级别名

##### `logging.levelName(level)` / `formatMessage(name, level, message)`

签名：
- `logging.levelName(level: int) -> str` — `getLevelName` 别名
- `logging.formatMessage(name: str, level: int, message: str) -> str` — 返 `"[name] LEVELNAME: message"`

##### `logging.shutdown()`

签名：`() -> void`

行为：关闭所有已注册日志器的所有 handler（调 `.close()`），释放资源。建议在进程退出前调用。

##### `logging.lastResort`

类型：`_Handler` 属性

行为：默认 `StreamHandler`（stderr，WARNING 级）实例，仅在 logger 链上没有任何 handler 挂载时作为后备。判定规则：仅因级别过滤而未输出的 handler 仍算挂载，会抑制 `lastResort`。

---

##### Logger 对象方法

`logging.getLogger()` 返回的 Logger 对象：

属性：

| 属性 | 类型 | 默认值 | 说明 |
|---|---|---|---|
| `name` | str | — | 日志器名称 |
| `level` | int | `NOTSET` (0) | 当前级别 |
| `parent` | Logger \| void | `void` | 父日志器（非根日志器才有） |
| `propagate` | bool | `true` | 是否向父传播 |
| `disabled` | bool | `false` | 是否完全禁用 |

方法：

| 方法 | 签名 | 说明 |
|---|---|---|
| `setLevel(level)` | `(int\|str) -> void` | 设置级别（str 接受 `"DEBUG"` 等） |
| `getEffectiveLevel()` | `() -> int` | 沿父链找首个非 NOTSET；全 NOTSET 返 `WARNING` |
| `isEnabledFor(level)` | `(int) -> bool` | `disabled` true 时返 false；否则 `level >= getEffectiveLevel()` |
| `addHandler(handler)` | `(Handler) -> void` | 添加处理器 |
| `removeHandler(handler)` | `(Handler) -> void` | 移除处理器 |
| `clearHandlers()` | `() -> void` | 清空处理器列表 |
| `handlers()` | `() -> list` | 返处理器列表 |
| `log(level, msg, pathname, lineno, codeName)` | `(int, str[, str[, int[, str]]]) -> void` | 通用日志方法 |
| `debug(msg)` / `info` / `warning` / `error` / `critical` | `(str) -> void` | 级别快捷方法（自动捕获调用者位置） |
| `callHandlers(record)` | `(dict) -> void` | 遍历处理器；若 `propagate` 递归父 |
| `makeRecord(level, msg)` | `(int, str) -> dict` | 构造日志记录 dict |

##### Handler 基类方法

所有 handler 继承 `_Handler` 基类：

| 方法 | 签名 | 说明 |
|---|---|---|
| `setLevel(level)` | `(int\|str) -> void` | 设置处理器级别 |
| `setFormatter(formatter)` | `(Formatter) -> void` | 设置格式化器 |
| `format(record)` | `(dict) -> str` | 格式化记录；无 formatter 时用 `[name] LEVELNAME: message` |
| `handle(record)` | `(dict) -> void` | 级别检查后调 `emit()`；格式化抛错时每个 handler 只报告一次原因，并降级为内置默认形状（`[name] LEVELNAME: message`），不向调用方传播 |
| `emit(record)` | `(dict) -> void` | 抽象方法（基类 no-op；子类实现）。**不得向调用方抛异常**：文件/网络类 sink 失败时每个 handler 只报告一次原因，并继续把每条记录镜像到 stderr；用户自定义 handler 抛错由 logger 层捕获处理 |
| `close()` | `() -> void` | 释放资源（基类 no-op；FileHandler 等覆盖） |

##### Formatter 对象方法

| 方法 | 签名 | 说明 |
|---|---|---|
| `set(fmt, datefmt, style)` | `(str, str, str) -> this` | 设置格式、日期格式、样式；返 this 便于链式 |
| `usesTime()` | `() -> bool` | 格式串是否含 `%(asctime)`/`{asctime}`/`$asctime` |
| `format(record)` | `(dict) -> str` | 格式化记录 |

支持的样式与字段：

| 样式 | 值 | 占位符示例 |
|------|-----|---------|
| `%` 风格 | `"%"` | `%(name)s`/`%(levelname)s`/`%(message)s`/`%(asctime)s`/`%(funcName)s`/`%(pathname)s`/`%(filename)s`/`%(lineno)d`/`%(levelno)d` |
| `{` 风格 | `"{"` | `{name}`/`{levelname}`/`{message}`/`{asctime}`/`{funcName}`/`{pathname}`/`{filename}`/`{lineno}`/`{levelno}` |
| `$` 风格 | `"$"` | `$name`/`$levelname`/`$message`/`$asctime`/...（也支持 `${name}` 形式） |

日志记录字段：

| 字段 | 类型 | 来源 |
|---|---|---|
| `name` | str | 日志器名称 |
| `level` | int | 级别数值 |
| `levelname` | str | 级别名 |
| `message` | str | 用户消息 |
| `created` | float | `time.time()` 时间戳 |
| `asctime` | str | 格式化时间（`usesTime()` 触发填充） |
| `funcName` | str | `sys.frame(1)` codeName |
| `lineno` | int | `sys.frame(1)` 行号 |
| `pathname` | str | `sys.frame(1)` 源文件 |
| `filename` | str | pathname 的 basename |
| `formatted` | str | `handle()` 调 `format()` 后填充 |

##### 具体处理器

##### `_StreamHandler`

写到某个进程标准流：默认 stderr（stdout 是全屏 TUI 应用的渲染通道，未配置的日志器绝不落 stdout）。构造时用 `StreamHandler("stdout")`/`StreamHandler("stderr")` 选择目标，之后也可用 `config(...)` 重配。

`config(stream)` 仅接受 `void`、`""`、`"stdout"`、`"stderr"`；`void`/`""` 保持当前目标不变，非 str 参数抛 `TypeError`，其他字符串抛 `ValueError`。返回 `this` 支持链式。`config` 本身保持必填参数（类方法参数默认值不支持 `void` 字面量）。

```al
handler = logging.StreamHandler()          # stderr（默认）
handler = logging.StreamHandler("stdout")  # stdout
handler = logging.StreamHandler().config("stdout")  # 等价
handler.setLevel(logging.WARNING)
handler.setFormatter(logging.Formatter())
```

##### `_FileHandler`

输出到文件，懒加载（首次 `emit` 时调 `fs.open`）。

文件名日期模式：`config`/`basicConfig` 传入的 `filename` 一律按 strftime 模式解释（指令集见 §16.9 `time.strftime`，本地时区）：

- 活动文件名 = 模式展开到当前时刻的结果；不含指令的名字原样通过，行为与普通文件名完全一致
- 每次 `emit` 前重新展开并与活动名比较，不一致则关闭当前句柄、以新展开名重新打开（`filemode` 语义不变，追加模式下新文件自动创建）；切换是惰性的，由变更后的第一条日志触发，无定时器，期间无写入则不产生新文件
- 旧文件原样保留（如 `%Y%m%d` 模式下每天一个独立文件）
- 字面 `%` 须写为 `%%`；模式经 `time.strftime` 处理（缓冲动态扩容，无截断）

| 方法 | 签名 | 说明 |
|---|---|---|
| `config(filename, mode)` | `(str, str) -> void` | 配置文件名模式与模式打开方式（`"w"` 覆盖/`"a"` 追加） |
| `emit(record)` | `(dict) -> void` | 同步活动名（展开值变化则关旧开新）后写 `record.formatted + "\n"` |
| `close()` | `() -> void` | 关文件 |

##### `_NullHandler`

丢弃所有消息（测试/抑制输出用）。

##### `_RotatingFileHandler`

按文件大小循环。`filename` 同样支持日期模式：`doRollover` 对当前展开名做 `name.N` 链式重命名，rollover 后继续写入新展开的文件名。

| 方法 | 签名 | 说明 |
|---|---|---|
| `config(filename, mode, maxBytes, backupCount)` | `(str, str, int, int) -> void` | 配置 |
| `doRollover()` | `() -> void` | 触发循环：删除 `name.N`（如存在）；`name.i` → `name.(i+1)`（i=N-1 downto 1）；`name` → `name.1` |
| `emit(record)` | `(dict) -> void` | 先同步活动名（日期变化则重开），若 `currentSize >= maxBytes` 触发 rollover；写入并更新 `currentSize` |

`maxBytes=0` 表示不循环。

##### `_TimedRotatingFileHandler`

按时间间隔循环。`filename` 同样支持日期模式（`_FileHandler` 的同步语义同样生效）。

| 方法 | 签名 | 说明 |
|---|---|---|
| `config(filename, when, interval, backupCount, utc)` | `(str, str, int, int, bool) -> void` | 配置 |
| `doRollover()` | `() -> void` | 关闭当前文件；用 `time.strftime("%Y%m%d_%H%M%S", lastRollover)` 作后缀重命名；更新 `lastRollover` |

`when` 取值：`"s"`/`"m"`/`"h"`/`"d"`/`"w"`/`"midnight"`，对应 1/60/3600/86400/604800/86400 秒。

> 注意：`backupCount` 已声明但当前实现不删除旧备份；只重命名当前文件。

##### `_HTTPHandler`

通过 HTTP POST 发送日志。

| 方法 | 签名 | 说明 |
|---|---|---|
| `config(url, httpMethod)` | `(str, str) -> void` | 配置 URL 与方法 |
| `emit(record)` | `(dict) -> void` | `http.post(url, record.formatted, {"Content-Type": "text/plain"})` |

##### `_SocketHandler`

通过 TCP socket 发送。

| 方法 | 签名 | 说明 |
|---|---|---|
| `config(host, port)` | `(str, int) -> void` | 配置目标 |
| `emit(record)` | `(dict) -> void` | 每条消息建新连接：`tcpConnect` → `tcpSend` → `tcpClose` |

---

##### 日志器层级与传播

```al
import logging

parent = logging.getLogger("app")
child = logging.getLogger("app.db")
assert(child.parent == parent)

# 子日志器消息默认传播给父处理器
parent.addHandler(logging.StreamHandler())
child.warning("会被 child 与 parent 的处理器同时处理")

# 禁用传播
child.propagate = false
child.info("不会传播到父")

# 完全禁用
child.disabled = true
child.warning("不会输出")
```

##### 生效级别计算

```al
import logging

logger = logging.getLogger("myapp")
assert(logger.level == logging.NOTSET)
assert(logger.getEffectiveLevel() == logging.WARNING)  # 默认

parent = logging.getLogger("myapp")
parent.setLevel(logging.ERROR)
child = logging.getLogger("myapp.db")
assert(child.getEffectiveLevel() == logging.ERROR)  # 继承父
```

##### 日志记录流程

调用 `log(level, msg)` 时：
1. 如 `disabled == true`，直接返回
2. `isEnabledFor(level)` 检查（false 则返回）
3. `makeRecord(level, msg)` 构造记录 dict
4. `callHandlers(record)` 遍历处理器；若 `propagate` 递归父

##### 完整示例

```al
import logging
import fs

# 配置根日志器
logging.basicConfig(logging.DEBUG, "%(levelname)s: %(message)s")
logging.info("应用启动")

# 创建子日志器
dbLogger = logging.getLogger("app.db")
dbLogger.setLevel(logging.WARNING)

# 添加文件处理器
fh = logging.FileHandler()
fh.config("/tmp/app.log", "a")
fmt = logging.Formatter()
fmt.set("%(asctime)s %(levelname)s %(name)s: %(message)s", void, "%")
fh.setFormatter(fmt)
dbLogger.addHandler(fh)

dbLogger.warning("数据库连接超时")
dbLogger.error("数据库查询失败")

# 清理
dbLogger.removeHandler(fh)
fh.close()

# 进程退出前
logging.shutdown()
```

---

**第四部分 · 工具与运行时**

---

## 17. 内存与泄漏治理

ALang 的内存管理在生产环境中仅以引用计数（pure RC）作为回收路径：每个堆对象的引用计数都被精确维护，计数归零即刻析构释放。环收集器（cycle/full）只作为可选的诊断与取证手段提供，不属于生产依赖。本章定义内存语义、打破引用环的机制、`gc` 模块的观测与治理接口、泄漏检测契约以及调试方法论。

### 17.1 内存模型

#### 17.1.1 纯 RC 语义

每个堆对象（Object/List/Dict/Set/String/Bytes/HeapFrame/ExceptionInfo/Iterator）都持有一个引用计数。强引用的建立与断开一一对应：赋值、实参传递、向容器写入元素时各持有一个强引用；槽位被覆盖、作用域退出、容器收缩时各释放一个强引用。

引用计数归零时对象立即析构：先执行 `__finalize`（若已定义），再级联释放子对象。对象的销毁时机是确定的、即时的，与 GC 轮次无关。

处于环中的对象（互相引用且不再被外部持有）计数永远不会归零，纯 RC 不回收环。打破引用环的手段见 17.2；自动环回收仅在 `AL_GC_MODE=cycle|full` 诊断模式下启用。

弱引用（`weak` 属性、WeakRef、弱容器）不持有强引用，见 17.2.1/17.2.2。

守卫：`tests/SPEC/17_memory_governance/1_pure_rc/`。

#### 17.1.2 生命周期与终结器

对象可以定义 `__finalize` 方法，析构时自动调用（至多一次），用于归还原生资源（句柄、socket、临时文件）。实现注记：当前生效的是 attrs 注册的 `__finalize`（原生句柄对象的注册形态），类方法形式的 finalizer 尚未接入（镜像 RED 在案：`tests/SPEC/17_memory_governance/2_lifecycle_finalize/`）。

终结器内部不得复活对象或制造新的环依赖；终结器抛出的异常会被忽略并记录诊断（终结器上下文中的异常无法被用户代码捕获）。

进程正常退出时（`~VM`）先清空根集，执行完延迟释放队列，再整体释放剩余堆；`exit()` 与 panic 路径走紧急释放（跳过终结器的顺序保证，见 §22 实现注记）。

守卫：`tests/SPEC/17_memory_governance/2_lifecycle_finalize/`。

#### 17.1.3 所有权树

容器与其元素、对象与其属性构成一棵所有权树：父节点持有子节点的强引用。树之外的引用（父→子关系之外的边，如闭包捕获、协程持有、原生注册表）同样持有真实的强引用，由根枚举（`gc_root_walk`）完整覆盖。

list/dict/set 的内部存储作为内嵌数据依附在父对象上（持有真实强引用），父对象销毁时随之释放。

每个对象的 rc 必须等于所有可枚举持有来源的强引用边数之和，`gc.rcAudit()`（17.5.3）以此作为不变量。

守卫：`tests/SPEC/17_memory_governance/3_ownership_tree/`。

### 17.2 断环机制

#### 17.2.1 weak 属性

见 §7.1.2（weak 属性语义）：`weak` 属性槽不持有强引用，目标死亡后读取返回 void。适用于父→子方向的非所有权边（观察者、缓存、回指）。

#### 17.2.2 weakref 与弱容器

见 §15.5（WeakRef/WeakDict/WeakSet/WeakKeyDict）：注册表双向持有裸指针、不占用引用计数；upgrade 在目标存活时于 shard 锁下补加 1 个强引用。

#### 17.2.3 显式断环

`gc.collect("cycle")`（17.3.1）是语句级同步的环回收入口：调用后迭代至收敛，完成环回收（rc 模式经根标记种子走试探删除 trial-deletion，任意模式下均可回收环）。用户也可以用 weak 边或显式置 `void` 手工打破引用环。

守卫：`tests/SPEC/17_memory_governance/4_explicit_break/`。

#### 17.2.4 GUI/编辑器所有权模式

长生命周期宿主（GUI/编辑器）的所有权约定：

- 树根在宿主，叶子在脚本：窗口/文档树由宿主持有，脚本回调只持弱边或借用句柄（通过 `retain-object`/`pin-arg` 站点约定，见 `gc.stats()` 的 native 部分）。
- 回调注销必须对称：注册监听时持强引用的 API 必须提供对称的注销接口；否则应改用 WeakRef 建立监听边。
- 跨语言边界的引用记账：LangSlot 交出的对象由原生侧持有真实的强引用，消费完必须调用 `ConsumeLangSlotGCRef` 释放；此类泄漏由退出 canary 报告的 `native-held` 站点定位（17.4.1）。

守卫：`tests/SPEC/17_memory_governance/5_host_ownership/`。

### 17.3 gc 模块

`import gc` 绑定 VM 内建原生模块（无文件系统探测，`sys.modules` 可见）。

#### 17.3.1 collect

- `gc.collect(mode = "cycle")`：语句级同步的显式回收。`mode` 取 `"cycle"` 或 `"full"`；非法值抛 TypeError；no-collector 构建直接拒绝。
- 收敛语义：单次调用内部最多循环 8 轮，freed 计数、候选队列、延迟释放队列与 verdict 待处理量全部归零才算收敛；超出则记 `truncated`（仍保证不丢工作，最终由 teardown 阶段回收）。
- 语句级同步：调用线程处于 native 帧内（GcGuard 活跃）时，请求延迟到下一个无守卫的 cadence 窗口执行；到达后逐轮参与回收直至终态。
- 返回 void；结果经 `gc.stats()["lastCollect"]` 观测，共四态：`completed | truncated | deferred | refused`。
- 请求合并：与进行中的自动回收轮交叠时合并（显式请求优先，不做 pacing）；合并窗口内后续 collect 调用的 `lastCollect` 可以合法读到 `deferred` 或 `none`，直至合并轮到达终态。

守卫：`tests/SPEC/17_memory_governance/6_collect/`。

#### 17.3.2 stats / liveCount / mode

- `gc.stats()`：返回单次快照的字典，包含 9 个类型桶（object/list/dict/set/string/bytes/heapFrame/exceptionInfo/iterator）、`other`、`live`（等于各桶之和）、`slabPages`、`mallocLive`，以及簿记统计字段（`internPoolSize`/`abandonedNewborns`/`pendingDataReleases`）、`mode` 与 `lastCollect`（含 `state/kind/rounds/freed/durationMs`）。
- `gc.liveCount(cls?)`：无参调用返回总存活数；传入 `"object"` 等类型名返回对应类型桶计数；传入用户类名返回该类实例的存活数（类定义时分配稠密计数 id）；未知名称抛 TypeError。
- `gc.mode()`：进程选择器（`rc|cycle|full`，`AL_GC_MODE`，见 §19.2）。

守卫：`tests/SPEC/17_memory_governance/7_stats_surface/`。

#### 17.3.3 audit / findCycles / retainers

两步协议（诊断轮在屏障静止窗口运行，调用线程处于 native 帧内时不能中途加入）：发起调用返回 void，轮次在下一语句级窗口执行，随后用 `gc.result()` 取报告（未就绪返回 void，继续轮询）。

- `gc.audit()`：不可达滞留对象普查，返回 unmarked 且 rc>0 的对象直方图（`total` 加 `byType`）。
- `gc.findCycles()`：只读返回试探删除的判定结果，按环岛分组（`islandCount` 加 `islands[].byType`）；v1 的分组为 dead-set 而非 SCC。
- `gc.retainers(obj)`：反查持有者，返回 `refcount`、`expectedIn` 与 `holders[]`（按 frame/heap/native/upvalue/argument 分类）。
- `gc.auditObject(obj)`：单对象的引用记账核对（期望入边口径与 retainers 相同）。
- 单飞纪律：已有 pending 或未读取的报告时，再次发起会抛错。

守卫：`tests/SPEC/17_memory_governance/8_diagnostics/`。

#### 17.3.4 snapshot / diff / auditObject / rcAudit

- `gc.snapshot()`：全堆直方图档案（最多 8 个），返回 `id`。
- `gc.diff(id)`：与档案做差分（`total` 加 `byType`）；未知 id 报错。
- `gc.rcAudit()`：全堆 rc 记账审计，对每个非 interned、非命名空间对象核对 rc 与可枚举的强引用（根槽、堆子边、收集器 pin 三类来源）。报告键包括 `audited`/`unaccounted`/`corrupt`/`edges`（记账总量）、`unaccountedByType`/`corruptByType`（按类型的直方图）、`unaccountedSamples`/`corruptSamples`（最多 8 个样本，含 `type`/`rc`/`expected`/`flags`（sweepGrace 位，pin 仲裁状态）与 `holders`（反查持有者））。`unaccounted`（rc 大于期望）说明存在不可枚举的 C++ 持有；`corrupt`（rc 小于期望）说明记账损坏，是硬不变量，必须为 0。
- `gc.result()`：取上一次诊断轮的报告（两步协议的取件口）。

守卫：`tests/SPEC/17_memory_governance/9_rc_audit/`。

### 17.4 泄漏检测

#### 17.4.1 canary 契约

`AL_GC_LEAKCANARY=1`（或嵌入器开关，17.4.2）在正常完成路径（`VM::Run`
跑完返回，`~VM` 释放堆）对残余堆做普查：

- 普查时机在延迟释放排空之后、注册表作废之前，此时残余堆就是精确的泄漏集合。
- 分类为 by-design 保留（interned 字符串、模块命名空间及其可达闭包、原生持有集合）与泄漏两类；泄漏内部按强边连通分量分组，区分纯环岛与悬空根分量（rc 超出内部边的成员说明存在不可枚举的 C++ 持有），悬空样本附带反查的持有者与创建站点信息（与 `AL_GC_SITES` 交叉）。
- 非泄漏的记账桶：`candidatePinned` 与 `birthPinned`（收集器自有的 pin 已计入 rc，报告中单列），非零不代表泄漏；`abandonedNewborns` 是聚合注记（被弃的新生儿没有逐对象旗标，呈悬空单例形态，以该计数为界）。
- 报告：`<dump dir>/alang_gc_leakcanary.log`（追加式），格式冻结（头部含版本字段 v1）；`SystemExit`/panic/紧急释放路径不触发。
- 指纹门：`tests/gc/baselines/canary_fingerprint.txt` 对固定负载的稳定字段逐行 diff（CI 门槛：格式漂移、回收回归或滞留变化都会变红）。

守卫：`tests/SPEC/17_memory_governance/10_canary/`。

#### 17.4.2 嵌入器开关与环境

- env `AL_GC_LEAKCANARY=1`（`0`/空 = 关；生产默认关）。
- 嵌入器 API（C++，见 §22）：`VM::SetGcLeakCanary(bool)` 启用；
  `VM::SetGcLeakCanaryReportPath(path)` 覆盖报告文件路径（空 = dump dir
  缺省）。Run 前调用。
- 无 ALang 层开关（脚本不可开启/关闭泄漏普查）。

守卫：`tests/SPEC/17_memory_governance/10_canary/`（重 UT
`tests/ut/gc_canary_api/` 覆盖纯 API 门）。

### 17.5 GC 调试

#### 17.5.1 三模式行为

| 模式 | 选择 | 职责 |
|---|---|---|
| `rc`（生产默认） | `AL_GC_MODE` 未设置 | 纯 RC；无环回收；显式 collect 走根标记种子 |
| `cycle` | `AL_GC_MODE=cycle` | RC 主路径 + 候选环收集（trial-deletion） |
| `full` | `AL_GC_MODE=full` | 取证 mark-sweep（grace 阶梯 + holder-island verdict；mem_suite 的 oracle） |

- 未知的 `AL_GC_MODE` 值在启动时立即 abort（fail-fast，并在消息中指出该变量）。
- `ALANG_NO_COLLECTORS` 编译开关剥离收集器（编译期门禁）；该构建下 `gc.collect` 直接拒绝，flag 构建产物上请求 cycle/full 会 abort。
- 显式 collect 的回收语义按模式区分：rc 模式做确定性回收（并对 freed 记账做断言）；cycle/full 模式下被候选钉住的环岛对根标记轮采用存活偏向，归入自动机制（17.5.4）。

守卫：`tests/gc/test_gc_module_mode_matrix.al`（三模式差分矩阵）。

#### 17.5.2 诊断开关域

| 开关 | 域 | 用途 |
|---|---|---|
| `AL_GC_STATS` | 轮次采样 | 逗号 token：`1`（采样）/`report`/`preserve`/`strict`（岛即 abort）/`fanout`/`census`/`sweep`/`nocensus`/`ins-check`；未知 token abort |
| `AL_GC_WATCH` | 逐轮类增量 | `A,B` 类名列表（冷路解析），每轮打印 `[GCWATCH] class=X delta=+N live=M`（仅非零增量） |
| `AL_GC_GROWTH_ALARM` | 稳态增长报警 | `on|1|true`（默认关）：10 轮滑动窗内逐轮单调非降且净增 ≥100 的类一次性 `[GCGROWTH]` 警告 |
| `AL_GC_SITES` | 分配点追踪 | `full`（每分配记录）/`sample`（1/N，`AL_GC_SITES_N` 缺省 256）/`off`（生产默认，零记录）；ALang 站点=(codeIndex,pc)，报告解析为源码行 |
| `AL_GC_LEAKCANARY` | 退出普查 | 17.4.1 |
| `AL_REF_REC` / `AL_REF_BALANCE_REPORT` | 引用记账 | 记账环 + 余额报告（`AL_REF_BALANCE_COLD=1` 含冷节点 + 全操作史） |
| `AL_GC_STATS=1` 的 `[GCROUND]`/`[GCSTATS]` | 轮次取证 | 17.5.1 的轮形态/判决计数 |

守卫：`tests/gc/test_gc_module_growth_alarm.al`、`tests/gc/test_gc_module_alloc_sites.al`。

#### 17.5.3 RC 记账审计

`gc.rcAudit()` 的判定口径见 17.3.4：rc 等于可枚举强引用之和即为账目平衡。设计上不追求完备：遗漏面（unaccounted）是信号而非断言，`corrupt`（rc 低于可枚举期望）是硬不变量，任何模式下都必须为 0。CI 门槛为 `tests/gc/test_gc_module_rc_audit.al` 的严格轮（rc 默认轮），每次提交强制执行。

守卫：`tests/gc/test_gc_module_rc_audit.al`。

#### 17.5.4 症状速查表

| 症状 | 首选工具 | 判读 |
|---|---|---|
| live 爬升、GCPAGES 平坦 | `gc.audit` / `gc.rcAudit` | 真实对象滞留：unaccounted 样本可定位持有者 |
| live 平坦、GCPAGES 爬升 | `[SLABTREND]`/`[GCPAGES]` | 分配器驻留（碎片/延迟释放），非对象泄漏 |
| 短进程 PASS 盲区 | mem_suite 末态 live 上限 | 短 span 用 [GCSTATS] 末态判（17.4.1 指纹门同源） |
| full 轮不收敛 | `[GCROUND]` ambig/kept | Ambiguous 永续 = 持有面泄漏（#281 族签名） |
| 退出泄漏报告非零 | canary + `AL_GC_SITES=full` | island 即环；danglingRoots 即悬空强引用（附持有者反查） |

（速查表为方法论指引，不做镜像断言。）

## 18. CLI 与运行方式


ALang 解释器 `al`（`output/bin/al`）支持以下命令行选项：

### 18.1 调用语法

```bash
al [解释器选项] script.al [脚本选项...]
al [解释器选项] --code "代码字符串" [脚本选项...]
al --version
```

`--` 分隔符将解释器选项与脚本选项分开。分隔符后的所有参数通过 `sys.argv` 和 `sys.opts` 暴露给 ALang 程序（见 §16.14）。

### 18.2 完整选项表

| 短选项 | 长选项 | 取值 | 默认 | 说明 |
|--------|--------|------|------|------|
| `-v` | `--verbose` | — | 关 | 等同 `-l -p -c`（打印 token + AST + 字节码） |
| `-s` | `--silent` | — | 关 | 不打印编译输出（`-v` 的反义） |
| `-l` | `--lex` | — | 关 | 打印词法分析 token |
| `-p` | `--parse` | — | 关 | 打印语法分析 AST |
| `-c` | `--compile` | — | 关 | 打印编译器字节码 |
| `-t` | `--timing` | — | 关 | 打印各阶段耗时（lexer/parser/compiler/VM） |
| `-r` | `--run[=disable]` | `=disable`/`=0` | 启用 | 解释执行代码。`--run=disable` 跳过执行 |
| — | `--interpret` | — | — | `--run` 的别名 |
| `-o` | `--output <FILE>` | 文件路径 | — | 输出字节码到文件 **[待实现]** |
| — | `--code <CODE>` | 代码字符串 | — | 执行代码字符串（位置参数含 `.al` 子串（覆盖 `.al`/`.alc`/`.alb` 结尾）即按脚本文件处理，否则按代码字符串执行） |
| `-b` | `--bytecode-cache[=disable]` | `=disable`/`=0` | 启用 | 模块字节码缓存 |
| `-f` | `--from-cache` | — | 关 | 从 `.alc` 缓存运行（无需源文件） |
| `-j` | `--jit[=disable]` | `=disable`/`=0` | 启用 | JIT 编译（见 §21.6） |
| — | `--jit-dump` | — | 关 | 将 JIT 编译的机器码（hex 字节）+ IR 输出到 stderr |
| `-B` | `--bundle` | — | 关 | 创建 `.alb` bundle 目录（自动禁用解释执行） |
| — | `--bundle-output <DIR>` | 目录路径 | — | bundle 输出目录（与 `--bundle` 配合） |
| — | `--pack` | — | 关 | 创建自解压单文件可执行程序（自动禁用解释执行，见 §18.5） |
| — | `--pack-lib <FILE>` | 文件路径 | — | 额外复制进 payload 根目录的文件（可重复，与 `--pack` 配合） |
| — | `--app-tag <TAG>` | 字符串 | — | 写入 trailer 的应用标签（默认取 `-o` 文件名；标识应用而非版本，`--uninstall` 按 `<TAG>-*` 清扫缓存） |
| — | `--app-version <VER>` | 字符串 | — | 写入 trailer 的版本串，运行时经 `AL_APP_VERSION` 注入内嵌程序（≤16 字节） |
| — | `--permission` | — | — | 启用能力门控：fs/net/env/spawn 默认拒绝（见 §20.2/§20.3） |
| — | `--permission-audit` | — | — | 审计模式：违规只记 stderr 事件行不拒绝（见 §20.8） |
| `-A` | `--allow-all` | — | — | 授予全部能力（逃生阀；不覆盖拒绝清单与 `--no-*` 无条件拒绝选项） |
| — | `--allow-fs <PATH>` | 路径 | — | 允许 PATH 下的文件系统读+写访问（可重复；不带 PATH 表示整个文件系统，写作 `--allow-fs=`——带值选项会把紧随其后的脚本文件名当作自己的参数） |
| — | `--allow-fs-read <PATH>` | 路径 | — | 允许 PATH 下的文件系统读访问（可重复；`--allow-fs-read=` 表示整个文件系统可读） |
| — | `--allow-fs-write <PATH>` | 路径 | — | 允许 PATH 下的文件系统写访问（可重复；`--allow-fs-write=` 表示整个文件系统可写） |
| — | `--deny-fs <PATH>` | 路径 | — | 拒绝 PATH 下的文件系统访问，读写双向（可重复；优先于任何 fs 授予与 `-A`） |
| — | `--no-fs-read` | — | — | 无条件拒绝全部文件系统读取（优先于任何 fs 授予与 `-A`；非门控运行同样生效） |
| — | `--no-fs-write` | — | — | 无条件拒绝全部文件系统写入（优先于任何 fs 授予与 `-A`；非门控运行同样生效） |
| — | `--allow-net <HOST>` | 主机 | — | 允许到 HOST 的连接+监听，支持 `.suffix` 后缀匹配（可重复；`--allow-net=` 表示所有主机） |
| — | `--allow-net-connect <HOST>` | 主机 | — | 允许到 HOST 的连接（可重复；`--allow-net-connect=` 表示所有主机） |
| — | `--allow-net-listen <HOST>` | 主机 | — | 允许在 HOST 上监听（可重复；`--allow-net-listen=` 表示所有主机） |
| — | `--deny-net <HOST>` | 主机 | — | 拒绝到 HOST 的网络访问，连接+监听双向（可重复；优先于任何 net 授予与 `-A`） |
| — | `--no-net-connect` | — | — | 无条件拒绝全部网络连接（优先于任何 net 授予与 `-A`；非门控运行同样生效） |
| — | `--no-net-listen` | — | — | 无条件拒绝全部网络监听（优先于任何 net 授予与 `-A`；非门控运行同样生效） |
| — | `--allow-env <VAR>` | 变量名 | — | 允许环境变量 VAR 的读+写（可重复；`--allow-env=` 表示全部变量） |
| — | `--allow-env-read <VAR>` | 变量名 | — | 允许读取环境变量 VAR（可重复；`--allow-env-read=` 表示全部变量可读） |
| — | `--allow-env-write <VAR>` | 变量名 | — | 允许写入环境变量 VAR（可重复；`--allow-env-write=` 表示全部变量可写） |
| — | `--deny-env <VAR>` | 变量名 | — | 拒绝环境变量 VAR，读写双向（可重复；优先于任何 env 授予与 `-A`） |
| — | `--no-env-read` | — | — | 无条件拒绝全部环境变量读取（优先于任何 env 授予与 `-A`；非门控运行同样生效） |
| — | `--no-env-write` | — | — | 无条件拒绝全部环境变量写入（优先于任何 env 授予与 `-A`；非门控运行同样生效） |
| — | `--allow-run` | — | — | 允许派生子进程（`os.system/popen/spawn`、`pty.spawn`、`os.kill`） |
| — | `--no-run` | — | — | 无条件拒绝子进程派生（优先于 `--allow-run` 与 `-A`） |
| — | `--allow-native <MOD>` | 模块名 | — | 允许装载原生模块 MOD（可重复；`--allow-native=` = 全部；默认门控模式下导入即允许，函数级门生效） |
| — | `--deny-native <MOD>` | 模块名 | — | 拒绝装载原生模块 MOD（可重复；优先于白名单与 `-A`） |
| — | `--no-native` | — | — | 禁止装载任何原生模块（含标准库原生模块） |
| — | `--allow-eval` | — | — | 门控模式下允许 `eval`/`exec` |
| — | `--no-eval` | — | — | 无条件拒绝 `eval`/`exec`/`debug.printExpr`，并附带 solo 门（资源门保持开放，见 §20.4）；优先于 `--allow-eval` 与 `-A` |
| — | `--allow-signal` | — | — | 门控模式下允许非保护信号的 re-arm/wait（保护信号表仍拒绝，见 §20.5） |
| — | `--no-signal` | — | — | 无条件拒绝 `signal.enableSignals/waitSignal`（优先于 `--allow-signal` 与 `-A`） |
| — | `--allow-exit-handler` | — | — | 门控模式下允许 `registerExitHandler`（门控默认拒绝） |
| — | `--no-exit-handler` | — | — | 无条件拒绝 `registerExitHandler`（优先于 `--allow-exit-handler` 与 `-A`） |
| — | `--allow-terminal` | — | — | 门控模式下允许终端 raw-mode 操作（`setRawMode/feedInput/readRaw`） |
| — | `--no-terminal` | — | — | 无条件拒绝终端 raw-mode 操作（优先于 `--allow-terminal` 与 `-A`） |
| — | `--allow-gc-collect` | — | — | 门控模式下允许 `gc.collect` |
| — | `--no-gc-collect` | — | — | 无条件拒绝 `gc.collect`（优先于 `--allow-gc-collect` 与 `-A`） |
| — | `--timeout-ms <MS>` | 整数 | 0 | 墙钟总预算毫秒数（0 = 不限）；软语义默认，见 §20.7 |
| — | `--timeout-hard` | — | — | 与 `--timeout-ms` 同用：超限走看门狗终态（dump + abort）而非可捕获异常 |
| — | `--stdout-diagnostics` | — | — | 过渡期兼容阀：诊断（错误/警告/未捕获报告）改道 stdout；默认 stderr（见 §8.2.1） |
| — | `--max-heap <BYTES>` | 字节 | 0 | GC 堆占用量上限（软预算错误，每次运行交付一次；见 §20.7.1） |
| — | `--max-output-bytes <BYTES>` | 字节 | 0 | fd 1 输出量上限（stderr 不计入；见 §20.7.1） |
| — | `--max-fs-bytes <BYTES>` | 字节 | 0 | 单次 fs 写大小上限（先于副作用拒绝；见 §20.7.1） |
| — | `--max-coroutines <N>` | 整数 | 0 | 活协程数量上限（spawn 站点抛错；见 §20.7.1） |
| — | `--capability-scan <script>` | 文件 | — | 静态能力预扫描：输出 JSON 能力清单，不执行脚本（见 §20.10） |
| — | `run [--json] [管控选项] <script> [args...]` | — | — | 子命令：恢复式前端诊断（带错误码）+ 子解释器执行；`--json` 输出结构化 envelope（ok/exitCode/diagnostics/stdout/stderr/durationMs/events，事件为子进程 stderr 的能力审计行解析，见 §20.8）；不带 `--json` 时原样转发执行 |
| — | `--install` | — | — | 以应用标签将本可执行文件复制到用户本地可执行目录（见 §18.5） |
| — | `--uninstall` | — | — | 按安装名移除已安装副本并清理本应用解压缓存（配置文件保留，见 §18.5） |
| `-V` | `--version` | — | — | 显示版本信息并退出 |

### 18.3 代码执行模式

文件模式（默认）：`al script.al` — 从 `.al` 源文件执行。

代码字符串模式：`al --code "1+2"` 或 `al "1+2"`（自动检测：位置参数包含 `.al` 子串即视为脚本文件路径，否则视为代码字符串；子串匹配意味着 `x.cal` 也会按文件处理，注意命名）。

缓存模式：`al -f module.alc` — 从预编译的 `.alc` 字节码缓存运行，无需源文件。

Bundle 模式：`al -B -o bundle script.al` — 创建 `.alb` bundle 目录，包含编译后的字节码和依赖。`al bundle/` — 从 bundle 目录运行。

打包模式：`al --pack [-o APP] script.al` — 创建自解压单文件可执行程序（见 §18.5）。

### 18.4 脚本参数传递

`--` 分隔符后的参数传递给脚本，通过 `sys.argv`（原始列表）和 `sys.opts`（命名选项字典）访问：

```bash
al script.al --name Alice --count 3 pos_arg
# sys.argv = ["script.al", "--name", "Alice", "--count", "3", "pos_arg"]
# sys.opts  = {"name": "Alice", "count": "3"}  # pos_arg 不在 opts 中
```

解析规则（见 §16.14）：`--key value` → 字符串值（仅当下一个参数不以 `-` 开头，否则按布尔标志处理，如 `--key -5` → `{key: true}`）；`--key=value` → 字符串值；`--flag` → `true`（布尔）；`--` → 被消费；单短横线 `-x` 不被解析为 opts。

打包程序（§18.5）的实参面不经过解释器选项解析：保留动作之外的全部参数按上述规则进入 `sys.argv` / `sys.opts`，`--` 不做分隔。

### 18.5 自解压单文件应用程序

`al --pack` 将入口程序及其完整运行时闭包打包为单个可执行文件，目标机器无需安装 ALang 即可运行。

打包命令：

```bash
al --pack -o dist/tide main.al     # 输出 dist/tide(.exe)，应用标签取自 -o 的文件名
al --pack main.al                  # 默认输出为当前目录下 <入口文件名去扩展名>
al --pack --pack-lib data.bin main.al   # 额外文件复制进 payload 根目录（按文件名）
```

镜像格式：`[解释器二进制][ALPA payload][ALANGSFX trailer]`。trailer 固定 96 字节，含魔数、payload 偏移/长度、payload SHA-256、应用标签（≤16 字节）。

payload 内容（ALPA 格式，扁平文件名条目）：

- 编译后的 bundle：`main.alc`、各导入模块 `.alc`（按模块名层级）、`manifest.alb`；
- 外部预编译 stdlib 模块（如 `logging.alc`）及其传递依赖；
- 导入树可达的原生模块库（如 `fs.dll`/`libfs.so`）；
- 原生库的非系统动态库依赖闭包（Windows 用 dumpbin、macOS 用 otool、Linux 用 ldd 逐层收集；系统内置库不打包，VC 运行库打包）。

运行：直接执行打包后的文件。打包程序的实参面 = 保留终结动作之外的全部参数：除 `--install` / `--uninstall` / `--version` 三个互斥的终结动作外，其余参数按原顺序逐字传入内嵌程序（进入 `sys.argv`，并按 §18.4 规则解析出 `sys.opts`）。解释器自身的选项在打包态不存在：运行时调试选项属于源码态，产物不暴露；`--` 无特殊含义，与其他参数一样透传。

```bash
./tide                             # 运行内嵌程序
./tide one two                     # sys.argv 含 ["one", "two"]
./tide --key value ~/dir           # "--key value" 解析进 sys.opts，位置参数照传
./tide --version                   # 打印 "<应用标签> <版本>" 并退出
```

部署形态声明（`AL_APP_TAG` / `AL_APP_VERSION` / `AL_APP_DIR`）：运行内嵌程序前，运行器将 trailer 中的应用标签与应用版本分别注入环境变量 `AL_APP_TAG` 与 `AL_APP_VERSION`（均覆盖继承值），供内嵌程序感知单文件部署形态与其发布版本（如仅在打包态展示 `--install`/`--uninstall` 提示、About 展示版本号）；同时注入 `AL_APP_DIR` = 提取根目录，内嵌程序可据此读取随 payload 分发的文件（如经 `--pack-lib` 放入的构建信息）；未打包的解释器不注入这三个变量，应用可自行回退显示开发态标识。版本串写入 trailer 原 reserved 区（NUL 填充，≤16 字节；旧产物该区全零，解析为空版本，双向兼容）。运行器不提供其他打包态查询接口，部署形态信息一律经此通道传递，不进入语言运行时。

提取缓存：首次运行将 payload 解压到内容寻址目录（应用标签 + payload SHA-256 前 16 位十六进制），解压完成后写入 `.complete` 标记；后续运行校验一致后直接复用。缓存根目录：

| 平台 | 默认缓存根 |
|------|-----------|
| Windows | `%LOCALAPPDATA%\alang-sfx` |
| macOS | `~/Library/Caches/alang-sfx` |
| Linux | `${XDG_CACHE_HOME:-~/.cache}/alang-sfx` |

环境变量 `AL_SFX_CACHE_DIR` 覆盖缓存根目录。payload 校验失败（SHA-256 不匹配、标记缺失）时重新解压；解压目录以原子方式重建，损坏不会残留半成品目录。POSIX 上新建的缓存根与解压目录为属主私有（0700）；缓存命中额外校验目录属主为当前用户且不开放组/他人写权限，否则视为无效并重新解压，共享缓存根中他人预置的目录不会被执行。

与 bundle 的关系：`--pack` 内部先构建 bundle 目录（与 `-B` 相同），随后连同解释器与运行时闭包一并打入 payload；运行打包文件等价于从提取根目录执行 `al bundle/`。

安装与卸载（stub 生命周期）：打包出的单文件程序自带 `--install` / `--uninstall` / `--version` 三个终结动作，三者互斥，且不能与其他任何参数同时给出；它们不运行内嵌程序、不创建 bundle。

```bash
./tide --install
./tide --uninstall
```

- `--install` 把运行中的可执行文件复制到用户本地可执行目录并覆盖已有副本（幂等，重复安装提示 already installed）：POSIX 为 `~/.local/bin`（自动创建；宿主无 `HOME` 时报错退出），Windows 为 `%LOCALAPPDATA%\Programs`（回退 `%USERPROFILE%\AppData\Local\Programs`）。安装名 = 应用标签（`--app-tag`，版本无关的稳定命令名：版本产物升级覆盖同名副本，命令不随版本变化；Windows 上按平台可执行惯例为标签追加 `.exe`，命令输入不带后缀）。未打包二进制与 trailer 无标签的旧产物回退为可执行文件自身文件名。PATH 永不自动改写：目录不在 PATH 中时仅打印提示与目录路径。安装成功即晋升本 payload（清退语义见下方不变量 3）。
- `--uninstall` 移除已安装副本（安装名解析与 `--install` 相同，故从任一同标签副本（包括下载的原产物）发起都会定位到同一安装副本）；若进程正运行于该副本（Windows 下文件被占用），改为打印精确的手动删除命令（`del "<path>"`）而不尝试删除；POSIX 允许删除运行中镜像（磁盘条目消失，进程继续持有映射直至退出），此情形会附加说明。同时清理本应用在解压缓存根下的全部条目（所有形如 `<应用标签>-<哈希>` 的目录），已打包（含有效 ALANGSFX trailer）才执行该清理，否则仅提示。用户配置目录（POSIX `~/.config/<应用标签>`）永不删除：卸载后打印其路径由用户自行处置。从未安装、未打包等情形均为幂等操作，成功退出码为 0。

三种使用形态与存储位置的关系：打包程序有三类使用形态：直接运行（自解压）、`--install` 安装、`--uninstall` 卸载；三者作用于四个互不重叠的存储位置，行为由下列不变量完整定义：

| 存储位置 | 写入者 | 说明 |
|---|---|---|
| 分发产物本体 | 用户下载所得 | 三个动作都只读它 |
| 安装副本（用户本地可执行目录下 `<安装名>`） | 仅 `--install`（覆盖复制） | 仅 `--uninstall` 删除 |
| 解压缓存 `<缓存根>/<标签>-<payload SHA 前 16 位>` | 任一副本首次运行时按需创建 | 内容寻址：同 payload 的所有副本（安装副本 + 同版产物）共用一条目；不同版本各占条目并存 |
| 用户配置目录 | 应用自身 | 三个动作都不写；仅卸载时打印路径 |

1. 无隐式升级：直接运行任何产物只创建/复用自己 payload 的缓存条目，永不改写安装副本，已安装副本只随显式 `--install` 变化（last-install-wins，允许降级重装）。
2. 版本共存：不同版本的缓存条目按 payload 内容寻址天然并存、互不覆盖；并发首跑由解压目录的原子重建与 `.complete` 标记保证安全。
3. 安装即晋升：`--install` 成功后清退同标签下其它 payload 的缓存条目（缓存只是缓存，保留的旧产物再用时按需重解压），升级后缓存根中本应用恰有一条目；其它标签的条目不受影响。
4. 卸载即总清：`--uninstall` 删除安装副本并清扫本标签全部缓存条目（含当前版本）；配置目录永不删除。
5. 应用隔离：标签不同的应用（安装名、缓存前缀、配置目录）完全独立。

历史约束：无标签的旧产物在缓存命名与卸载清扫中共用 `app` 前缀（`SanitizeAppTag` 对空标签的默认值），两个不同的无标签旧产物会共享该前缀；现行打包流程强制 `--app-tag`，该约束只影响历史产物。

---

### 18.6 Shebang

`.al` 文件可在第一行使用 `#!al` 作为 shebang 标识。词法分析器把任何以 `#` 开头的行当注释处理，因此 shebang 行被整体跳过：

```al
#!al
# ALang script
<: "hello world\n"
```

规则：
- 词法分析器无 `#!al` 特判、无首行判定，任何以 `#` 开头的行都是注释；因此 `#!al` 并非"仅第一行被识别"，`#!/usr/bin/env al` 首行同样被整体当作注释跳过，脚本正常执行（Unix 直接执行的限制来自内核 exec 的 shebang 解析，而非词法器）
- `#!al` 不是必须的，省略不影响执行
- 在 Unix 系统上可配合 `chmod +x script.al` 实现直接执行 `./script.al`（需系统配置 `al` 为关联解释器）

## 19. 环境变量

ALang 运行时通过环境变量控制多种行为。所有环境变量都是可选的，未设置时使用默认值。

取证类开关的默认值规则：内存取证/崩溃归因类开关（`AL_MEM_DEBUG` 系、`AL_SLAB_TRAP`、`AL_DEAD_REF`、`AL_FRAME_REC`、`AL_OVERUNREF_TRACE`、`AL_SWEEPLIVE_SCAN` 等）在未设置时的默认值取决于构建类型：ASan 构建全部开启（下发给下游的取证版，崩溃现场自带完整的调用栈与归因链）；Debug 构建开启开销较低的捕获层（`AL_SLAB_TRAP` 因 mprotect 的开销默认关闭）；release 构建全部关闭。显式设置 `1`/`0` 一律覆盖构建类型的默认值。

### 19.1 模块与库路径

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_MODULE_PATH` | 未设置 | 额外的模块搜索目录列表，插入到搜索路径中（入口目录之后、二进制相对 `../lib/` 之前）。多路径列表：POSIX 用 `:` 分隔，Windows 用 `;` 分隔；空条目忽略；按序搜索，首个命中生效。见 §13.1.13。 |
| `AL_NATIVE_CLASS_PATH` | 未设置 | 原生类插件 `.so`/`.dll` 文件目录。设置后在启动阶段加载该目录下所有原生类插件（`lang/cli/main.cc`）。若值不是目录则打印警告。 |
| `AL_SFX_CACHE_DIR` | 未设置 | 覆盖自解压单文件应用（§18.5）payload 缓存根目录（默认为平台缓存目录）。目录属主/权限校验与失效重建规则见 §18.5。 |
| `AL_KERNEL_LIB_PATH` | 未设置 | tensor 图执行所需的 kernel 库搜索路径（逗号分隔）。仅在 `RUN_TENSOR` 编译时启用。 |
| `AL_KERNEL_LIB_NAME` | `"Mindspore"` | tensor 图执行的 kernel 库名称（在 `KernelLibRegistry` 中查找）。仅在 `RUN_TENSOR` 编译时启用。 |
| `AL_GRAPH_THREAD_POOL_SIZE` | `1` | tensor 图执行的线程池大小。仅在 `RUN_TENSOR` 编译时启用。 |

### 19.2 GC 模式与调优

回收模式主开关 `AL_GC_MODE`（取代并清除旧开关 `AL_GC_CYCLE`/`AL_GC_FULL`/`AL_GC_RC_ONLY`，不做兼容别名；进程启动时读取一次，此后不可变）：

| 值 | 语义 |
|----|------|
| `rc`（默认）/ `0` | 纯引用计数。候选捕获与两套收集器全部关闭；每个回收轮降级为 drain-only 轮（newborn prune + 分配器 drain）。回收主路径是 RC，新生儿网络（birth pin + prune）继续兜住被抛弃的半构造临时量。refcount 大于 0 的成环岛保留至进程退出，由 `AL_GC_STATS` 的 `report`/`preserve`/`strict` 令牌负责显形，而非回收。 |
| `cycle` / `1` | **候选式环收集器**（生产可选，见 §21.5）：RC 仍是回收主路径，收集器只对候选子图做 trial deletion、只回收 refcount>0 的成环岛。 |
| `full` / `2` | **全量 mark-sweep 取证**（见 §21.5）：全局根标记 + 全堆清扫。mem_suite 泄漏判定固定使用：根可达者存活、其余全部回收，RSS 斜率/活集判定度量真实应用驻留。 |

非法值（非上表字面值）启动即报错退出（`alang: AL_GC_MODE='...' is not one of rc|cycle|full`）：静默选错收集器会使该会话产生的所有内存判定失效。

GC 诊断开关 `AL_GC_STATS`（逗号分隔令牌值域，一个令牌对应一个诊断面；取代旧 `AL_GC_FANOUT_DEBUG`/`AL_GC_CENSUS_DEBUG`/`AL_GC_SWEEP_DEBUG` 变量与 `AL_GC_CENSUS=0` 逃生口；未知令牌与互斥令牌组合启动即报错退出）：

| 令牌 | 语义 |
|------|------|
| `1` | 每 GC 轮次向 stderr 打印统计采样：`[GCSTATS] live=... obj=... list=... dict=... str=... frame=...`（按类型统计的存活对象数）、`[GCPAGES]`（slab 分配器各桶页数）与 `[GCROUND]`（轮次形态与计时/判决计数）。用途：区分"GC 回收正常但堆驻留爬升"（live 平坦而 GCPAGES 单调增长 = 分配器驻留问题）与真实泄漏（live 同步增长）。见 `GcCollector::EmitStatsTrace`、`tests/gc/mem_suite/`。 |
| `report` | 岛报告：每个被发现（未回收）的成环岛向转储目录（`AL_CRASH_DUMP_DIR` 通道，`alang_gc_islands.log`，追加式）写一行报告（成员数/判决/安全弃岛计数/类型直方图/模块命名空间名）。不写入 stderr，因为 pty 宿主应用中 stderr 就是终端画面（`AL_OVERUNREF_TRACE` 的既有教训）。 |
| `preserve` | 报告 + **保留岛**（放弃回收判决）：供堆检查会话在进程存活期检视成环岛。 |
| `strict` | 报告 + 全量取证转储 + **中止退出**（exit code 134）：dev/CI 泄漏门禁，发现岛即失败。与 `preserve` 互斥，同设启动报错。 |
| `fanout` | `[GCFANOUT]` 面包屑：试删走查被访问预算截断时，一次性打印节点类型与规模，归因巨扇出容器。 |
| `census` | `[CENSUSDBG]` 逐轮根普查直方图：被根普查命中的候选集合按类型/数学死亡数展开，定位膨胀的根面。 |
| `sweep` | 数据释放管线普查（延迟 pin drain 的进出队列/票证结果）与取证清扫的逐分支走查普查。 |
| `nocensus` | 关闭根锚点普查覆盖（纯 rc 算术判决），用于普查判决调查的 A/B 取证缝。 |
| `ins-check` | **成因现场环检查（dev 用）**：容器 put/add/insert 与对象属性写屏障处，对新值做有界 DFS（预算 1 万节点）反查宿主，命中即抛**可捕获** `RuntimeError`（报错站点即 ALang 栈现场），在写入口提前暴露"这个赋值会闭合成环、rc-only 默认下滞留到退出"的问题。预算外静默漏报（漏报安全：被错过的环仍会被 `report`/`strict` 的岛诊断覆盖）。 |

GC 调参（带参调优项，保留独立变量名）：

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_GC_THRESHOLD` | 未设置 | 设置后切换 GC 为**固定阈值模式**（禁用自适应增长）。固定阈值默认为 100000。 |
| `AL_GC_GROWTH` | 未设置 | 自适应模式的 GC 增长因子（double 值，默认 2.0）。覆盖增长因子但不禁用自适应模式。 |
| `AL_GC_MAX_THRESHOLD` | 未设置（默认 4000000） | 自适应模式下单轮分配预算上限：`gcThreshold_ = liveCount × growthFactor_` 的棘轮被钳制在该值，防止大 live 集负载（burst 分配/大缓冲重建）把堆推到多 GB 并让单轮清扫超时。固定阈值模式（`AL_GC_THRESHOLD`）不受影响。见 `GcCollector::InitThreshold`。 |
| `AL_GC_ALLOC_TRACE_MS` | 未设置 | ASan 构建下按毫秒间隔向 stderr 打印 `ALLOC_TRACE <ms> <bytes>` 行，暴露 GC 堆字节足迹（斜率即泄漏信号）。非 ASan 构建无效。诊断用途。见 `lang/c/vm/gc.cc`、`tests/gc/mem_suite/`。 |
| `AL_GC_FAULTINJ_PHANTOM_EDGES` | 未设置 | **测试故障注入缝**：对每个被根普查命中的候选节点将 internalIn 虚增 1（"幽灵内边恰好抵消外部锚点单位"的实测缺陷形态），驱动根锚点普查覆盖路径。与 `nocensus` 组合构成普查开/关 × 故障注入的 A/B 矩阵（`tests/gc/test_gc_root_anchor_census.al` 消费）。 |
| `AL_GC_LEAKCANARY` | 未设置（关） | 退出泄漏普查门（§17.4）：正常完成路径对残余堆分类报告至 `<dump dir>/alang_gc_leakcanary.log`；`0`/空 = 关。嵌入器 API：`VM::SetGcLeakCanary`/`SetGcLeakCanaryReportPath`（§22）。 |
| `AL_GC_WATCH` | 未设置 | 逐轮类增量采样（§17.5.2）：逗号分隔类名列表，每轮打印非零 `[GCWATCH] class=X delta=+N live=M`。 |
| `AL_GC_GROWTH_ALARM` | 未设置（关） | 稳态增长报警（§17.5.2）：`on`/`1`/`true` 开启：10 轮滑动窗内单调非降且净增 ≥100 的类一次性 `[GCGROWTH]` 警告。 |
| `AL_GC_SITES` | 未设置（off） | 分配点追踪三档（§17.5.2）：`full`/`sample`（1/N，`AL_GC_SITES_N` 缺省 256）/`off`。泄漏报告的样本行附创建站点（源码行）。 |

嵌入宿主取证：

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_CRASH_FORENSICS` | 未设置 | 设为 `1` 时在 VM 析构起点安装精简 SIGSEGV/SIGBUS/SIGABRT 处理器（故障地址 + FP 链原生栈，async-signal-safe 路径写入 stderr）。CLI 本就由 main() 安装完整处理器；此项供 apy/宿主进程排障。见 `InstallEmbeddedForensics`。 |

### 19.3 调试与诊断

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_GRAPH_DUMMY_RUN` | 未设置 | 设为 `"on"` 时启用 dummy-run 模式（graph 模式跳过实际执行，仅记录结构）。隐藏/调试用途。 |
| `AL_HTTP_LOG` | 未设置 | 控制 http 模块的传输层日志。整数日志级别：`0`=VERBOSE，`1`=DEBUG，`2`=INFO，`3`=WARN，`4`=ERROR，`5`=FATAL（通过 `atoi` 解析）。设置后启用 http 模块的传输层日志并写入当前工作目录的 `libhttp.YYYYMMDD.log`；未设置或为空值则完全禁用。仅在启用传输层日志的构建中生效（构建脚本 `-L` 开关，默认 ON）。 |
| `AL_CRASH_DUMP_DIR` | 未设置 | 取证转储目录（跨平台契约）：崩溃转储（POSIX `al_crash_<时间戳>_<pid>.log` 文本取证；Windows minidump `al_crash_<时间戳>_<pid>.dmp`）与看门狗转储、GC 岛报告（`AL_GC_STATS=report` 的 `alang_gc_islands.log`）的落盘目录。未设置时 POSIX 走 `<TMPDIR\|/tmp>/alang_crash`，Windows 崩溃 minidump 落当前工作目录。见 `lang/c/vm/crash_dump.h`（`ResolveDumpDir`）、`lang/cli/main.cc` 的 SEH 崩溃路径。 |
| `AL_VM_INST_COUNT` | 未设置 | 设置后（任意非空值）并启用 `DEBUG_VM_TRACE` 编译时标志时，统计每条指令的分派次数，进程退出时输出 `AL_INSTS <opcode> <count>` 到 stderr。仅 debug 构建有效。 |
| `AL_VM_WATCHDOG` | 未设置 | 看门狗卡死检测开关：未设置或 `on`/`1` = 开启（默认），三类卡死检测全部运行；`off`/`0` = 关闭卡死检测。`AL_VM_WATCHDOG` 不影响 SysMon 的调度观察（抢占/回收/GC 催办）。见 §19.3.1。 |
| `AL_VM_WATCHDOG_TIMEOUT` | `30` | 看门狗超时阈值，单位为**秒**。设为 `0` 时回退到默认值 30。见 §19.3.1。 |
| `AL_CO_STATE_TRACE` | 未设置 | 协程状态机迁移追踪（任意非空值启用）：每次协程状态 CAS 迁移成功打印 `[COROTRACE] trans hf=... id=... N->M`，强制状态写打印 `[COROTRACE] force ... ->M`。是 `AL_CO_TRACE`（生命周期事件）在状态机内部的细化视图，用于排查唤醒丢失/重复唤醒/停泊迁移错误。见 `lang/c/vm/vm.h`（`TryTransition`/`ForceState`）。 |
| `AL_FRAME_TRACE` | 未设置 | HeapFrame 泄漏诊断（任意非空值启用）：每第 5000 次帧构造时向 stderr 打印创建/析构累计差值。帧数量只增不减差值为正即泄漏信号。见 `lang/c/vm/vm.cc`。 |
| `AL_UV_DEBUG` | 未设置 | 编译器 upvalue 捕获调试（任意非空值启用）：赋值语句的 upvalue 归属分析阶段向 stderr 打印 `[UVDBG] assign-target <名> in code=<代码对象>` 行。编译器诊断用途。见 `lang/c/compiler/compiler.cc`。 |
| `AL_DEPTH_TRACE` | 未设置 | 协程 park/resume 帧深不变量追踪（任意非空值启用）：栈交换恢复点检查恢复深度之上的帧，发现残留活槽位或活变量（即"交换跳过了仍持引用的帧"）时打印现场（resume 建立期复用 Clear 误释放活调用者操作数的守卫取证）。见 `lang/c/vm/core/coro/slice.cc`。 |
| `AL_CRASH_DUMP_SELFTEST` | 未设置 | 设为 `1` 时在 CLI 启动阶段运行崩溃转储管线自检（`RunCrashDumpSelfTest`，POSIX 专属）：验证信号处理器、转储文件创建与故障地址取证链的端到端可用性。CI/发布前验证用途。见 `lang/cli/main.cc`。 |
| `AL_VM_STRAGGLER_SIM_MS` | 未设置 | **测试故障注入器**：设为正整数毫秒时，首个到达 GC 屏障的 worker 故意滞留该时长（裸 sleep 变体，`MaybeSimulateBarrierStraggler`），屏障滞留形态下看门狗转储必须命名屏障形状并携带全部 worker 原生栈的守卫用例驱动器。未设置零开销。见 `lang/c/vm/core/mn/scheduler.cc`。 |
| `AL_VM_STRAGGLER_SIM_WAIT` | 未设置 | 同上滞留改走**真实原生等待点协议**（`BeginNativeWait` → sleep → `EndNativeWait`）：worker 以 quiescent 身份注册，滞留期间的 GC 轮正常完成、进程存活，作为等待点原语的存活守卫（与裸 sleep 变体的"必须 abort"互为对照断言）。需与 `AL_VM_STRAGGLER_SIM_MS` 同设。 |

#### 19.3.2 Slab 分配器诊断（`AL_SLAB_*`）

GC 堆的 slab 分配器将 64KB 页整块申请后切割为固定尺寸槽位，页内槽位之间没有隔离区：堆内越界（相邻对象的越界写、对已释放槽位的陈旧写）ASan 无法感知，只会在很久之后以 freelist 链表行走（`Refill`/`ReturnSurplus`）野指针解引用的形式显形，届时原始写者的证据已经丢失。本节开关用于把此类腐蚀在诊断阶段显形。

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_SLAB_VERIFY` | 未设置(全部关闭) | 共享 freelist 完整性走查分级开关。**未设置 = 全部关闭（生产默认，走查曾按轮收取 gc_pause +8ms）**：不执行任何走查。设为 `1` = 仅 Free 时桶归属校验（捕捉外部指针/错桶尺寸的 Free，打印 `[SLABBAD]`）；设为 `2` = Free 校验 + 每 GC 轮对每桶共享 freelist 做整链走查（节点必须落在本桶页内、链长不超过桶容量，检测失败打印 `[SLABCHAIN] ...` 并故意出错）+ 每线程私有 cache 走查（`[SLABCACHE]`）；设为 `0` = 全部关闭。取证会话排障时按 `1` → `2` 递进。 |
| `AL_SLAB_DEPTH` | 未设置 | 任意非空值启用后，`[GCPAGES]` 每桶追加 `(f=<共享 freelist 深度>,c=<当前线程私有 cache 长度>)`。用途：定位"live 平坦但页数增长"的驻留问题：f 深而页仍涨 = refill 供给不足持续 carve；c 高 = 槽位滞留某线程私有 cache；f、c 双低而页涨 = 槽位真丢失（链被写坏）。见 `SlabAllocator::DumpBucketPages`。 |
| `AL_SLAB_POISON` | **开启** | **共享 freelist 金丝雀（默认开启）**。槽位进入共享 freelist 的两条路径（私有 cache 溢出返还、新页 carve）把字节 `[8..64)` 涂为金丝雀值 `0x5AFEC0DEBAADF00D`（`[0..8)` 恒为链表指针不涂）；链离开共享 freelist（`Refill` 批量取槽）时逐 qword 校验。若仍有代码持有已释放对象并写入（过早释放类缺陷），该写落在驻留的共享 freelist 槽位上时，会在下一次分配时被当场捕获：打印 `[SLABCANARY]`、槽地址、桶号与 7 个 qword 的存活字节，残留值直接刻画写者形态（NaN-boxed Slot 标签、`CodeType` 枚举值、原始指针），随后故意出错转储栈。`AL_SLAB_POISON=0` 关闭（如基准对比需绝对干净路径时）。 |

| `AL_SLAB_TRAP` | 按构建型（ASan 构建默认开；Debug/release 构建默认关） | 设为 `1`（或 ASan 构建默认）启用 mprotect 陷阱页：全槽位均已进入共享 freelist/quarantine 的 slab 页整页只读保护，对陷阱槽的任何触碰（含非插桩的裸读/裸写）当场 SIGSEGV 取证于**触碰者现场**（过早释放写者/引用者的原生栈直出）。陷阱模式额外禁用线程 cache 分发（Refill 不再 splice，线程 cache 恒空）并在 Free 站点恒跑 VerifyPtr；每轮 GC 经 `ReleaseTrappedPages` 归还上一轮陷阱页，驻留有界。Debug 构建默认关闭的原因：逐页 mprotect 淬火在 churn 负载下约 3.5x 墙钟 / 2x sys 税，而逐槽位的 `AL_DEAD_REF` 金丝雀层已覆盖 ref/unref 站点归因。POSIX 专属（Windows no-op）。见 `SlabAllocator::TrapOn`、`tests/gc/test_gc_slab_trap_churn.al`。 |
| `AL_SLAB_TRAP_ROUNDS` | `1`（钳制 1..64） | 陷阱页保持只读的 GC 轮数：默认 1 在每轮 GC 归还上一轮陷阱页；调大后最近释放的槽位跨 N 轮保持陷阱，迟到写者（释放后数十毫秒才触碰的 polluter）也能在自己上下文引爆。内存上界 = N 轮释放量。仅在 `AL_SLAB_TRAP` 生效时相关。 |

实现与代价说明：

- 上述走查与金丝雀开关全部只存在于冷路径（陷阱页开关见上行，同为冷路径 + 每轮一次 mprotect 往返）：`AL_SLAB_VERIFY=1` 仅在 Free 时多一次桶归属校验；`=2` 仅在每 GC 轮清扫后各桶走链一次；`AL_SLAB_POISON` 的涂写发生在溢出返还/新页 carve（每 ≤128 次释放最多一次批量涂写），校验发生在 refill 批量（每 ≤64 次分配一次）。alloc/free 热路径零新增开销。
- 金丝雀无误报路径：共享 freelist 上的槽位没有合法写者（仅页互斥锁下的链指针 `[0..8)` 会被修改）；槽位作为对象交付后，构造函数覆写 `[0..对象大小)`；超出对象大小的尾部金丝雀字节（如 128B 槽内 112B 对象的 `[112..128)`）会在该槽再次进入共享 freelist 时重涂，不会跨校验残留。
- 排障建议顺序：默认配置已双护栏在线（`AL_SLAB_POISON` 金丝雀捕 `[8..64)` 陈旧写并给出写者指纹 + 共享 freelist 链走查捕 `next` 指针腐蚀与环/重复 Free）→ 需要把可疑 Free 当场归因时叠加 `AL_SLAB_VERIFY=1` → 基准对比需绝对干净路径时 `AL_SLAB_VERIFY=0`（仅关走查）或再叠加 `AL_SLAB_POISON=0`。

#### 19.3.3 内存取证与引用记账（`AL_MEM_DEBUG` 系）

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_MEM_DEBUG` | 按构建型（ASan/Debug 构建开启，release 构建关闭） | 内存取证层主开关：ref 记录环（REFREC）、slab 毒化/金丝雀、节点引用账本、死对象探针等全部探测面的总门。显式设置 `1`/`0` 覆盖构建型默认（release 二进制可对下游开启全套探测器；ASan 二进制亦可剥离取证运行）。关闭时热路径仅余一次可预测分支。各 `AL_SLAB_*`/`AL_REF_*` 开关在其内细化。见 `lang/c/vm/memdbg.h`（`MemDebugOn`）。 |
| `AL_REF_REC` | 取证层开启时默认开 | 每引用历史环（REFREC）：`GcRef`/`GcUnref` 逐操作记录（调用者 RA(0..2)、槽位地址、操作后 rc），dead-object bust 回放与 `#190` 系过额释放归因的数据源。设 `0` 关闭（Linux release 下 RA 帧链穿走与 LTO 无帧指针不兼容时的规避开关，见引用记账专项单据）。 |
| `AL_REF_BALANCE_REPORT` | 未设置 | VM Run 结束时打印每节点引用收支账本：ref/unref 计数分歧的热节点（≥100 次操作）及其最后的 ref/unref 调用者对，是"丢失一次 +1"家族的确定性不变量。见 `tests/gc/test_gc_refbalance_churn.al`（子进程自孵化断言零失衡行）。 |
| `AL_DEAD_REF` | 按构建型（ASan/Debug 开，release 关） | 死对象金丝雀守卫层：每次 slab Free 在槽位 `[8..16)` 涂金丝雀，`GcRef`/`GcUnref`/`FreeObject` 的死对象探针按金丝雀命中当场归因ref 侧命中默认抛出可捕获的 RuntimeError（应用层数据竞争以语言级异常呈现，进程不崩）；unref 侧命中永远不抛（析构上下文抛出未定义），扣减被扣留、对象幻影计数单元泄漏（有界、无害），stderr 有界诊断；`AL_DEAD_REF_ACTION=abort` 恢复"转储后 `_Exit(139)`"行为。配合 free-site 环回放释放者归属。逐槽位粒度，补足 `AL_SLAB_TRAP` 整页粒度（页内仍有活槽时陷阱不可用）。热路径为桶区间判定 + 直读（slab 页永不 unmap，免逐次系统调用）。 |
| `AL_DEAD_REF_ACTION` | `"throw"` | 死对象命中动作：`"throw"`（默认）= ref 侧抛 `RuntimeError`（消息含对象地址与"未同步并发访问"指引），unref 侧跳过扣减；`"abort"` 表示命中即全量取证转储后 `_Exit(139)`（旧行为，取证会话需要 core 时使用）。首次命中输出全量转储，重复命中仅一行（防洪水）。`AL_SLAB_TRAP` 的 mprotect 陷阱不适用于本开关：裸写陷阱是 SIGSEGV，无法转换为异常。 |
| `AL_FRAME_REC` | 按构建型（ASan/Debug 开，release 关） | 指令飞行记录器：每次切片认领记录执行中 (code, pc)，dead-object bust 转储据此命名确切指令站点（帧记录按认领点刷新，属"认领时点"语义）。 |
| `AL_REFNODE_TRACE` | 未设置 | 逐引用操作追踪（值为**类名子串**过滤）：对类名包含该子串的节点，每次 ref/unref 打印 `[REFNODE]` 行（操作、前置 rc、RA(0..2) 调用者链，镜像相对地址）。引用收支对账的逐站点直方图来源，据此可以看出哪个拷贝站点没有配对析构站点一目了然。 |
| `AL_OVERUNREF_TRACE` | 未设置 | 过额释放 stderr 追踪（env 显式开启；**不随取证层默认开，打印落在 stderr，pty 宿主应用中 stderr 即终端画面，会污染渲染帧并破坏 e2e 断言）：引用账本每个条目首次过额释放时打印 `[OVERUNREF]`（含原生栈）；rc≤0 守卫的诚实失衡信号打印 `[OVERUNREF-REAL]`。打印全局封顶各 64 次（churn 下账本条目按地址回收，"每条目一次"的门不构成总量上界），计数器与首次释放的调用者链无条件捕获并进 bust 转储回放，打印本身不增加归因能力。 |
| `AL_SWEEPLIVE_ECHO` | 未设置（默认 0 = 静默） | sweep-live 释放（未标记且 rc>0 被清扫的对象）的每轮回显条数上限。环内记录恒在、dead-object bust 恒回放；回显默认关闭（churn 下 rc>0 宽限对象曾致 stderr 洪水）。捕获会话按需调高。 |
| `AL_SWEEPLIVE_SCAN` | 按构建型（ASan/Debug 开，release 关） | 持有者岛屿扫描：每轮前若干个 sweep-live 受害者触发 `VM::SweepLiveScanIsland` 全堆持有者走查，确定保活"死"对象的确切未追踪字段或 C++ 侧持有者（用于裁决是 mark 缺口还是引用记账失衡）。每轮上限 8 次。 |
| `AL_MARK_VERIFY` | 未设置 | 标记阶段校验：push 时点校验入栈对象带注册戳（裸容器缓冲/已释放槽位入栈当场 bust）+ pop 时点陈旧引用检测（`CheckMarkedObjectAlive`）。trail 环与活动标志无条件存在（喂给致命信号取证路径），该开关只控制逐点校验。测试套件 GC Stress 轮默认叠加（`tests/run.sh`）。 |
| `AL_RC_FREE_HELD` | 未设置 | rc 释放持有者探针：FreeObject 对垂死对象跑 `VM::ScanExecFramesForPtr`（预算按 sweep 补给，不拖累 churn 热路径），命中即命名"rc 路径判死时仍有帧槽位引用它"的确切帧与槽位（过早释放家族的持有者半边归因）。 |
| `AL_WEAK_PROBE` | 未设置 | 弱注册表持有者探针：FreeObject 对垂死对象跑 `VM::ScanWeakRegistriesForPtr`（逐注册表 try_lock，不与 prune/detach 自锁），在 rc 判死瞬间核对每个以裸指针持有 GC 对象的 C++ 注册表（stdout/stdin park 表、调度队列、原生模块缓存、原生持有交接注册表等）在 rc 判死瞬间被核对，命中即确定"mark 根看不见但 C++ 侧仍持有"的确切持有者。 |
| `AL_CONST_AUDIT` | 未设置 | 常量指针审计注册表：`StabilizeConstants` 安装的每个指针登记在册，`InstLoadConst` 裸回退路径核对成员资格，对绕过 VM 稳定化的指针（从垂死常量池拷贝的 Code）以 code/offset 身份 bust，而不是裸的 ASan strlen abort。 |
| `AL_DUMP_CODE` | 未设置 | 字节码转储（每进程一次）：全部 Code 的指令数组按 (pc, 助记符, 偏移) 打印到 stderr。与 `AL_FRAME_REC` 转储对照，把失效的 resume pc 映射回确切的指令。 |

#### 19.3.1 SysMon 服务线程与看门狗卡死检测（`AL_VM_WATCHDOG`）

随每个 VM 启动一个常驻服务线程（SysMon，`lang/c/vm/sysmon.cc`），每 500us 轮询各执行线程，承担调度公平性观察与看门狗卡死检测两类职责。

职责一：调度公平性观察（始终运行）

| 职责 | 触发条件 | 动作 |
|------|----------|------|
| 定向抢占（async preempt） | 某执行线程的协程切片存活超过 `AL_CO_PREEMPT_MS`（默认 2ms；`AL_CO_SCHED_STRESS=on` 降至 100us 作抢占风暴放大器） | 向该线程发送 `SIGURG`，切片在下一个节拍检查点（每 64 条指令 / JIT 回边）结束。短切片零信号；长原生调用持续被信号但**从不中断**（defer-to-completion） |
| 队列回收（retake） | 某执行线程的分派进度冻结超过 `AL_CO_RETAKE_MS`（默认 100ms），即切片存活但困在一个长原生调用里 | 将该线程的本地就绪队列回收到全局队列，滞留协程保持可被其它线程调度 |
| GC 催办（nudge） | GC 安全点请求 5ms 未被任何线程到达 | 触发一轮抢占广播，为 GC 延迟设界（时间片不设指令上限后，安全点到达由该机制保障） |

`AL_CO_PREEMPT_MS=0` 关闭整个观察轮询（调试逃生口）。三个阈值的环境变量说明见 §19.7。

Windows 平台差异（无信号抢占）：定向抢占依赖 POSIX 信号（`SIGURG`），Windows 不支持该机制：Windows 上 SysMon 仅运行队列回收与 GC 催办两项观察，超时切片的强制结束不可用，切片只能在其协作式让出点（时间片墙上预算检查、阻塞 I/O 入口、`yield`）结束。因此单个不合作的纯计算切片在 Windows 上的最长占用等于其时间片预算（2ms 墙钟，§14.3）而非被信号截断；同批其它协程的调度粒度相应变粗。语义契约（结果、异常、取消、超时，§14.14）不受影响，差异仅在调度公平性的实现粒度。看门狗各项检测在 Windows 上行为一致（转储后 `abort()`，生成 WER crash dump）；差异仅在心跳停摆的升级路径：Windows 无 `SIGURG`，检测到停摆直接转储中止，POSIX 先经最多 4 轮异步抢占。

职责二：看门狗卡死检测（`AL_VM_WATCHDOG`）

看门狗监控三类卡死形态（同一服务线程上，500ms 真实时间节奏）：

- 陈旧定时器检测：某个已注册的一次性定时器超期超过 `AL_VM_WATCHDOG_TIMEOUT` 仍未触发。覆盖"整个协程冻结"类卡死：丢失的一次性唤醒、死锁的事件循环。
- 静默泵检测（quiescent blocking pump）：VM 线程进入阻塞事件泵时既无可运行协程、泵入口处也无任何已注册的唤醒（watchers/timers/pending posts，VM 自身的并行 kick 轮询定时器在其后才装配、不计入），且该状态持续超过 `AL_VM_WATCHDOG_TIMEOUT`。覆盖"等待定时器已触发销毁但唤醒丢失"的形态：此时心跳被 kick 定时器周期刷新、事件循环上又无陈旧条目，前述检测对此无感知；也覆盖应用层死锁（如无发送方的通道接收）。检测以协程零进度时长为准；泵入口处已装配定时器/等待者的等待（如 `time.sleep` 的唤醒定时器、交互式 stdin watcher）不视为静默，有界等待由自身的唤醒源驱动。线程池等待（`os.system`/`os.sleep`/`os.popen`/fs 异步读/长 `time.sleep` 等 `BlockingWorkQueue` 形态）由完成探测（completion probe）声明其外部驱动性：只要池中有在飞任务，`CoroCompletionHub` 在事件循环上维持一个 500ms 自续期的一次性探测定时器，泵入口因此非静默；最后一个任务完成后探测链停止续期，无泄漏。
- 心跳停摆检测：VM 线程心跳超时未更新（`RunCoroUntilDone` 未再迭代）。能捕获无挂起定时器时的死锁；VM 线程处于阻塞泵驻留期间跳过：armed watcher（交互式 stdin 等待）可合法超过任意超时，泵驻留形态由静默泵检测负责报告。POSIX 上先触发最多 4 轮异步抢占（`SIGURG`，运行中的切片在下一个节拍检查点结束）再升级为转储中止，只有多轮抢占仍无法恢复的停摆（不可中断的原生调用或真正的丢失）才中止；Windows 无信号抢占，直接转储中止。

三项检测默认全部开启（`AL_VM_WATCHDOG=on`/`1` 与未设置等价）；`off`/`0` 全部关闭。500ms 检测节奏按真实时间测量而非轮询轮次计数：Windows 默认调度器计时粒度（~15.6ms）会把 500us 的轮询等待放大到 ~15.6ms，按轮次计数会把检测节奏漂移到 ~15.6s，小于该值的 `AL_VM_WATCHDOG_TIMEOUT` 将无法生效。

历史版本中看门狗是独立可选线程（默认关闭），心跳停摆检测为 `AL_VM_WATCHDOG=on` 显式选入；现行模型下 SysMon 线程始终随 VM 启动（调度观察不可关闭），`AL_VM_WATCHDOG` 只控制卡死检测的开关。

触发后的行为：

1. 写入全量诊断转储到当前工作目录的 `al_watchdog_dump.log`
2. 向 stderr 打印概要信息（卡死时长、dump 文件路径、core dump 提示）
3. 向 stderr 打印完整 dump 内容
4. 调用 `abort()` 终止进程（POSIX 生成 core dump，Windows 生成 WER crash dump）

转储内容：

转储文件 `al_watchdog_dump.log` 包含以下部分：

```
=== ALang Watchdog: Hang Detected ===
No VM progress for 1 seconds (last heartbeat: 2354592 ms, now: 2355666 ms)

=== Coroutine State ===
  Coroutines in readyQueue_: 1

Coroutine #0: 0x...
  State: WAITING  retryPc: 0  coroNativeContext: 0x... (blocked in native module)
  Call stack (1 frames):
    [0] main  /path/program.al  pc=4  line=7

=== Event Loop State ===
  Watchers: 0
  Timers: 1
  Posted callbacks pending: 0

=== VM Thread Native Stack ===
  #0  NtWaitForSingleObject+0x14  [0x7ffb3fe20404]      ← Windows
  #1  ...
  （POSIX: backtrace_symbols 输出，含 RunEventLoop → kevent/epoll_wait）

Aborting. Set AL_VM_WATCHDOG=off to disable.
```

| 部分 | 内容 |
|------|------|
| **Coroutine State** | `readyQueue_` 中所有协程的状态（READY/RUNNING/WAITING/SUSPENDED/DONE）、`retryPc`、完整调用栈（函数名、源文件、PC、行号）、`coroNativeContext`（非空表示在 native 模块中阻塞） |
| **Stdin-Blocked Coroutines** | 因 stdin 读取而阻塞的协程列表 |
| **Event Loop State** | 事件循环的 watchers 数量及 fd/events、timers 数量、posted callbacks 待处理数量（若持续增长说明后台 I/O 完成回调无法被调度） |
| **VM Thread Native Stack** | VM 线程的 C++ 原生调用栈。POSIX 通过 `pthread_kill(SIGUSR1)` + `backtrace()` 捕获；Windows 通过 `SuspendThread` + `StackWalk64` + `SymFromAddr` 捕获。直接显示卡住的确切位置（如 `NtWaitForSingleObject` = `WSAPoll` 的底层等待、`kevent` = macOS kqueue 等待） |

典型场景：

| 场景 | 原生栈特征 | 根因 |
|------|-----------|------|
| ConPTY 管道 `ReadFile` 阻塞 | `NtWaitForSingleObject` (Windows) | ConPTY parser mid-conversion |
| VT-input `ReadFile` 阻塞 | `NtWaitForSingleObject` (Windows) | signal-only 记录，无字符字节 |
| `epoll_wait`/`kevent` 阻塞 | `epoll_wait` / `kevent` (POSIX) | 正常 I/O 等待（非卡死，看门狗的超时需设为大于最长正常等待时间） |
| Native 模块阻塞 | `read`/`recv`/`connect` 等 | 未使用 `CoroBlock` 的阻塞式 native 调用 |

假阳性防护：

- 默认 30 秒超时，正常 I/O 等待（50ms WSAPoll 轮询、事件循环迭代）远短于此
- 心跳停摆检测在 VM 线程阻塞泵驻留期间跳过：armed watcher（交互式 stdin 等待）可以合法超过任意超时；泵驻留内的卡死由静默泵检测报告，而该检测要求泵入口处无任何已注册唤醒，armed 等待不满足
- 静默泵检测以协程零进度时长为准，正常运行中任何有 watcher/定时器装配或协程轮转的等待都不静默；仅"无可运行协程且泵入口处无任何注册唤醒"的纯停驻会触发（`tests/watchdog/test_watchdog_hang_channel_deadlock.al` 固化该契约；`test_watchdog_default_no_false_alarm.al` 覆盖定时器驱动的 `time.sleep` 不触发）；线程池在飞任务携带的完成探测定时器令 `os.system`/`os.sleep` 等池等待不静默（`tests/watchdog/test_watchdog_pool_wait_kill.al` 覆盖超时子进程存活）
- 心跳在 `RunCoroUntilDone` 每次迭代更新，VM 线程在单个长原生调用中阻塞超过阈值可能触发心跳误报：此类操作应使用 `CoroBlock` 异步化，或通过 `AL_VM_WATCHDOG_TIMEOUT` 提高超时，或 `AL_VM_WATCHDOG=off` 关闭检测
- `time.sleep()` 注册未来到期的一次性定时器，定时器未到期即不陈旧，陈旧定时器检测不会误报；仅当定时器已超期仍不触发（唤醒丢失）才判定卡死

内部取证开关（非公开契约）：以下环境变量服务于内存/调度取证，不在本节逐项展开，行为可能随版本调整，如 `AL_FRAME_LEAK_SCAN`、`AL_SLAB_FREELIST_SCAN`、`AL_SLAB_THREAD_TRACE`、`AL_VM_STRAGGLER_SIM_COUNT`。使用前以源码（`memdbg.h`、`gc*.cc`、`scheduler.cc`）为准。（GC 观测族的 `AL_GC_CENSUS(_DEBUG)`/`AL_GC_SWEEP_DEBUG`/`AL_GC_FANOUT_DEBUG` 已并入 `AL_GC_STATS` 令牌值域，见 §19.2；`AL_GC_FAULTINJ_PHANTOM_EDGES` 已在 §19.2 表内文档化。）

### 19.4 日志配置（`AL_LOG_*`）

C++ 实现层（词法/语法/编译/VM/运行时）使用一套统一的流式日志系统（`lang/common/logger.h`）。API 为流式（如 `LOG_W << "message"`）：

```cpp
LOG_D << "loading module " << name;   // debug
LOG_I << "module " << name << " loaded";  // info
LOG_E << "open failed: " << path;     // error
```

设计原则：

- 默认零输出：默认级别为 `info`，默认目的地为 `stderr`，正常脚本的 stdout 与诊断输出互不干扰；未配置任何 `AL_LOG_*` 变量时，调试级日志在禁用路径上只花一次原子读，流参数（如 `ToString(x)`）完全不求值。
- 模块名 = 源文件父目录名：`lang/c/vm/vm.cc` 的日志属于 `vm` 模块。编译期由 `__FILE__` 推导（`constexpr`），运行期无需注册。
- 运行期配置：全部通过环境变量控制，无编译期开关；进程启动时读取一次，测试与嵌入式场景可用编程 API（`Init(Config)`）覆盖。

#### 19.4.1 环境变量总表

| 变量 | 默认值 | 取值 | 说明 |
|------|--------|------|------|
| `AL_LOG_LEVEL` | `info` | verbose/debug/info/warning/error/fatal | 全局级别阈值（大小写不敏感，非法值回退默认） |
| `AL_LOG_MODULES` | 未设置 | `模块:级别` 逗号列表 | 模块级覆盖，如 `lexer:debug,vm:off`；`off` 静音该模块；非法段忽略 |
| `AL_LOG_OUTPUT` | `stderr` | stderr/stdout/split/none | 控制台输出目的地 |
| `AL_LOG_FILE` | 未设置 | 路径 | 文件 sink 基路径；目录自动逐级创建；无扩展名自动补 `.log`；置为空字符串或纯空白等同未设置（文件 sink 关闭） |
| `AL_LOG_ROTATE` | `size` | size/daily | 轮转模式 |
| `AL_LOG_FILE_MAX` | `10485760` | 非负整数（字节） | size 模式单文件上限，`0` = 不限 |
| `AL_LOG_FILE_COUNT` | `10` | ≥1 整数 | 轮转保留的旧文件数 |
| `AL_LOG_KEEP_DAYS` | `0` | 非负整数（天） | 按 mtime 清理过期日志，`0` = 不清理 |
| `AL_LOG_FORMAT` | `full` | full/brief/plain | 日志行格式 |
| `AL_LOG_COLOR` | `auto` | auto/on/off | 控制台着色；auto 按 tty 检测 |
| `AL_LOG_FLUSH` | `auto` | auto/always/never | 刷盘策略；auto = Warning 及以上每条 flush |
| `AL_LOG_ASYNC` | `off` | on/off | 后台线程写文件 sink |
| `AL_LOG_ASYNC_MAX` | `65536` | >0 整数 | 异步队列上限（满则丢弃并计数） |

#### 19.4.2 变量详解

`AL_LOG_LEVEL` — 全局阈值，只有级别 ≥ 阈值的日志才输出。七个级别从低到高为 verbose < debug < info < warning < error < fatal。何时调整：排查语言实现层问题时降到 `debug` 或 `verbose`；长跑/生产保持默认 `info`（此时 debug/verbose 全部静默，零 I/O）。非法值（如 `bogus`）回退为 `info`。

`AL_LOG_MODULES`：按模块精细控制，语法为逗号分隔的 `模块名:级别`（冒号两侧空白会被去除）。有两条规则：(1) 模块覆盖可以高于全局阈值：`AL_LOG_LEVEL=error AL_LOG_MODULES=vm:debug` 时只有 vm 输出 debug；(2) `模块:off` 彻底静音该模块（即使全局为 verbose）。典型场景：全进程 info 级别下单独打开 vm 调度追踪，或静音吵闹的模块。无条目的模块回退全局阈值；没有冒号的段、级别名非法的段直接忽略。

`AL_LOG_OUTPUT`：控制控制台输出目的地（stderr/stdout/split/none）。日志默认写入 stderr，与程序的 stdout 天然隔离；`stdout` 把日志并入标准输出（适合 `2>/dev/null` 场景）；`split` 将 Info 及以下写 stdout、Warning 及以上写 stderr：脚本管道中最有用：`al prog.al | grep 结果` 时正常输出进管道、诊断/错误直接落到终端，互不污染；`none` 关闭控制台输出（配合 `AL_LOG_FILE` 只落文件）。

`AL_LOG_FILE` — 启用文件 sink（叠加在控制台 sink 之上，不替代；只想落文件时配 `AL_LOG_OUTPUT=none`）。目录不存在会逐级自动创建；路径最后一段无 `.` 时自动补 `.log`。写入为追加模式，重启不覆盖旧文件。设为空字符串等同未设置：文件 sink 保持关闭，不会在工作目录产生扩展名补齐出的无名 `.log` 文件。

`AL_LOG_ROTATE` — `size`（默认）按字节数轮转；`daily` 按天轮转，文件名为 `基名.YYYYMMDD.log`，跨天首次写入自动切换。

`AL_LOG_FILE_MAX` — size 模式下单文件上限（字节）。当前文件写入将超限时：关闭并平移 `基名.log → 基名.1.log → … → 基名.N.log`，新日志写入空的新基名文件。`0` 表示不限制。

`AL_LOG_FILE_COUNT` — 轮转后保留的旧文件数量（`.1` 到 `.N`），更旧的在轮转时被覆盖/删除。

`AL_LOG_KEEP_DAYS` — 按 mtime 的过期清理：文件 sink 每次重新打开时，仅删除 `基名.<数字>.扩展名` 形式（即本 sink 轮转产生的 `基名.1.log`、`基名.20260903.log` 等）且 mtime 早于 `now - KEEP_DAYS 天` 的文件；仅共享前缀的无关文件（如 `基名foo.log`）不受影响。`0` = 不清理。用于长期运行机器上的日志卫生。

`AL_LOG_FORMAT` — 三种行格式，见 §19.4.3。

`AL_LOG_COLOR` — 仅控制台 sink：Warning 黄色、Error 红色、Fatal 亮红。`auto`（默认）在输出为 tty 时着色，重定向/管道自动关闭；`on`/`off` 强制。文件 sink 永不着色。

`AL_LOG_FLUSH` — `auto`（默认）：Warning 及以上每条 flush，低级别由 `Flush()` 或进程退出时刷新；`always` 每条 flush（最安全，最慢）；`never` 从不主动 flush（最快，崩溃可能丢尾部）。

`AL_LOG_ASYNC` — `on` 时由后台线程写文件 sink，把文件 I/O 移出 VM 线程（低延迟脚本/高频日志场景）。两个保证：(1) Error 及以上走同步旁路，绕过队列直接落盘，崩溃前最后一条错误不丢；(2) 队列满时丢弃并计数、不阻塞，队列恢复后补一条 `AL_LOG: dropped N async messages (queue full)`。关闭（默认或切回 off）时队列排空、线程 join。

`AL_LOG_ASYNC_MAX` — 异步队列容量。调大降低丢日志概率，调小限制内存占用。

#### 19.4.3 日志行格式

`full`（默认）：

```
2026-09-02 19:10:30.192 P21027 T9fb9fdae C53003534344 DEBUG [vm.cc:15966 InstCompareLocalConstJumpFalse] CompareLocalConstJumpFalse: op=5, res=0, jumpTo=2
```

| 字段 | 含义 |
|------|------|
| `2026-09-02 19:10:30.192` | 本地时间戳，毫秒精度 |
| `P21027` | 进程 ID（十进制） |
| `T9fb9fdae` | 线程 ID（`std::hash<thread::id>` 低 32 位，8 位十六进制） |
| `C53003534344` | 协程 ID（协程对象地址，十进制）；**不在协程中时整段省略** |
| `DEBUG` | 级别名（VERBOSE/DEBUG/INFO/WARNING/ERROR/FATAL） |
| `[vm.cc:15966 InstCompareLocalConstJumpFalse]` | 源文件基名:行号 函数名 |
| 其余 | 日志消息本体 |

`brief`（时间/级别/位置，适合人读）：

```
19:10:30.192 D [vm.cc:15966] CompareLocalConstJumpFalse: op=5, res=0, jumpTo=2
```

`plain`（仅消息本体，适合脚本再加工）：

```
CompareLocalConstJumpFalse: op=5, res=0, jumpTo=2
```

#### 19.4.4 模块名清单

模块名 = 源文件父目录名。当前使用日志的模块：

| 模块名 | 源码目录 | 内容 |
|--------|----------|------|
| `lexer` | `lang/c/lexer/` | 词法分析 |
| `parser` | `lang/c/parser/` | 语法分析 |
| `compiler` | `lang/c/compiler/` | 字节码编译 |
| `cache` | `lang/c/compiler/cache/` | 字节码缓存 |
| `vm` | `lang/c/vm/` | 虚拟机、协程调度、事件循环 |
| `ops` | `lang/ir/ops/` | 张量算子 |
| `pass` | `lang/ir/pass/` | IR 优化 pass |
| `tensor` | `lang/ir/tensor/` | 张量表示 |
| `runtime` | `lang/rt/runtime/` | 图执行器、kernel 库 |
| `py` | `py/lang_py/` | Python 绑定 |
| `common` | `lang/common/` | 日志核心自身 |
| `api` / `cli` | `lang/api/`, `lang/cli/` | C API / 命令行入口 |

同名目录（如两处 `pass`）共用同一模块开关。`modules/` 下的原生模块（独立 `.so`）不使用该日志系统。`lang/common/logger.h` 中无父目录的路径回退为 `core` 模块。

#### 19.4.5 典型用例

```bash
# 1. 排查 VM/协程调度问题：只打开 vm 模块的 debug 追踪
AL_LOG_MODULES=vm:debug ./output/bin/al lang/sample/fibonacci_20.al

# 2. 带轮转的文件日志：单文件 10MB、保留 5 份、控制台保持静默
AL_LOG_OUTPUT=none AL_LOG_FILE=/tmp/alang.log \
AL_LOG_FILE_MAX=10485760 AL_LOG_FILE_COUNT=5 \
./output/bin/al lang/sample/fibonacci_20.al

# 3. 全进程 debug 但静音 vm（vm 的调度日志太吵时）
AL_LOG_LEVEL=debug AL_LOG_MODULES=vm:off ./output/bin/al prog.al

# 4. 默认即低开销长跑：不设任何变量（info 级别 + stderr，禁用路径一次原子读）
./output/bin/al long_running.al
```

#### 19.4.6 轮转与清理规则

- size 模式：写入将超过 `AL_LOG_FILE_MAX` 时触发平移 `基名.log → .1 → … → .N`（`AL_LOG_FILE_COUNT` 为 N）；产生 `.N+1` 溢出文件时在下次打开时删除。Windows 上 rename 前先删除目标（CRT rename 不覆盖）。
- daily 模式：文件名 `基名.YYYYMMDD.log`，跨天首次写入切换新文件，旧文件保留（不自动删除）。
- KEEP_DAYS 清理：文件 sink 每次打开（含 Init、轮转）时执行一次，仅删除 `基名.<纯数字>.<扩展名>` 形式的轮转文件（size 轮转 `.1`/`.2`… 与 daily 轮转 `.YYYYMMDD` 同为数字中段形态，均受 KEEP_DAYS 清理）中 mtime 早于阈值的文件（POSIX `stat` / Windows `GetFileAttributesEx` 级语义）。仅共享前缀的文件（如 `基名foo.log`、无数字中段的 `基名.log`）与当前正在写的基名文件均不受影响。

#### 19.4.7 与其他诊断开关的关系

- `AL_HTTP_LOG`（http 模块）：控制 http 模块传输层自带的日志器，写入独立文件 `libhttp.YYYYMMDD.log`，不在 `AL_LOG` 体系内（需传输层日志构建开关）。见 §19.3。
- `AL_VM_WATCHDOG`：卡死诊断工具，触发时一次性转储 `al_watchdog_dump.log` 并 abort，不是日志流。见 §19.3.1。
- stdlib `logging` 模块：ALang 脚本层的日志 API（`import logging`），默认输出到脚本进程的 stderr，与本节 C++ 实现层日志互不影响。

#### 19.4.8 性能特性

- 禁用的日志点 = 一次 relaxed 原子读 + 一条高预测命中分支；流式参数（函数调用、字符串拼接）完全不求值。
- 无模块覆盖时整条快速路径无锁；有覆盖时慢路径查一次互斥锁保护的表。
- vm 热路径上的局部变量 trace（`InstLoadLocal`/`InstStoreLocal`/`InstDeclareVar`）额外做了静态缓存门：首次调用时缓存 `ShouldLog(Verbose)` 结果，之后每条指令只花一次普通内存读；因此这些 trace 为 verbose 级（`AL_LOG_MODULES=vm:debug` 下不出现在热路径，需 `vm:verbose`），且进程启动后修改级别不影响已缓存的门。
- `AL_LOG_ASYNC=on` 时文件 I/O 在后台线程执行；Error+ 仍同步落盘。
- 多 DSO 场景（`liblang` 与 Python 扩展 `_py`）各持一份日志单例（OBJECT 库对象复制），环境变量一致则行为一致。

### 19.5 系统环境变量

| 环境变量 | 说明 |
|----------|------|
| `HOME` | 用于 `fs` 模块中 `~` 路径展开 |
| `USERPROFILE` | Windows 上 `HOME` 未设置时 `~` 路径展开的回退 |

### 19.6 运行时访问

在 ALang 代码中通过 `os` 模块读写环境变量：

```al
import os
path = os.getEnv("AL_MODULE_PATH")    # 返回字符串，未设置返回 ""
os.setEnv("MY_VAR", "value")      # 设置环境变量
os.unsetEnv("MY_VAR")             # 删除环境变量
```

### 19.7 解析器与运行时调优

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_PARSE_DEPTH` | `1000` | 解析器递归深度上限（表达式嵌套与语句块嵌套共用）。超出时报编译错误 `expression or statement nesting too deep (limit N)` 并退出（eval 等内嵌解析场景改为抛出运行时异常）。值须为 ≥1 的整数（上限 1000000），否则打印警告并回退默认值。该限制防止深度嵌套输入触发解析器栈溢出（SIGSEGV）。它是编译期的干净守卫，而不是栈容量保证：在 8MB 主线程栈上把该值设到 ~8000 以上仍可能真实栈溢出（Windows 构建已通过 `/STACK` 抬升主线程栈至 8MB）。|
| `AL_COMPILE_DEPTH` | `1000` | 编译器表达式遍历的深度上限（`CallExprHandler` 分发器计数，覆盖二元运算链、一元链、调用/属性链、嵌套容器等全部表达式编译递归）。扁平 token 串（`1+1+...+1`）由解析器循环展开（`AL_PARSE_DEPTH` 对其不可见），但生成的左深 AST 在编译期逐层递归，16k 项链曾直接击穿线程栈 SIGSEGV。超出时报编译错误 `expression nesting too deep to compile (limit N)` 并退出；eval/exec 内嵌编译场景转为可捕获的 `RuntimeError: eval: compile error: ...`（编译边界与解析失败同策略）。值须为 ≥1 的整数（上限 1000000），否则打印警告并回退默认值。|
| `AL_RECURSION_LIMIT` | `10000` | ALang **函数递归深度**上限（VM 帧深，含入口帧；自递归快路径的帧复用层级一并计入）。超出时抛出**可捕获**的 `RuntimeError: maximum recursion depth exceeded (limit N)`（未捕获则按运行时错误干净退出）。帧栈位于堆上，若无此限制，失控递归（漏写基线）的唯一结局是无诊断的内存耗尽中止。值须为 ≥1 的整数（上限 1000000），否则打印警告并回退默认值。JIT 与协程路径经由同一调用入口，守卫同路覆盖。|
| `AL_JIT` | 未设置 | 设为 `0` 时禁用 JIT trace 录制（回退纯解释器执行，无需重新构建）。诊断用途：对照定位编译 trace 与解释器的行为差异。见 `lang/c/vm/vm.h`。 |
| `AL_JIT_TICK` | 未设置（默认开启） | JIT trace 回边 tick：循环回边消费时间片预算，超限时经专用让出 exit 回到解释器（见 §14.11、§21.6.8）。设为 `0` 关闭。|
| `AL_BLOCKING_QUEUE_WORKERS` | `4` | 共享阻塞工作池（BlockingWorkQueue）的 worker 线程数（取值 1..64，越界回退默认值）。http 等模块的阻塞操作提交至该池执行；队列上限 1024，饱和时打印警告并内联执行，完成回调仍经事件循环回投。|
| `AL_CO_MN` | `1` | M:N 协程运行时的执行形态选择器，三形态并列：`0` 为 single，单执行器（仅主线程），永不提升（历史行为保险开关）；`1` 或未设置为 lazy（默认）：单执行器起步，首次协程创建（`co`/`coScope.run`）在静默点自动提升到 `AL_CO_MAXPROCS` 上限（单向，不可降级）；`2` 为 eager：启动即满配（提升前的历史行为）。单协程脚本在 lazy 形态下不付出容器锁、GC quorum 握手与线程内存的并行代价。提升语义见 §14.14。|
| `AL_CO_MAXPROCS` | 未设置 | 池上限（executor 总数，含主线程；1..64 钳制）。**未设置或 `0`（默认）= 按硬件核数自动选定**。三种形态共用：eager 形态下它同时是立即启动数（两概念重合）；lazy 形态下它只是提升目标（`1` = 提升为空操作，等价 single）；single 形态下无意义。`>1` = 主线程作为协调者（事件循环 + 补充执行）加 N-1 个 worker 线程在共享堆上并行执行协程切片。并行模式语义边界见 §14.14。|
| `AL_CO_SCHED_STRESS` | 未设置 | 设为 `"on"`（精确匹配，且 `AL_CO_MN` 未被设为 `0`）时启用调度压力模式：时间片收缩为 12 条指令的微切片并强制 worker 交接，同时 SysMon 抢占阈值降至 100us（抢占风暴），放大低概率 M:N 调度竞态窗口（复现放大器）。见 `lang/c/vm/vm.cc`（`MnConfigure`）、`lang/c/vm/sysmon.h`。|
| `AL_CO_PREEMPT_MS` | `2` | SysMon 定向抢占阈值（毫秒）：协程切片存活超过该值时被发信号，在下一个节拍检查点结束。设为 `0` 关闭 SysMon 的整个观察轮询（调试逃生口，调度公平性与 GC 催办一并关闭）。|
| `AL_CO_RETAKE_MS` | `100` | SysMon 队列回收阈值（毫秒）：某执行线程困在长原生调用中、分派进度冻结超过该值时，其本地就绪队列被回收到全局队列，滞留协程保持可调度。|
| `AL_CO_SCHED_DBG` | 未设置 | 事件循环调度调试开关（任意非空值启用 kqueue/事件循环调度追踪打印）。诊断用途。见 `lang/c/vm/event_loop.cc`。 |
| `AL_CO_TRACE` | 未设置 | 协程生命周期追踪开关（任意非空值启用）：向 stderr 打印 `[COROTRACE]` 前缀行（协程创建/入队/唤醒/回收/销毁等）。GC 根覆盖排查用途。见 `lang/c/vm/gc.h`。 |
| `AL_CO_WAIT_CHAIN_DEPTH` | 未设置（M:N 默认 64，单 worker 默认 1024；ASan 下单 worker 96） | 嵌套等待泵深度上限：链式协程 wait（递归 spawn+wait）的**每线程真实嵌套泵深度**记账，超限在压帧前抛**可捕获** RuntimeError（`maximum wait-chain depth`）。与 `AL_RECURSION_LIMIT` 同款解析器。显式设置优先于任何构建型默认。见 `lang/c/vm/core/mn/scheduler.cc`、`tests/coroutine/test_co_wait_chain_native_stack.al`。 |
| `AL_EV_DBG` | 未设置 | 事件循环逐事件取证开关（任意非空值启用）：每次 kevent 返回打印 `[EVDBG]` 行（ident/filter/data/flags），永久正值的 EVFILT_READ data = 无人排空的 fd（自旋源定位）。见 `lang/c/vm/event_loop.cc`。 |
| `AL_JITSTATS` | 未设置 | JIT 逐 trace 统计：设为 `1` 后录制器按 trace 记录指令/出边/中止计数，进程退出时打印汇总（诊断用途；与 `AL_JIT=0` 组合可对照录制开销）。见 `lang/c/jit/jit_stats.h`。 |
| `AL_EXC_TRANSPORT` | 未设置 | 异常跨 VM 边界的传输实现选择器：未设置或任意非 `legacy` 值 = 现代槽位传输（默认）；`legacy` = 回退 C++ 异常传输（旧行为保险开关）。见 `lang/c/vm/core/ops/control.cc`。 |

### 19.8 CLI 选项预置

| 环境变量 | 默认值 | 说明 |
|----------|--------|------|
| `AL_OPTIONS` | 未设置 | 预置管控选项（空格分隔），启动时先于命令行参数应用；命令行同名选项覆盖，清单类选项叠加。只接受管控选项，出现其他内容直接报错退出；设置后 stderr 打印一行 `Picked up AL_OPTIONS=...`。打包后的单文件程序不读取该变量。语义与约束见 §20.11。 |

---

## 20. 执行管控（能力门控与资源预算）

本章定义面向 agent 宿主的脚本执行治理：能力默认可拒、资源可预算、宿主的终止手段不可被脚本抵消。普通运行（无管控选项）不受任何影响——全信任语义与既有版本完全一致。

### 20.1 威胁模型与职责边界

执行管控定位为**治理层**：约束 AI 生成代码的失控行为、限制 agent 的影响范围；它不是对抗恶意攻击者的安全边界——后者需要 OS 级沙箱（Landlock/Seatbelt/AppContainer）与容器隔离配合。两条能力边界：

- `--allow-run` ≈ `--allow-all`：子进程以自身全权运行，语言层无法约束其内部行为
- `--allow-native` 列出的模块直发系统调用，语言层门控对其内部行为无效

管控配置为宿主注入（CLI 选项在 VM 构造前定型），脚本代码不可变更：`os.setEnv` 对门控配置无影响面。

### 20.2 门控开启后的默认行为

普通运行完全放行（seat belt）。`--permission` 开启门控后，未显式授予的操作一律拒绝：

- 文件系统读写、网络连接/监听、环境变量读写、子进程（`run.spawn`）、`eval`、`signal`、`exit.handler`、`terminal`、`gc.collect` 全部默认拒绝，逐项以 `--allow-*` 显式授予（见 §20.3）
- **原生模块导入默认放行**（`native.load`）：标准库本身经 dlopen 装载（`import fs` 必须可用），函数级 fs/net/env 门才是真正的边界；`--no-native` 可整体关闭（含标准库）
- `exit`/`exit.handler`：`exit()` 成为宿主的终止手段（不可被脚本捕获，`finally` 块照常执行）；`registerExitHandler` 默认拒绝，`--allow-exit-handler` 显式授予
- 信号保护表生效（见 §20.5）
- `--timeout-ms` 隐式开启门控；`--max-*` 配额不会

典型场景的选项组合（agent 沙箱、只读执行、受限网络客户端等）见 §20.11 配方表。

### 20.3 能力门控

`--permission` 开启门控后，副作用 API 经调用边界映射到能力检查：

| 能力名 | 覆盖 API | 授予选项 |
|---|---|---|
| `fs.read` | fs 读族（open/readFile/stat/listDir/walk/...） | `--allow-fs=<dir>` / `--allow-fs-read=<dir>` |
| `fs.write` | fs 写族（writeFile/remove*/rename/copy*/mkDir/chmod/...）、`os.chDir`/`os.chmod` | `--allow-fs=<dir>` / `--allow-fs-write=<dir>` |
| `net.connect` | `socket.tcpConnect/dnsResolve/udpSendTo`、http 客户端动词 | `--allow-net=<host>` / `--allow-net-connect=<host>` |
| `net.listen` | `socket.tcpListen/udpBind`、`http.server` | `--allow-net=<host>` / `--allow-net-listen=<host>` |
| `env.read` / `env.write` | `os.getEnv` / `os.setEnv`/`os.unsetEnv` | `--allow-env=<var>` / `--allow-env-read=<var>` / `--allow-env-write=<var>` |
| `run.spawn` | `os.system/popen/spawn`、`pty.spawn`、`os.kill` | `--allow-run`（无条件拒绝：`--no-run`） |
| `native.load` | 原生模块装载（dlopen 与内建绑定） | `--allow-native=<mod>` / `--no-native` / `--deny-native=<mod>` |
| `eval` | `eval`/`exec`/`debug.printExpr` | `--allow-eval`（无条件拒绝：`--no-eval`，优先于授予与 `-A`） |
| `signal` | `signal.enableSignals/waitSignal`（非保护信号） | `--allow-signal` |
| `exit.handler` | `registerExitHandler` | `--allow-exit-handler`（门控默认拒绝） |
| `terminal` | `setRawMode`/`feedInput`/`readRaw` | `--allow-terminal` |
| `gc.collect` | `gc.collect` | `--allow-gc-collect` |

判定顺序：先查无条件拒绝选项（`--no-*`，覆盖全部 13 个能力种类）与拒绝清单（`--deny-*`），命中即拒绝——`-A` 和任何授予都不能解除；其次看 `-A`，未被无条件拒绝时全部放行；门控开启后，未显式授予的操作一律默认拒绝，`--allow-*` 逐一放行。`--deny-fs`/`--deny-net`/`--deny-env` 对读写双向生效；fs/net/env 各自的方向拆分选项只影响本方向，旧三选项（`--allow-fs`/`--allow-net`/`--allow-env`）保持读写同时授予的语义。

路径规则硬约束：所有路径先做符号链接解析（weakly_canonical）再与规则比较，deny 规则永远优先于 allow；目录前缀按路径段匹配（`/data` 不匹配 `/database`）。

主机规则：`--allow-net=example.com` 精确匹配，`.example.com` 后缀匹配任意子域；URL/host:port 形态的端点先剥离 scheme/path/port 再比较。

拒绝抛可捕获的 `CapabilityError`（见 §8.3.5.15），携带 `.capability` 与 `.resource`。审计模式（`--permission-audit`）不拒绝，改为向 stderr 输出一行结构化事件：

```
[CAPABILITY-AUDIT] {"capability":"fs.write","resource":"...","line":N}
```

已通过检查后打开的句柄不回收（revoke 语义与 Node 一致，文档明示）。

### 20.4 --no-eval solo 门

`--no-eval` 仅拒绝动态求值（`eval`/`exec`/`debug.printExpr` 抛 `CapabilityError`），资源门（fs/net/env/spawn/native.load/signal）保持开放——宿主可以只拆掉动态求值能力，而不必让全部资源都默认拒绝。

### 20.5 信号保护表

门控模式下，`SIGTERM`/`SIGINT`/`SIGQUIT`/`SIGUSR1`/`SIGUSR2` 为宿主的紧急终止手段与取证通道：`signal.enableSignals`/`signal.waitSignal` 对这些信号一律抛 `CapabilityError`（`--allow-signal` 也不豁免）。其余信号需 `--allow-signal` 授予。非门控模式语义不变。

### 20.6 原生模块装载门

门控模式下默认允许导入原生模块（函数级门是真正的边界）；`--no-native` 禁止一切装载（含标准库原生模块）；`--allow-native=<mod>` 列表收窄为白名单。拒绝抛 `CapabilityError`（能力名 `native.load`）。

### 20.7 墙钟预算（--timeout-ms）

`--timeout-ms <MS>` 设定进程级墙钟总预算。到期交付语义分两档：

- **软（默认）**：交付**一次**可捕获的 `BudgetExceededError`（`.kind = "time"`）——捕获后脚本可优雅收尾；预算一次性，交付后不再重复触发
- **硬（`--timeout-hard`）**：超限走看门狗终态（完整诊断 dump + `abort()`），派发节拍点与 sysmon 轮询线程双路检查——卡在长原生调用中也能终止

退出码：软超限未捕获 = 1；硬超限 = 信号终止（POSIX SIGABRT）。

### 20.7.1 资源配额（--max-* 选项）

配额独立于门控（不带 `--permission` 也生效），全部交付可捕获异常：

| 选项 | 配额 | 触发点 | 交付 |
|---|---|---|---|
| `--max-output-bytes <N>` | fd 1 输出量（eprint/stderr 不计入） | stdout 协作写路径单点计数 | `BudgetExceededError`（kind `"output"`） |
| `--max-fs-bytes <N>` | 单次 fs 写大小（writeFile/writeBytes/appendFile 的内容参数） | fs 写调用边界（先于任何副作用） | `BudgetExceededError`（kind `"fs"`） |
| `--max-coroutines <N>` | 活协程数量上限 | 协程创建漏斗（spawn 站点） | `BudgetExceededError`（kind `"coroutines"`） |
| `--max-heap <N>` | GC 堆占用量（slab 页 × 64KB） | 派发节拍点（墙钟预算同路） | `BudgetExceededError`（kind `"heap"`，每次运行交付一次） |

### 20.8 审计模式

`--permission-audit` 把一切"本应拒绝"的判定改为 stderr 事件行（§20.3 格式），供 agent 宿主做行为画像与"先观测后收紧"的推广路径。事件不进 stdout，不污染程序输出。

### 20.9 运行时 capability API（`import capability`）

脚本可在运行时查询与收窄自身的权限（"启动后降权"的正式途径）：

| 函数 | 语义 |
|---|---|
| `capability.query(cap, resource?)` | 当前策略下该能力是否已授予（返回 bool；审计模式下返回 true——审计不拒绝） |
| `capability.request(cap, resource?)` | 非门控运行 = 已拥有（true）；门控非交互运行 = 无提示通道，返回 false（fail-closed；交互式 prompt 随 permission broker 集成提供） |
| `capability.revoke(cap, resource?)` | **不可逆收窄**：fs/net/env 传入 resource = 精确拒绝该项（路径/主机/变量名）；resource 缺省 = 整门拒绝；`native.load` 传模块名 = 精确拒绝该模块（deny 优先于 `--allow-native` 与白名单）。已打开的句柄不回收（与 Node revoke 语义一致） |

`cap` 取 §20.3 的能力名（`fs.read`/`fs.write`/`net.connect`/`net.listen`/`env.read`/`env.write`/`run.spawn`/`native.load`/`eval`/`signal`/`exit.handler`/`terminal`/`gc.collect`）。未知能力名抛 `ValueError`。撤销清单先于门控检查——**非门控运行中的 revoke 同样生效**；撤销不可撤销（irreversible），后续 `--allow` 选项无法恢复。

#### 运行时调低配额与预算（setQuota / quota / shortenTimeout / setSliceBudget / sliceBudget）

配额与预算类旋钮同样支持运行时收窄（只降不升，立即生效，非门控运行同样生效）：

| 函数 | 语义 |
|---|---|
| `capability.setQuota(kind, ceiling)` | 调低资源配额上限；`kind` ∈ `output`/`fs`/`coroutines`/`heap`（对应 `--max-output-bytes`/`--max-fs-bytes`/`--max-coroutines`/`--max-heap`）。`ceiling` 必须为正且严格小于当前值（当前 0 = 无限时任意正值均可）；下一次检查即按新上限执行 |
| `capability.quota(kind)` | 只读查询当前上限（0 = 无限） |
| `capability.shortenTimeout(ms)` | 缩短墙钟预算：`deadline = min(当前 deadline, now+ms)`；宿主未设预算时即脚本自设预算（同为收窄）。软预算的"一次交付"语义不变，硬预算保持硬终态 |
| `capability.setSliceBudget(ms)` | 调低协程片墙钟预算（调度公平性旋钮；默认 2ms，下限 1ms，逐片生效） |
| `capability.sliceBudget()` | 只读查询当前片预算（ms） |

加宽方向（调高配额、延长/解除超时、调高片预算）一律抛 `ValueError`——脚本侧永远只收窄，不可逆；嵌入宿主（C++ `SetCapabilityPolicy`/`SetResourceQuotas`）不受此限。并发收窄按单调最小值合并（CAS），M:N worker 并发调用不会把已收窄的上限调回去。

### 20.10 静态能力预扫描（`al --capability-scan <script>`）

运行前的能力清单：token 扫描脚本（并跟随一层同目录 .al sibling 导入），把模块限定调用映射到 §20.3 的能力词汇，输出 JSON manifest：

```json
{"capabilities":[{"capability":"fs.read","source":"fs.readFile"},{"capability":"run.spawn","source":"os.system"}]}
```

扫描采取**超集近似**——语法上出现的调用即计入需求（宿主据此生成 `--allow-*` 参数或人工审查）；不执行任何脚本代码。无能力映射的导入（如 `import time`）不产生条目。经局部变量中转的模块调用（接收者来自 `m = f` 这类赋值）同样计入超集：接收者能解析到模块时，扫描无法归属的成员名会把该模块的全部能力词汇计入清单。

### 20.11 典型场景与命令组合（配方表）

本章的选项按操作逐项拆分：每种能力都有对应的授予选项（`--allow-*`）与无条件拒绝选项（`--no-*`），路径、主机、环境变量另有一组精确拒绝的清单选项（`--deny-*`）。下表按场景给出常用组合。语言本身不提供预设选项——agent 沙箱、只读执行这类场景，都是这几组选项的组合。

**阅读配方前需要知道的几点**：

- 判定顺序：`--no-*` 与 `--deny-*` 最优先，`-A` 其次，然后是 `--allow-*` 授予与默认拒绝
- 无条件拒绝选项在**非门控运行同样生效**（与运行时 `capability.revoke` 的语义一致）；`-A` 不能解除任何无条件拒绝
- 门控开启后默认拒绝的操作：文件系统读写、网络连接/监听、环境变量读写、子进程、`eval`、`signal`、`exit.handler`、`terminal`、`gc.collect`；原生模块导入默认放行（`--no-native` 可关闭）
- 整域放行要写成空值形式（如 `--allow-fs-read=`）：带值选项后面如果直接跟脚本文件名，会被当作选项自己的参数
- 解释器自身的选项都写在脚本路径之前。脚本路径之后的参数（包括以 `-` 开头的）都传给脚本，解释器不再解析——把选项写在脚本路径之后是常见错误，表现为该选项不起作用。需要给脚本传以 `-` 开头的参数时，用 `--` 分隔
- 管控选项（`--permission`、`--allow-*`、`--deny-*`、`--no-*`、`--max-*`、`--timeout-*`、`--capability-scan`、`-A`）写在脚本路径之后时，解释器会在 stderr 打印一行警告（照常透传给脚本）；这类选项不起作用，应当改写命令行
- 环境变量 `AL_OPTIONS` 可以预置管控选项（空格分隔），启动时先于命令行参数应用，命令行同名选项覆盖它，清单类选项两者叠加。只接受管控选项，出现其他内容直接报错退出；设置后 stderr 打印一行 `Picked up AL_OPTIONS=...`。打包后的单文件程序不读取该变量
- 注意 `--timeout-ms` 会顺带开启门控；`--max-*` 配额不会
- 只读运行若要求连 `.alc` 编译缓存也不写入磁盘，再加 `--bytecode-cache=disable`

#### agent 沙箱

| 场景 | 命令 |
|---|---|
| 标准 agent 沙箱 | `al --permission --timeout-ms=600000 --timeout-hard app.al` |
| agent + 文件工作区 | `al --permission --allow-fs=<workdir> --timeout-ms=600000 --timeout-hard app.al` |
| agent + 白名单网络 | `al --permission --allow-net-connect=api.example.com --timeout-ms=300000 --timeout-hard app.al` |
| agent + 白名单原生模块 | `al --permission --allow-native=json --allow-native=re --timeout-ms=600000 --timeout-hard app.al` |
| agent + 解锁退出钩子 | `al --permission --allow-exit-handler --timeout-ms=600000 --timeout-hard app.al` |
| agent + 解锁动态求值 | `al --permission --allow-eval --timeout-ms=600000 --timeout-hard app.al` |

#### 只读执行

| 场景 | 命令 |
|---|---|
| 整个文件系统与环境变量只读（可再被 `--allow-*` 放行） | `al --permission --allow-fs-read= --allow-env-read= app.al` |
| 只读的严格形式（`-A` 与后续授予也无法恢复写权限） | `al --permission --allow-fs-read= --allow-env-read= --no-fs-write --no-env-write app.al` |
| 只读 + 单点输出目录 | `al --permission --allow-fs-read= --allow-env-read= --allow-fs-write=<outdir> app.al` |
| 只读 + 隐藏敏感子树 | `al --permission --allow-fs-read= --allow-env-read= --deny-fs=<secrets-dir> app.al` |
| 严格只读（连编译缓存都不写入磁盘） | `al --permission --allow-fs-read= --allow-env-read= --bytecode-cache=disable app.al` |
| 只读 + 单变量环境白名单 | `al --permission --allow-fs-read= --allow-env-read=API_TOKEN app.al` |
| 只读 + 禁网 | `al --permission --allow-fs-read= --allow-env-read= --no-net-connect --no-net-listen app.al` |

#### 网络受限

| 场景 | 命令 |
|---|---|
| 单主机 API 客户端 | `al --permission --allow-net-connect=api.example.com app.al` |
| 子域批量授权（`.suffix` 规则） | `al --permission --allow-net-connect=.example.com app.al` |
| 本地服务监听 | `al --permission --allow-net-listen=127.0.0.1 app.al` |
| 所有主机可监听 | `al --permission --allow-net-listen= app.al` |
| 仅监听、禁止外连（webhook 接收器） | `al --permission --allow-net-listen= --no-net-connect app.al` |
| 连接与监听全部禁止 | `al --permission --no-net-connect --no-net-listen app.al` |
| 放行所有主机、拒绝个别主机 | `al --permission --allow-net= --deny-net=evil.example.com app.al` |

#### 文件系统受限

| 场景 | 命令 |
|---|---|
| 构建脚本（工作区可读写 + 子进程） | `al --permission --allow-fs=<builddir> --allow-run app.al` |
| 配置读 / 输出写分离 | `al --permission --allow-fs-read=<confdir> --allow-fs-write=<outdir> app.al` |
| 追加日志型（整个文件系统可读，仅日志目录可写） | `al --permission --allow-fs-read= --allow-fs-write=<logdir> app.al` |
| 只写不读（如把机密数据写入指定目录） | `al --permission --allow-fs-write=<dir> --no-fs-read app.al` |
| 保护源码子树（工作区内单路径禁写） | `al --permission --allow-fs=<dir> --deny-fs=<dir>/src app.al` |
| 纯计算（文件系统全部禁止） | `al --permission --no-fs-read --no-fs-write app.al` |

#### 环境变量

| 场景 | 命令 |
|---|---|
| 单变量注入读取 | `al --permission --allow-env-read=API_TOKEN app.al` |
| 全读禁写（容器配置面） | `al --permission --allow-env-read= --no-env-write app.al` |
| 写白名单（子进程环境准备） | `al --permission --allow-env-read= --allow-env-write=MY_APP_HOME app.al` |
| 双变量双向授予 | `al --permission --allow-env-read=API_TOKEN --allow-env-write=APP_MODE app.al` |

#### 子进程 / 原生模块 / 动态求值

| 场景 | 命令 |
|---|---|
| 工具链放行（构建/打包） | `al --permission --allow-fs=<dir> --allow-run app.al` |
| 禁用子进程，且 `-A` 也无法放行 | `al -A --no-run app.al` |
| 原生模块白名单 | `al --permission --allow-native=json --allow-native=re app.al` |
| 禁单个原生模块 | `al --permission --deny-native=ffi_ext app.al` |
| 禁动态求值但资源开放（solo 门） | `al --no-eval app.al` |
| 门控 + eval 例外 | `al --permission --allow-eval app.al` |
| 禁 gc.collect / 终端 raw-mode | `al --permission --no-gc-collect --no-terminal app.al` |

#### 资源限流（配额可独立于门控使用）

| 场景 | 命令 |
|---|---|
| CI 单测限流 | `al --max-coroutines=64 --max-output-bytes=1000000 app.al` |
| 内存受限长任务 | `al --max-heap=536870912 --timeout-ms=3600000 app.al` |
| 输出防刷屏 | `al --max-output-bytes=100000 app.al` |
| fs 单次写量限流 | `al --max-fs-bytes=1000000 app.al` |
| 限流 + 硬超时 | `al --max-coroutines=64 --timeout-ms=10000 --timeout-hard app.al`（注意：`--timeout-ms` 会隐式开门控） |

#### 审计与观测

| 场景 | 命令 |
|---|---|
| 先观测后收紧 | `al --permission --permission-audit app.al`（按 stderr 审计行逐步加 `--allow-*`） |
| 宿主事件流集成 | `al run --json --permission app.al`（events 数组，见 §20.8） |
| 静态能力门禁（不执行） | `al --capability-scan app.al`（见 §20.10） |
| 审计 + 工作区 | `al --permission --permission-audit --allow-fs=<dir> app.al` |

#### 运行时降权（脚本内主动收窄，见 §20.9）

| 场景 | 组合 |
|---|---|
| 启动放行 + 自初始化后降权 | `al --permission --allow-fs=<dir> --allow-net=api.example.com app.al`，脚本初始化完成后 `capability.revoke("fs.write")` / `capability.revoke("net.connect")` |
| 预算内自缩短 | 脚本内 `capability.shortenTimeout(30000)` |
| 运行时收紧内存 | 脚本内 `capability.setQuota("heap", 268435456)` |
| 收紧协程片预算 | 脚本内 `capability.setSliceBudget(1)` |

---

## 21. ALang 语言底层设计与运行时架构

本节描述 ALang 语言的底层实现架构，包括编译管线、执行模型、值表示、内存管理和即时编译（JIT）等核心运行时特性。

### 21.1 编译与执行管线

ALang 程序的执行流程为经典的 词法分析 → 语法分析 → 字节码编译 → VM 解释执行 四阶段管线：

```
源代码 (.al)
  → Lexer (词法分析, 生成 Token 流)
  → Parser (语法分析, 生成 AST)
  → Compiler (字节码编译, 生成 Code 对象 + InstCall 指令序列)
  → Bytecode Optimization Passes (编译后优化, 指令融合/特化)
  → VM (堆栈式字节码解释器, 执行 InstCall 指令)
```

各阶段职责：

| 阶段 | 输入 | 输出 | 主要工作 |
|------|------|------|----------|
| Lexer | `.al` 源文件或代码字符串 | Token 流（含缩进级别跟踪，自动插入 `}` 闭合块） | 词法分析、关键字/运算符/字面量识别、缩进块闭合 |
| Parser | Token 流 | AST（抽象语法树） | 递归下降解析、表达式/语句/函数/类/图节点构建 |
| Compiler | AST | `Code` 对象数组 + `InstCall` 指令序列 | Visitor 模式遍历 AST、符号池/常量池构建、字节码生成 |
| Pass Manager | `Code` 对象 | 优化后的 `Code` 对象 | 15 个编译后优化 Pass（指令融合、类型特化等，见下表） |
| VM | `Code` 对象数组 | 程序执行结果 | 堆栈式字节码解释执行、GC、异常处理、协程调度 |

编译后优化 Pass（15 个，按执行顺序）：

| # | Pass | 优化模式 | 融合/特化指令 | 效果 |
|---|------|----------|----------|------|
| 1 | IncLocalFusion | 4 → 1 | `IncLocalInt`/`IncLocalFloat`/`IncLocal` | `LoadLocal+LoadConst+BinaryAdd+StoreLocal` → 单条增量指令 |
| 2 | ArithAugLocalFusion | 4 → 1 | `DecLocalInt`/`MulLocalInt`/`DivLocalInt` | 局部变量与常量复合赋值（`-=`/`*=`/`/=`） |
| 3 | CompareLocalLocalFusion | 4 → 1 | `CompareLocalLocalJumpFalse` | 两个局部变量比较 + 条件跳转 |
| 4 | CompareJumpFusion | 4 → 1 或 2 → 1 | `CompareJumpTrue`/`False`/`CompareLocalConstJumpFalse` | 比较与跳转融合，跳过中间 bool Slot |
| 5 | BinaryConstFusion | 2 → 1 | `BinaryAddConst`/`BinarySubConst`/等 | `LoadConst+BinaryOp` → 常量二元运算 |
| 6 | ReturnFusion | 2 → 1 | `LoadLocalReturn`/`BinaryAddReturn` | 返回值加载与返回指令融合 |
| 7 | ArithLocalFusion | 4 → 1 | `ArithAddLocal`/`ArithSubLocal`/等 | 两个局部变量算术运算 + 存回局部变量 |
| 8 | TailCallOptimization | 2 → 1 | `TailCallSelf` | 自递归尾调用 → 复用当前帧 |
| 9 | StoreLocalFast | 1 → 1 | `StoreLocalFast` | 函数内 StoreLocal → 跳过模块对象检查 |
| 10 | AttrImmFusion | 1 → 1 | `LoadAttrImm`/`StoreAttrImm` | `LoadAttr`/`StoreAttr` → 内联 flat attr index |
| 11 | TypeSpecializeBinary | 1 → 1 | `BinaryAddInt`/`BinarySubInt`/`BinaryMulInt`/`BinaryModInt` | 类型栈跟踪，将通用二元运算特化为 int 版本 |
| 12 | CallMethodImmFusion | 回溯合并 | `LoadLocalCallMethodImm` | `LoadLocal+[args]+CallMethodImm` → 单条融合指令 |
| 13 | LoadLocalAttrImmFusion | 2 → 1 | `LoadLocalAttrImm` | `LoadLocal+LoadAttrImm` → 单条融合指令 |
| 14 | LoadLocalStoreAttrImmFusion | 回溯合并 | `LoadLocalStoreAttrImm` | `LoadLocal+[value]+StoreAttrImm` → 单条融合指令 |
| 15 | LoadAttrReturnFusion | 2 → 1 | `LoadAttrReturn` | `LoadAttrImm+ReturnVal` → 单条融合指令 |

Pass 顺序由 `Compiler::BuildDefaultPassPipeline`（`compiler.cc:150-187`）固定，长匹配 Pass 必须先于可能消耗相同指令的短匹配 Pass（如 `ArithAugLocalFusion` 必须在 `BinaryConstFusion` 之前）。若任一 Pass 报告 `changed=true`，所有分析结果失效并重跑。

### 21.2 执行模型

ALang 使用 堆栈式字节码解释器（Stack-based Bytecode Interpreter）作为主要执行引擎。

执行特性：

- 解释执行：VM 直接解释执行字节码指令，无需预先编译为机器码
- 堆栈式架构：每个函数调用对应一个 Frame，Frame 内含 operand stack（`slots`）和 local variables（`vars`）
- 计算 goto 分派：在 GCC 编译器下使用 `goto *dispatch_table[instType]` 实现指令分派，比 switch/case 约 15-25% 更快；非 GCC 编译器回退到 switch/case
- 协程分片调度：VM 以 2ms 墙上时间预算（`kCoroSliceTimeBudgetMs`）为切片切换协程，切片内无指令数上限，支持 I/O 阻塞的异步协作调度；嵌套原生回调超耗预算时在下一时间片边界立即让出
- 指令指针缓存：`ip_`/`ipEnd_` 直接指向当前指令数组，避免三级间接寻址
- 内联缓存：LoadName/StoreName 使用 `unordered_map<(codeIndex<<32)|pc, ...>` 缓存，命中时跳过作用域链遍历
- 自递归快路径：CallDirect 指令在目标函数与当前函数相同时复用 Frame，避免 PushFrame/PopFrame 开销

指令格式（InstCall）：

```c
struct InstCall {
  Inst inst;         // 指令类型枚举（64 基础 + 38 优化 = 102 种，另有 Inst_End 哨兵）
  ssize_t offset;    // 操作数：常量池索引、跳转目标、位打包多字段等
  ssize_t lineno;    // 源代码行号
  int colStart;      // 列起始（-1 = 未知）
  int colLen;        // 列长度（-1 = 未知）
};
```

`offset` 字段根据指令类型编码不同含义，优化指令常将多个字段位打包：

| 指令 | offset 编码 |
|------|-------------|
| `LoadConst`/`LoadLocal`/`StoreLocal` | 简单索引 |
| `CallDirect` | `(codeIndex << 32) | argc` |
| `CallDirectLocalConstSub` | `(codeIndex << 32) | (localIndex << 16) | constIndex` |
| `IncLocalInt` | `(localIndex << 16) | constIndex` |
| `CompareLocalConstJumpFalse` | `(compareOp << 56) | (localIndex << 40) | (constIndex << 24) | jumpTarget` |
| `ArithAddLocal` | `(a << 16) | b`（a、b 为局部变量索引） |

### 21.3 值表示（Slot）

ALang 的所有运行时值使用 NaN-boxing 编码，将类型标签嵌入 IEEE 754 双精度浮点数的 NaN 尾数位中，整个 Slot 仅占 8 字节。

```cpp
// Slot 使用 uint64_t 存储值 + 类型标签（8 字节）
// 高 16 位（bits 48-63）= 类型标签
// 低 48 位（bits 0-47）= 值数据（或指针）
//
// Int 编码（内联，kTagInt = 0xFFFC << 48）:
//   值 = 48 位有符号整数（补码），范围 [-2^47, 2^47-1] ≈ [-1.4e14, 1.4e14]
//
// Int 编码（堆装箱，kTagInt64Box = 0x7FFC << 48）:
//   超出内联 Int47 范围的 int64 自动装箱：低 48 位 = GcBytes 指针（48 位掩码），
//   GcBytes.data 中保存完整 8 字节 int64（范围 [-2^63, 2^63-1]）。
//   装箱值由 GC 引用计数管理，参与普通的拷贝/析构生命周期。
//
// Double 编码:
//   当值是一个规范 NaN（IEEE 754 NaN + 高 16 位为 kTagInt 等已知标签）时，
//   解码为 Int/Object/等类型；否则直接按 IEEE 754 双精度浮点解释。
//   硬件生成的 NaN 一律规范化为 0x7FF8，保证 0x7FFC（kTagInt64Box）唯一。
//
// Object/Ptr 编码（kTagObject = 0xFFF1 << 48）:
//   低 48 位 = 对象指针（实际地址 & 48 位掩码）
```

Nan-boxing 布局：

```
 63  62  61  60  59  58  57  56  55  54  53  52  51  50  49  48  47 --- 0
+---+---+---+---+---+---+---+---+---+---+---+---+---+---+---+---+---------+
| 标签 (16 bits) ...                                                      |
+------------------------------------------------------------------+------+
                                                                    ^ 值/指针
```

`kTagInt` = `0xFFFC << 48` — 整数标签。值为 48 位有符号整数（补码编码）。
`kTagObject` = `0xFFF1 << 48` — 对象指针。值为实际指针 & 48 位掩码，解码时按掩码还原。

整数范围（Int47 内联 + 堆装箱双表示）：

内联整数使用低 48 位编码（bit 47 为符号位），可直接表示：

$$-2^{47} \leq n \leq 2^{47}-1 \quad (\approx -1.4 \times 10^{14} \text{ ~ } 1.4 \times 10^{14})$$

超出该范围的整数自动切换为堆装箱表示（`kTagInt64Box`）：Slot 低 48 位指向一个
GC 管理的 `GcBytes`，其中存放完整 8 字节 int64，因此 `int` 的完整值域为：

$$-2^{63} \leq n \leq 2^{63}-1$$

关键行为：

- 透明性：内联/装箱对语言层完全透明。赋值、传参、容器存取、相等比较（值相等，
  与编码方式无关）均自动处理，`type()` 始终返回 `"int"`
- 精确算术：int64 加/减/乘按二补码环绕（`INT64_MAX + 1 == INT64_MIN`），除法与
  求模向零截断（`INT64_MIN % -1 == 0`，规避硬件陷阱）
- GC 生命周期：装箱值由引用计数 + mark-sweep 双重保护，在容器、全局变量、
  栈帧中存活安全
- JIT 安全边界：trace 编译时若算术/存储结果超出 Int47、或遇到装箱值，一律
  side-exit 回退到解释器（x86 与 arm64 均有对应的 tag guard 与 shl/sar 范围检查），
  不会截断
- 字面量同样支持完整 int64 范围（含 `9223372036854775807` 与 `-9223372036854775808`）

类型标签表（`vm.h` TagValue 枚举；所有指针型载荷均为实际指针 & 48 位掩码 `kPtrMask`，解码时按掩码还原）：

| 标签值 (bits 48-63) | 主标签枚举 | 值域（bits 0-47） |
|---------------------|-----------|-------------------|
| `0xFFF0` | `kTagMisc` | 子标签（bits 47:44）+ 载荷（bits 43:0）：void / bool / ops / intrinsic / native_class 等非指针值 |
| `0xFFF1` | `kTagObject` | `Object*`（list/dict/set 由 Object 内的数据指针区分） |
| `0xFFF2` | `kTagString` | `GcString*` |
| `0xFFF3` | `kTagFunction` | `CallableExt*`（函数） |
| `0xFFF4` | `kTagGraph` | `CallableExt*`（图） |
| `0xFFF5` | `kTagClass` | `CallableExt*`（类） |
| `0xFFF6` | `kTagNativeFunc` | `NativeFuncExt*`（原生模块 C 函数） |
| `0xFFF7` | `kTagCoro` | `HeapFrame*`（协程帧） |
| `0xFFF8` | `kTagException` | `ExceptionInfo*`（异常元数据） |
| `0xFFF9` | `kTagTypeType` | `GcString*`（类型描述符） |
| `0xFFFA` | `kTagPtr` | `void*`（原始不透明指针） |
| `0xFFFB` | `kTagTensor` | `void*` 或 `Object*`（张量数据） |
| `0xFFFC` | `kTagInt` | 内联 48 位有符号整数（Int47，bit 47 为符号位） |
| `0x7FFC` | `kTagInt64Box` | `GcBytes*`（box 内保存完整 int64） |
| `0xFFFD` | `kTagInternedString` | `GcString*`（驻留字符串，借用引用，无 GcRef/GcUnref） |
| `0xFFFE` | `kTagBytes` | `GcBytes*` |
| `0xFFFF` | `kTagIterator` | `Iterator*`（惰性迭代器） |
| 非 NaN | — | IEEE 754 double（SlotFloat） |

> module 没有独立的主标签，模块是 `kTagObject` 指向的 `Object`（`type()` 返回 `"module"` 的派生区分）。

设计要点：

- NaN-boxing：Slot 仅 8 字节，利用 IEEE 754 NaN 的尾数区编码非浮点类型。缓存效率高、值传递开销小
- Int47 内联 + 堆装箱双表示：常用范围（列表索引、计数器、常规数学运算）零堆分配内联；超出范围自动装箱为完整 int64，精度不降级（不转 float）
- GC 引用计数：Slot 的拷贝构造/析构函数自动调用 `GcRef`/`GcUnref` 管理 GC 对象的引用计数（含 int64 堆装箱）
- 公共 API：外部 C API 使用带 `strLen` 字节长度尾域的 `LangSlot`（显式标签+联合体；字符串槽按长度携带内嵌 NUL），与内部 8 字节 `Slot` 通过 `ConvertVmSlotToLangSlot`/`ConvertLangSlotToVmSlot` 双向转换

SlotType 枚举（`vm.h`）：

| SlotType | `.name` 字符串 | 用途 |
|---------|----------------|------|
| `SlotInvalid` | `"invalid"` | 哨兵：未初始化或无效值 |
| `SlotFunction` | `"function"` | 用户定义函数（Code 引用） |
| `SlotGraph` | `"graph"` | 图定义（tensor 计算图） |
| `SlotClass` | `"class"` | 类对象（可实例化的 Code） |
| `SlotModule` | `"module"` | 已导入模块的命名空间对象 |
| `SlotObject` | `"object"` | 对象实例（含可选 listData/dictData/setData） |
| `SlotBool` | `"bool"` | 布尔值 |
| `SlotInt` | `"int"` | 整数：Int47 内联或堆装箱 int64（双表示） |
| `SlotFloat` | `"float"` | IEEE 754 双精度浮点 |
| `SlotString` | `"str"` | GC 管理字符串（GcString 指针） |
| `SlotBytes` | `"bytes"` | 字节串（GcBytes 指针） |
| `SlotPtr` | `"ptr"` | 原始 `void*` 指针（无 GC） |
| `SlotTensor` | `"tensor"` | 张量（计算图运行时） |
| `SlotVoid` | `"void"` | 无值标记 |
| `SlotOps` | `"ops"` | tensor 运算符模块（`ops.matmul` 等） |
| `SlotIntrinsic` | `"intrinsic"` | 内置函数引用 |
| `SlotTypeType` | `"type"` | `type()` 返回的类型描述符 |
| `SlotCoro` | `"coro"` | 协程句柄（`co Func()` 的返回值） |
| `SlotNativeFunc` | `"native_func"` | 原生模块中的 C 函数 |
| `SlotException` | `"exception"` | 异常信息（捕获时的元数据） |
| `SlotNativeClass` | `"native_class"` | 原生类（如 `Exception`） |
| `SlotIterator` | `"iterator"` | 惰性迭代器（iter/next 协议） |

`type(x)` 内置函数返回 `SlotTypeType` 类型值，其 `.name` 属性即为上表第三列字符串。`SlotObject` 在 `type()` 中会按 `listData`/`dictData`/`setData`/`classCodeIndex` 字段进一步区分返回 `"list"`/`"set"`/`"dict"`/`"class"`/`"module"`。

数值与资源限制：

| 项目 | 限制 | 说明 |
|------|------|------|
| int 范围 | -2^63 ~ 2^63-1（完整 int64） | Int47 内联 [-2^47, 2^47-1]，超出自动堆装箱（kTagInt64Box）；算术按二补码环绕 |
| float 精度 | IEEE 754 double (53 位有效数字) | 范围 ±1.8×10^308；含 NaN/Inf |
| 单行最大长度 | 无显式限制 | 词法器 `getline` 动态行缓冲（4096 上限出自早期定长缓冲实现，已不复存在；`tests/lexer/test_long_string_line.al` 固定该事实行为） |
| 表达式/块嵌套深度 | 默认 1000（`AL_PARSE_DEPTH` 可调） | 解析器递归上限，超限编译报错 `nesting too deep (limit N)`（见 §19.7） |
| 函数递归深度 | 默认 10000（`AL_RECURSION_LIMIT` 可调） | VM 帧深（含入口帧），超限抛可捕获 RuntimeError（见 §19.7） |
| 调用栈初始容量 | 64 帧 | `frameStack_` 初始 64，溢出翻倍扩容 |
| 字符串长度 | 无显式限制 | 受 GC 内存约束 |
| 列表大小 | 无显式限制 | 受 GC 内存约束 |
| 每函数最大局部变量 | 无显式限制 | 受符号池索引范围约束 |
| 每函数最大常量 | 无显式限制 | 受常量池索引范围约束 |
| JIT 最大 trace 长度 | 1024 IR 节点 | `kMaxTraceLength`（见 §21.6.8） |
| 协程时间片 | 2ms 墙上时间预算（无指令数上限） | `kCoroSliceTimeBudgetMs`（见 §14.3）；指令数预算仅压力模式使用（`AL_CO_SCHED_STRESS`，见 §19.7） |
| GC 默认阈值 | 100000 次分配 | `gc.h`（GcCollector 构造），可调（见 §19.2） |

### 21.4 堆栈帧（Frame）

每个函数调用对应一个 Frame，存储操作数栈、局部变量和执行状态：

```c
struct Frame {
  CodeType type;                   // CodeBlock/CodeFunction/CodeGraph/CodeClass/CodeModule
  size_t code;                     // codes_ 数组索引
  size_t pc;                       // 程序计数器
  SlotStack slots;                 // 操作数栈（定容栈结构，预分配槽位）
  std::vector<Slot> vars;          // 局部变量（索引 = 符号池索引）
  std::unique_ptr<std::unordered_map<std::string, Slot>> names;           // 模块级名称存储（按需分配）
  std::unique_ptr<std::unordered_map<std::string, ssize_t>> symbolIndex;  // 名称 → 变量索引（按需分配）
  Upvalue upvalues;              // 闭包 upvalue 指针数组
  Slot retainedCallable;           // 被调函数槽位的存活锚（防止临时闭包在栈弹出后被释放）
  Object *moduleObject;            // 模块命名空间对象
  bool returnModuleToCaller;       // 模块帧返回语义标记
  bool cacheModule;                // 模块缓存标记
  std::unique_ptr<std::unordered_map<std::string, Slot>> initializerOverrides;       // 类初始化参数覆盖（按需分配）
  std::unique_ptr<std::unordered_set<std::string>> usedInitializerOverrides;         // 已消费的初始化覆盖（按需分配）
  const InstCall *instsBase;       // 缓存的指令数组基指针
  size_t instsCount;               // 缓存的指令数量
  size_t numVars;                  // 缓存的符号数量
  size_t numArgs;                  // 缓存的参数数量
  std::unique_ptr<std::vector<size_t>> returnStack;  // 自递归调用返回地址栈（按需分配）
  std::unique_ptr<std::vector<Slot>> savedVars;      // 自递归调用保存的局部变量（按需分配）
};
```

帧池机制： Frame 存储在预分配的 `std::vector<Frame> frameStack_` 中（初始 64 个槽位，溢出时翻倍扩容）。`PushFrame` 复用已有槽位（调用 `clear()` 清空向量），避免反复分配/释放 Frame 对象。

### 21.5 垃圾回收（GC）

> 本节为实现视角。语言级内存语义、断环机制、`gc` 模块契约与泄漏治理见 §17。

ALang 的内存回收以引用计数（RC）为唯一生产回收路径，收集器为可选件（`AL_GC_MODE` 三值选择，见 §19.2）：

- 引用计数（Ref-Counting，主流程）：`GcRef`/`GcUnref` 即时释放 refcount=0 的对象（级联销毁：finalizer → 子槽释放 → 内存归还 slab）。绝大多数对象（包括全部非环垃圾）由 RC 路径回收
- `rc`（默认）：纯 RC。候选捕获与两套收集器全部关闭，回收轮降级为 drain-only 轮；refcount>0 的成环岛保留至进程退出，由 `AL_GC_STATS` 的 `report`/`preserve`/`strict` 令牌显形（岛报告落转储目录，不落 stderr）
- 候选式环收集器（`cycle`，生产可选）：以"降档不归零"（rc 2→1）为候选信号的 trial-deletion 环收集器，只回收 refcount>0 的成环岛，永不释放 rc>0 的非环对象，GC 严格退化，只作为环回收的最后手段。新生儿网络（birth pin + 屏障 prune，rc/cycle 两模式共用）兜住半构造临时量；嵌入宿主 teardown 由 host-teardown 门禁保护（`SetEmbedTeardown`）。弱持有审计已落地：stdout 协作写余量、extern shadow 等借用窗口均改为真实引用持有，候选快照的选项先清后放
- 标记-清除（Mark-Sweep，`full` 取证模式）：全局 mark-sweep，回收所有不可达对象（含循环引用），清除阶段无视 refcount。保留为泄漏侦测/取证后备（mem_suite 泄漏判定固定使用），生产路径不依赖
- 容器的内嵌数据结构持有真实引用：Object 的 listData/dictData/setData 挂靠时 `GcRef`、脱离时经 `DeferDataChildRelease` 延迟至下一个 safepoint 轮释放（借引用窗口保持有效，等价于旧孤儿清扫的生命周期模型）
- 新生儿网络（rc/cycle 模式）：`GcNew` 出生的对象自带一枚收集器持有的 birth pin；个真实引用经 ticket 机制释放 pin；从未被引用的新生儿由轮屏障 prune 退役选项与记账，对象本身保留至 VM teardown 整体释放，因为原生 handout 借用窗口（模块 API LangSlot 持有者、非参与者 I/O 线程）没有引用计数边，销毁不安全；保留量有界（仅构造中途抛出路径），迟到首引用仍经条目擦除正常释放 pin

GC 触发条件：
- 每次堆分配（`GcNew<T>`）递增 `allocCount_`
- 当 `allocCount_ >= gcThreshold_` 时请求一轮 safepoint 屏障收集
- 默认阈值 `100000`，默认增长因子 `2.0`（`gc.h` GcCollector 构造）

自适应阈值算法（`AdjustThreshold`，`gc.cc`）：
- 每次 `Collect()` 后，`gcThreshold_ = liveCount * growthFactor_`（最小 100）
- `liveCount` 由 RegisterObject/FreeObject 增量维护（O(1)，无全堆走查）
- 增长因子可通过 `AL_GC_GROWTH` 环境变量覆盖（见 §19.2）

固定阈值模式：设置 `AL_GC_THRESHOLD` 环境变量后，禁用自适应增长，使用固定阈值。适合需要可预测 GC 行为的场景（见 §19.2）。

轮次形态（safepoint 屏障内按 `AL_GC_MODE` 分派，见 §14.3/§19.2）：
- rc 模式 / drain-only 轮：newborn prune + 退役容器缓冲（SlabAlloc 延迟释放）+ 内嵌数据结构的 pin 释放，分配器 churn 不再要求完整收集；rc 模式下每个回收请求都走该形态
- 环收集轮（cycle 模式）：newborn prune + 候选子图试删
- 取证轮（full 模式）：全量 mark-sweep（`AL_GC_MODE=full` 显式选择）

延迟 GC：`gcDisableCount_ > 0` 时 GC 被延迟（`gc.cc`）。GC 开关是 VM 内部的 C++ 方法（`EnableGC`/`DisableGC`，配合 `GcGuard` RAII 守卫使用），不在原生模块 C API（`LangModuleApi`）中，原生模块无法直接控制 GC。延迟期间分配仍计 `allocCount_`，但 `Collect()` 不触发，直到 `gcDisableCount_` 归零后按需触发。

无法从 ALang 强制 GC：当前无 `gc.collect()` 内置函数或模块。GC 仅在分配达到阈值时自动触发。

GC 管理的对象类型：

| 类型 | GcType 枚举 | 说明 |
|------|-------------|------|
| Object | GcType_Object | 类实例/容器（含可选 listData/dictData/setData） |
| GcString | GcType_String | GC 管理字符串 |
| List | GcType_List | 列表底层数据 |
| Dict | GcType_Dict | 字典底层数据 |
| Set | GcType_Set | 集合底层数据 |
| GcBytes | GcType_Bytes | 字节串/int64 装箱载荷 |
| HeapFrame | GcType_HeapFrame | 协程帧（含完整调用栈） |
| ExceptionInfo | GcType_ExceptionInfo | 异常元数据 |
| Iterator | GcType_Iterator | 惰性迭代器 |

GC 关键设计决策：

- GcHeader 必须为第一个字段：所有 GC 管理结构体的第一个成员为 `GcHeader`（含 refcount、type、marked、prev/next 链表指针），允许 `reinterpret_cast<GcHeader*>(obj)` 安全访问
- 销毁路径级联释放子对象：RC 归零销毁时 `UnrefChildSlots` 对每个子槽 `GcUnref` 后清槽（函数/图/类槽只暴露弱模块回指针，不 unref）。`ClearChildSlots`（免引用清槽）仅用于 `ReleaseAll` 退出批清
- 字符串池（GcStringPool）：`Intern()` 方法在哈希表中维护字符串唯一性，首次 Intern 分配 `GcNew<GcString>`，后续返回缓存指针。驻留池永不过期（GC 根），仅用于编译期常量与标识符/名称；运行时数据字符串（f-string 插值、`str()`/`repr()`、`readLine`/`readRaw`、原生模块返回值等）一律走 `StoreUnique` 唯一分配，不可达后由 GC 回收，不进入驻留池
- 单字符缓存：`singleCharCache_[128]` 预 Intern ASCII 0-127 字符，避免 `str[i]` 下标访问时的哈希查找 + GC 分配

弱引用协议（WeakRef 注册表）：`weakref()`、四类弱容器与类体 `weak` 属性共用一个分片注册表（目标头 → 侵入式 WeakRefData 链），结构变更与升级校验都在目标分片锁下进行，弱侧载荷不持引用计数单位：

- 附加/升级：建立弱引用时按目标头挂链并置 `kWeakReferedBit`（此后 FreeObject 才走清除路径）；读取（`get()`/弱属性解包/弱容器解析）时在分片锁内校验后 `fetch_add` 一枚单位交给调用方：dying 选项已立或 rc 已归零时拒绝升级，杜绝复活已销毁对象
- 同步清除：销毁路径先立 `kWeakDyingFlag` 再级联，级联前清空指向该目标的所有节点并摘除注册表条目，弱侧死亡读取是同步语义，不依赖任何后续收集轮；`WeakRef` 载荷对象自身销毁时先摘链再回收内存
- 驻留豁免：interned 字符串永生（GC 根），不进注册表、无需单位交接，弱读取直接返还
- 三种形态：`weakref()`/`weak` 属性以 WeakRef 形态载荷挂链（`weak` 属性槽存的是包装器对象，读取解包，见 §7.1.2）；弱容器把弱侧包装为同一形态的包装器对象存入内部普通 dict/set，死亡条目在访问/`len()` 时惰性清除，`iter()` 走存活快照（见 §15.5）

### 21.6 即时编译（JIT）

ALang 在字节码解释器之上实现了 Trace-based JIT（基于执行路径的即时编译），采用类似 LuaJIT/PyPy 的 trace 录制 + 类型特化 + guard 守卫 模型，运行时将热点循环编译为原生机器码。JIT 代码位于 `lang/c/jit/`，支持 x86-64 与 ARM64 两种 CPU 架构。

#### 21.6.1 架构概述

JIT 的核心思路：运行时收集类型信息，将热点循环编译为原生机器码。与解释执行相比，JIT 编译的代码消除了以下开销：
- 每条指令的类型标签检查和类型分发
- Slot 的 push/pop 操作（JIT 中值直接保存在 CPU 寄存器）
- `GcRef`/`GcUnref` 引用计数操作（JIT 作用域内的局部变量无需 refcount）
- 指令分派循环本身（computed goto / switch/case）

JIT 源码组成（位于 `lang/c/jit/`）：

| 文件 | 角色 |
|------|------|
| `arch.h` | 编译期 CPU 架构检测，定义 `JIT_ARCH_X86_64` / `JIT_ARCH_ARM64` / `JIT_ARCH_NONE` |
| `ir.h` / `ir.cc` | JIT IR 定义：`IrOpcode` 枚举、`IrNode`/`IrRef`/`SideExit`/`Trace` 结构 |
| `trace_recorder.h` / `.cc` | `TraceRecorder` 类，将 VM 指令录制为 SSA-form IR（约 2100 行） |
| `trace_compiler_arch.h` / `.cc` | 架构分发：根据 `JIT_ARCH_*` 选择 x86 或 ARM64 后端 |
| `trace_compiler.h` / `.cc` | x86-64 后端代码生成器（约 1500 行） |
| `trace_compiler_arm64.h` / `.cc` | ARM64 后端代码生成器（约 1150 行） |
| `x86_emitter.h` / `.cc` | x86-64 原始字节 emitter（无外部汇编器依赖） |
| `arm64_emitter.h` / `.cc` | ARM64 32-bit 指令 word emitter |
| `jit_runtime.h` / `.cc` | 运行时辅助函数：side exit handler、attr/subscript/method/new-object helpers |

录制 → 编译 → 执行流水线：

```
VM 正常解释执行字节码
  → Jump 回跳计数超过阈值 kHotThreshold = 1000（热点检测）
  → IsJitTraceableLoop() 预扫描循环体（不支持的指令直接标记 untraceable）
  → 开启 trace 录制模式
  → 执行每条字节码指令时，同步翻译为 SSA IR 节点
  → IR 中嵌入 guard（运行时类型守卫条件）
  → trace 结束（回到循环头）→ Finish()
  → CompileTrace() 架构分发：x86_64 用 TraceCompiler，ARM64 用 TraceCompilerArm64
  → 后端：last-use 分析 → EmitPrologue（保存被调用者保存寄存器 + 类型守卫）→ 逐 IR 节点 emit → EmitSideExitStubs → PatchGuardJumps → PatchLoopBackJump → mmap RWX 内存页 + 拷贝机器码
  → 安装到 jitTraceCache_，键为 (codeIndex << 32) | loopPc
  → 下次执行该循环时 InstJump 直接跳入 JIT native 入口
  → guard 失败时 JitSideExitHandler → 回到 VM 解释器
```

JIT 入口位置：VM 在两处触发 JIT：`InstJump` 处理（非内联路径）和 `do_hot_Jump:` 标签（热指令快速路径），两者均检测回跳、查询 trace cache 并直接调用 `trace->nativeCode + nativeEntryOffset`。

#### 21.6.2 平台与架构支持

JIT 支持两种 CPU 架构（其他架构自动回退为纯解释执行）：

| 架构 | 宏定义 | 后端文件 | 寄存器池 | 状态 |
|------|--------|----------|----------|------|
| x86-64 | `JIT_ARCH_X86_64`（`__x86_64__` 或 `_M_X64`） | `trace_compiler.cc` | 8 GP (Win) / 10 GP (Linux) + 16 XMM | 完整支持 |
| ARM64 | `JIT_ARCH_ARM64`（`__aarch64__` 或 `_M_ARM64`） | `trace_compiler_arm64.cc` | 25 GP + 16 D | 完整支持 |
| 其他 | `JIT_ARCH_NONE` | — | — | `CompileTrace` 返回 nullptr，回退解释器 |

> GP 池（`kGpRegPool`，`trace_compiler.cc`）：Linux 为 RAX/RCX/RDX/RSI/RDI/R8/R9/RBP/R12/R14；Windows 因 RSI/RDI 为被调用者保存且 prologue 不保存而排除，为 RAX/RCX/RDX/R8/R9/RBP/R12/R14。R10/R11/R15 为编译器保留（shift/tag 常量 scratch 与 hoisted `kTagInt`），不入池。

OS 专属的内存可执行页处理：

| OS | 机制 | 代码位置 |
|----|------|----------|
| Windows | `VirtualAlloc(... PAGE_EXECUTE_READWRITE)` + `FlushInstructionCache` | `trace_compiler.cc` |
| macOS（Apple Silicon） | `mmap(MAP_PRIVATE|MAP_ANON|MAP_JIT)` + `pthread_jit_write_protect_np(0/1)` 切换 W/X | `trace_compiler.cc`、`trace_compiler_arm64.cc` |
| Linux 及其他 Unix | `mmap(PROT_READ|PROT_WRITE|PROT_EXEC, MAP_PRIVATE|MAP_ANONYMOUS)` | `trace_compiler.cc` |

ABI 差异处理：
- Windows x64 ABI：预留 32 字节 shadow space（`sub rsp, 0x28` / `0x38`），从 GP 池排除 RSI/RDI（被调用者保存），在 prologue 保存 XMM8-XMM15
- SysV ABI（Linux/macOS x86-64）：使用 RDI/RSI/RDX/RCX/R8/R9 传参，栈对齐到 16 字节
- ARM64 AAPCS64：使用 X0-X7 传参，X19-X28 + LR + D8-D15 为被调用者保存（`EmitPrologue` 保存）

#### 21.6.3 可追踪的指令

Trace recorder 在 `RecordInstruction` 中识别以下 VM 指令并翻译为 IR。其他指令（包括 `try`/`catch`/`throw`/`finally`）会触发 `Abort()`，循环被加入 `untraceable_` 集合不再重试。

常量与局部变量：
- `Inst_LoadConst`（仅 int/float；string 等会 abort）
- `Inst_LoadLocal`（仅 int/float/object）
- `Inst_StoreLocal`、`Inst_StoreLocalFast`、`Inst_PopTop`

二元算术（int/float 类型特化）：
- `Inst_BinaryAdd` / `Inst_BinaryAddInt`
- `Inst_BinarySub` / `Inst_BinarySubInt`
- `Inst_BinaryMul` / `Inst_BinaryMulInt`
- `Inst_BinaryDiv`、`Inst_BinaryMod` / `Inst_BinaryModInt`
- 与常量组合的版本：`Inst_BinaryAddConst`、`Inst_BinarySubConst`、`Inst_BinaryMulConst` / `*Int`、`Inst_BinaryDivConst` / `*Int`

融合算术（单条 VM 指令 = local+local+op+store）：
- `Inst_ArithAddLocal` / `ArithSubLocal` / `ArithMulLocal` / `ArithDivLocal`
- `Inst_IncLocal` / `IncLocalInt` / `IncLocalFloat` / `DecLocalInt` / `MulLocalInt` / `DivLocalInt`

比较与控制流：
- `Inst_CompareJumpFalse`、`Inst_CompareLocalConstJumpFalse`、`Inst_CompareLocalLocalJumpFalse`（编译为 guard）
- `Inst_Jump`（仅当目标为循环头时finalize trace；其他跳转 abort）

下标与属性访问：
- `Inst_LoadSubscript`（仅 int/float 元素）
- `Inst_LoadAttr` / `Inst_LoadAttrImm`（仅 int/float 属性）
- `Inst_StoreAttr` / `Inst_StoreAttrImm`
- `Inst_LoadLocalAttrImm`（融合 local-load + attr-load）*
- `Inst_LoadLocalStoreAttrImm`（融合 local-load + attr-store）*
- `Inst_LoadAttrReturn`（融合 attr-load + return）*

\* 这三条融合指令 recorder 已实现翻译，但不在 `IsJitTraceableLoop` 的 `traceableInsts` 白名单中，循环体自身包含它们时，循环在热点判定阶段即被标记 untraceable。它们仅在被内联的方法体内部出现（内联方法体的指令不受循环白名单约束，见 §21.6.5 方法内联）。

OOP / 全局 / 分配：
- `Inst_LoadGlobal`
- `Inst_NewObject`（仅常量初始化参数；变量参数会 abort）
- `Inst_CallMethodImm`、`Inst_LoadLocalCallMethodImm`（先尝试方法内联，失败回退 `IR_CALL_METHOD_RUNTIME`）

会 abort 的指令：`Inst_ReturnVal`（在非内联方法外）、`Inst_LoadLocalReturn`（录制 load 后 abort）、所有 `try`/`catch`/`throw`/`finally` 指令、字符串值操作、函数直接调用 `Inst_DoCall` / `Inst_CallIntrin` 等。

#### 21.6.4 IR 设计与类型特化

JIT 使用 静态单赋值（SSA） 中间表示，每个操作产生一个 SSA 值，guard 是副作用节点。类型特化意味着 int 和 float 运算使用不同的 IR opcode（`IR_ADD_INT` vs `IR_ADD_FLOAT`），录制时在 `IR_GUARD_TYPE` 中嵌入期望类型，运行时若类型不符则 side exit。

完整的 IrOpcode 枚举（`ir.h`）：

```c
IR_NOP
// 常量加载（类型特化）
IR_LOAD_CONST_INT, IR_LOAD_CONST_FLOAT, IR_LOAD_CONST_VOID
// 局部变量
IR_LOAD_LOCAL, IR_STORE_LOCAL
// 整数算术
IR_ADD_INT, IR_SUB_INT, IR_MUL_INT, IR_DIV_INT, IR_MOD_INT
// 浮点算术
IR_ADD_FLOAT, IR_SUB_FLOAT, IR_MUL_FLOAT, IR_DIV_FLOAT, IR_MOD_FLOAT
// 类型转换
IR_INT_TO_FLOAT, IR_FLOAT_TO_INT
// 一元负号
IR_NEG_INT, IR_NEG_FLOAT
// 比较守卫（int 与 float 分离）
IR_CMP_LT_INT, IR_CMP_LE_INT, IR_CMP_EQ_INT, IR_CMP_NE_INT, IR_CMP_GT_INT, IR_CMP_GE_INT
IR_CMP_LT_FLOAT, IR_CMP_LE_FLOAT, IR_CMP_EQ_FLOAT, IR_CMP_NE_FLOAT, IR_CMP_GT_FLOAT, IR_CMP_GE_FLOAT
// 守卫
IR_GUARD_TYPE,            // 类型守卫
IR_GUARD_CMP,             // 比较守卫
IR_GUARD_NO_OVERFLOW,     // 整数溢出守卫（已定义未启用：EmitGuardNoOverflow 无任何发射点，死代码）
// 控制流
IR_JUMP,                  // 回跳到循环头
IR_SIDE_EXIT,             // guard 失败退出点
// 运行时辅助调用
IR_CALL_RUNTIME,          // 调用 jit_runtime.cc 中的辅助函数
IR_LOAD_SUBSCRIPT_INT, IR_LOAD_SUBSCRIPT_FLOAT,  // 列表下标读（运行时 helper）
IR_LOAD_ATTR, IR_STORE_ATTR,                       // 对象属性读写（直接偏移）
IR_CALL_METHOD_RUNTIME,   // 方法调用运行时回退
IR_LOAD_GLOBAL,           // 全局变量加载（运行时 helper）
IR_NEW_OBJECT,            // 对象实例化（运行时 helper，复用类初始化缓存）
IR_OPCODE_END
```

JitSlotType（`ir.h`）：`JitSlotInvalid`、`JitSlotBool`、`JitSlotInt`、`JitSlotFloat`、`JitSlotString`、`JitSlotObject`。实际录制只接受 `JitSlotInt`、`JitSlotFloat`、`JitSlotObject` 三种值类型操作；string/bool 录制时会 abort。`IR_LOAD_CONST_VOID` 由 recorder 发射、x86 与 ARM64 两后端均处理（void 常量参与 store 等 raw 位传递场景）。

Trace 录制与类型特化示例：

对以下 ALang 循环：
```al
while i < n {
    sum = sum + i * 2 - 1
    i = i + 1
}
```

当 VM 观察到 `i`、`n`、`sum` 均为 `SlotInt` 时，trace recorder 生成如下 IR（已类型特化为 int）：

```
; guard: i is int, n is int, sum is int
v0 = IR_LOAD_LOCAL(2)              ; i (含 IR_GUARD_TYPE: type == SlotInt)
v1 = IR_LOAD_LOCAL(0)              ; n (含 IR_GUARD_TYPE)
v2 = IR_GUARD_CMP(v0, v1, LT)      ; guard: i < n, 否则 side exit
v3 = IR_LOAD_LOCAL(1)              ; sum (含 IR_GUARD_TYPE)
v4 = IR_LOAD_CONST_INT(2)
v5 = IR_MUL_INT(v0, v4)            ; i * 2
v6 = IR_ADD_INT(v3, v5)            ; sum + i*2
v7 = IR_LOAD_CONST_INT(1)
v8 = IR_SUB_INT(v6, v7)           ; sum + i*2 - 1
v9 = IR_STORE_LOCAL(1, v8)         ; sum = result
v10 = IR_LOAD_CONST_INT(1)
v11 = IR_ADD_INT(v0, v10)          ; i + 1
v12 = IR_STORE_LOCAL(2, v11)       ; i = i + 1
IR_JUMP(loop_start)                ; 回到循环头
```

编译为机器码后，`v0`~`v12` 直接映射到 CPU 寄存器，guard 生成紧凑的比较+条件跳转指令，side exit 跳到末尾的 exit stub 调用 `JitSideExitHandler`。

#### 21.6.5 优化

方法内联（commit 7c4ec0b3, f2e338d1）：

`TryInlineMethod()`（`trace_recorder.cc`）将方法体 ≤ 15 条指令的方法内联展开到 trace 中，避免方法分发开销。被内联的方法只能包含以下指令：`LoadLocal`、`LoadConst`、`LoadAttr`/`*Imm`、`LoadLocalAttrImm`、`StoreAttr`/`*Imm`、`LoadLocalStoreAttrImm`、`ReturnVal`、`LoadAttrReturn`、`BinaryAdd/Sub/Mul/Div` 及其 Const/Int 变体。

内联时将 callee 的 local 0 映射到 `self`，local 1..n 映射到参数；状态在尝试前保存，失败时回滚。内联成功后，`CallMethodImm` 的实际执行通过帧深跳过机制省略（`RecordInstruction` 检测 `frameDepth_ != entryFrameDepth_` 时跳过 callee 帧内的所有指令，不计入 IR； runaway 由 `skipInstrCount_` 上限保护）。

类初始化变量缓存（commit e50e19e1, 7bbb9dbb）：

`JitNewObject`（`jit_runtime.cc`）调用 `vm->TryUseCachedClassInitVars(classCode)` 复用上一次类初始化后的变量快照，跳过重新执行类 init 字节码。`BuildClassInitVarsCache()`（`vm.cc`）：
- 快照通过原始 `data_` 拷贝（避开 refcount churn）
- 仅当所有方法槽位都引用 `cachedPlainMethodClosure`（无自由变量）时才缓存，有自由变量的方法每次实例化都要创建新闭包，不缓存，走慢路径

自由变量无关方法闭包缓存（commit 4fb8cb50）：

`InstDefineFunc` 检测无自由变量的方法，缓存其闭包对象。同一类多次实例化时复用同一闭包，避免反复分配。

trace 录制中的指令融合：

VM 编译器产生的融合指令在 trace 录制时进一步融合为单个 IR 节点：
- `Inst_LoadAttrImm` / `Inst_LoadLocalAttrImm` → `IR_LOAD_ATTR`（带 flat attr index 常量）
- `Inst_StoreAttrImm` / `Inst_LoadLocalStoreAttrImm` → `IR_STORE_ATTR`
- `Inst_LoadAttrReturn` → 在 `TryInlineMethod` 中作为融合 attr-load + return 处理
- `Inst_LoadLocalCallMethodImm` → 先尝试方法内联，失败回退 `IR_CALL_METHOD_RUNTIME`
- `Inst_ArithAddLocal/Sub/Mul/Div` → local-load + arith + local-store 单节点（`RecordArithLocal()`）

寄存器重用与 last-use 分析：

- `lastUseGp_` / `lastUseXmm_` map 跟踪每个 ref 的最后使用节点
- 节点编译完成后，若其操作数的 last use 为本节点，对应寄存器立即归还 `freeGpRegs_` / `freeXmmRegs_`
- `AllocGpReg` / `AllocXmmReg` 优先从 free 池分配

微优化：

- SHR 48 type-tag trick：NaN-boxed Slot 的高 16 位为类型 tag，单条 `shr reg, 48` + `cmp` 替代 AND/TEST/Jcc/OR 序列
- LoadConstInt mov imm32：32-bit 常量用 5-byte `mov r32, imm32` 替代 10-byte `mov r64, imm64`
- LoadLocal/LoadSubscriptInt shift decode：NaN-boxed int 通过 `shl reg, 16` + `sar reg, 16` 符号扩展解码；解码前先做 Int tag guard（`shr reg, 48` + `cmp 0xFFFC`，不匹配则 side-exit），防止堆装箱 int64（`kTagInt64Box`）被误解码
- StoreLocal INT shift trick：`shl rax, 16` + `shr rax, 16` 规范化后 OR tag；打包前先做 Int47 范围检查（`shl 16` + `sar 16` 往返与原值比较，不等则 side-exit），防止超出内联范围的 int64 被静默截断（x86 与 arm64 同构实现；`CallMethodRuntime` 的 IR_INT 参数打包与返回值解码同样有 guard）
- Trace cache 数据结构：`Uint64FlatMap<jit::Trace*>` 与 `Uint64FlatSet`（替换 `unordered_map`/`unordered_set`）减少哈希查找开销

#### 21.6.6 Side Exit 与回退

guard 失败处理流程：

```
JIT native 代码执行
  → guard (IR_GUARD_TYPE / IR_GUARD_CMP) 失败
  → 跳转到该 guard 对应的 side-exit stub
  → stub 恢复被调用者保存寄存器，加载 (codeIndex, pc, exitId) 到参数寄存器
  → 调用 JitSideExitHandler（C 函数，位于 jit_runtime.cc）
  → JitSideExitHandler 调用 VM::HandleJitSideExit（vm.cc）
  → HandleJitSideExit：
      - frame_->pc = exit.pc        // 恢复解释器 PC 到 side exit 位置
      - trace->isCompiled = false   // 失效该 trace
      - jitTraceCache_.Erase(key)   // 从缓存移除
      - hotCounters_.Erase(key)     // 清空热点计数（下次重新计数）
  → 返回 VM dispatch 循环继续解释执行
```

Trace 失效与重新录制： guard 失败后 trace 被移除，循环会重新计数。再次达到 1000 次热点阈值时会重新触发 `IsJitTraceableLoop` 预扫描，若仍可追踪则重新录制，这次可能基于新的类型观察产生不同的特化代码。

永久回退（untraceable 集合）： 若录制过程中 `Abort()`（遇到不支持的指令、类型不匹配等），循环键被加入 `untraceable_`（`Uint64FlatSet`），`IsJitTraceableLoop` 后续直接返回 false，不再重试。该循环永久留在解释器中执行。每次 abort 都会以 error 级别记录日志（原因、循环键、录制位置），可通过 `AL_LOG_MODULES=jit:info` 或默认日志观察到。

恢复点契约（side exit 恢复 PC 的可靠性）： 编译执行期间解释器的操作数栈冻结在循环头深度（编译代码只接收 `vars` 与 `Frame`）。mid-body 的 side exit 恢复 PC 必须满足两个条件才可靠：(1) 该 PC 处字节码模型栈深等于循环头深度，否则解释器恢复后弹到从未压入的值；(2) 恢复 PC 与守卫之间不存在编译执行已提交的语句（store、fallback 调用），否则该语句被重放、状态被静默破坏（实测：累加器每次 deopt 多加一）。属性读取守卫与除/模零守卫通过 `TraceRecorder::SafeResumePc()` 沿录制指令流反向扫描选取恢复点；compare-jump 守卫恢复到结构化出口（录制时未跳转 → jump target；录制时已跳转 → fall-through，即 `currentPc_` 本身；dispatch 循环预递增 `frame_->pc`，`currentPc_` 是被守卫指令自身 pc 加一）。

FrameStack 容量保证： 进入 JIT native 代码前，VM 确保 `frameStack_` 至少还有 16 个嵌套帧的容量，因为 JIT trace 可以通过 `IR_CALL_METHOD_RUNTIME` 回调解释器执行方法（`RunCoroSlice` 的 JIT 入口与 `HandleJitSideExit`，`vm.cc`）。

#### 21.6.7 控制选项

JIT 功能通过 CLI 选项控制，另有环境变量逃生口（`AL_JIT=0` 禁用 trace 记录、`AL_JIT_TICK=0` 关闭回边 tick，见 §19.7），默认启用：

| 标志 | 作用 | 默认 |
|------|------|------|
| `-j` / `--jit` | 启用 JIT | 启用 |
| `-j=disable` / `--jit=disable` / `-j=0` | 关闭 JIT，纯解释执行 | — |
| `--jit-dump` | 将 JIT 编译的机器码（hex 字节）+ IR 输出到 stderr | 关闭 |

`lang/cli/options.cc` 解析这些标志到 `args.jitEnabled` / `args.jitDump`，`lang/cli/main.cc` 通过 `vm.SetJitEnabled()` / `vm.SetJitDump()` 应用到 VM。

VM 端状态（`vm.h` VM 类字段）：
- `jitEnabled_`（bool，默认 true）
- `jitDump_`（bool，默认 false）
- `hotCounters_`（`unordered_map<uint64_t, uint32_t>`，键为 `(codeIndex << 32) | pc`）
- `kHotThreshold = 1000`（热点阈值，编译期常量）
- `jitTraceCache_`（`Uint64FlatMap<jit::Trace*>`）
- `untraceable_`（`Uint64FlatSet`，永不重试的循环集合）
- `jitRecorder_`（`TraceRecorder*`，录制期非空）
- `jitRecording_`（bool，录制期 true）

设计保证：

- 关闭 JIT 时行为与纯解释器完全一致：VM 跳过所有热点计数、trace 录制和 JIT 代码缓存
- 关闭 JIT 时零额外开销：dispatch 循环中 JIT 检查为单个 bool 分支，CPU 分支预测器稳定命中
- JIT 失败不影响正确性：guard 失败时自动回退到解释器，程序结果与纯解释执行一致
- 可直接对比性能：使用 `-j=disable` 运行同一程序，对比 JIT 开启/关闭的性能差异

#### 21.6.8 限制

JIT 当前不支持以下场景（循环中包含这些特性的会被加入 `untraceable_`，永久留在解释器）：

不支持的数据类型：
- 字符串：录制时遇到 string-typed local/attr 直接 abort（recorder 的类型检查路径），无字符串拼接、切片、方法调用的 JIT
- 布尔值作为操作数：`JitSlotBool` 出现在类型映射中但 recorder 在 `LoadLocal` 中拒绝
- list/dict/set 容器操作：仅支持 `Inst_LoadSubscript` 的 int/float 元素读取；不支持 `append`/`pop`/`insert`/`keys`/`values` 等
- tensor：不支持

不支持的控制流：
- 异常处理：`try`/`catch`/`throw`/`finally` 指令不在 `traceableInsts` 集合中
- 函数直接调用：`Inst_DoCall`、`Inst_CallIntrin` 不可追踪（仅在内联方法中通过帧深跳过机制执行，不计入 IR）
- 模块帧循环：模块帧的局部变量即模块全局变量，编译 trace 只写 vars 数组会绕过属性同步，因此模块帧循环永不 trace：只有函数帧内的循环可 JIT
- fallback 调用的结果为 raw slot：`IR_CALL_METHOD_RUNTIME` 的结果以 `IR_VOID`（原始 slot 位）表示，类型录制期不可知。store 消费合法（raw 直存）；算术/比较/属性存储消费会 abort 录制（保守正确）。给 fallback 结果标注类型（int + tag guard）会导致运行时类型翻转后每轮 deopt churn 并重放循环头窗口（已修复，见 19.6.6 恢复点契约）
- `Inst_ReturnVal`：在非内联方法外 abort
- 前向跳转：只有回跳到循环头才 finalize trace，其他跳转 abort

不支持的 OOP 场景：
- 多重继承属性重映射：`RemapAttrFlatIdx` 返回值与原 flat index 不等时 abort（只支持类自身布局，不处理继承带来的属性重新映射）
- 内联方法中的嵌套属性链：`self.foo.bar` abort（attr check 针对错误对象）
- 内联方法中非 self 对象的属性访问：`obj.id != objRef.id` abort
- 带自由变量的方法：`BuildClassInitVarsCache` 拒绝非 `cachedPlainMethodClosure` 方法，走慢路径
- NewObject 的非常量参数：`JitNewObject` 仅支持常量初始化参数；变量/表达式参数 abort

结构性限制：
- 最大 trace 长度：1024 个 IR 节点（`kMaxTraceLength`）
- 寄存器池容量：x86_64 8 GP (Windows) / 10 GP (Linux) + 16 XMM；ARM64 25 GP + 16 D。耗尽时 `compileFailed_ = true`，返回 nullptr，回退解释器
- 仅热点循环可追踪：无直线代码/函数级 trace
- 单态假设：`IR_LOAD_ATTR` 不带 class guard，trace 仅对录制时观察到的类布局有效；混合类调用会产生错误结果（当前实现已知限制）
- 协程：JIT 不处理 `coroYieldRequested_`（hot path 中通过 side exit 退出）。回边 tick 机制（`AL_JIT_TICK` 控制，默认开启、`=0` 关闭）会在循环回边检查全局计数器，耗尽时调用 `LangJitLoopTick` 检查时间片墙上预算并经专用让出 exit（不驱逐 trace）回到解释器；启用后 trace 热循环照常受时间片约束（已跨 ARM64/x86_64 SysV/Win64 三架构真机验证，见 §14.11）
- 调试钩子：trace 执行期间断点不会触发，直到 trace 退出

#### 21.6.9 与解释器的协作模型

JIT 编译的 trace 与解释器共享同一套 Frame/vars 数据结构。当 JIT 代码执行时：

- 局部变量读写：JIT 直接读写 `Frame.vars[index]`，跳过 Slot 装箱开销，读时通过 `shr reg, 48` 解码 NaN-boxed tag 校验类型，写时通过 `shl/shr` 规范化后 OR tag
- guard 失败恢复：side exit stub 不需要写回所有寄存器，`HandleJitSideExit` 直接以 `frame_->pc` 为出口 PC 恢复执行，vars 中保留最近一次写回的值即可
- GC 安全：JIT 代码中创建 GC 对象（如 `IR_NEW_OBJECT`）通过 `IR_CALL_RUNTIME` 调用 VM 运行时函数（`JitNewObject` 等），确保 GC 可追踪
- 协程交互：JIT trace 在检测到 `coroYieldRequested_` 标志时通过 side exit 退出回到 VM，确保协程调度不受影响
- 方法调用回退：未内联的方法通过 `IR_CALL_METHOD_RUNTIME` 调用 `JitCallMethodRuntime`，该函数回调 VM 的方法分发逻辑，可在 JIT 代码中安全调用任意方法

### 21.7 模块与字节码缓存

ALang 支持三种模块加载方式：

| 方式 | 执行路径 | 说明 |
|------|----------|------|
| `.al` 源码 | Lexer → Parser → Compiler → VM | 默认方式，首次执行 |
| `.alc` 缓存 | VM 直接反序列化字节码 | 缓存命中时跳过编译三阶段 |
| `.so` 原生模块 | `dlopen` + `LangModuleInit` | C/C++ 编写的原生模块（C API 见第 20 章） |

字节码缓存把编译结果写到磁盘，后续导入直接反序列化，跳过词法/语法/编译三个阶段。缓存文件格式、验证规则与使用方式见 19.7.1-19.7.6。

#### 21.7.1 缓存文件格式 (.alc)

模块字节码以二进制格式缓存在 .alc 文件中，文件格式结构为：

```
┌─────────────────────────────────────┐
│ Header (variable size)              │
│   Magic: "ALC1" (4 bytes)           │
│   Version: uint32 (4 bytes)         │
│   Build ID: 8 bytes（编译器构建指纹，│
│     失配即缓存作废）                 │
│   Module name (varint len + bytes)  │
│   Source path (varint len + bytes)  │
│   Timestamp: uint64 (8 bytes)       │
│   File size: uint32 (4 bytes)       │
│   Content hash: 16 bytes            │
│   Payload checksum: uint64 (8 bytes)│
├─────────────────────────────────────┤
│ Dependency List                     │
│   Count: varint                     │
│   Dependencies: [string]...         │
├─────────────────────────────────────┤
│ String Pool (all strings pooled)    │
│   Count: varint                     │
│   Strings: [varint len + bytes]...  │
├─────────────────────────────────────┤
│ Code Vector                         │
│   Count: varint                     │
│   For each Code:                    │
│     type: uint32                    │
│     name: string_ref (varint)       │
│     symbols: [string_refs]          │
│     symbolIndex: [(string_ref,      │
│                    ssize_t)]        │
│     constants: [(type, value)]      │
│     instructions: [(inst, offset,   │
│                     lineno)]        │
│     ... other fields                │
├─────────────────────────────────────┤
│ Compile Diagnostics Section         │
│   （编译期警告记录，缓存命中时重放）  │
└─────────────────────────────────────┘
```

说明：
- string_ref：指向字符串池的 varint 索引（避免重复存储）
- 整数编码：头部定宽字段（Magic/Version/Build ID/Timestamp/FileSize/Content hash/Payload checksum）为小端格式；长度、计数与 string_ref 使用 varint（protobuf 风格）
- 依赖列表：位于 Content hash 之后、String Pool 之前（模块导入依赖的规范标识列表）
- 内容哈希：FNV-1a 双 64-bit 哈希（两条独立 64-bit FNV-1a 填充 16 字节哈希数组，用于内容验证；非加密哈希）
- 时间戳：源文件修改时间用于缓存失效判断
- Build ID：编译器构建指纹；解释器升级后旧缓存自动作废重建（见 §21.7.3）
- Payload checksum：整个 payload 的 FNV-1a 校验和，反序列化前先验证完整性

#### 21.7.2 缓存位置与模块标识

缓存文件存储在入口脚本所在目录的 `.alc/` 子目录中（`GetCachePath` / `ModuleCacheFilePath`，`bytecode_cache.cc`、`module_path.cc`）。缓存路径完全由模块的规范标识（canonical module id）和入口目录决定：

```
<入口目录>/.alc/<规范标识>.alc
```

规范标识的构造规则：

- 对每个 `.al` 源模块，规范标识 = 该文件相对于入口目录的路径（去掉 `.al` 后缀）
- 路径中的 `..` 段（模块位于入口目录之外的祖先目录）编码为保留段 `__alc_parent_dir__`，使标识始终是安全的相对路径
- 例如：入口脚本 `tests/unit/main.al` 导入 `../../agent/core`（物理文件 `<proj>/agent/core.al`），规范标识为：
  ```
  __alc_parent_dir__/__alc_parent_dir__/agent/core
  ```
  其缓存文件位于：
  ```
  tests/unit/.alc/__alc_parent_dir__/__alc_parent_dir__/agent/core.alc
  ```

标识一致性：

- 同一个物理文件无论如何被导入（不同入口、不同拼写），规范标识始终相同 → 缓存键相同，字节码只编译/保存一份
- 不同目录中同名模块（如 `x/helper` 与 `y/helper`）的规范标识不同 → 不会互相覆盖（消除旧的「扁平化 basename」碰撞）
- 模块文件无法相对入口目录表达时（如跨磁盘卷），规范标识回退为 `<basename>_<路径 FNV-1a 16 位十六进制>` 形式，仍保证唯一
- 规范标识写入 `.alc` 缓存头（`moduleName` 字段）并作为 `Inst_ImportModule` 的模块名，保证「编译期 → 缓存 → 运行期重解析」三处一致

示例（在入口目录 `.alc/` 下的完整结构）：

```
<entry>/                # 入口脚本所在目录
  main.al
  utils.al         → .alc/utils.alc (cache)
  math/
    calc.al        → .alc/math/calc.alc (cache)
  ../lib/helper.al → .alc/__alc_parent_dir__/lib/helper.alc (cache，入口目录之外的模块)
```

#### 21.7.3 缓存验证

使用四个标准检查缓存有效性：
1. Build ID：缓存头中的编译器构建指纹必须与当前解释器匹配（升级后旧缓存自动失效）。指纹由两部分构成：opcode 表（名称与声明顺序）和编译器语义版本常量——只改发射行为而不动 opcode 表的编译器变更必须随提交翻语义版本，否则旧缓存不会失效
2. Timestamp：源文件不能比缓存更新
3. File size：必须与原始大小匹配
4. Content hash：必须与计算的哈希匹配

除源文件校验外，缓存载荷自身带完整性校验：头部记录整个载荷
（依赖表 + 字符串池 + 代码段）的 FNV-1a 64 校验和，加载时先校验再反
序列化；反序列化全程 fail-fast（长度/计数受剩余字节上限约束，任何读
取失败即中止）。任何校验失败（含载荷截断、位翻转、magic/版本失配）
都使缓存失效并重新编译，绝不执行带伤字节码，也绝不因损坏缓存 abort。

standalone 执行（`-f` / `--from-cache`）：直接运行 `.alc` 字节码，
跳过上述源文件三项校验（时间戳/大小/内容哈希）；magic、版本与载荷完
整性校验仍然生效。适用于把字节码与源文件分离分发的部署形态。

如果任何检查失败，则使缓存失效并重新编译模块。

#### 21.7.4 使用方法

启用缓存（默认）：
```bash
./al program.al
./al --bytecode-cache=enabled program.al
```

禁用缓存：
```bash
./al --bytecode-cache=disable program.al
```

手动清除缓存：
```bash
rm -f <入口目录>/.alc//*.alc
```

#### 21.7.5 性能影响

- 首次导入：编译模块，保存缓存（大型模块约 100ms）
- 缓存导入：直接加载字节码（约 1-2ms，加速 50-100 倍）
- 缓存命中率：取决于模块稳定性

#### 21.7.6 运行时模块解析

`Inst_ImportModule` 运行时按以下顺序解析模块（`vm.cc`、`module_loader.cc`）：

1. 已加载注册表：模块规范名已在本进程加载过 → 直接复用（去重）
2. 入口逃逸模块（规范名含 `__alc_parent_dir__` 段）：通过规范名解码为入口相对路径，在入口目录下解析物理 `.al` 文件（`module_path.cc ResolveEntryModuleFile`）。该分支只拦截含保留标记的模块名，不影响对标准库、原生模块及入口目录内模块的既有查找逻辑
3. 常规查找（`FindModuleFile`）：当前文件同目录 → 入口目录 → `AL_MODULE_PATH` → `<binDir>/../lib` → `/usr/lib/alang`（与 §13.1.13 一致，标准库预编译 `.alc` 与原生 `.so` 走此路径，不受影响）
4. 缓存加载：缓存命中直接从 `<entryDir>/.alc/<规范标识>.alc` 加载字节码；未命中则该 Entry 锚定方式编译模块（`SetEntryDirectory` 统一入口锚定），再保存缓存

---

### 21.8 协程与事件循环

ALang 支持 协作式并发（Cooperative Concurrency），通过 `co`/`yield` 关键字和事件循环实现：

- 协程创建：`co` 表达式创建一个 HeapFrame（GC 管理的独立调用栈，预分配 32 帧容量）
- 调度策略：VM 以 2ms 墙上时间预算为切片（`kCoroSliceTimeBudgetMs`，见 §14.3）分片执行各协程，`RunCoroUntilDone` 以 round-robin 轮转 `readyQueue_`；M:N 模式下 SysMon 服务线程负责超时抢占与回收（见 §19.3.1）
- 5 种协程状态（`.state` 查询）：`ready` / `running` / `suspended`（时间片耗尽或 `yield`）/ `waiting`（I/O 或 `waitGroup.wait()`）/ `done`
- I/O 阻塞：原生模块通过 `CoroBlock(api, ctx)` 让出协程（设置 `CORO_WAITING` + 回退 PC），I/O 就绪时通过 `CoroUnblock(api, hf, ctx)` 恢复为 `CORO_READY` 入队。`CoroUnblock` 返回投递结果：`0` 已投递；`1` 已拒绝（协程不在 `CORO_WAITING`，或其挂起的原生等待上下文与 `ctx` 不匹配（例如协程正阻塞在外层调用回调内部的协作式 stdout 等待上）。拒绝的唤醒不得丢失：发起方模块必须重新投递（如 HTTP 流式回调），或在该次操作已确定结束时丢弃
- 嵌套阻塞禁止：协程的等待槽（`retryPc` + `coroNativeContext`）只有一份。在原生调用内部嵌套执行的 ALang 回调（如 `http.post` 的 `chunkCb`，经 `CallFunctionAndReturn` 跑在调用者栈上）中再次阻塞会覆写外层调用的挂起等待，恢复时以错误的 PC/上下文重派发（表现为栈下溢、协程 fault、悬挂唤醒写已释放帧）。因此嵌套上下文中 `CoroBlock`/`CoroBlockWithCleanup` 抛出 `RuntimeError`；协作式 stdout 写在嵌套上下文下降级为同步等待（不 park、不覆盖等待槽）
- 事件循环：VM 维护 `lang::EventLoop`（自托管 epoll/kqueue/WSAPoll），管理 stdin、定时器、文件描述符 watcher 和 posted 完成事件。当所有协程都 `waiting` 时调度器调用 `RunEventLoop` pump
- 阻塞 pump 集成：`RegisterBlockingPump` 允许原生模块（如 http 模块的服务器）注册全局 pump，在所有协程 waiting 时被调用
- 异常传播：协程内未捕获异常被存入 `coroExceptionValue_`，访问 `.result` 时以 `RuntimeError("unhandled exception in coroutine: " + msg)` 重新抛出（保留原异常类名），可被外层 `try/catch` 捕获
- 协程间通信：共享模块级全局变量（每次协程分片前同步主模块 vars 到协程根帧）。注意"读-改-写"复合操作非原子，并发写入可能丢失增量（见 §14.5）
- 调度器 stall 检测：当所有协程 waiting 且无事件循环可推进时，stall 计数器递增；≥100 次抛出 `coroutine stalled on I/O - no event loop available`

### 21.9 线程安全

ALang VM 主线程是单线程的，字节码解释执行、JIT 编译、GC 收集、协程调度均在同一线程（VM 线程）上进行。

原生模块与线程：
- 原生模块可通过 `BlockingWorkQueue`（4 个后台工作线程）在后台执行阻塞 I/O（如 `socket.tcpRecv`、`fs.readFile`、`pty.read`）
- `CoroCompletionHub::PostCompletion` 通过 `PostEventLoopCallback` 将完成回调投递回 VM 线程执行，该函数是线程安全的，可从任意线程调用
- `CoroUnblock` 按线程安全实现（状态 CAS + 锁保护的字段发布），可从任意线程调用；但模块侧不应缓存协程帧指针跨 park 生命周期使用，帧在协程完成并被清扫后可能释放。close 类路径（如 `socket.tcpClose` 唤醒同一连接上挂起的 recv）使用 `CoroUnblockByContext(api, ctx)`：它按挂起注册表（`CoroBlockWithCleanup` 挂起时登记并 GcRef 钉住帧）扫描匹配 `ctx` 的挂起协程并唤醒，不接触模块内存中的帧指针
- 原生模块的其他 API（`MakeInt`/`MakeString`/`SetAttr` 等）不可从非 VM 线程调用

数据竞争：
- 协程间共享模块级变量时，"读-改-写"操作（如 `counter = counter + 1`）非原子，并发写入可能丢失增量（见 §14.5）
- ALang 无互斥锁/原子操作内置函数，并发安全需通过 `waitGroup` 同步或单协程串行化实现

---

## 22. 原生模块开发（C API）

原生模块是用 C/C++ 编写的动态链接库（`.so`），通过 `import` 语法加载到 ALang 中。原生模块可以提供高性能计算、系统调用、网络操作等能力。

原生模块通过 C API 与 VM 交互，API 版本 `LANG_MODULE_API_VERSION = 1`（`lang/api/lang_module.h`）。模块入口为 `AL_API int LangModuleInit(LangModuleApi *api)`，在 `dlopen` 后由 VM 调用。完整 API 函数指针（78 个）按功能分组如下（分组为功能概览，各函数细节见本章后续小节）：

| 分组 | 函数 | 用途 |
|------|------|------|
| **值创建** | `MakeInt` / `MakeFloat` / `MakeBool` / `MakeString` / `MakeVoid` / `MakePtr` / `MakeBytes` | 创建基本类型 Slot（必须使用这些函数返回值，不能直接构造 args[i] 的别名，见 §22.4） |
| **容器创建** | `MakeList` / `MakeDict` / `MakeSet` / `MakeObject` | 创建空容器，返回 Slot |
| **容器操作** | `ListAppend` / `DictPut` / `SetAdd` | 向容器追加元素 |
| **容器迭代** | `ListIter` / `DictIter` / `SetIter` | 通过 callback 遍历容器元素（callback 返回非零停止） |
| **原生迭代器** | `MakeNativeIterator` | 将 C 回调（next 函数）包装为 ALang 惰性迭代器（`LANG_SLOT_ITERATOR`） |
| **对象属性** | `GetAttr` / `SetAttr` | 读写对象属性（`GetAttr` 依次查动态属性、dict 键与类声明字段；声明字段返回原始存储值，void 字段返回 void，`weak` 声明字段不在此解包） |
| **函数注册** | `RegisterFunction` / `RegisterFunctionN` | 在模块命名空间注册函数（`*N` 变体直接接 LangSlot 数组参数） |
| **对象方法注册** | `RegisterObjectMethod` | 在对象上注册方法 |
| **函数调用** | `CallFunction` | 调用 ALang 函数（同步，阻塞当前协程） |
| **函数释放** | `FreeFunction` | 释放函数引用 |
| **GC 引用计数** | `RetainObject` / `ReleaseObject` | 防止 GC 回收 / 释放保留对象 |
| **协程** | `CoroBlock(api, ctx)` / `CoroUnblock(api, hf, ctx)` / `CoroBlockWithCleanup` / `CoroBlockWithCleanup2(api, ctx, cleanup, abandon)` / `CoroUnblockByContext(api, ctx)` | 让出协程等 I/O / I/O 完成后恢复协程 / 带清理回调的阻塞 / 带清理与弃置回调的阻塞（取消时安全放弃原生等待）/ 按等待上下文唤醒（不持帧指针） |
| **关机闩锁** | `IsVmShuttingDown(api)` | VM 销毁已开始的进程级标志；后台线程捕获后在投递前自检，防止销毁后触碰 api/事件循环 |
| **阻塞 pump** | `RegisterBlockingPump(api, pump, ctx)` | 注册全局阻塞 pump（所有协程 waiting 时调用） |
| **事件循环** | `GetEventLoop` / `PostEventLoopCallback` / `AddEventLoopTimer` / `DelEventLoopTimer` / `StopEventLoop` / `WatchFd` / `UnwatchFd` | 自托管事件循环（epoll/kqueue/WSAPoll）集成 |
| **Trace 钩子** | `SetTraceHook` / `GetTraceHook` | 安装/获取 `sys.setTrace` 回调（`frame`/`event`/`arg` 三参数） |
| **调试 API** | `SetBreakPoint` / `ClearBreakPoint` / `ClearAllBreakPoints` / `GetBreakPointCount` / `GetBreakPointAt` / `GetFrameDepth` / `GetPausedFrameDepth` / `GetFrameInfo` / `EvalInFrame` / `SetDebugStepMode` / `SetDebugCallback` / `GetDebugCallback` | 断点、单步、帧信息、表达式求值（详见 §16.15 debug 模块） |
| **脚本参数** | `GetScriptArgv` / `GetScriptOpts` | 返回 `sys.argv` 列表 / `sys.opts` 字典（详见 §16.14） |
| **错误** | `ThrowError(api, msg)` / `ThrowTypedError(api, cls, msg)` | 抛出可被 `try/catch` 捕获的 RuntimeError / 指定异常类的错误 |
| **函数引用** | `MakeFunction` | 用现有 Slot 创建可调用函数引用 |

上下文字段（`LangModuleApi` 结构体内的状态）：
- `vm` — 不透明 VM 指针
- `namespaceObj` — 当前模块命名空间 Object（被 `RegisterFunction` 等使用）
- `heapFrame` — 当前协程 HeapFrame（非协程上下文中为 nullptr）
- `resumeContext` — VM 在协程恢复时设置的上下文指针（native 函数第二次调用时检查）

事件循环集成：原生模块通过 `GetEventLoop()` 获取 VM 的事件循环句柄，使用 `WatchFd(loop, fd, events, cb, ctx)` 监听文件描述符（`LANG_EVENT_READ` / `LANG_EVENT_WRITE` / `LANG_EVENT_ERROR`），或用 `AddEventLoopTimer(loop, delayMs, cb, ctx)` 注册定时器。`PostEventLoopCallback` 是线程安全的，可从后台线程提交回调到事件循环线程。

### 22.1 模块结构

每个原生模块是一个动态库，导出 `LangModuleInit` 函数作为入口点：

```cpp
#include "lang_module.h"

AL_API int LangModuleInit(LangModuleApi *api) {
  api->RegisterFunction(api, "my_func", (LangNativeFunc)MyFunc, 2);
  return 0;  // 0 = success
}
```

`LangModuleInit` 在模块被 `import` 时调用一次。模块通过 `RegisterFunction` 注册所有对外暴露的函数。

> 工具链一致性要求：原生模块与 VM 之间通过 C++ 异常传递错误
> （ThrowError/ThrowTypedError 以 C++ 异常跨越 dlopen 模块边界，
> §22.10），异常展开（unwinding）要求两端使用兼容的 C++ 工具链与
> 标准库 ABI。模块必须与 VM 使用同一编译器家族及主版本构建
> （如 clang↔clang、MSVC↔MSVC、同版本 libstdc++）；clang 模块加载进
> MSVC VM、不同 libstdc++ 版本混载等组合属未定义行为面。发布原生模块
> 时应随附其构建工具链说明。
>
> status 形态错误通道（无异常跨界）：`SetPendingError(api, typeName,
> msg)` 以「存储 + 返回」报告失败，VM 在调用边界内（自身栈帧）抛出等价
> 类型化异常：纯 C 模块或异常 ABI 与 VM 不同的模块可经此通道报错，
> 免除上述工具链一致性约束（该约束仅约束 throw 形态通道）。pending 槽
> 按调用为周期：每次原生调用前置位清除，调用完成时消费；与 CoroBlock
> 不可并用（已停车调用丢弃 pending 槽，重派发的调用重新报告）。
>
> 模块 ABI 稳定窗口：`LangModuleApi` 结构体只允许尾部追加新成员
> （函数指针或内部簿记字段），既有成员的偏移/签名一经发布即冻结；
> 不兼容变更必须递增 `LANG_MODULE_API_VERSION`，VM 按版本校验拒绝
> 旧/新失配的模块。`version` 递增规则：① 新增成员（尾部追加）不递增
> 兼容旧模块（旧模块继续可加载（VM 只读取其已知前缀，新字段由 VM 初始化）；
> ② 修改既有成员签名/语义、删除成员、调整成员顺序，递增主版本，VM
> 拒绝加载失配模块；③ `LangSlot` 布局变更同样递增。模块侧只应依赖
> `api->version` 判定可用面，不做结构体大小假设。

### 22.2 函数签名

每个原生函数的签名必须为：

```cpp
LangSlot MyFunction(LangModuleApi *api, LangSlot *args, int argc);
```

参数：
- `api` — 模块 API 接口指针，用于创建值、操作容器、访问运行时功能
- `args` — 参数数组，顺序与 ALang 调用侧一致
- `argc` — 参数个数

返回值：`LangSlot` 结构体，表示函数返回的值。

### 22.3 LangSlot 类型系统

`LangSlot` 是一个 C 结构体（trivially copyable），由类型标签和值联合体组成：

```cpp
typedef struct {
  LangSlotType type;       // 类型标签
  union {
    int boolVal;           // LANG_SLOT_BOOL
    int64_t intVal;        // LANG_SLOT_INT
    double floatVal;       // LANG_SLOT_FLOAT
    const char *strVal;    // LANG_SLOT_STRING（VM 通过 ConvertLangSlotToVmSlot 释放，模块不得释放）
    void *ptrVal;          // LANG_SLOT_PTR / LANG_SLOT_FUNCTION
    void *objVal;          // LANG_SLOT_OBJECT（GC 管理对象）
  } value;
  size_t strLen;           // 字符串载荷字节长度（见下）
} LangSlot;
```

`strLen` 尾域承载字符串载荷的真实字节长度（§10.1 字符串可携带内嵌 NUL，
C-string 指针无法表达长度）。VM 分期原生调用参数（`ConvertVmSlotToLangSlot`）
与 `MakeString`（其入参为 C-string 有界，`strLen = strlen`）时都会写入；
`strVal` 非空而 `strLen == 0` 表示 NUL 终止文本，消费方回退 `strlen`（与编译器
常量池 `Constant::strLen` 同一约定）。参数槽应经 `LangSlotStrLen(&args[i])`
读取长度，它按上述语义取值。注意：`strLen` 仅在 VM 分期的参数槽上权威；
模块手工构造的 `LANG_SLOT_STRING` 槽（错误扩展属性、`CallFunction` 实参）
无法设置它，VM 消费这类槽时按 `strlen` 处理。

可用的类型常量：
- `LANG_SLOT_INVALID` — 未初始化
- `LANG_SLOT_BOOL` — 布尔值（`value.boolVal`）
- `LANG_SLOT_INT` — 整数值（`value.intVal`）
- `LANG_SLOT_FLOAT` — 浮点值（`value.floatVal`）
- `LANG_SLOT_STRING` — 字符串（`value.strVal`，VM 分期的长度保全副本；VM 在消费返回值时释放，模块不得释放，见 §22.6。字节长度见 `strLen` 尾域 / `LangSlotStrLen`，内嵌 NUL 完整保留）
- `LANG_SLOT_PTR` — 不透明指针（`value.ptrVal`，不参与 GC）
- `LANG_SLOT_OBJECT` — GC 管理对象（`value.objVal`，`Object*`）
- `LANG_SLOT_VOID` — 空值
- `LANG_SLOT_FUNCTION` — ALang 函数引用（`value.ptrVal`，`LangFuncRef*`）
- `LANG_SLOT_BYTES` — 字节串（`value.ptrVal` 指向 `LangBytesBuffer`；`MakeBytes` 创建，VM 在消费返回值时释放）
- `LANG_SLOT_ITERATOR` — 原生迭代器（`value.ptrVal`；`MakeNativeIterator` 创建）

### 22.4 创建返回值：必须使用 Make* 函数

原生函数的返回值必须通过 `api->Make*` 工厂函数创建。这是最重要的规则。

#### 正确的做法

```cpp
// ✓ 正确：通过 Make* 工厂函数创建返回值
static LangSlot MyFunc(LangModuleApi *api, LangSlot *args, int argc) {
  return api->MakeInt(42);                          // 整数
  return api->MakeFloat(3.14);                      // 浮点
  return api->MakeString("hello");                  // 字符串
  return api->MakeBool(true);                       // 布尔
  return api->MakeVoid();                           // 空
  return api->MakeObject(api);                      // 新对象
  return api->MakeList(api);                        // 新列表
  return api->MakeDict(api);                        // 新字典
  return api->MakeSet(api);                         // 新集合
  return api->MakePtr(ptr);                         // 不透明指针
}
```

#### 错误的做法

```cpp
// ✗ 错误：直接返回 args[i]
static LangSlot BadReturn(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc > 0 && args[0].type == LANG_SLOT_OBJECT) {
    return args[0];  // 直接复制 LangSlot，绕过了引用计数管理！
  }
  return api->MakeVoid();
}
```

#### 风险说明

`LangSlot` 是一个没有析构函数的 C 结构体。当它被复制、传递或返回时，不会自动调整 GC 引用计数。`Make*` 函数内部会正确设置引用计数（`GcRef`），确保 GC 对象在原生函数调用期间不被回收。

直接返回 `args[i]`（不经过 `Make*`）的风险：

1. 对象过早释放：返回的 LangSlot 不拥有独立的 GC 引用。VM 的 `ConvertLangSlotToVmSlot` 在转换结果时会通过 `Slot::MakeObject` 添加 `GcRef`，但 VM 会假设此 `GcRef` 是唯一的引用。如果该对象原本只被 `args[i]` 的 LangSlot 引用（引用计数为 1），转换后的 VM Slot 会将其增加到 2。然而当 `CleanupLangSlotArgs` 释放 `args[i]` 的引用时，引用计数降为 1，导致对象泄漏（直到 GC 扫描回收）。更严重的是，defensive `GcUnref` 逻辑会将此引用过度递减，导致引用计数归零 → RC 立即释放 → 后续 VM Slot 成为悬空指针 → use-after-free 崩溃。

2. 字符串双重释放：直接返回 `args[i]`（类型 `LANG_SLOT_STRING`）会使字符串的 `strdup` 指针被两个 LangSlot 共享。当两个 LangSlot 都被清理时，会调用 `free()` 两次 → double-free。

3. 函数引用双重释放：直接返回 `args[i]`（类型 `LANG_SLOT_FUNCTION`）会使 `LangFuncRef*` 被两个 LangSlot 共享，导致 `delete` 两次 → double-free。

本质原因：`LangSlot` 是纯 C 结构体，没有所有权语义。`Make*` 函数通过 `LangModuleApi` 内部机制（`GcRef`、`strdup`、`new`）为返回值建立独立的资源所有权。绕过 `Make*` 意味着绕过所有权管理，导致资源生命周期混乱。

#### 安全使用 `args[i]` 的例外：容器操作函数

以下 `LangModuleApi` 函数可以安全地接受 `args[i]`，因为它们在内部通过 `ConvertLangSlotToVmSlot` 正确处理了引用计数和字符串所有权：

```cpp
// ✓ 安全：SetAttr 内部调用 ConvertLangSlotToVmSlot（为对象 +1 GcRef，为字符串 strdup）
api->SetAttr(api, obj.value.objVal, "ref", args[0]);

// ✓ 安全：ListAppend 内部同样处理
api->ListAppend(api, &list, args[1]);

// ✓ 安全：DictPut 内部同样处理
api->DictPut(api, &dict, api->MakeString("key"), args[2]);

// ✓ 安全：SetAdd 内部同样处理
api->SetAdd(api, &set, args[3]);
```

这些函数是例外，因为它们不返回 `LangSlot`，而是将参数值存入容器。容器中存储的 `Slot` 拥有独立的 `GcRef`，而原始 `args[i]` 的引用由 `CleanupLangSlotArgs` 正常释放。

注意上述 sink 是消费型的：除容器内存储的独立引用外，它们还会释放 `val` 所携带的 Make* 交接 pin 或参数 pin（`ConsumeLangSlotGCRef`）。因此向这些 sink 传入裸借用槽（模块不持有其 pin 的对象，例如方法回调里经 `api->namespaceObj` 拿到的接收者）会多释放一次引用，使对象引用计数漂移、提前释放（use-after-free）。对裸借用必须使用非消费型 sink：

```cpp
// SetAttrBorrow：存储语义与 SetAttr 相同（容器内槽位持有独立 GcRef），
// 但不释放 val 的任何 pin，专用于 api->namespaceObj 等裸借用。
api->SetAttrBorrow(api, matchObj, "re", selfSlot);
```

#### 正确返回参数值的方法

如果需要返回参数值，必须通过 `Make*` 创建新值：

```cpp
static LangSlot ReturnArgSafely(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 1) return api->MakeVoid();

  switch (args[0].type) {
    case LANG_SLOT_INT:
      return api->MakeInt(args[0].value.intVal);
    case LANG_SLOT_FLOAT:
      return api->MakeFloat(args[0].value.floatVal);
    case LANG_SLOT_BOOL:
      return api->MakeBool(args[0].value.boolVal);
    case LANG_SLOT_STRING:
      return api->MakeString(args[0].value.strVal);  // MakeString 内部会 strdup
    case LANG_SLOT_OBJECT:
      // 需要返回对象时，创建一个新对象并复制属性
      return api->MakeVoid();  // 或通过其他方式返回
    default:
      return api->MakeVoid();
  }
}
```

### 22.5 创建和操作对象

#### 创建对象并设置属性

```cpp
static LangSlot MakePerson(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot obj = api->MakeObject(api);
  api->SetAttr(api, obj.value.objVal, "name", api->MakeString("Alice"));
  api->SetAttr(api, obj.value.objVal, "age", api->MakeInt(30));
  return obj;
}
```

#### 创建列表

```cpp
static LangSlot MakeNumberList(LangModuleApi *api, LangSlot *args, int argc) {
  long n = (argc > 0 && args[0].type == LANG_SLOT_INT) ? args[0].value.intVal : 10;
  LangSlot list = api->MakeList(api);
  for (long i = 0; i < n; ++i) {
    api->ListAppend(api, &list, api->MakeInt(i));
  }
  return list;
}
```

#### 创建字典

```cpp
static LangSlot MakeConfig(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot dict = api->MakeDict(api);
  api->DictPut(api, &dict, api->MakeString("host"), api->MakeString("localhost"));
  api->DictPut(api, &dict, api->MakeString("port"), api->MakeInt(8080));
  return dict;
}
```

#### 创建集合

```cpp
static LangSlot MakeIdSet(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot set = api->MakeSet(api);
  api->SetAdd(api, &set, api->MakeInt(1));
  api->SetAdd(api, &set, api->MakeInt(2));
  api->SetAdd(api, &set, api->MakeInt(3));
  return set;
}
```

### 22.6 字符串所有权规则

`LANG_SLOT_STRING` 类型的字符串在 VM 侧按长度保全复制传入（参数槽保留内嵌
NUL 并在 `strLen` 尾域记录真实字节长度；缓冲区仍 NUL 终止，`strlen` 消费方
行为不变）。所有权规则：

1. `api->MakeString(str)`：内部 `strdup` 传入的 `str`（入参 C-string 有界，
   `strLen = strlen`），返回的 LangSlot 拥有该副本的所有权。VM 在转换结果时会释放这个副本
2. 参数中的字符串：`args[i].value.strVal` 是 VM 创建的长度保全副本（内嵌
   NUL 完整保留），模块可以安全读取；字节长度经 `LangSlotStrLen(&args[i])`
   取得，以 `(ptr, len)` 对分期载荷（如 `std::string(ptr, len)`）
3. 模块不应直接释放参数字符串：参数清理由 VM 的 `CleanupLangSlotArgs` 自动处理
4. 返回参数字符串：必须通过 `api->MakeString(args[i].value.strVal)` 创建新的副本，不要直接返回 `args[i]`；
   注意 `MakeString` 入参是 C-string 有界的，含内嵌 NUL 的文本无法经它返回
   （decode 侧平台限制，SPEC 16.17 Platform note）

调用作用域追踪（call-scope ownership tracking）：每次原生调用进入时，VM 将
thread-local 的「slot 持有集」清空并存档（`PushLangSlotScope`）；`MakeString`/
`MakeBytes` 创建的缓冲区自动登记到持有集。调用结束时 `CleanupUnconsumedArgs` 释放
持有集中未被消费的缓冲区，因此 MakeString 缓冲区有三条消化路径：

5. 返回给 VM（函数返回值、`SetAttr`、容器元素）：转换即移交，由 VM 的字符串
   释放机制接管，持有集登记随之解除
6. 调用结束仍未消费：由调用结束时的扫除释放（不泄漏，但属于设计不良，见纪律 7）
7. 异常抛出：VM 的原生调用分发在 `catch (...)` 中同样执行调用末扫除，抛出路径
   与返回路径一致释放持有集中未消费的缓冲区（历史上 throw 曾绕过扫除、需要错误辅助
   函数手动释放，该缺陷类已闭合）。`std::string` 组装消息、仅在抛出边界转换仍是
   推荐纪律：避免中间缓冲区依赖调用结束时的扫除

所有权纪律（必须遵守）：不交给 VM 的值不过 `MakeString`。仅在值到达
VM 可见存储的边界（返回值、属性、容器元素）使用 `MakeString`/`MakeBytes`；纯
native 内部使用的值（日志组装、路径拼接、错误消息构造）一律使用 `std::string`，
不得为「方便」先 MakeString 再读 `strVal`，那样的缓冲区依赖调用结束时的扫除，
徒增生命周期负担且易在新的分发路径上重新泄漏（历史案例：sys 模块 init 与
fs/json 错误辅助函数）。后台线程/任务对象中的原生缓冲区同样不受调用作用域
保护，必须自带明确的所有权与释放点。

### 22.7 GC 引用计数规则

`LANG_SLOT_OBJECT` 类型的对象由 GC 管理。引用计数规则：

1. `api->MakeObject(api)`：创建新对象并增加一次 GC 引用（`GcRef`）。返回的 LangSlot 拥有此引用
2. 参数中的对象：`args[i].value.objVal` 已由 VM 的 `ConvertVmSlotToLangSlot` 增加了 `GcRef`，模块可以安全使用
3. 模块内部临时对象：通过 `MakeObject` 创建的临时对象如果不返回给调用方，其 GC 引用不会被显式释放。这些对象会在下次 GC 扫描时被回收
4. GC 安全性：`MakeObject` 创建的对象在返回调用方之前保持活跃。如果在 `MakeObject` 和 `return` 之间触发了 GC（例如通过大量 ListAppend 分配），新对象可能被回收。但 `MakeObject` 在创建时设置 `marked = true`，GC 扫描不会回收标记为 true 的对象。重要：如果模块在 `MakeObject` 之后长时间持有对象引用而不返回，且期间触发了 GC 扫描，对象可能被取消标记 → 在下次扫描时被回收。对于这种情况，应使用 `api->RetainObject`/`api->ReleaseObject`（见 20.8 节）
5. 不要直接使用 `GcRef`/`GcUnref`：这些是内部 API，模块不应直接调用。所有引用管理通过 `Make*` 和 `CleanupLangSlotArgs` 自动完成

### 22.8 CallFunction 和 RetainObject/ReleaseObject

模块可以通过 `api->CallFunction` 调用 ALang 函数：

```cpp
static LangSlot CallLangFunc(LangModuleApi *api, LangSlot *args, int argc) {
  // args[0] 是一个 ALang 函数
  LangSlot func = api->MakeFunction(api, args[0]);
  LangSlot callArgs[2] = { api->MakeInt(1), api->MakeInt(2) };
  LangSlot result = api->CallFunction(api, func, callArgs, 2);
  api->FreeFunction(api, func);
  return result;
}
```

重要：`CallFunction` 返回的 `LangSlot` 自带 1 个 caller-owned GC 引用（由 `ConvertVmSlotToLangSlot` 添加），且对象被注册到 thread-local retainer 集中作为 GC trace 根。因此 `CallFunction` 返回的对象无需立即调用 `RetainObject` 即可在原生代码中安全使用。但若要在跨多次 GC 周期或异步路径中长期持有，仍建议使用 `RetainObject`/`ReleaseObject` 显式管理引用。

线程与 GC safepoint 契约（跨线程调用）：`CallFunction`、`RunFunctionToCompletion` 可在任意原生线程上调用。非执行器线程（非主线程、非调度 worker）的首次调用会惰性绑定一个私有执行上下文，并在该调用的整个执行期间加入 GC safepoint quorum：调用入口先加入再到达，字节码派发循环每 64 条指令检查一次屏障请求并停泊，调用退出（返回/让出/异常展开）即退出 quorum。由此：

1. 非执行器线程执行的 ALang 代码与 GC mark 阶段互斥，回调内变异容器是安全的；
2. 调用者不得在持有任何原生互斥量的同时跨 `CallFunction`/`RunFunctionToCompletion`，停泊等待期间持有原生锁会与收集路径（其刻意不取原语 payload 锁）以外的持锁者形成死锁；
3. 回调内的原生调用不得无限阻塞，quorum 会等待该线程到达（内建方法作用域内的 GC 守卫会推迟到达，但仅限指令粒度）；
4. `RunFunctionToCompletion` 在非执行器线程上仅停泊等待（子协程由调度器推进），不会触碰协调者专属结构；宿主必须在 `Run()` 返回后、VM 析构前停止其线程上的 ALang 调用。

`RetainObject`/`ReleaseObject` 的两种语义：

1. 对非 `CallFunction` 来源的对象（如 `MakeObject` 长期持有）：
   - `RetainObject` 通过 `GcRef` 加 1 引用
   - `ReleaseObject` 通过 `GcUnref` 减 1 引用
   - 标准的加/减配对模式

2. 对 `CallFunction` 的结果对象：
   - `RetainObject` 是 no-op（对象已在 retainer 集中，`insert` 返回 false，不调用 `GcRef`）
   - `ReleaseObject` 从 retainer 集移除对象并调用 `GcUnref` 一次，释放 `ConvertVmSlotToLangSlot` 添加的 caller-owned 引用
   - 调用 `ReleaseObject` 后，`result.value.objVal` 不可再被解引用，对象可能立即被释放（refcount=0）或被下一次 GC sweep 回收

如果需要在 `CallFunction` 返回的结果上提取属性，可用如下模式（仍正确，意图不变，用完后释放）：

```cpp
LangSlot result = api->CallFunction(api, func, callArgs, 2);
if (result.type == LANG_SLOT_OBJECT) {
  // result 已自带 1 ref + GC trace 保护，立即可用，无需 RetainObject
  // ... 访问 result.value.objVal 的属性 ...
  LangSlot name = api->GetAttr(api, result.value.objVal, "name");
  // ... 使用 name ...
  api->ReleaseObject(api, result.value.objVal);    // 释放 caller-owned ref
  // 此后 result.value.objVal 不可再用
}
return result;  // 正常返回 result，VM 会处理引用
```

### 22.9 协程支持（yield）

原生模块可以支持协程 yield，用于异步操作。基本模式：

```cpp
// 异步上下文结构体
struct MyAsyncCtx {
  LangModuleApi *api;
  void *coro;       // api->heapFrame
  int someData;
};

// 回调函数：操作完成时恢复协程
static void OnComplete(void *ctx) {
  auto *mc = (MyAsyncCtx *)ctx;
  mc->api->CoroUnblock(mc->api, mc->coro, mc);
  if (mc->api->StopEventLoop != nullptr) {
    mc->api->StopEventLoop(mc->api->GetEventLoop());
  }
}

// 原生函数
static LangSlot MyAsyncFunc(LangModuleApi *api, LangSlot *args, int argc) {
  // 恢复路径：返回结果
  if (api->resumeContext != nullptr) {
    auto *ctx = (MyAsyncCtx *)api->resumeContext;
    LangSlot result = api->MakeString(ctx->someData ? "done" : "");
    delete ctx;
    return result;
  }

  // 首次调用：启动异步操作并 yield
  auto *ctx = new MyAsyncCtx{api, api->heapFrame, 42};
  StartAsyncOperation(ctx);            // 启动异步
  api->CoroBlock(api, ctx);            // yield
  return api->MakeVoid();              // yield 路径的返回值（会被丢弃）
}
```

yield 路径说明：
- `CoroBlock` 设置协程状态为 `CORO_WAITING`，暂停当前协程
- 之后返回的 `LangSlot`（通常是 `MakeVoid()` 或 `MakeString("")`）会被 VM 丢弃（走 yield 路径）。协程恢复后，指令重新派发，函数被再次调用
- 第二次调用时 `api->resumeContext != nullptr`，函数进入恢复路径，返回真正的结果

### 22.10 错误处理

使用 `api->ThrowError` 抛出可捕获的运行时错误：

```cpp
static LangSlot SafeDivide(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[0].type != LANG_SLOT_INT || args[1].type != LANG_SLOT_INT) {
    api->ThrowError(api, "divide requires two integers");
    return api->MakeVoid();  // ThrowError 不返回，此行不会执行
  }
  if (args[1].value.intVal == 0) {
    api->ThrowError(api, "division by zero");
    return api->MakeVoid();
  }
  return api->MakeInt(args[0].value.intVal / args[1].value.intVal);
}
```

`ThrowError` 会抛出一个可在 ALang 侧通过 `try`/`catch` 捕获的异常。

status 形态（无异常跨界）：不能或不愿以 C++ 异常跨越模块边界报错的
模块（纯 C 模块、异常 ABI 与 VM 不同的工具链）改用 `SetPendingError`：

```cpp
static LangSlot SafeDivide(LangModuleApi *api, LangSlot *args, int argc) {
  if (argc < 2 || args[1].value.intVal == 0) {
    api->SetPendingError(api, "ZeroDivisionError", "division by zero");
    return api->MakeVoid();  // 返回值被丢弃：VM 在调用边界抛出等价异常
  }
  return api->MakeInt(args[0].value.intVal / args[1].value.intVal);
}
```

`SetPendingError(api, typeName, msg)` 存储挂起错误并正常返回；VM 在
该次原生调用的完成边界消费槽位，在自己的栈帧内抛出等价类型化异常
（`typeName` 为 `nullptr` 时为普通 RuntimeError 形态，与 `ThrowError`
一致）。ALang 侧捕获行为与 throw 形态完全相同（类型化 catch、异常属性、
位置信息）。pending 槽以调用为周期，不可与 CoroBlock 并用（§22.1）。

### 22.11 完整示例

以下是一个完整的原生模块示例：

```cpp
// my_module.cc
#include "lang_module.h"
#include <cstring>

static LangSlot Hello(LangModuleApi *api, LangSlot *args, int argc) {
  const char *name = (argc > 0 && args[0].type == LANG_SLOT_STRING)
                     ? args[0].value.strVal : "world";
  char buf[256];
  snprintf(buf, sizeof(buf), "Hello, %s!", name);
  return api->MakeString(buf);
}

static LangSlot MakePerson(LangModuleApi *api, LangSlot *args, int argc) {
  LangSlot obj = api->MakeObject(api);
  api->SetAttr(api, obj.value.objVal, "name",
               (argc > 0) ? args[0] : api->MakeString("unknown"));
  api->SetAttr(api, obj.value.objVal, "score", api->MakeInt(100));
  return obj;
}

AL_API int LangModuleInit(LangModuleApi *api) {
  api->RegisterFunction(api, "hello", (LangNativeFunc)Hello, 1);
  api->RegisterFunction(api, "makePerson", (LangNativeFunc)MakePerson, 1);
  return 0;
}
```

编译：
```bash
g++ -shared -fPIC -o libmy_module.so my_module.cc -I/path/to/lang/api
```

在 ALang 中使用：
```
import my_module

msg = my_module.hello("Alice")
assert(msg == "Hello, Alice!")

p = my_module.makePerson("Bob")
assert(p.name == "Bob")
assert(p.score == 100)
```

---

**第五部分 · 参考与附录**

---

## 23. 语法速查

本章是查阅型参考：关键字清单、配对符号、括号与冒号的全部用途、源文件编码规则。

### 23.1 关键字

以下关键字在 `keyword.list` 中定义，不能用作标识符：

| 关键字 | 别名 | 说明 |
|--------|------|------|
| `function` | `func`, `def`, `method` | 函数定义 |
| `class` | `cls` | 类定义 |
| `if` | - | 条件语句 |
| `elif` | - | else-if 缩写，等价于 `else if` |
| `else` | - | else分支 |
| `for` | - | for-in循环 |
| `while` | - | while循环 |
| `break` | - | 中断循环 |
| `continue` | `cont` | 继续循环 |
| `pass` | - | 空语句 |
| `return` | - | 返回语句 |
| `import` | - | 导入模块 |
| `as` | - | 导入别名 |
| `this` | `self` | 实例引用 |
| `try` | - | 异常处理 |
| `catch` | - | 异常捕获 |
| `throw` | - | 抛出异常 |
| `finally` | - | finally 块 |
| `void` | - | 空值类型 / 字面量 |
| `yield` | - | 协程显式让出 |
| `co` | - | 协程创建 |
| `graph` | - | 图定义 |
| `ops` | - | 张量运算命名空间 |
| `extern` | - | 外部变量声明（嵌套函数引用外层作用域） |

> 注意：`true`、`false` 不是关键字而是布尔字面量（在词法分析中通过 `TYPE(bool)` 匹配，优先于标识符）。`not` 不是关键字而是逻辑运算符（等价于 `!`，在词法分析中作为运算符匹配）。三者均不可用作标识符。

### 23.2 保留关键字

| 关键字 | 说明 | 解析行为 |
|--------|------|---------|
| `inline` | 内联修饰符 | 静默忽略（无语义效果） |
| `static` | 静态修饰符 | 静默忽略（无语义效果） |
| `const` | 常量修饰符 | 只读绑定（变量声明形式生效，见 §3.5；类属性与其余形式静默忽略） |
| `weak` | 弱引用属性修饰符 | 上下文关键字：仅类体内 `weak name` 裸属性声明生效（见 §7.1.2）；其余位置为普通标识符 |
| `do` | do-while 循环 | 保留；使用会导致解析错误 |
| `goto` | 无条件跳转 | 保留；使用会导致解析错误 |

---

### 23.3 配对符号（闭合块配对符号）

#### 23.3.1 `()` 圆括号

| 用途 | 示例 | 说明 |
|------|------|------|
| 表达式分组 | `(a + b) * c` | 改变运算符优先级 |
| 函数参数列表 | `function foo(a, b)` | 定义函数的形参列表 |
| 函数调用 | `foo(1, 2)` | 调用函数并传入实参 |
| 类/对象初始化（命名） | `Point(x=5, y=3)` | 按属性名初始化 |
| 类/对象初始化（位置） | `Point(5, 3)` | 按属性声明顺序逐个初始化 |
| 空初始化 | `Point()` | 使用默认值初始化 |
| 模块初始化器 | `import m(level=3)` | 导入时覆盖模块变量默认值 |

语法规则：
- `if`/`while` 等控制流语句的条件表达式不要求用括号包裹（`if x > 5 {` 而非 `if (x > 5) {`）；如果写了括号，它只是表达式分组的一部分，非语法强制
- 圆括号内的逗号分隔多个表达式或参数
- 对象初始化支持命名参数 `(key=val)` 和顺序参数 `(val1, val2)` 两种语法
- `(expr)` 是表达式分组，不是单元素列表（与 `[expr]` 区分）

#### 23.3.2 `[]` 方括号

| 用途 | 示例 | 说明 |
|------|------|------|
| 列表字面量 | `[1, 2, 3]` | 创建列表 |
| 单元素列表 | `[42]` | 单个元素必须用 `[]` 包裹 |
| 空列表 | `[]` | 创建空列表 |
| 嵌套列表 | `[[1, 2], [3, 4]]` | 多维列表 |
| 下标访问 | `arr[0]` | 0-based 索引访问 |
| 负数下标访问 | `arr[-1]` | -1 表示最后一个元素 |
| 切片语法 | `arr[1:5]` | `[start:end]` 形式 |
| 带步长切片 | `arr[1:5:2]` | `[start:end:step]` 形式 |
| 省略边界切片 | `arr[:5]`, `arr[2:]`, `arr[::-1]` | 省略 start/end/step |
| 表达式切片 | `arr[a:b:c]` | start/end/step 可使用表达式 |

语法规则：
- `[42]` 是单元素列表，与 `(42)`（表达式分组）严格区分
- 下标访问支持负数索引
- 切片语法中 `:` 作为分隔符，start/end/step 均可省略
- 切片不越界报错，超出范围自动截断

#### 23.3.3 `{}` 花括号

| 用途 | 示例 | 说明 |
|------|------|------|
| 代码块 | `if x > 5 { body }` | 定义语句体 |
| 函数体 | `function foo() { body }` | 函数定义体 |
| 类体 | `class Point { attrs }` | 类定义体 |
| 图体 | `graph net() { body }` | 图定义体 |
| 字典字面量 | `{"a": 1, "b": 2}` | 键值对，用 `:` 分隔 |
| 集合字面量 | `{1, 2, 3}` | 逗号分隔，无冒号 |
| 格式化字符串插值 | `%"value = {x}"` | 在 `%"..."` 内嵌入表达式 |
| 转义花括号 | `%"{{literal}}"` | `{{` 输出 `{`，`}}` 输出 `}` |

语法规则：
- 代码块使用 `{ }` 定义，空格/缩进无语义
- `{ }` 在 格式化字符串 `%"..."` 内表示插值表达式
- `{expr}` 在初始化器中是带冒号的字典字面量 → `{key: val}` = 字典
- `{expr, expr}` 无冒号 → 集合字面量
- `{ }` 空花括号 = 空字典（不是空集合）

#### 23.3.4 `""` 双引号

| 用途 | 示例 | 说明 |
|------|------|------|
| 字符串字面量 | `"hello world"` | 定义字符串 |
| 空字符串 | `""` | 长度为0的字符串 |
| 格式化字符串前缀 | `%"..."` 或 `f"..."` | 格式化字符串 |
| 多行字符串 | `"line1\nline2"` 或直接换行 | 字符串内可含换行 |

转义序列：
| 序列 | 说明 |
|------|------|
| `\'` | 单引号字面量 |
| `\"` | 双引号字面量 |
| `\\` | 反斜杠字面量 |
| `\?` | 问号字面量 |
| `\n` | 换行符 |
| `\r` | 回车符 |
| `\t` | 制表符 |
| `\v` | 垂直制表符 |
| `\a` | 响铃符 |
| `\b` | 退格符 |
| `\e` | ESC 字符（U+001B） |
| `\f` | 换页符 |
| `\xNN` | 十六进制转义（恰好两位）：字符串中产生码位 U+00NN（`NN ≥ 0x80` 时按 UTF-8 编码为多字节序列）；`b"..."` 字节串中为原始字节 `0xNN` |
| `\uXXXX` | Unicode 转义（恰好 4 位十六进制）：产生对应码位并按 UTF-8 编码；代理对自动合并，孤立代理为编译错误；`b"..."` 字节串中非法 |
| `\UXXXXXXXX` | Unicode 转义（恰好 8 位十六进制，码位 ≤ U+10FFFF，超出为编译错误）；`b"..."` 字节串中非法 |
| `\0` … `\377` | 八进制转义（1-3 位八进制数字，值 ≤ 0o377，超出为编译错误）：字符串中产生码位 U+00NN（≥ 0x80 时按 UTF-8 编码）；`b"..."` 字节串中为原始字节 |

语法规则：
- 字符串支持使用双引号 `""` 或单引号 `''` 定义（两种引号等价）
- 格式化字符串前缀 `%"..."`（或 `%'...'`）内的 `{expr}` 会被插值替换
- 字符串可跨行（直接包含换行符）
- 未列出的转义序列（如 `\q`、`\8`、`\9`）为编译错误（`unexpected string literal`）；`\u`/`\U` 在 `b"..."` 字节串中同为编译错误

#### 23.3.5 `''` 单引号

两个单引号与两个双引号用法完全等价，可以互换使用

#### 23.3.6 `<>` 尖括号（复合运算符）

| 用途 | 示例 | 说明 |
|------|------|------|
| 输出运算符 | `<: "hello"` | 标准输出（`<:` 是两个字符的组合记号） |
| 输入运算符 | `>: x` | 标准输入（`>:` 是两个字符的组合记号） |

语法规则：
- `<>` 不作为独立的配对括号使用
- `<:` 和 `>:input` 是各自独立的复合运算符（两个字符组成的单一记号）
- `print()` 是内置函数，作用等同于 `<:`

#### 23.3.7 `'''...'''` 三单引号（块注释）

`'''` 三引号块注释语法：

```al
'''SKIP
# 此处代码被语法分析器Parser直接忽略
# 适用于临时禁用大段代码

function SkippedCode() {
  return 42
}
'''
```
语法规则：
- 以三个连续单引号 `'''` 开始，以三个连续单引号 `'''` 结束
- 开闭引号必须匹配（`'''` 不能与 `"""` 混用）
- 支持单行：`'''comment'''`，也支持跨越多行
- 可用在代码中间：`x = 5 '''comment''' + 3`
- 两个引号 `''` 为空字符串字面量（不是注释），四个引号 `''''` 为 `'''` 注释开头加一个多余的 `'`
- 不嵌套：首个 `'''` 即关闭注释

#### 23.3.8 `"""..."""` 三双引号（块注释）

与 `'''...'''` 完全等价的双引号版本：

```al
"""SKIP
# 此处代码被语法分析器Parser直接忽略
function Skipped() {
  return 0
}
"""
```

语法规则：
- 以三个连续双引号 `"""` 开始和结束
- 与 `'''...'''` 完全等价，可按需选用
- 支持单行、行内、多行三种形式（同 §23.3.7）
- 两个引号 `""` 为空字符串字面量（不是注释）

#### 23.3.9 `/*...*/` 块注释符号（块注释）

与三引号完全等价：

```al
/*SKIP
# 此处代码被语法分析器Parser直接忽略
function Skipped() {
  return 0
}
*/
```

语法规则：
- 以 `/*` 开始，以 `*/` 结束
- 与三引号注释等价，可按需选用
- 支持单行、行内、多行三种形式（同 §23.3.7）

---

### 23.4 括号用途总结

重要区分：

| 语法 | 含义 | 说明 |
|------|------|------|
| `[1, 2, 3]` | 列表字面量 | 逗号分隔多个元素 |
| `[42]` | **单元素列表** | 方括号包裹单个元素 → 列表 |
| `(expr)` | **表达式分组** | 圆括号包裹表达式 → 改变优先级 |
| `(42)` | 表达式分组（值为42） | 圆括号包裹单个值 → 还是该值本身 |
| `{1, 2}` | 集合字面量 | 逗号分隔，无冒号 |
| `{"a": 1}` | 字典字面量 | 键值对用冒号分隔 |
| `"text"` | 字符串字面量 | 双引号包裹 |
| `%"text {x}"` | 格式化字符串 | 双引号加 `%` 前缀，支持插值 |

### 23.5 代码块

使用 `{ }` 定义代码块：

```al
if x > 5 {
  <: "greater"
}

function Foo() {
  x = 10
  return x
}
```

注意：空格和制表符只起分隔作用，不用于定义代码块范围（代码块由 `{}` 定界）。

### 23.6 `:` 冒号的多重用途

`:` 是多用途的符号，根据上下文不同含义不同：

| 上下文 | 用途 | 示例 |
|--------|------|------|
| 类型注解（前置） | 变量声明时标注类型 | `x : int = 5` |
| 类型注解（后置） | 值后标注类型 | `x = 5 : int` |
| 类型注解（声明） | 仅声明类型不赋值 | `x : int` |
| 返回类型注解 | 函数返回类型（运行时检查） | `function foo() : int` |
| 参数类型注解 | 函数参数类型（当前仅接受语法，解析后丢弃，不做任何检查） | `function foo(a : int)` |
| for-in | 迭代分隔 | `for x : arr { }` |
| 切片 | 起始/结束/步长分隔 | `arr[1:5:2]` |
| 字典 | 键值对分隔 | `{"key": "value"}` |

### 23.7 源文件编码

- 源文件编码为 UTF-8。字符串字面量、f-string、注释内容对 UTF-8 字节透明透传；标识符中的 Unicode 字母规则见「标识符命名规则」。
- 文件首行行首的 UTF-8 BOM（`EF BB BF`）会被词法分析器自动跳过，与 `fs.readFile` 的 BOM 剥离行为（§16）及标准输入路径保持一致；不带 BOM 的文件不受影响。
- 首行 `#!al` shebang（§18.6）与 BOM 可共存（BOM 在前）。
- 行尾统一为 LF 语义：每行末尾紧邻 `\n` 的 `\r`（Windows CRLF 行尾）会被词法分析器静默剥除，CRLF 源文件与 LF 源文件解析行为完全一致（Windows 编辑器/git autocrlf 检出形态直接可用）。行中间孤立的 `\r`（非行尾）仍为非法字符，报错显示转义形态 `'\x0d'` 而非不可见空字符。

---

## 24. 命名约定

标识符的大小写风格、私有成员前缀与内置名冲突规则在此统一定义，编译器按本章规则给出引导性错误。

### 24.1 标识符命名规则

标识符（变量名、函数名、类名等）必须以字母（`a-z`/`A-Z`）、下划线 `_` 或 Unicode 字母开头，后续可含字母、数字、下划线或 Unicode 字母。ASCII 部分正则：`[a-zA-Z_][a-zA-Z0-9_]*`。大小写敏感。支持 Unicode 字母：非 ASCII 字符按 Unicode XID_Start（首字符）/ XID_Continue（后续）字符类判定（Unicode 16.0），UTF-8 序列须合法（严格 RFC 3629：过长编码/代理区/超 U+10FFFF/截断均报错）；组合标记（Mn 类，如 U+0301）不可作首字符但可作后续。不做 NFC/NFD 规一化：组合与分解形式是不同标识符。不可见格式字符（Cf 类：零宽空格 U+200B、双向控制符 U+202A-202E、U+FEFF 等）与符号/emoji 均不可作标识符字符，词法期明确报错。关键字仍为 ASCII，XID_Continue 后缀使 `ifπ` 整体词法为标识符。模块/目录命名暂仍限定 ASCII。标识符最大长度无显式限制（词法器动态行缓冲）。

### 24.2 大小写约定

| 分类 | 约定 | 示例 |
|------|------|------|
| 用户函数 | **PascalCase** | `function Fibonacci(n)`、`function ParseAction()` |
| 类名 | **PascalCase** | `class Point`、`class StreamReader` |
| 类方法 | **PascalCase** | `function SetValue()`、`function IsAlive()` |
| 局部变量 | **camelCase** | `actionPos`、`emptyCount`、`baseVal` |
| 类属性 | **camelCase** | `this.count`、`this.filePath` |
| 模块名/目录名 | snake_case 允许 | `math_utils`、`string_utils` |
| 文件名 | snake_case 允许 | `test_array_methods.al`、`repl_utils/` |

### 24.3 snake_case 拒绝

内置类型方法名必须使用 camelCase。VM 在方法分发时显式拒绝 snake_case 及其它错误命名写法，并给出指引错误：

| 错误写法 | 正确写法 | 错误消息 |
|--------------------|--------------------|----------|
| `.to_string()` | `.toString()` | `'to_string' is incorrect, use 'toString'` |
| `.startswith()` | `.startsWith()` | `'startswith' is incorrect, use 'startsWith'` |
| `.endswith()` | `.endsWith()` | `'endswith' is incorrect, use 'endsWith'` |
| `.rFind()` | `.rfind()` | `'rFind' is incorrect, use 'rfind'` |
| `.rStrip()` | `.rstrip()` | `'rStrip' is incorrect, use 'rstrip'` |
| `.to_list()` | `.toList()` | `'to_list' is incorrect, use 'toList'` |

字符串方法拒绝 4 个错误别名（`rFind`/`startswith`/`endswith`/`rStrip`），其中 `rfind` 与 `rstrip` 为全小写例外；列表方法拒绝 `to_string`；字典方法拒绝 `to_string`；集合方法拒绝 `to_list` 和 `to_string`。

### 24.4 私有成员约定

以 `_` 开头的标识符（含 `__` 双下划线开头）为私有成员：

- 模块级私有：`_var`、`_func()` 只能在定义它的模块内部访问
- 类级私有：`_attr`、`_method()` 只能在类方法内部访问（直接 `_attr` 或 `this._attr`）
- 从外部访问 `_` 开头的成员（如 `module._var`、`obj._attr`）会导致编译错误（动态路径上为运行时错误）

### 24.5 内置函数命名

| 分类 | 约定 | 示例 |
|------|------|------|
| 内置类型构造函数 | 小写 | `int()`、`float()`、`str()`、`bool()`、`list()`、`set()`、`dict()`、`tensor()`、`bytes()`、`void()`、`fstr()` |
| 内置全局函数 | 小写 | `len()`、`range()`、`type()`、`print()`、`assert()`、`eval()`、`exec()`、`chr()`、`ord()`、`abs()`、`min()`、`max()`、`exit()`、`registerExitHandler()`、`input()`、`readLine()`、`readRaw()`、`setRawMode()`、`feedInput()`、`waitGroup()` |
| 模块函数 | camelCase | `socket.tcpConnect`、`http.get`、`fs.readFile`、`time.timeNs`、`os.getEnv`、`signal.waitSignal` |
| 模块常量 | 小写 camelCase | `math.pi`、`math.e`、`logging.DEBUG`、`logging.INFO` |

约束（新增原生/stdlib 模块时必须遵守）：通过 `LangModuleInit` 的 `RegisterFunction`/`RegisterFunctionN`（原生模块）或 stdlib 源码模块导出的函数与方法名一律使用 camelCase（多词首个词小写，如 `waitSignal`、`getTermSize`）；单个单词全小写（如 `names`、`kill`）。不得使用 PascalCase 或 snake_case 导出内置 API。

### 24.6 保留字

关键字列表中定义的所有关键字（见 §23.1）均不能用作标识符。`true`、`false`（布尔字面量）和 `not`（逻辑运算符）在词法分析中优先于标识符匹配，不可用作标识符。

### 24.7 正典形式速查表

语言中存在少量等价写法族（历史兼容与常见外来写法兼容），本节指定每个族的**正典形式**。非正典形式合法、不会被拒绝，但文档、formatter 与 lint 都引导到正典列；新增代码应统一使用正典形式。来自其他语言的常见写法不属于等价族（如 `for x in arr`、`lambda`、`__init__`），它们不是合法语法，使用时会得到引导性错误（见 §5.2.2、§6.1、§7.2、§8.1）。

| 等价族 | 正典形式 | 非正典形式（合法） |
|--------|----------|-------------------|
| 函数定义关键字 | `function` | `func`、`def`、`method` |
| 类定义关键字 | `class` | `cls` |
| else-if | `else if` | `elif` |
| 逻辑非 | `!` | `not` |
| continue | `continue` | `cont` |
| 实例引用 | `this` | `self` |
| f-string 前缀 | `%"..."` | `f"..."`、`%'...'`、`f'...'` |
| 注释 | `#` | `//`、`/* */`、`''' '''`、`""" """` |
| 字符串引号 | `""` | `''` |
| 类型注解位置 | 前置 `x : int = 5` | 值后 `x = 5 : int`、仅声明 `x : int` |
| dict 插入 | `put` | `insert` |
| dict 查键 | `contains` | `has` |
| list 追加 | `push` | `append` |
| 字符串去空白 | `trim` | `strip`（含 `lstrip`/`rstrip` 场景除外） |
| json 序列化/反序列化 | `json.stringify` / `json.parse` | `json.dumps` / `json.loads` |
| 输出 | 语句级 `print(x)`；流式/无空格场景 `<: x` | 混用两种（同一函数内择一并保持一致） |
| 导入初始化器分隔 | `,` | `;` |
| 长度读取 | `.len` 属性 | `len(x)`（对容器统一属性形式） |

正典化不是语言硬约束：编译器不拒绝非正典形式，也不会对既有别名新增拒绝表（§24.3 的 snake_case 拒绝与各方法名引导错误仍然生效）。formatter（§26.3）的正典化改写档与 lint 的风格提示（`als --check --strict`）都以本表为准。

---

## 25. 附录：完整示例程序

可直接运行的完整程序样例；更小的片段示例在各章正文内。

### 25.1 基础示例

```al
#!al
# Hello World 示例

function Main() {
  <: "Hello, ALang!\n"
  
  x = 10
  y = 20
  <: %"x + y = {x + y}\n"
  
  arr = [1, 2, 3, 4, 5]
  sum = 0
  for n : arr {
    sum = sum + n
  }
  <: %"sum of list = {sum}\n"
}

Main()
```

### 25.2 类示例

```al
#!al
# 类定义示例

class Person {
  name = "unknown"
  age = 0
  
  function Greet() {
    <: %"Hello, I'm {this.name}, age {this.age}\n"
  }
  
  function SetAge(a) {
    this.age = a
  }
}

p = Person(name="Alice")
p.SetAge(25)
p.Greet()
```

### 25.3 模块示例

```al
#!al
# 模块使用示例

import math_utils as math

result = math.factorial(5)
<: %"5! = {result}\n"

import config(environment="production")
<: %"Environment: {config.environment}\n"
```
## 26. 语言服务（als）

`als` 是 ALang 官方语言服务器（clangd 的 ALang 等价物）。它与解释器共用同一前端
（lexer/parser/compiler），诊断语义同源；对外采用 LSP 3.17 over stdio，任何 LSP
客户端均可连接。

### 26.1 命令行形态

| 命令 | 行为 |
|---|---|
| `als` | 启动语言服务器（stdin/stdout 上的 LSP JSON-RPC）；stdin 为 TTY 时打印提示并退出 |
| `als --check <file>` | 单文件诊断：输出 JSON 诊断数组，退出码 0/1（有错误为 1）；`--semantic` 追加编译级诊断 |
| `als --gen-stubs --out <dir> [--llm]` | 生成桩/清单文件（modules.json / stdlib.json / intrinsics.json / builtins.json）；`--llm` 追加产出 `llm_context.md`——单文件 LLM 快速参考（正典形式表、常见误写对照表、内建面、异常层次、原生模块清单），可整体注入模型 system prompt |
| `als --version` | 版本号 |

`--check` 的诊断对象字段：`file`、`line`（1-based）、`col`（1-based）、`len`（字节）、
`severity`（`error`/`warning`）、`message`。语法级诊断启用语句级错误恢复：单文件
报告多条诊断（上限 50 条），第一条之后的语句错误不再互相遮蔽。

### 26.2 能力矩阵

- 文本同步：全量（`TextDocumentSyncKind.Full`）
- 诊断：`publishDiagnostics`（解析级，随 `--semantic` 语义扩展）
- 大纲/符号：`documentSymbol`（层级）、`workspace/symbol`
- 折叠：`foldingRange`（块级）
- 选区：`selectionRange`（AST 节点链）
- 导航/重命名：`definition`、`references`、`documentHighlight`、`rename`（带 `prepareRename`）
- 悬停：`hover`（纯文本：声明形态，含注解/推断/签名/导入 + 附着的 `#` 文档块；桩清单补齐原生/stdlib/内建名）
- 补全：`completion`（成员访问，包括 import 成员/按接收者类型的内建方法/`this.` 类成员；类型注解位、import 位、默认作用域；关键字与块片段；启发式排序，上限 120 条）
- 签名帮助：`signatureHelp`（反向 token 扫描定位包裹调用，支持跨行/嵌套；顶层逗号数定 `activeParameter`；callee 经文档声明（fn/graph）与桩清单两级解析）
- 行内提示：`inlayHint`（编译器推断引擎记录未注解名称赋值的初始化器类型，与注解校验同源；每个提示 `": 类型"` 附着于目标名后间隙；分析诊断走暂存槽，发布诊断保持解析级）
- 代码操作：`codeAction`（光标落在未注解名称赋值目标上时提供唯一 refactor 动作，标题 `Annotate 'x' as '类型'`，WorkspaceEdit 在目标名后零宽插入 `": 类型"`；注解目标与解析破损时无动作）
- 调用层次：`prepareCallHierarchy` + `incomingCalls`/`outgoingCalls`（prepare 解析包含位置的最内层函数/方法，名称覆盖优先；incoming 由引用同源的标识符出现映射到最内层包裹函数，定义名不算调用点；outgoing 来自分析 pass 的 callee 记录，仅解析到顶层函数/图声明（方法与构造调用不解析，文档化 v1 边界；打开文档走活解析，未打开文件走索引快照，不做临时解析，前端 AST 池单活）
- 类型层次：`prepareTypeHierarchy` + `supertypes`/`subtypes`（类基链跨打开文档与索引文件解析；索引在重建时收集每文件的定义行与基名快照）
- 语义着色：`semanticTokens/full`（词法级 keyword/operator/comment/string/number 加分析级 type/function，类型注解与类名着 type，函数/方法定义名与调用 callee 着 function；内嵌于字符串字面量的记录跳过，起点重合时语义分类优先于词法关键字）
- 格式化：`documentFormattingProvider`、`documentRangeFormattingProvider`
- 位置编码：`positionEncodings` 协商，优先 `utf-8`（字节列直通），回退 `utf-16`

### 26.3 格式化规则

als 格式化器是保留注释的 token 级格式化器，规则固定：

- 4 空格缩进；`{` 保留在头部同行；多行块的 `}` 独占一行，`} else {` / `} elif ... {` 保持同行
- 二元运算符两侧各一空格；逗号后一空格；`(`/`[` 紧贴调用目标；一元运算符紧贴操作数
- 切片冒号紧凑（`s[1:3]`）；其余冒号两侧空格（`x : int`、`a ? b : c`）
- 注释内容与空行原样保留；不重排长行；不做引号归一（字符串按原文切片回放）
- 源码中写在同一行的块（`if x { return 1 }`）保持单行
- 红线：格式化幂等（对输出再格式化结果不变）；注释保留

### 26.3.1 strict lint（`als --check --strict`）

`--strict` 在诊断 JSON 中追加 WARNING 级 lint 提示（永不作为错误），检查三族：

- **重复顶层定义**：同名顶层函数定义多次（运行时后者静默覆盖）
- **snake_case 用户标识符**：顶层函数名含下划线（正典形式为 PascalCase，见 §24.7；内置 API 的 camelCase 不受影响）
- **未使用导入**：导入绑定的名字（别名或模块命名空间末段）在导入语句之后从未再出现

实现为解析后的 token 流扫描（design/ai_affinity_plan.md §3.4）；仅建议、不阻断。

### 26.4 工具链测试

als 的一致性测试位于 `tests/lsp/`（真实 stdio 拉起 als 的 ALang 脚本化 JSON-RPC
断言）与 `tests/ut/lsp/`（JSON-RPC 分帧、格式化幂等的 C++ 单元测试）；前端复用层
（`Frontend::Parse`）的测试位于 `tests/ut/frontend/`。

---

## 27. 版本信息

- 语言版本: v0.1（构建脚本 `build.sh` 注入 `LANG_VERSION`；CMake `project` 版本 1.0 不驱动语言版本号）
- 实现能力与限制：支持 Trace-based JIT（x86-64 与 ARM64 双后端，含 Apple Silicon W^X、Windows Win64 ABI），覆盖整数/浮点算术、对象属性、方法内联、类初始化缓存等优化。支持 `co`/`yield`/`waitGroup` 协程与 socket/http/fs/os/time 等 I/O 集成。标准库提供 re/socket/http/math/array/fs/path/time/os/json/pty/sys/debug 模块（原生）与 logging 模块（ALang 源码）。限制：模块循环导入不支持；JIT 不支持字符串操作、异常处理、dict/set 操作、多重继承属性重映射等（详见 §21.6.8）。

---

