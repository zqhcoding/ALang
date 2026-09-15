# tofix Issue #63: 泄漏门禁失败类收口（MakeString/MakeBytes 孤儿、pcre2_code 异常路径、http worker 退出面、fs 异步上下文孤儿）

- **修复**: 2026-09-15（分三个提交：MakeString 跟踪 / MakeBytes+re+http / fs 注册表）
- **对应 issue**: `issue_63_makestring_makebytes_orphan_leak_20260915.md`（低-中，六类）
- **状态**: tofix（待蓝军验收）

## 修复内容

| 文件 | 变更 | 覆盖类 |
|---|---|---|
| `lang/c/vm/module_api.cc` | `ApiMakeString` strdup / `ApiMakeBytes` buf 登记进 `s_langSlotOwnedStrings`；STRING/BYTES 转换分支与 `CleanupLangSlotArgs` BYTES 分支补 erase；范围末 `CleanupUnconsumedArgs` 释放剩余 | 1、2 |
| `modules/re/re_adapter.cc` | `Pcre2CodeGuard`（RAII）替换 ReSub/ReSubN/RegexObj.sub 三站点裸 `pcre2_code_free` | 3 |
| `modules/http/http_hv.cc` + `http_hv.h` + `http_module.cc` | 未消费 marshal ctx 注册表 + worker 句柄注册表（`HttpHvDoAsync` 不再 detach）；命名空间 `__finalize` 先 join 全部 worker（libhv 超时上界保证有界）再扫 marshal | 4、6 |
| `modules/fs/fs_context.cc` + `fs_context.h` + `fs_module.cc` | `FsAsyncContextNew/Free` 挂活上下文注册表（Free 即注销）；命名空间 `__finalize`（`FsAsyncShutdownSweep`）释放遗留 ctx；fs 阻塞队列按设计不可 join，sweep 后完成的 worker 仍泄漏（既定接受面） | 5 |

## 验证记录

- macOS：fs/http 全分类 0 失败；全量回归终态见下。
- Linux（Deepin 8C，ASan+LSan）：门禁全量终态（全修复 + 上游 baeaafc9 树）：见下方补录。
- Windows（WSA 路径）：re/http/socket 全分类 0 失败。
