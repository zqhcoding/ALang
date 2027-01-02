# issue_588: eval 与 exec 的代码串在首个 NUL 字节处静默截断

- **类别**: 内置函数（lang/c/vm/core/intrinsics.cc 的 EvalOrExec 调用点）
- **风险**: 中低（代码串 NUL 之后的部分不执行且无任何报错）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

```al
nul = b"\x00".decode("utf-8")
code = "x = 1" + nul + "\nx = 2"
x = 0
eval(code)
println(x)
```

输出 `1`，没有报错。`exec` 同理：`"y = 1" + nul + "\ny = 2"` 执行后 `y` 为 1。

## 根因

`lang/c/vm/core/intrinsics.cc:2075` 以 `codeSlot.GetString()->c_str()` 取代码串并传给 `EvalOrExec`，按 NUL 结尾读取。
`LangSlot` 自带字符串长度，长度感知读取可用，但这里没有使用。

## 影响

从文件或网络读入的文本含 NUL 字节时，eval 与 exec 只执行前半段，剩余语句被丢弃。

## 复现测试用例

`tests/builtin/test_eval_code_string_nul.al`（当前状态：预期失败，rc=1，断言消息
"eval dropped the code after a NUL byte: x=1"）。

## 复现命令

```
cd <checkout>
output/bin/al tests/builtin/test_eval_code_string_nul.al
```

## 修复方向

`EvalOrExec` 以指针加长度接收代码串；或在调用点检查 NUL 字节并抛出 `ValueError`。两种行为都能让守卫通过，由开发方
按 SPEC §18.6 的 eval 契约定夺，并在 SPEC 中写明。

## 验收标准

1. 守卫通过。
2. `tests/builtin` 聚焦套件通过。
