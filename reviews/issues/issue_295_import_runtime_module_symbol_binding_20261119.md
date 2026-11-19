# Issue #295 — [导入机制/高] 运行时模块的 `module.symbol` 符号导入静默绑定模块命名空间对象，且裸名导入不遵守同级文件优先

- **分类**: 编译器/VM 模块导入（SPEC §13.1.2、§13.1.3、§13.1.6/§13.1.7、§20.7.6、§27.9）
- **风险**: **高**（文档化语言特性对整类模块静默失效；错绑不在 import 处暴露，而在之后任意远的调用点抛出难诊断的 `TypeError: expected callable slot, got: object`，违背 fail-fast；下游 AUI/TIDE 应用启动即崩）
- **日期**: 2026-11-19
- **状态**: open

## 现象（实测）

`import module.symbol [as alias]`（SPEC §13.1.6/§13.1.7）落在**运行时（内置）模块**上时，符号部分被静默丢弃，别名无条件绑定模块命名空间对象本身。同一二进制三组对照探针：

| 用法 | SPEC 期望 | 实测 |
|---|---|---|
| `import time.monotonicMs as M` | 绑定函数值（§13.1.3 "Symbol aliases bind the value directly"） | `type(M).name == "object"` |
| `import capability.QueryImageCapabilities as Q` | 解析同级文件 `capability.al` 并绑定其函数（§13.1.2 "looks for utils/string.al first"；§20.7.6 FindModuleFile "the current file's directory" 优先） | `type(Q).name == "object"`（绑定了 §27.9 的内置 capability 门面模块） |
| `import <源码模块>.NoSuchSymbol as X` | 未知符号报错 | import 处 `AttributeError: object has no attribute 'NoSuchSymbol'` ✓（源码模块语义正确） |

对照组：同一二进制下成员访问路径正常 —— `type(time.monotonicMs).name == "function"`、
`time.monotonicMs()` 可调用、`type(capability.query).name == "function"`。即符号真实存在，
仅"经 import 符号导入绑定"这一条路径出错。

下游实际损害（自内置 capability 门面落地后，e323bc3c5，2026-11-18）：

- 下游 AUI 仓库 `aui/terminal/image_encoder.al:34` `import capability.QueryImageCapabilities as ...`
  与其**同级文件** `aui/terminal/capability.al`（用户模块）被运行时模块同名抢先。调用点抛出：

  ```
  [AL3001] aui/terminal/image_encoder.al:117:13: TypeError: expected callable slot, got: object
      r = QueryImageCapabilities(_backend, ImageIdAlloc(), timeoutMs)
  ```

  消费方 TIDE 应用启动即崩（BuildApp → App::ProbeImageCaps → TerminalImageEncoder::Probe）。
- `aui/terminal/clipboard.al:19` `import capability.ReadWindowReader as ...`，协程内调用（:163）
  抛同型 TypeError；AUI UT `tests/ut/ut_terminal_caps.al`（禁缓存全新编译）101/102，
  唯一失败项 UT-CLIP-004 即此路径。

## 影响

1. 文档化特性（§13.1.6/§13.1.7 符号导入）对全部内置模块静默失效，且编译期与 import 处均无诊断；
2. 静默错绑 → 延迟爆炸：错误表现为任意调用点的 `expected callable slot, got: object`，定位成本高；
3. 内置门面模块名（`gc`、`capability`）在 `FindModuleFile` 中先于文件系统搜索返回哨兵路径，
   违背 §13.1.2 同级文件优先 —— 今后每新增一个内置模块，都会静默遮蔽下游同名用户模块；
4. 下游 AUI 两处导入点、TIDE 启动路径受损；更广泛的 `import time.X` 等内置符号导入写法全部不可用。

## 根因方向

两处独立缺陷，均在导入解析路径上：

1. **编译器丢弃符号**：`module_import.cc` 的 native 模块分支（`Inst_ImportNativeModule` 路径，
   含 fresh 与 cached-re-import 两处 `emitNativeImport`）在 `isSingleSymbolImport` 时不发射
   `Inst_LoadAttr(symbolName)`，直接 `StoreLocal(bindName)` —— 别名绑定了 `ImportNativeModule`
   压栈的命名空间对象。对照源码模块路径 `emitImport()`（发射 `LoadAttr` 后再 Store）语义正确。
   运行时侧门面/原生命名空间对象均已注册真实成员（`InitBuiltinNativeModule` 注册
   `capability.query/request/revoke`、`gc.*`），`LoadAttr` 可直接命中，缺符号时的报错行为
   与源码模块一致（import 处 AttributeError）。
2. **门面模块名抢占同级文件**：`module_loader.cc` `FindModuleFile` 对
   `IsBuiltinNativeModuleName`（`gc`/`capability`）在任何文件系统搜索之前返回哨兵路径，
   绕过了 §13.1.2/§20.7.6 规定的"当前文件目录 → import 路径"的 `.al` 优先序。

修复方向：
1. native 模块分支补发 `LoadAttr`（符号导入绑定符号值；缺符号 import 处报错，与源码模块对齐）；
2. `FindModuleFile` 对门面名先尝试 `.al` 搜索（同级文件优先），仅在无 `.al` 命中时回落哨兵。

已知边界（沿用 §13.1.2 命名空间冲突语义，不在本次处理）：同一编译单元内，同名模块的
infos 去重表按"先导入者定身份"——混合"有同级文件的导入"与"无同级文件的导入"时，
先出现的导入决定该编译单元内的解析结果，后导入者按文档化的"later import silently rebinds"处理。

## 复现命令

```bash
# 1) 运行时模块符号导入绑定命名空间对象（实测 "object"，期望 "function"）
al --code 'import time.monotonicMs as M
print(type(M).name)'

# 2) 门面名不遵守同级文件优先（守卫，RED = 开放中；fixture 为同级 capability.al）
al tests/module/test_import_runtime_module_symbol.al
al tests/module/test_import_sibling_shadows_runtime_module.al

# 3) 下游对照（AUI 仓库内，禁缓存全新编译；UT-CLIP-004 为失败点）
AL_MODULE_PATH=<aui-checkout>:<aui-checkout>/native/lib \
  al --bytecode-cache=disable tests/ut/ut_terminal_caps.al
```

守卫：`tests/module/test_import_runtime_module_symbol.al`、
`tests/module/test_import_sibling_shadows_runtime_module.al`（+ fixture
`tests/module/capability.al`），RED 表示缺陷开放，与修复同会话转绿闭环。
