# ALang Unicode 重构方案：从字节级到字符级（跟随 Python 3 路线）

> 状态：已定稿（评审通过 2026-08-17）— 实现进行中
> 作者：zqh
> 创建日期：2026-08-17
> 关联 bug：`agent/lama` 的 `PrintStreamChunk` 中文字节级迭代导致流式响应乱码
> 关联 spec：`.al/A_LANG_SPECIFICATION_v0.1.md` 第 9 章

## 1. 背景与动机

### 1.1 现状（v0.1）

ALang 字符串采用 Python 2 / Rust / Go 的设计路线：**内部 UTF-8 字节存储，字符串操作在字节层面进行，但加了一层「UTF-8 安全网」**（spec line 3487）：

| 操作 | v0.1 行为 |
|------|-----------|
| `s.len` | 字节长度（byte length） |
| `s[i]` | 单字节（1-byte string） |
| `s.char(i)` | 完整 UTF-8 字符；`i` 在续延字节上则**抛 RuntimeError** |
| `s.slice(start, end)` step>0 | 字节切片，`end` 自动向后调整到字符边界——**落在中间返回空串** |
| `s.split("")` | 按 UTF-8 字符拆分 |
| `s.reverse()` | 按字符反转 |
| `s.upper()` / `s.lower()` | 仅转换 ASCII，非 ASCII 字节原样保留 |
| `ord(s)` | 第一个字符解码为 Unicode 码点 |
| `chr(n)` | 码点编码为 UTF-8 字符串 |

### 1.2 已暴露的设计缺陷

在 `agent/lama` 的 `tui/layout_mgr.al::PrintStreamChunk` 中，作者按字节迭代字符串：

```al
while i < text.len {
    ch = text.slice(i, i + 1)   # 期望返回单字节
    <: ch
    i = i + 1
}
```

对 `"要分析"`（9 字节 / 3 字符）实际行为（已测试验证）：

| `i` | `slice(i,i+1)` | 终端收到 |
|-----|----------------|----------|
| 0 | `""`（空串，end 被向后调整到 0） | 无 |
| 1 | `""` | 无 |
| 2 | `"\x81"`（续延字节） | `□` 替换字符 |
| 3,4 | `""` | 无 |
| 5 | `"\x86"` | `□` |
| 8 | `"\x90"` | `□` |

每个 3 字节中文字符只输出**最后 1 字节**（孤立续延字节），终端无法解码 → 乱码。

同样的 bug 模式存在于 `tui/ansi.al::StripAnsi` 与 `TruncateAnsi` 中。

### 1.3 根因分析

不是 spec 的实现 bug，而是**设计层面的脚枪（footgun）**：

1. **静默失败模式**：`s.slice(0, 1)` 在 end 落在字符中间时返回空串，**不抛错**。而 `s.char(1)`（落在续延字节）会抛 RuntimeError。两种 API 的失败模式不一致，让字节级迭代 bug 隐藏到运行时才表现为乱码。
2. **默认行为不符合直觉**：用户直觉上认为 `slice(i, i+1)` 返回一个「单元」（字符或字节），实际既非完整字符、也不输出字节——而是吞掉。
3. **三种「长度」概念混淆**：
   - 字节长度（`s.len`，当前）
   - 字符数（codepoint count）
   - 显示宽度（CJK=2，ASCII=1，组合字符=0）
   
   v0.1 把字节长度作为默认，迫使所有需要字符或显示宽度的代码手动用 `Utf8CharByteWidth` / `CodepointWidth` 计算——极易出错。

### 1.4 各语言对照

| 语言 | 字符串底层 | `len(s)` | `s[i]` | 切到字符中间 | 字符迭代惯用法 | 此类 bug |
|------|-----------|----------|--------|--------------|------------------|---------|
| **ALang v0.1** | UTF-8 字节 | 字节数 | 单字节 | **静默返回 `""`** | `s.char(i)` / 手算 | 有 |
| Python 3 | Unicode 码点 | 字符数 | 完整字符 | 不可能 | `for ch in s` | 无 |
| Rust | UTF-8 字节 | 字节数 | **panic** | **panic** | `s.chars()` | 编译期/运行期立即暴露 |
| Go | UTF-8 字节 | 字节数 | 单字节 | 不可能（`range` 自动按 rune） | `for i, r := range s` | 无 |
| JavaScript | UTF-16 单元 | UTF-16 单元数 | UTF-16 单元 | 返回半个代理项 | `Array.from(s)` / `[...s]` | 仅代理对（emoji） |

**结论**：Python 3 通过把字符串默认定义为码点序列，从根本上消除此类 bug。A-Lang 应跟随此路线。

## 2. 目标设计（v0.2）

### 2.1 核心原则

1. **字符串 = Unicode 码点序列**（不是字节序列）
2. **字节级访问必须显式**：通过新的 `bytes` 类型或 `s.byteLen` / `s.byte(i)` 显式获取
3. **切片永不产生半字符**：`s.slice(a, b)` 总是返回完整的若干字符
4. **失败模式统一为 panic 或显式错误**：消除静默吞字节

### 2.2 新语义表

