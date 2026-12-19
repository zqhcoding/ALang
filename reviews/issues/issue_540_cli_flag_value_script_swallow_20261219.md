# Issue #540: [cli·低] 域授权旗标裸值绑定吞掉脚本路径：无入口程序落入 code-string 通道，诊断错位

- 类别：CLI
- 风险：低（`--allow-net <script>` 这一自然拼法丢失脚本；错误信息与真实原因无关）
- 日期：2026-12-19
- 状态：open（审计方新立；#401/#328 相邻面）

## 现象（实测，macOS arm64 release）

```
al --permission --allow-net script.al
→ [AL1001] <code-string>:1:1: can not handle token: [Separator: ?]   rc=1
```

#401 修复把域授权旗标改为"改绑裸值并归一 --flag="：`--allow-net script.al` 把脚本路径绑为旗标值（设计内），但"无入口程序"状态落进 code-string/REPL 通道，报出与"缺脚本"无关的 token 诊断。`--allow-net= script.al` 与裸脚本运行正常（对照）。

## 复现测试用例

`tests/cli/test_cli_flag_value_script.al`（守卫已写入仓库，当前 RED：断言裸值拼法应运行脚本）。

## SPEC 引用

§16.1（CLI 选项语法：值选项与位置参数的边界；无入口程序的诊断契约）。

## 源码证据

`lang/c/cli/options.cc`（共享边界扫描器的裸值绑定分支）与入口程序缺失检查的顺序。

## 修复方向

值选项绑定位置参数前先核对剩余位置参数是否构成入口脚本（存在入口则旗标走无值/`=` 语义并报 requires a value）；无入口程序时报告 "no script given" 而非进入 code-string 通道。
