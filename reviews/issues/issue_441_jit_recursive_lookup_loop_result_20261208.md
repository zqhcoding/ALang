# 441 — 热循环结束后递归查找的对象结果变为 void

分类为 JIT（Just-in-Time，即时编译）正确性。风险为高。2026-12-08 登记，状态为 resolved（2026-12-10 验证）。

## 复现测试用例

`tests/jit/test_jit_recursive_lookup_loop_result.al` 是独立用例，无外部依赖。在 macOS arm64 上使用部署的 `output/bin/al`，关闭字节码缓存。同一进程依次建立含 32、128、512 个子节点的树，每次在循环中查找最后一个节点 1000 次。树在查找期间保持不变。`found` 是循环前声明的函数局部变量。

```sh
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 output/bin/al --bytecode-cache=disable tests/jit/test_jit_recursive_lookup_loop_result.al
AL_MEM_DEBUG=0 TMPDIR=/tmp timeout 120 output/bin/al --bytecode-cache=disable --jit=disable tests/jit/test_jit_recursive_lookup_loop_result.al
```

默认执行模式输出：

```text
count=32 result=item31
count=128 result=missing
AssertionError: lookup result disappeared after the loop for count=128
```

解释执行通过全部断言，输出 `item31`、`item127`、`item511`。这是两种模式都应得到的结果。缺陷会使调用方把存在的对象判断为缺失。其余架构尚未验证。

## 契约与定位

`SPEC_zh.md` §3.2「变量赋值」与 §7.5.2「带返回值的方法」规定了该赋值的语义。§21.6「即时编译」描述热点循环的编译执行。循环结束后读取 `found` 应得到最后一次方法调用的返回值。

`--jit-dump` 显示调用点生成 `CALL_METHOD_RUNTIME`，紧接着 `STORE_LOCAL` 把调用结果写入局部槽 3。`lang/c/jit/trace_recorder.cc:3017` 附近记录运行时方法调用的原始返回槽，`lang/c/jit/trace_compiler_arm64.cc:1022` 附近生成对应的局部写入。应对照检查传入运行时调用的字符串参数、实际返回槽及循环退出后的局部槽。现有输出尚不能确定错误发生在哪一步。

## 验收

上述两个命令均须通过三个规模的对象标识断言，且输出相同。在保留同一进程连续执行的条件下复验。

## 验证结果

默认 JIT 和 `--jit=disable` 两种模式均输出 `item31`、`item127`、`item511`，三个规模
的断言通过。字节码缓存关闭，连续查找在同一进程内完成。