| 操作 | v0.2 行为 | 与 v0.1 差异 |
|------|-----------|-------------|
| `s.len` | **字符数**（codepoint count） | ⚠ 破坏性：原为字节数 |
| `s[i]` | **完整字符**（1 codepoint string） | ⚠ 破坏性：原为单字节 |
| `s.char(i)` | 弃用（= `s[i]`，发出 deprecation warning） | 兼容 |
| `s.slice(start, end)` step>0 | 字符级切片，`end` 不调整 | ⚠ 破坏性：原自动向后调整 |
| `s.slice(start, end)` step<0 | 字符级反向切片 | ⚠ 破坏性 |
| `s.split("")` | 字符级拆分（与 v0.1 一致） | 无差异 |
| `s.reverse()` | 按字符反转（与 v0.1 一致） | 无差异 |
| `s.upper()` / `s.lower()` | **按 Unicode 大小写规则转换**（含 Latin-1 补充、Greek、Cyrillic 等） | ⚠ 行为变化：原仅 ASCII |
| `ord(s)` | 第一个字符的码点（与 v0.1 一致） | 无差异 |
| `chr(n)` | 码点 → 字符串（与 v0.1 一致） | 无差异 |
| `s.byteLen` | **新增**：字节长度（原 `s.len` 的行为） | 新增 |
| `s.byte(i)` | **新增**：第 i 字节（返回 int） | 新增 |
| `s.bytes()` | **新增**：返回 `bytes` 类型实例 | 新增 |
| `bytes(s)` 内建 | **新增**：字符串 → bytes（UTF-8 编码） | 新增 |
| `str(b)` 内建 | **新增**：bytes → 字符串（UTF-8 解码，无效序列用 U+FFFD 替换） | 新增 |

### 2.3 三种「长度」的清晰边界

```
s.len            → 字符数（用于循环、显示逻辑）
s.byteLen        → 字节长度（用于缓冲区分配、序列化大小预估）
style.StrDisplayWidth(s) → 显示宽度（用于终端列宽、表格对齐）
```

后两者保持显式调用，避免与「逻辑长度」混淆。

### 2.4 字节级 API 细节

#### 2.4.1 `bytes` 类型

新增原生类型 `bytes`（不可变字节序列）。设计参考 Python 3：

```al
b = bytes("你好")        # UTF-8 编码 → 6 字节的 bytes 对象
b.len                   # 6（字节数）
b[0]                    # 0xE8（int，不是 string！）
b[0:3]                  # bytes("\xE8\xA6\x81")
b.decode()              # "你好"（UTF-8 解码，无效字节替换为 U+FFFD）
b.decode("utf-8", "strict")  # 严格模式，无效字节抛错
b.decode("utf-8", "replace") # 替换模式（默认）
b.hex()                 # "e8a681"（十六进制表示）
str(b)                  # 等同 b.decode()
```

`bytes` 也可从字面量创建：
```al
b = b"\xE8\xA6\x81"     # bytes 字面量
b = b"hello"            # ASCII bytes 字面量
```

#### 2.4.2 字符串上的字节访问

为兼容底层场景（如 `fs.readFile` 读取未编码字节、网络协议解析），字符串保留显式字节访问：

```al
s = "你好"
s.byteLen               # 6
s.byte(0)               # 0xE8 (int)
s.bytes()               # bytes 对象（= bytes(s)）
```

### 2.5 字符串字面量语法

保持不变：

```al
s1 = "hello"
s2 = 'hello'
s3 = %"text {expr}"          # 插值字符串
s4 = f"text {expr}"          # 同上
b1 = b"\xE8\xA6\x81"        # 新增：bytes 字面量
```

### 2.6 字符迭代惯用法

```al
# 推荐写法（与 Python 3 一致）
for ch : s {           # 字符迭代
    <: ch
}

# 索引访问
for i : range(s.len) {
    <: s[i]            # 完整字符
}

# 字符 split
chars = s.split("")    # 字符列表
```

## 3. 内部实现策略

### 3.1 存储表示

**采用方案 C：UTF-8 字节 + 码点缓存**

理由：
- 保持磁盘上字符串序列化格式不变（与 v0.1 `.alc` 文件兼容）
- `s.len` 从 O(n) 降为 O(1)（缓存码点数）
- 修改字符串时（拼接、切片）重新计算缓存
- 内存开销小（仅多存一个 int）

```c
struct String {
    uint8_t* utf8_bytes;   // UTF-8 字节缓冲
    size_t byte_len;
    size_t codepoint_count; // 缓存：码点数（v0.2 新增）
    // 可选：缓存索引数组（byte_pos → codepoint_index），加速随机访问
    size_t* cp_index;      // NULL 表示未构建（懒加载）
};
```

随机访问 `s[i]`（i 是码点索引）：
1. 若 `cp_index` 已构建：O(1) 查找 → `utf8_bytes[cp_index[i]]`
2. 若未构建：从上次访问位置线性扫描 UTF-8 序列，平均 O(1)（顺序访问模式）

### 3.2 关键操作实现要点

