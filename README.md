# ALang

简体中文 | [English](README_en.md)

ALang 是一门字节码解释型语言：源代码先编译为字节码，由虚拟机执行，同时内置 JIT 即时编译。语言支持函数式与面向对象两种编程范式。类型系统是可选的：既可以不加注解直接编写，也可以按 `a : int = 5` 的形式书写注解，由编译器完成类型推断与编译期验证。

项目仍在开发中，语言规格以 [SPEC_zh.md](SPEC_zh.md) / [SPEC_en.md](SPEC_en.md) 为准，基于 Apache-2.0 协议开源。

## 语言特性

- 字节码虚拟机执行，热点代码经 JIT 编译为机器码；编译产物可缓存为 `.alc` 字节码，后续加载无需源文件
- 可选类型注解与编译期类型验证，支持 `list[str]` 这类参数化类型
- 类支持多重继承；对象构造由属性初始化器与初始化器调用完成，语言不引入构造方法
- 轻量级协程（`co`）提供协作式并发与异步 I/O，配套 channel、mutex、atomic、waitGroup 等同步原语，运行时可切换 M:N 并行形态
- 内存管理采用纯引用计数，对象销毁时机确定、即时；环收集器仅作为可选的诊断手段
- `try` / `catch` / `finally` / `throw` 异常处理，支持按异常类型过滤，运行时错误分类为内置异常类
- 字符串按 UTF-8 编码存储、按码点索引与迭代，标识符支持 Unicode
- 标准库包含 18 个 C/C++ 原生模块与 1 个源码模块（logging），覆盖正则、网络、文件系统、进程、编解码等

## 代码速览

```al
function Fib(n) {
  if n <= 1 {
    return n
  }
  return Fib(n - 1) + Fib(n - 2)
}

class Greeter {
  name = "ALang"
  function Greet() {
    return %"Hello, {this.name}!"
  }
}

<: Greeter().Greet() + "\n"
<: %"Fib(20) = {Fib(20)}\n"

wg = waitGroup()
wg.add(2)
co function() {
  <: "worker 1 done\n"
  wg.done()
}
co function() {
  <: "worker 2 done\n"
  wg.done()
}
wg.wait()

try {
  throw ValueError("bad input")
} catch e : ValueError {
  <: %"caught: {e.message}\n"
}
```

运行输出：

```text
Hello, ALang!
Fib(20) = 6765
worker 1 done
worker 2 done
caught: bad input
```

## 架构

执行管线分为四个阶段，热点代码另有两条加速路径（字节码缓存与 JIT）：

```mermaid
flowchart LR
    A[".al 源码"] --> B["词法分析 Lexer"]
    B --> C["语法分析 Parser"]
    C --> D["字节码编译 Compiler"]
    D --> E["优化 Pass x15"]
    E --> F["VM 解释执行"]
    D -.->|缓存| H[(".alc 字节码缓存")]
    H -.->|加载| F
    E -.->|热点 trace 录制| I["JIT 编译"]
    I -.->|机器码| F
```

运行时由解释器、协程调度、内存回收与事件循环组成，`al` 是解释器入口，`als` 是语言服务进程：

```mermaid
flowchart TB
    subgraph TOOLS["开发工具"]
        al["al 解释器 / 编译器"]
        als["als 语言服务（LSP）"]
    end
    subgraph LANG["语言层"]
        intrin["内置函数（免导入）"]
        subgraph STDLIB["标准库"]
            native["原生模块：re socket http math array fs path time os json pty sys debug signal codec digest uuid random"]
            srcmod["logging（源码模块）"]
        end
    end
    subgraph VM["虚拟机"]
        interp["字节码解释器"]
        jit["JIT 编译器"]
        sched["M:N 协程调度器"]
        gcm["引用计数回收（可选环收集器）"]
        evloop["事件循环"]
    end
    VM --> OS["Linux / macOS / Windows"]
```

## 快速开始

依赖：CMake 3.11 及以上，支持 C++17 的编译器（MSVC、GCC 或 Clang）。

Linux / macOS 构建并运行：

```bash
bash build.sh
output/bin/al hello.al
```

Windows 使用 `build.ps1`，运行 `output\bin\al.exe`。

常用构建选项：

| 标志 | 作用 |
|---|---|
| `-i` | 增量构建（日常开发） |
| `-D` | 调试构建 |
| `-A` | ASan 调试构建 |
| `-r` | 启用张量图运行时（RUN_TENSOR） |
| `-y` | 构建 Python 嵌入模块（apy） |

测试与基准：

```bash
bash tests/run.sh                     # 全量测试（约 40 分钟）
bash tests/run.sh --only coroutine    # 只跑指定类目
bash tests/run.sh --test tests/coroutine/test_co_basic.al   # 单个用例
bash benchmark/run.sh --al-only --c-only   # ALang 与 C 对照基准
```

注意：模块加载依赖 `output/bin/` 的目录布局（`bin/al` 按相对路径定位 `../lib/`），请始终通过 `output/bin/al` 运行脚本，不要直接执行 `build/` 内的中间产物。

## 仓库结构

| 目录 | 内容 |
|---|---|
| `lang/c` | 编译器与虚拟机核心实现 |
| `lang/ir` | JIT 中间表示与后端 |
| `lang/cli` | `al` 与 `als` 的命令行入口 |
| `lang/api` | 原生模块 C API |
| `lang/lsp` | 语言服务（LSP）实现 |
| `lang/common` | 公共基础库（日志、诊断等） |
| `modules/` | 原生标准库源码 |
| `stdlib/` | 源码标准库（构建时编译为 `.alc`） |
| `tests/` | 按类目组织的测试套件，`tests/SPEC/` 与语言规格逐节对应 |
| `benchmark/` | 性能基准，与 C 实现对照 |
| `docs/` | 设计笔记与贡献者文档 |
| `repl/` | 交互式解释器（REPL） |
| `py/` | Python 嵌入 |

## 文档

| 文档 | 内容 |
|---|---|
| [SPEC_zh.md](SPEC_zh.md) / [SPEC_en.md](SPEC_en.md) | 语言规格说明书（权威参考） |
| [docs/design/](docs/design/) | 设计笔记：语言服务（als）、异常传输、JIT 覆盖面 |
| [docs/agents/](docs/agents/) | 面向贡献者的工程守则（架构、GC、调试方法论等，另见 [AGENTS.md](AGENTS.md)） |
| [reviews/](reviews/) | 审计与缺陷单：分阶段审计计划与问题单协议（[reviews/README.md](reviews/README.md)）、issue 单索引（[reviews/issues/summary.md](reviews/issues/summary.md)） |
| [NOTICE](NOTICE) / [LICENSES/](LICENSES/) | 许可证与第三方组件说明 |

## 许可证

本项目以 [Apache-2.0](LICENSE) 协议开源，第三方组件的许可信息见 [NOTICE](NOTICE) 与 [LICENSES/](LICENSES/)。
