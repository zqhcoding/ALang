# Issue #506: [语言运行时/高] 被导入模块的模块级函数按名自引用丢失闭包标识，加载期抛 RuntimeError

- **分类**: 语言运行时（VM / 模块加载与闭包标识）。功能性回归：合法程序无法加载。
- **风险**: 高。被导入模块只要在模块级初始化链里有"函数按名引用自身"的写法（典型：
  用 `id(_F)` 采集对象标识做熵源），整个模块在加载期抛 RuntimeError，导入它的应用
  无法启动。下游 FreeExchange 的 `fe/random.al`（`id(_Entropy)`）经
  `profile → uuid → random` 导入链命中，FE 全部用例在加载期失败。
- **日期**: 2026-12-17
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_506_resolved.md`）。原状态记录：tofix（2026-12-17 开发方修复，待审计方验收，见 `reviews/issues/tofix_issue_506.md`）

## 症状

被导入模块的模块级调用链（模块初始化语句 → 模块函数 A → 模块函数 B）中，被调
函数按名引用自身时报错：

```
RuntimeError: self reference in a frame without a running closure (closure identity missing on the call path)
        parts.append(str(id(_Entropy)))
Stack trace (most recent call first):
  at _Entropy (modself.al:8)
  at _InitSeed (modself.al:13)
  at <main> (modself.al:16)          # 模块初始化语句
  at <main> (test_module_self_reference.al:14)   # import 语句
```

同样的形状写在**入口脚本**里则完全正常（下方对照），缺陷只出现在**被导入模块**
的调用路径上。

## 复现

已提交最小复现：
`tests/SPEC/13_module/1_import/14_self_reference_on_import_path/`
（`modself.al` 为被导入 fixture，`test_module_self_reference.al` 为入口）。

```bash
al --bytecode-cache=disable -s tests/SPEC/13_module/1_import/14_self_reference_on_import_path/test_module_self_reference.al
# 退出码 1，报错见上
```

fixture 核心（模块级初始化 → 两层模块函数调用 → 按名自引用）：

```al
function _Entropy() {
    parts = []
    parts.append(str(id(parts)))
    parts.append(str(id(_Entropy)))
    return parts.join("|")
}
function _InitSeed() {
    return _Entropy() + _Entropy()
}
_InitSeed()
value = "module-ok"
```

入口对照（**通过**，`resolved: ok`，退出码 0）——同一形状在入口脚本里可解析：

```al
function _F() {
    return id(_F)
}
x = _F()
println("resolved:", x == void ? "void" : "ok")
```

## 环境

- macOS arm64 构建机；部署二进制 `output/bin/al`（2026-12-17 10:39 构建，
  `6cf9991d4`）。
- 关闭字节码缓存复跑仍复现（排除陈旧缓存）。
- 回归窗口（推断，未逐一二分）：12-16 晚间的闭包与模块帧批次
  ——`663bd24e6`（序列化 code intern）、`357eb2b6f`（重建入口扁平表、解析池
  线程化）、`fdbfee0e5`（精确根闭包并登记 native 持有的函数引用）。下游套件在
  12-16 早间构建上未见此错，12-17 10:39 构建稳定复现。

## 预期与实际

- 预期：模块级函数按名自引用是合法写法（SPEC §6/§7 的模块函数绑定在调用点解析到
  模块级函数槽本身）；被导入模块照常初始化，`value == "module-ok"`。
- 实际：被导入模块路径上，帧内按名解析自身时找不到闭包标识，抛 RuntimeError，
  import 失败。

## 初步分析（供定位参考）

错误消息来自闭包标识缺失的运行时防护。入口脚本与被导入模块的差异在于模块槽帧
的构建路径（入口 `PushFrame` 与 `InitImportedModule` 的模块帧复用）与函数引用的
登记方式；同一按名自引用在入口路径可解析、在被导入路径抛错，指向被导入模块的
函数对象在该调用帧里没有取得（或没有登记）闭包标识。建议对比两条路径上模块级
函数值的根登记时机。

## 验收建议

1. 提交的复现用例转绿（import 完成、`value == "module-ok"`）。
2. 下游 FreeExchange 在新二进制上全套件通过（其 `fe/random.al` 即此形状的真实
   用例）。