| 操作 | 实现要点 |
|------|----------|
| `s.len` | 返回 `codepoint_count`（O(1)） |
| `s[i]` | 通过 `cp_index` 或线性扫描定位到第 i 个字符的起始字节，解码并返回完整字符 |
| `s.slice(a, b)` | 字符级切片：定位 a 和 b 的字节位置，返回新 String |
| `s + s2` | 字节级拼接（保持原行为）+ 重算 codepoint_count |
| `bytes(s)` | 直接复用 `utf8_bytes` 缓冲，构造 bytes 对象 |
| `bytes.decode()` | UTF-8 解码，无效字节用 U+FFFD 替换 |
| `s.byte(i)` | 直接索引 `utf8_bytes[i]` |
| `s.byteLen` | 返回 `byte_len` |
| `ord(s)` | 解码第一个字符 → 码点 |
| `chr(n)` | 码点 → UTF-8 字符串 |

### 3.3 错误处理

**`s[i]` 越界**：保持当前行为（运行时 panic 或返回 `""`，按 spec 决定）

**`s.slice(a, b)` 越界**：保持当前行为（自动截断到 `[0, len]`）

**UTF-8 解码失败（`bytes.decode()` 严格模式）**：抛 `RuntimeError: invalid UTF-8 sequence at byte offset N`

**无效码点（`chr(n)` 中 n 不在 [0, 0x10FFFF]）**：保持当前行为（panic）

## 4. 改动点清单

### 4.1 spec 文档（`A_LANG_SPECIFICATION.md` 与 `.al/A_LANG_SPECIFICATION_v0.1.md`）

| 章节 | 改动 |
|------|------|
| §9.1 字符串基础 | 改为「字符串是 Unicode 码点序列，内部以 UTF-8 编码存储」 |
| §9.6 字符串操作表 | `s.len` 改为「字符数」；`s[i]` 改为「完整字符」；移除「end 自动调整」语义 |
| §9.6.13 `char(i)` | 标注弃用（deprecation），保留作为 `s[i]` 别名 |
| §9.7 切片语义 | 删除「end 自动调整」段落；改为「切片按字符边界，永远不会产生半字符」 |
| §9.8（新增）`bytes` 类型 | 新增 bytes 类型、字面量、操作 |
| §9.9（新增）字符迭代 | 推荐用 `for ch : s` 迭代，与 Python 3 一致 |
| §9.10（新增）字节级 API | `s.byteLen`、`s.byte(i)`、`s.bytes()`、`bytes()` 内建 |
| §7 内建函数表 | 新增 `bytes(x)`、`str(b)` 内建 |
| §9 字符串大小写 | `upper()`/`lower()` 改为 Unicode 大小写规则 |

### 4.2 编译器（`lang/c/`）

| 文件 | 改动 |
|------|------|
| `value.h` / `value.cc` | `String` 结构体新增 `codepoint_count`、`cp_index` 字段；构造时计算 |
| `string_ops.cc` | `len`、`index`、`slice`、`charAt` 等操作改为码点级 |
| `builtins.cc` | 新增 `bytes()`、`str(b)` 内建；`ord`、`chr` 保持 |
| `vm.cc`（字符串指令） | 字符串长度、索引字节码改为码点级语义 |
| `compiler.cc` | 字符串字面量编译时计算 codepoint_count；新增 `b"..."` 字面量解析 |
| `parser.cc` | 新增 `b"..."` bytes 字面量语法 |
| `type_system.cc` | 新增 `bytes` 类型；`str` 与 `bytes` 区分类型检查 |

### 4.3 标准库（`modules/`）

| 模块 | 改动 |
|------|------|
| `fs` | `fs.readFile` 返回 string（自动 UTF-8 解码）；新增 `fs.readBytes(path)` 返回 bytes；`fs.writeFile` 接受 string 或 bytes |
| `os` | `os.popen` 返回 string（UTF-8 解码）；新增 `os.popenBytes` 返回 bytes |
| `net` | `net.tcpRecv` 返回 bytes；`net.httpGet`/`httpPost` 返回 string（解码） |
| `re`（PCRE2） | 切换到 PCRE2 UTF 模式；match/replace 结果按字符索引 |
| `json` | `json.parse` 中字符串值保持为 string；`json.stringify` 输出 UTF-8 |
| `logging` | 日志消息字符串按字符处理 |

### 4.4 stdlib `.alc`（`stdlib/`、`.al/lib/`）

- `logging.alc` 等预编译模块需重新编译（`make -C build/stdlib_native`）
- 删除 entry-directory caches：`rm -rf agent/lama/.alc` 等

### 4.5 现有代码迁移（`agent/lama/` 与 `tests/`）

需逐个审查的使用模式：

#### 模式 A：字节级迭代（高危）

```al
# v0.1 写法（BUG-PRONE）
i = 0
while i < s.len {
    ch = s.slice(i, i + 1)
    ...
    i = i + 1
}
```

迁移到 v0.2：

```al
# v0.2 等价写法（自动正确）
i = 0
while i < s.len {           # s.len 现在是字符数
    ch = s[i]               # s[i] 现在是完整字符
    ...
    i = i + 1              # 按字符推进
}

# 或更 Pythonic：
for ch : s { ... }
```

