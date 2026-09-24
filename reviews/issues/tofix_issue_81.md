# tofix Issue #81: 字节码 dump 以旧 `<<20` 布局解码 Inst_TryEnter 操作数

- **修复**: 2026-09-24
- **对应 issue**: `issue_81_tryenter_dump_stale_decode_20260923.md`
- **状态**: tofix（待蓝军验收）

## 根因与修复

`CompileTry` 打包为 `(catchPc << 32) | catchVarIndex`（低 32 位），
`bytecode_cache.cc` 的 dump 解码仍按旧 20 位布局
（`packed >> 20` + `& 0xFFFF`）渲染，`catchPc=6` 显示为 24576。

修复（`lang/c/compiler/cache/bytecode_cache.cc`）：解码改为
`packed >> 32` + `& 0xFFFFFFFF`，两处注释同步（指令表注释 + 渲染分支）。
缓存序列化本身按原值往返，无格式变化，`kCacheVersion` 不动。

## 守卫同步（tofix 流程内）

`tests/cache/test_tryenter_dump_decode.al` 第 26 行守卫表达式用了
Python 风格 `or` 连接两个 find 结果——ALang 逻辑运算符是 `||`
（SPEC §15，正是 #83 记录的不对称），该行在本机当前实现下无法解析
（`can not handle token: [Separator: ,]`，NameError: not defined symbol:
'or' 同栈）。按守卫语法勘误改为 `||`，断言语义不变。

## 验证记录（红方）

- 守卫 `tests/cache/test_tryenter_dump_decode.al` 转正（真实 catchPc=6
  正确渲染，24576 伪影消失）。
- tests/cache 全套（consistency / flat-name / dump-class）全绿。
