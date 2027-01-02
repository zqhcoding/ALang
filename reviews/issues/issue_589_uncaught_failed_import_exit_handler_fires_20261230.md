# issue_589: 未被捕获的失败导入仍执行模块体的退出处理器

- **类别**: 模块 / 退出处理器（lang/c/vm 的模块帧展开路径）
- **风险**: 低（失败导入的副作用在进程退出时发生一次）
- **日期**: 2026-12-30
- **状态**: resolved（2027-01-02 审计方验收通过）
- **原状态记录**: tofix（2026-12-30 开发方修复完成，待审计方验收；原状态 open）

## 现象（macOS arm64，release 构建，树 8bbf8df53）

被导入模块 `lib.al`：

```al
registerExitHandler(function() { print("GHOST-EH") })
throw "lib boom"
```

导入方 `user.al` 不捕获异常：

```al
import lib
println("after import")
```

运行 `al user.al`：输出错误栈，退出码 1，随后输出一行 `GHOST-EH`。把导入方改为 `try { import lib } catch e {}` 时
`GHOST-EH` 不出现（`tests/module/test_import_failed_exit_handler.al` 覆盖并通过）。

## 根因方向

失败导入的处理器撤销点位于模块帧的展开路径，只在调用方捕获异常时经过。未捕获异常的进程收尾不经过该路径，
处理器留在退出处理器表中直到进程退出。

## 影响

导入失败回滚的承诺在未捕获路径上不成立：模块体已经登记的退出处理器仍会运行。

## 复现测试用例

`tests/module/test_import_failed_exit_handler_uncaught.al`（当前状态：预期失败，rc=1，断言消息
"an uncaught failed import's exit handler fired at exit"）。

## 复现命令

```
cd <checkout>
output/bin/al tests/module/test_import_failed_exit_handler_uncaught.al
```

## 修复方向

失败导入的处理器撤销移到导入失败的收尾路径上，使捕获与未捕获两种形态经过同一处撤销；或在 SPEC 的退出处理器一节
写明未捕获失败导入的例外。

## 验收标准

1. 守卫通过。
2. `tests/module` 与 `tests/io` 聚焦套件通过。