**lama 中受影响位置**（已通过 grep 定位）：
- `agent/tui/ansi.al::StripAnsi`（v0.2 后 `for ch : s` 即可，但需手动跳过 ANSI 转义）
- `agent/tui/ansi.al::TruncateAnsi`（同上）
- `agent/tui/layout_mgr.al::PrintStreamChunk`
- `agent/tui/input.al`（已正确使用 `style.Utf8CharByteWidth`，迁移后可简化）

#### 模式 B：字节长度判断

```al
# v0.1
if s.len > 100 { ... }    # 字节长度

# v0.2
if s.byteLen > 100 { ... }    # 字节长度（显式）
# 或
if s.len > 100 { ... }        # 字符数（语义变化！需评估场景）
```

**lama 中受影响位置**：`agent/llm.al` 多处 `body.len`、`response.len` 等。这些场景关心字节数（HTTP body size），应迁移为 `s.byteLen`。

#### 模式 C：字节级索引访问

```al
# v0.1
b = s[0]                   # 单字节 string
if b == chr(27) { ... }    # ESC 检测

# v0.2
if s[0] == chr(27) { ... } # s[0] 现在是完整字符；ESC 是单字节 ASCII，仍能比较
# 或更明确：
if s.byte(0) == 27 { ... } # 显式字节访问
```

#### 模式 D：字节切片（前缀匹配等）

```al
# v0.1
if s.slice(0, 6) == "paste:" { ... }   # 字节切片

# v0.2
if s.slice(0, 6) == "paste:" { ... }    # 字符切片；若 s 前 6 字符是 ASCII，行为一致
# 若需要字节级前缀匹配（处理可能含非 ASCII 的二进制数据）：
if s.bytes().slice(0, 6) == b"paste:" { ... }
```

#### 模式 E：显示宽度计算

```al
# v0.1（lama 已正确使用）
w = style.StrDisplayWidth(s)

# v0.2
w = style.StrDisplayWidth(s)   # 仍保留；显示宽度 ≠ 字符数 ≠ 字节数
```

`style.StrDisplayWidth` 在 v0.2 仍然必要，因为 CJK 字符宽度=2、组合字符宽度=0，与「字符数」概念不同。

## 5. 兼容性与迁移策略

### 5.1 破坏性变更分类

| 类别 | 影响 | 兼容措施 |
|------|------|----------|
| `s.len` 语义变化（字节→字符） | 高：所有 `s.len` 调用语义改变 | 提供 `--legacy-byte-len` 编译标志，运行期警告 |
| `s[i]` 语义变化（字节→字符） | 高：所有索引访问语义改变 | 同上 |
| `s.slice` 移除自动调整 | 中：少数代码依赖该行为 | 静默变更，原依赖者需手动处理 |
| `s.upper`/`s.lower` Unicode 化 | 低：原 ASCII 行为不变，新增 Unicode 转换 | 完全兼容 |
| 新增 `bytes` 类型 | 无 | 完全新增 |
| `s.char(i)` 弃用 | 低：仍可用，仅警告 | 编译期警告 |

### 5.2 迁移路径

#### 阶段 1：v0.2.0-alpha（破坏性发布）

- 实现 §3 中所有改动
- spec 文档更新
- 编译器支持 `--legacy-byte-len` 标志（运行期 deprecation warning）
- 标准库全部迁移
- `agent/lama` 迁移（删除 `Utf8CharByteWidth` 调用，改用 `s[i]`）
- `tests/` 全量迁移

#### 阶段 2：v0.2.0-beta（社区测试）

- 邀请外部项目测试迁移
- 收集 deprecation warning 反馈
- 调整未发现的破坏性场景

#### 阶段 3：v0.2.0（稳定发布）

- 移除 `--legacy-byte-len` 标志
- 移除 `s.char(i)` 兼容别名（或保留为 `s[i]` 永久别名）

#### 阶段 4：v0.3.0（清理）

- 移除所有 v0.1 字节级语义残留
- 移除 `s.char(i)` 别名

### 5.3 自动迁移工具

提供 `tools/migrate_to_unicode.al` 脚本：

1. 扫描所有 `.al` 文件
2. 静态分析识别字节级使用模式（模式 A-E）
3. 自动改写为字符级等价代码（保守的、需人工 review）
4. 输出迁移报告：哪些文件改了哪些行、为什么

工具无法自动判断的语义场景（如「这里的 `s.len` 是关心字节还是字符？」），输出待人工决策列表。

## 6. 测试计划

### 6.1 新增单元测试

`tests/unicode/` 下：

| 测试文件 | 覆盖点 |
|----------|--------|
| `test_str_len.al` | `s.len` 返回字符数（CJK、emoji、组合字符） |
| `test_str_index.al` | `s[i]` 返回完整字符（CJK、emoji） |
| `test_str_slice.al` | 切片按字符边界，跨字符切片不产生半字符 |
| `test_bytes_type.al` | `bytes` 类型、`b"..."` 字面量、`bytes(s)`、`b.decode()` |
| `test_byte_access.al` | `s.byteLen`、`s.byte(i)`、`s.bytes()` |
| `test_ord_chr.al` | `ord`/`chr` 在 BMP 外码点（emoji、CJK 扩展） |
| `test_iter.al` | `for ch : s` 迭代完整字符 |
| `test_upper_lower.al` | Unicode 大小写转换（Greek、Cyrillic、Latin-1） |
| `test_invalid_utf8.al` | `bytes.decode` 严格/替换模式 |

