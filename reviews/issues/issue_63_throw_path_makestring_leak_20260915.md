# Issue #63: 错误抛出路径的 MakeString 缓冲区绕过调用末扫除（fs/json/http 残余族）

- **日期**: 2026-09-15
- **状态**: open（#62 修复后门禁残余失败全数归因于此族；SPEC §21.6 规则 7 即为本单的契约化）
- **严重度**: 低-中（触发面 = fs/json/http 错误路径与后台任务；每条错误消息泄漏 10-43B）
- **类别**: 原生模块资源生命周期（MakeString × 异常路径）
- **发现途径**: 泄漏门禁全量跑在 #62 修复后的残余失败（主套件 46 + SPEC 7）逐站归因

## 现象（LSan 实测，Linux ASan 构建）

残余泄漏站点（`Direct leak` 栈顶归并）：

| 站点 | 说明 |
|---|---|
| `ThrowFsErrnoError` fs_adapter.cc:200 | fs 错误辅助函数（多次触发） |
| `ThrowFsError` fs_adapter.cc:193 | fs 错误辅助函数 |
| `ThrowJsonDecodeError` json_adapter.cc:58 | json decode 错误辅助函数 |
| `FsReadBytes` fs_adapter.cc:1310 | 读字节错误路径 |
| `HttpRequestTask` 后台线程 | http 任务对象内 MakeString（不在任何调用作用域内） |

## 根因

调用作用域追踪（`PushLangSlotScope`/`CleanupUnconsumedArgs`）在**调用正常返回**时
兜底释放未消费的 MakeString 缓冲区；`ThrowTypedError` 系列以 C++ 异常长跳 unwinding，
**绕过调用末扫除**——错误消息的 strdup 只被 `RuntimeError(msg,...)` 拷贝进异常对象，
原缓冲区无人释放。http 后台任务则根本不在调用作用域内。

SPEC §21.6 规则 7（异常抛出）与本单同步落地：错误辅助函数必须在抛出前释放消息
缓冲区，或以 `std::string` 组装、仅在抛出边界转换。

## 复现测试用例

- Linux `build.sh -A` 后全量 `bash tests/run.sh`：触发 fs/json 错误路径的测试
  （错误注入类）在门禁下红；修复后全绿。
- 期望终态：门禁下 845+357 全绿（无豁免，零白名单）。

## SPEC 引用

- §21.6 规则 7（异常抛出豁口）与所有权纪律段（本单同步写入）
- §21.3（LangSlot 无所有权语义的本质说明）

## 修复建议（供红方裁量）

1. 错误辅助函数（fs/json/socket 同族）改为 `std::string` 组装消息，抛出前以
   `RuntimeError(msg.c_str(), ...)` 构造（或等效的 owned 传递）；
2. 或 `ThrowTypedErrorEx` 变体接管消息缓冲区所有权并在异常对象构造后释放；
3. http 后台任务：任务对象持有 MakeString 槽位的，补显式释放点（任务完成/析构）。
