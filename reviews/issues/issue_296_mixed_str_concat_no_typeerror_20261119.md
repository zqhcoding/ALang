# Issue #296: [vm/semantics·中] str 与 number 混合相加静默拼接（SPEC 要求 TypeError）

- **分类**: VM / 运算符语义
- **风险**: **中**（违背类型强制约定——`1 + "s"` 产出 `"1s"` 且退出码 0，
  数字参与字符串拼接的错误（如循环计数器拼进日志、索引运算误拼）静默通过；
  与 SPEC 的强类型算术口径不一致）
- **日期**: 2026-11-19
- **状态**: **closed（invalid——误诊，2026-11-20 审计方裁定）**。裁定证据见文末
  「定论（2026-11-20 审计方）」节：单内核心前提「当前实现静默拼接」在
  立单 HEAD `4f6573c71` 的本机 release 与 ASan 双构建上均不成立，
  全形态探针均抛 TypeError；混合类型拒绝自 2026-09-11（#16 修复
  `037a59593`）持续至今，期间无行为翻转窗口。疑似立单方使用了陈旧
  二进制。平台交叉复核（Windows/Linux）作为遗留项记录，不影响本机裁定。

## 现象（实测）

```
x = 1 + "s"    # 期望（按类型强制约定）: TypeError
               # 实际: x == "1s"，退出码 0
```

两个操作数方向均如此：`str + int/float/bool` 与 `int/float + str` 都走
字符串拼接分支，无任何报错。

## 根因方向

`lang/c/vm/vm.cc` 的 `InstBinaryAdd`：`lhs.IsString() || rhs.IsString()`
分支对**两个操作数**都调用 `AppendSlotStr`，字符串分支把
number+string 组合也当成字符串拼接处理，未按算术类型强制规则先校验混合类型。

## 期望行为

混合 str/number 的 `+` 抛 `TypeError`，提示操作数不可相加、需显式
`str(x)` / f-string 转换。修复后守卫转绿（当前守卫无断言，实现现状下
静默通过——修复时应改为断言 `1 + "s"` 抛 TypeError）。

## 复现

```bash
printf 'x = 1 + "s"\n<: x\n' > /tmp/mixed_add.al && al /tmp/mixed_add.al
# 实际输出 "1s"；期望 TypeError
```

## 定论（2026-11-20 审计方）

**closed（invalid——误诊）**。单内核心前提不成立，实弹反证如下
（HEAD `4f6573c71`，macOS arm64，release 与 ASan 双构建）：

| 形态 | 实测 |
|---|---|
| `x = 1 + "s"` | `[AL3001] TypeError: 'int' and 'str' cannot be added; use str(x) for explicit conversion`，rc=1 |
| `x = "s" + 1` | `[AL3001] TypeError: 'str' and 'int' cannot be added`，rc=1 |
| `x = 1.5 + "s"` | `[AL3001] TypeError: 'float' and 'str' cannot be added`，rc=1 |
| `x += "s"`（int 局部） | `[AL3001] TypeError: 'int' and 'str' cannot be added`，rc=1 |
| `x = 1 + "s"` + `--jit=disable` | 同样 TypeError，rc=1 |
| ASan 构建同形态 | 同样 TypeError，rc=1 |

补充证据：

1. **行为史无翻转窗口**：`git log -S "cannot be added" -- lang/` 显示该拒绝
   自 `037a59593`（2026-09-11，#16 修复）引入，经 vm.cc 拆分重构
   （bb72bc616/1107dc7a3 等）与融合路径 bytes 分支批（`0521132ba`，#284）
   持续在场；11-13 之后至立单日（11-19）无任何 binop-add 语义提交。
2. **套件层契约未破**：守卫配套 `tests/type_annot/test_str_concat_error.expected`
   钉 `cannot be added` + `EXIT_CODE=1`——套件运行时该守卫持续断言
   TypeError 存在；若实现真的静默拼接，该契约测试在历次全量验证中必然可见
   （11-16 轮全量全绿）。
3. **单内源码引用已过期**：`lang/c/vm/vm.cc:6265` 的行号引用失效——vm.cc
   已拆分，混合类型拒绝现位于 `lang/c/vm/core/ops/arith_compare.cc:173`、
   `lang/c/vm/core/ops/fused.cc:294/976/1130`、
   `lang/c/vm/core/coro/slice.cc:919` 五个加法站点。
4. **守卫注释修正**：`tests/type_annot/test_str_concat_error.al` 头注释曾
   被改为宣称「实现静默拼接、本文件可直接复现」，与实际行为相反
   （`85a9ab3dd` 引入的注释失实）；2026-11-20 按事实修正，`.expected`
   钉与脚本体未动，守卫契约不变。

遗留：Windows/Linux 平台交叉探针待远程构建验证窗口顺带执行（预期同样 TypeError；
若远端出现静默拼接则说明远端树/二进制陈旧，属环境问题而非语言缺陷）。

疑似病因：立单方在 11-19 于某个陈旧二进制（早于 09-11 #16 修复的构建，
或 PATH 上的旧 `al`）上验证后提交了本工单。二进制身份核验（核对 HEAD 版本 + 输出
形态检查）应纳入立单前规程。
