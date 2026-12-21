# Issue 473: [标准库/低] stdlib 命名归一与自家 camelCase 强制的冲突族

- **分类**: 标准库（命名合规）。A 类真离群 + 语言内不一致。
- **风险**: 低。违反 §24.5 自家强制条款。
- **日期**: 2026-12-10
- **状态**: resolved（2026-12-21 开发方按甄别结论实现，提交 `e320105f8`，守卫在当前二进制上直跑通过）。原状态记录：open（2026-12-20 甄别：部分采纳，采纳项与保留项见文末甄别结论）

## 现状

1. `math.isinf/isnan/isfinite`、`os.isatty` snake_case（同模块 `isDir`/`consoleOwned` 是 camelCase）。
2. `time` 模块策略混用：`gmTime/localTime` camelCase 化，`strftime` 保留全小写 C 名。
3. 正典倒挂：§24.7 裁定 push 为正典，但全仓 append 446 处 vs push 70 处。
4. `ops.*` 全 snake_case 违反 §24.5；`graph`/`ops` ML 关键字进核心语法。
5. `fstr(...)` 第三种字符串构造途径；`sys.coroId/tid` 已注册但 SPEC 函数表未记载。

## 修复方向

逐模块归一到 camelCase（含别名过渡期）；append/push 正典裁定按实测反转或全仓引导迁移；ops.* 移入库或改名。

## 验收建议

`tests/` 全量调用点迁移 + §24.5 合规扫描脚本。SPEC §15/§16/§24 同步。

## 2026-12-20 甄别结论（需求方裁定）

采纳：只处理违反 ALang 自身 camelCase 强制的名字——math.isinf/isnan/isfinite、
os.isatty 增加 camelCase 名（isInf/isNaN/isFinite/isAtty，旧名保留为别名）；
sys.coroId/tid 补进 SPEC 函数表；time.strftime 加入全小写例外名单（与
str.rfind/rstrip 并列）。
保留：push/append 正典裁定、ops.*（可选 tensor 构建）、graph 关键字、fstr 第三
构造途径——均不动。

## 修复记录（2026-12-21 开发方）

甄别结论中的采纳项由提交 `e320105f8` 实现。守卫：`tests/math/test_math_aliases.al`、`tests/os/test_os_isatty_alias.al`、`tests/sys/test_sys_ids.al`（2026-12-21 在当前二进制上直跑通过）。未采纳项按甄别结论保留。