### 6.2 回归测试

- `tests/SPEC/` 全量回归
- `agent/lama/tests/` 全量回归
- 特别关注：`test_http_post_streaming*.al`（流式 HTTP，涉及字节/字符边界）、`test_coro_popen_full.al`（子进程字节输出）

### 6.3 集成测试

- 启动 lama 与本地 LLM 服务，输入中英日韩混合文本，验证流式响应渲染正确
- PTY 100% 复现测试（参考 AGENTS.md「REPL Verification with pty」）

## 7. 影响评估

### 7.1 性能影响

| 操作 | v0.1 | v0.2 | 差异 |
|------|------|------|------|
| `s.len` | O(n)（数 UTF-8 边界） | O(1)（缓存） | **更快** |
| `s[i]` 随机访问 | O(1)（直接字节） | O(n) 最坏 / O(1) 平均（顺序访问 + 缓存索引） | **可能更慢**（随机访问场景） |
| `s.slice(a, b)` | O(b-a) | O(b-a) + 定位 a 的开销 | 略慢 |
| 字符串拼接 | O(n+m) | O(n+m) + 重算 codepoint_count | 略慢 |
| `for ch : s` | O(n)（手动 Utf8CharByteWidth） | O(n)（原生码点迭代） | **更快**（去除手动计算） |

**整体**：字符串密集型应用性能提升；纯 ASCII 场景性能持平或略降（codepoint_count 维护开销）。

### 7.2 内存影响

- 每个 String 对象多 `size_t codepoint_count`（8 字节）
- 可选 `cp_index` 数组：仅对随机访问密集的字符串构建
- 整体内存增长 < 5%（典型字符串短小）

### 7.3 二进制兼容性

- `.alc` 字节码文件：字符串字面量格式不变（仍为 UTF-8 字节），但需要附带 `codepoint_count` 元数据
- v0.2 编译器**不兼容** v0.1 的 `.alc`（需重新编译所有 `.alc`）
- 迁移期工具：批量重新编译脚本

### 7.4 生态影响

- 已有 ALang 项目（如 lama）必须迁移代码
- 第三方模块必须迁移
- 文档、教程需更新
- 一次性痛苦，长期收益：消除字节/字符混淆类 bug

## 8. 风险与缓解

| 风险 | 缓解 |
|------|------|
| 迁移期间社区分裂 | 提供 `--legacy-byte-len` 兼容标志，渐进迁移 |
| 性能回归（随机访问场景） | 优化 `cp_index` 构建；提供 `s.byte(i)` 作为 O(1) 字节访问逃生口 |
| 自动迁移工具误判 | 仅自动改写高置信度模式；其余输出报告待人工 |
| 新 bug 引入 | 阶段化发布（alpha → beta → stable）；充分测试 |
| spec 与实现不同步 | 同步更新 spec 文档与编译器；spec 改动 PR 必须含实现 |

## 9. 决策记录

> **本节为已确认决策（2026-08-17 评审通过）。** 评审确认的最终决策见 §15「评审决策汇总」，本处保留原方案推导过程。

### 9.0 评审确认的最终范围与语义（替代以下部分草案）

评审确认的决策见 §15。以下小节（9.1-9.3）保留作为推导依据，其中与 §15 冲突的内容以 §15 为准。

### 9.1 为何选择 Python 3 路线而非 Rust/Go

- **Rust 的 panic 路线**：编译期/运行期立即暴露错误，但迫使所有字节级访问用 `chars()` 显式包装，代码冗长
- **Go 的 `range` 自动 rune 路线**：仅对迭代有效，索引访问仍是字节级，仍可能出 bug
- **Python 3 的码点序列路线**：默认字符级访问，最符合直觉，从根本上消除字节/字符混淆
- ALang 定位为应用层脚本语言（非系统语言），默认安全性 > 显式控制

### 9.2 为何保留 `bytes` 类型

- 仍需处理二进制数据（文件、网络、子进程输出可能含非 UTF-8 字节）
- Python 3 的实践证明：`bytes` 与 `str` 分离是处理二进制的最清晰模型
- 比 Rust 的 `Vec<u8>` 或 Go 的 `[]byte` 更类型安全

### 9.3 为何不彻底重构为 UCS-4

- 内存开销大（4 倍）
- 与现有 UTF-8 字节序列化格式不兼容
- UTF-8 + 缓存码点数已能满足主要性能要求
- Rust、Go 都用 UTF-8，生态兼容性好

## 10. 实施计划

### 10.1 任务分解

> **评审修订（2026-08-17）**：T14（`--legacy-byte-len` 兼容标志）**取消**——本变更为破坏性，不考虑向后兼容。T2/T3/T4/T6 中引用的文件不存在于本代码库，实际映射见 §15.2。T13（自动迁移工具）暂缓，不纳入本次实施。

