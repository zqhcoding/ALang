# 432 — [compiler/medium] Class methods reject documented void defaults

- 分类：编译器默认参数处理。
- 风险：中。合法的可选参数签名在编译阶段被拒绝，模块函数与方法的契约不一致。
- 日期：2026-12-04。
- 状态: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_432_resolved.md`）。原状态记录：待修复，已由部署解释器独立复现。

## 契约与实际结果

`SPEC_zh.md` 的“默认参数值”明确列出标量字面量、容器字面量和 `void` 为合法默认值，并说明类方法同样支持默认参数。`SPEC_en.md` 对应的“Default Parameter Values”也允许该形式。

声明 `function Init(provider = void)` 的类方法时，编译器在声明处报 `method parameter default must be a literal`，退出码为 1，尚未执行任何断言。预期省略实参得到 void，显式 void 同样合法，显式非空值覆盖默认值，所有断言通过并退出 0。

## 独立复现

文件：`tests/class/test_class_method_void_default.al`。无外部导入、原生依赖或宿主应用。

```al
class Metrics {
    provider = void

    function Init(provider = void) {
        this.provider = provider
        return this
    }
}

assert(Metrics().Init().provider == void, "omitted default must be void")
assert(Metrics().Init(void).provider == void, "explicit void must be accepted")
assert(Metrics().Init(7).provider == 7, "explicit values must override defaults")
print("method void default: PASS")
```

在 macOS arm64 的部署解释器上，从仓库根执行。`AL_BIN` 指向部署的 `output/bin/al`，不使用构建目录二进制：

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 "$AL_BIN" tests/class/test_class_method_void_default.al
```

部署测试文件第 9 行的诊断如下；路径使用相对位置，诊断正文保持原文：

```text
[AL2001] tests/class/test_class_method_void_default.al:9:30: method parameter default must be a literal
        function Init(provider = void) {
                                 ^
```

退出码为 1。测试在新建入口文件上复现，不依赖既有测试缓存。

## 根因方向

`lang/c/compiler/stmt_class.cc` 的方法参数默认值分支要求节点为 `ExprType_Literal`，否则直接拒绝。`void` 以名称节点进入该分支，不能通过此检查。模块函数已有编译期常量默认值树支持，方法仍走更窄的标量路径。

应让方法的默认值编译与模块函数的常量默认值契约一致，检查调用时参数补齐、跨模块类导入和缓存载入。不要通过改变调用处签名或要求显式传 void 来绕过合法默认值。

现有 `tests/error/test_class_method_nonliteral_default_error.al` 把 `= void` 当作必须拒绝的形式，与当前规范“默认参数值”的表格冲突。修复时应将该拒绝用例改为真正的非常量表达式，保留拒绝非法表达式的测试目的，不能继续用合法 void 固定错误行为。

规范该节末尾还有只列标量的旧限制说明，需与开头的容器及 void 表格统一，类方法部分明确适用相同规则。

## 修复状态

状态：tofix。类方法默认参数现复用统一的编译期常量默认值构建路径，支持 `void`、标量和容器默认值。非字面量错误用例已改为变量引用。代码提交为 `8b8b54037`，等待回归验收。

## 验收

独立复现以退出码 0 通过。补充方法省略、显式覆盖、多个默认参数、跨模块导入与缓存前后调用。保留真正非常量默认值的编译拒绝测试，运行类与函数测试组。更新中英文规范中相互矛盾的默认参数限制。
