# Issue 478: [原生模块/低] 多个 worker 同时调用 json.parse 时竞争 cJSON 的全局错误状态

- **分类**: 原生模块（json / 线程安全）
- **风险**: 低。竞争的是 cJSON 用来记录最近一次解析错误位置的全局变量。并发的 `json.parse` 之间互相覆盖这个位置，出错时适配层读到的可能是另一次调用的错误位置。解析结果本身不受影响。
- **日期**: 2026-12-13
- **状态**: resolved（2026-12-19 审计方验收通过，见 `reviews/issues/tofix_issue_478_resolved.md`）。原状态记录：tofix（实现已修改，待 TSan 复验）

## 现象（实测）

ThreadSanitizer 构建，运行 `tests/coroutine/test_co_module_race_family.al`，每次都报告两条数据竞争并以 SIGABRT 结束（退出码 139）。两条报告的形状相同，分别对应全局变量 `global_error` 的相邻两个字段：

```
Write of size 8 by thread T14:
    #0 cJSON_ParseWithLengthOpts cJSON.c:1110
    #1 JsonParse(LangModuleApi*, LangSlot*, int) json_adapter.cc:971
    #2 lang::vm::VM::InstCallMethod(long)

Previous write of size 8 by thread T10:
    #0 cJSON_ParseWithLengthOpts cJSON.c:1110
    #1 JsonParse(LangModuleApi*, LangSlot*, int) json_adapter.cc:971
    #2 lang::vm::VM::InstCallMethod(long)

Location is global 'global_error' (libjson.dylib)
```

这个问题早于当前工作树的改动：修复之前的代码上结果相同。

## 影响

两个以上的协程在不同 worker 线程上同时解析 JSON 时出现。解析成功时没有可见后果；某一次解析失败时，错误信息里的行号和位置可能来自同一线程之外的另一次解析。

## 根因方向

cJSON 把最近一次解析的错误位置保存在进程级的全局变量 `global_error` 中。`cJSON_ParseWithLengthOpts` 在入口处无条件地清空这两个字段，出错时再写入出错的位置。适配层的 `JsonParse` 直接调用这个函数，调用之间没有串行化，之后又用 `cJSON_GetErrorPtr` 读取错误位置来生成错误信息。

适配层自己的每次调用状态（数字占位符的标记）已经是线程局部的，不受影响。需要处理的只有 cJSON 的这一个全局变量。

修复放在项目自己的代码里，第三方源码保持原样：在 `modules/json/json_adapter.cc` 中用一把互斥锁包住整个解析过程，从第一次调用 `cJSON_ParseWithLengthOpts` 开始，到读取完 `cJSON_GetErrorPtr` 为止。同一次 `JsonParse` 里可能连续调用两次解析（先用替换过数字字面量的文本，失败后用原文），两次调用和错误位置的读取都要在同一把锁内。

## 复现

用 ThreadSanitizer 构建（`bash build.sh -T`），在 `<checkout>` 下运行：

```sh
<checkout>/output/bin/al <checkout>/tests/coroutine/test_co_module_race_family.al
```

退出码为 139，标准错误里有两条 `WARNING: ThreadSanitizer: data race`，位置是 `cJSON_ParseWithLengthOpts`，全局变量名是 `global_error`。

## 修复与验证（2026-12-15）

JSON 解码与 JSONC 编辑共用一个解析入口。该入口用同一把互斥锁保护所有 cJSON 解析调用。解码错误位置直接取自该次解析的 `parseEnd`，适配层不再读取全局错误位置。锁的范围只包含第三方解析调用。

macOS arm64、Linux x86_64 和 Windows x64 的 Release 构建中，JSON 类目均通过默认、单 worker 和强制并行轮。`test_co_module_race_family.al` 在 macOS 上通过上述三轮和调度压力轮。还需在 TSan 构建中确认 `global_error` 报告消失。