| ID | 任务 | 依赖 | 工作量 |
|----|------|------|--------|
| T1 | spec 文档更新（§9 全章重写） | 无 | 中 |
| T2 | `value.h`/`value.cc` 改 String 结构 | T1 | 大 |
| T3 | `string_ops.cc` 改 len/index/slice | T2 | 大 |
| T4 | `builtins.cc` 新增 bytes()/str(b) | T2 | 中 |
| T5 | `compiler.cc`/`parser.cc` 支持 b"..." 字面量 | T2 | 中 |
| T6 | `type_system.cc` 新增 bytes 类型 | T2 | 中 |
| T7 | `modules/fs.al` 新增 readBytes；readFile 改语义 | T3, T4 | 中 |
| T8 | `modules/os.al` popenBytes；popen 改语义 | T3, T4 | 中 |
| T9 | `modules/re.al` PCRE2 UTF 模式 | T3 | 中 |
| T10 | `modules/json.al` 验证 | T3 | 小 |
| T11 | `agent/lama` 全量代码迁移 | T3 | 中 |
| T12 | `tests/` 全量迁移 + 新增 unicode 测试 | T3, T11 | 大 |
| T13 | 自动迁移工具 `tools/migrate_to_unicode.al` | T3 | 中（暂缓） |
| T14 | `--legacy-byte-len` 兼容标志 | T3 | ~~小~~（取消） |
| T15 | 文档、教程更新 | T11 | 中 |

### 10.2 里程碑

| 里程碑 | 内容 | 预计周期 |
|--------|------|----------|
| M1: spec 定稿 | T1 完成，评审通过 | 1 周 |
| M2: 编译器原型 | T2-T6 完成，能编译简单 unicode 程序 | 3 周 |
| M3: 标准库迁移 | T7-T10 完成 | 2 周 |
| M4: lama 迁移 | T11 完成，lama 在 v0.2-alpha 上运行 | 1 周 |
| M5: 测试完整 | T12-T13 完成 | 2 周 |
| M6: alpha 发布 | T14 完成，发布 v0.2.0-alpha | 1 周 |
| M7: beta | 社区测试，收集反馈 | 4 周 |
| M8: stable | 移除兼容标志，发布 v0.2.0 | 2 周 |

总周期约 16 周（4 个月）。

## 11. 开放问题

> 本节问题已在评审（2026-08-17）全部决议，决议见 §15。原问题保留备查。

1. **`s.char(i)` 何时移除**：**决议：永久保留为 `s[i]` 别名，不做 deprecation warning**，规格中去掉「保留兼容」措辞（破坏性变更声明下无需兼容标注）。
2. **`bytes` 字面量语法**：**决议：采用 `b"..."`**（对齐 Python）。
3. **组合字符（如 emoji + ZWJ）**：**决议：码点级处理**（与 Python 3 一致），显示宽度单独处理。
4. **`ord()` 接受空串**：**决议：保持当前行为（抛错）**，不改为 void/-1。
5. **字符串切片越界**：**决议：对齐 Python** — 下标 `s[i]`/`s.char(i)` 越界**抛错**；切片越界**自动截断**。
6. **`bytes` 是否可变**：**决议：只做不可变 `bytes`**，不做可变版本。
7. **`re` 模块正则索引**：**决议：匹配结果按字符索引**（PCRE2 UTF 模式）。

## 12. 参考资料

- Python 3 PEP 3137: https://peps.python.org/pep-3137/ （immutable bytes/str）
- Python 3 "String and Bytes objects" docs: https://docs.python.org/3/library/stdtypes.html#textseq
- Rust `str` module: https://doc.rust-lang.org/std/primitive.str.html
- Go blog "Strings, bytes, runes and characters in Go": https://go.dev/blog/strings
- Unicode Standard: https://www.unicode.org/versions/latest/
- WHATWG Encoding Standard: https://encoding.spec.whatwg.org/

## 13. 附录：lama 临时修复方案

在 ALang v0.2 重构完成前，先在 v0.1 上修复 lama 的中文字节迭代 bug：

### 13.1 修复 `agent/tui/ansi.al::StripAnsi`

按字符迭代（用 `style.Utf8CharByteWidth` 推进），ANSI 转义序列仍按字节处理（ANSI 字节均为 ASCII，单字节切片不会触发自动调整）。

### 13.2 修复 `agent/tui/ansi.al::TruncateAnsi`

同上，且显示宽度用 `style.CodepointWidth` 而非字节计数。

### 13.3 修复 `agent/tui/layout_mgr.al::PrintStreamChunk`

```al
method PrintStreamChunk(text) {
    if !streamActive { return }
    if text == void { return }
    pos = 0
    while pos < text.len {
        byteW = style.Utf8CharByteWidth(text, pos)
        ch = text.slice(pos, pos + byteW)
        if ch == chr(10) {
            _FinalizeStreamRow()
            _StreamNewRow(streamContPrefix, false)
            pos = pos + byteW
            continue
        }
        if streamRowVisLen >= termWidth {
            _FinalizeStreamRow()
            _StreamNewRow(streamContPrefix, false)
        }
        <: ch
        streamRowBuf = streamRowBuf + ch
        streamRowVisLen = streamRowVisLen + style.CodepointWidth(ord(ch))
        pos = pos + byteW
    }
}
```

