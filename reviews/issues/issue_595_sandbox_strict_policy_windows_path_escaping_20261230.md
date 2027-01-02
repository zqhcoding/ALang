# issue_595: 严格沙箱策略守卫把 Windows 临时路径直接写进 JSON

- **类别**: 测试守卫（tests/safety/test_safety_sandbox_strict_policy.al）
- **风险**: 低（守卫在 Windows 上误判为策略解析失败；策略加载器本身正确）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方在 Windows 构建主机的全量套件中发现并修复，待审计方验收）

## 现象（Windows 构建主机，release 构建，树 49fbff40）

```
[AL3001] tests\safety\test_safety_sandbox_strict_policy.al:41:16: AssertionError: array form must parse and run:
al: sandbox-os: sandbox policy: not valid JSON (\Users\<user>\AppData\Local\Temp\al_dc218ff37abc1faf"]}})
```

## 根因

守卫用 `fs.realpath(os.mkTmpDir())` 取临时目录并直接拼进策略文档。Windows 上该路径含反斜杠，`\U`、`\z`、`\A`
在 JSON 字符串里是非法转义，策略加载器按 JSON 文法正确地拒绝了这份文档。同目录的其他沙箱守卫都做了
`.replace("\\", "/")`，这一个守卫漏了。

## 修复内容

守卫取临时目录后统一把反斜杠换成斜杠，与其他沙箱守卫一致。

## 复现测试用例

`tests/safety/test_safety_sandbox_strict_policy.al`（修复前在 Windows 上判负）。

## 验收标准

守卫在三个平台上通过或按后端可用性输出带原因的 SKIP。