### 13.4 修复 `agent/tui/layout_mgr.al::_StreamNewRow` 中 `streamRowVisLen` 初始化

```al
# v0.1（bug）
streamRowVisLen = ansi.StripAnsi(prefix).len   # 字节长度

# 修复
streamRowVisLen = style.StrDisplayWidth(ansi.StripAnsi(prefix))   # 显示宽度
```

### 13.5 验证

修复后用 `script` + pty 启动 lama，输入中文「分析一下当前目录的项目」，验证 LLM 流式响应渲染为正常中文（非 `□□□` 乱码）。

## 14. 变更历史

| 日期 | 版本 | 作者 | 变更 |
|------|------|------|------|
| 2026-08-17 | v0.1 | zqh | 初稿 |
| 2026-08-17 | v1.0 | zqh | 评审通过；补充 §11 决议与 §15 决策汇总、实施细则 |

## 15. 评审决策汇总与实施细则

> 评审确认 2026-08-17（与 zqh 逐项确认）。本节为最终实施依据。

### 15.1 决策汇总

| 事项 | 决策 |
|------|------|
| 实现范围 | **完整方案**：独立 `bytes` 类型 + `b"..."` 字面量 + `bytes()`/`str(b)` 内建 + `s.byteLen`/`s.byte(i)`/`s.bytes()` + fs/os/re 模块改动 |
| 破坏性 | 本变更**破坏性**，不考虑向后兼容；不实现 `--legacy-byte-len` 兼容标志（T14 取消） |
| `s.len` | 字符数（codepoint count），O(1)（`GcString::codepointCount` 已缓存） |
| `s[i]` / `s.char(i)` | 返回完整字符；越界**抛错**（对齐 Python IndexError）；`s.char(i)` 永久保留为 `s[i]` 别名 |
| 切片 `s[a:b:step]` | 码点索引；越界自动截断（对齐 Python） |
| `s.byteLen` | 属性，返回字节数（新增） |
| `s.byte(i)` | 方法，返回第 i 字节的 **int**（新增，越界抛错） |
| `s.bytes()` | 方法，返回 `bytes` 对象（新增） |
| `bytes` 类型 | 不可变字节序列；`b.len`（字节数）、`b[i]`→int、`b[a:b]`→bytes、`b.decode([mode])`、`b.hex()` |
| `b"..."` 字面量 | bytes 字面量（lexer/parser/compiler） |
| `bytes(x)` 内建 | 字符串→bytes（UTF-8 编码）；bytes→bytes（原样） |
| `str(b)` 内建 | bytes→字符串（默认 replace，U+FFFD 替换无效序列；`b.decode("utf-8","strict")` 抛错） |
| `s.upper()` / `s.lower()` | 仅转换 ASCII 字母（按规格编辑保留，偏离 design doc §2.2 的 Unicode 大小写） |
| `fs.readFile` | 返回**字符级** string，自动 UTF-8 **严格解码**，非法字节抛 `RuntimeError`（对齐 Python 默认 strict） |
| `fs.readBytes` | **新增**，返回 `bytes` 字节数据（新增） |
| `os.popenBytes` | **新增**，返回 bytes（子进程原始输出） |
| `re` 模块 | PCRE2 启用 UTF 模式；match/replace 结果按**字符索引** |
| `count("")` | 返回 `CodepointCount()+1`（修复当前返回字节数的缺陷） |
| 规格文档清理 | `A_LANG_SPECIFICATION.md` 全文档删除「兼容」「向后兼容」「v0.2」表述（含 f-string `f"..."` 前缀别名描述） |
| 提交策略 | A-Lang 实现**单独一次提交**（代码 + benchmark 数据同提交）；`agent/lama` 迁移**后续单独提交** |
| 测试 | 重写 `tests/string/test_string_unicode_codepoint.al` 匹配完整方案；新增 `tests/unicode/` 测试；全量回归 + SPEC 回归 + 基准对比 |

### 15.2 实施细则（架构映射）

> design doc §4.2 引用的 `value.h`/`string_ops.cc`/`builtins.cc`/`type_system.cc` 在本代码库不存在，映射如下：

| design doc 引用 | 实际文件 |
|-----------------|----------|
| `value.h`/`value.cc`（String 结构） | `lang/c/vm/gc.h`（`GcString` 已含 `codepointCount` 缓存，`Utf8CharByteLen`/`CountCodepoints`/`CodepointToByteIndex`/`ByteToCodepointIndex` 工具已就位） |
| `string_ops.cc`（len/index/slice） | `lang/c/vm/vm.cc`：`HandleStringMethod`、`InstLoadSubscript`、`InstLoadSlice`、`InstLoadAttr`、`RunCoroSlice` 快路径 |
| `builtins.cc`（bytes()/str(b)） | `lang/c/vm/vm.cc` `InstCallIntrin` + `lang/c/compiler/compiler.cc` `InitIntrinsicSymbols` |
| `type_system.cc`（bytes 类型） | `lang/c/vm/vm.h`（`SlotType`/`Slot` tag）+ `lang/c/lexer/literal_type.list`（`ConstType_bytes`）+ `lang/c/vm/gc_type.list`（`GCTYPE(Bytes)`） |
| 模块 | `modules/fs/fs_adapter.cc`、`modules/os/os_adapter.cc`、`modules/re/re_adapter.cc` |

#### S1 规格清理与重写（`A_LANG_SPECIFICATION.md`）

- 删除「兼容」「向后兼容」「v0.2」表述行：209、277、3487、3489、3494、3504、3734、3824、3834、3838、3866、3908、3924、3934、3936、6141、6839。
- §9 重写为码点语义 + bytes 类型章节；§7 内建表新增 `bytes(x)`/`str(b)`；越界描述改为「抛出错误」。
- 说明：`agent/lama/.al/A_LANG_SPECIFICATION_v0.1.md` 为 build.sh 生成的复制件，由构建流程自动更新，不手动编辑。

#### S2 bytes 类型核心（VM/GC/Slot）

1. `lang/c/lexer/literal_type.list`：`TYPE(bytes)` → `LiteralId_bytes`/`ConstType_bytes`。
2. `lang/c/vm/gc_type.list`：`GCTYPE(Bytes)`；`gc.h` 新增 `GcBytes`（复用 `GcStrData` 缓冲 + byte_len）。
3. `vm.h` `Slot`：新 tag `kTagBytes`（复用 `kTagSpare2`）+ `SlotBytes` 枚举 + `IsBytes()`/`GetBytes()`/构造。
4. `vm.cc` 全链路：`GetSlotTypeStr`、`SlotEqual`、`COMPARE_OP`、`ToString`、`AppendSlotStr`、`SlotHash`、`len()` 内建、`type()` 描述符、`InstLoadConst`。
5. `InstLoadAttr`：`b.len`；`InstLoadSubscript`：`b[i]`→int；`InstLoadSlice`：`b[a:b]`→bytes。
6. bytes 方法分派：`decode([mode])`（replace 默认 / strict）、`hex()`。

#### S3 b"..." 字面量

- `lang/c/lexer/literal.cc` 新增 `MatchBytes`（`b` 前缀 + `'`/`"`），`lang/c/lexer/lexer.cc` 列宽计算同步。
- parser 识别 `LiteralId_bytes` → bytes 常量；compiler 常量池生成 `ConstType_bytes`（复用 `UnescapeString` 的 `\xNN` 转义）。

#### S4 字符串字节访问 + 内建 + 缺陷修复

- `InstLoadAttr` 新增 `byteLenNameId_` → `s.byteLen`（fast path + 通用路径）。
- `HandleStringMethod`：`byte(i)`→int（越界抛错）、`bytes()`→bytes 对象。
- `InstCallIntrin`：`IntrinsicType_bytes`（`bytes(s)` UTF-8 编码）；`str(b)` 解码分支（replace 默认 / strict 抛错）。
- 缺陷修复：`count` 空子串 `strVal.size()+1` → `CodepointCount()+1`；清理 `count`/`contains`/`split`/异常 attr 的重复赋值语句。
- **命名决议（2026-08-18）**：`str.rFind()` 改为全小写 `str.rfind()`（用户指令，惯常写法）。仅此一个方法例外，其余内置方法保持 camelCase。VM 拒绝 `rFind` 并给出指引错误 `'rFind' is incorrect, use 'rfind'`。同步更新 spec §9.6、命名约定表、`stdlib/logging.al`、相关测试。

#### S5 模块改动

- `modules/fs/fs_adapter.cc`：新增 `readBytes(path)` 返回 bytes；`readFile` 读入后严格 UTF-8 校验（非法字节 `api->ThrowError`）。
- `modules/os/os_adapter.cc`：新增 `popenBytes` 返回 bytes。
- `modules/re/re_adapter.cc`：`pcre2_compile` 加 `PCRE2_UTF`；match 返回字符索引。
- `modules/json`：验证（预期无改动）。

#### S6 测试

- 重写 `tests/string/test_string_unicode_codepoint.al`：`s.byte(i)`→int、`s.bytes()`→bytes 对象 + `b.decode()==s`。
- 新增 `tests/unicode/`：len/index/slice/bytes 类型/字面量/byte 访问/迭代/upper_lower/invalid_utf8。
- 回归：`timeout 120 bash tests/run.sh`；SPEC 9_string；清理 entry-dir `.alc`（**绝不动** `stdlib/.alc/`、`.al/lib/`）。
- 基准：`bash benchmark/run.sh --al-only --c-only`。

#### S7 验证与提交

1. `bash build.sh -i` 构建；`./output/bin/al` 跑新测试。
2. 全量测试通过率 ≥ 基线；基准无回归。
3. **单次提交** A-Lang 实现（含 benchmark 数据更新）。
4. 之后单独进行 S8：`agent/lama` 迁移（`agent/utf8.al`、`agent/style.al`、`agent/tui/ansi.al`、`agent/tui/input.al`、`agent/tui/layout_mgr.al`、`tools/tools.al`、`agent/llm.al` 等），运行 `agent/lama/tests/run.sh` 验证。
