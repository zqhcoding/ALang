# Issue #365: [api·高] 所有权家族：CallModuleFunction 消费调用者参数；消费式转换不查 freed 集；ApiFreeFunction 双重释放

- **分类**: 模块 API（slot 所有权契约）
- **风险**: 高（模块复用自建参数数组/槽位即 double free 或悬垂读；头文件未声明"参数被消费"）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证；P1 批次）

## 现象

1. `CallModuleFunction` 把调用者的 `LangSlot*` 数组直接传给内部 `CallNative`，call-end 的 `CleanupUnconsumedArgs` 对**调用者自己的数组**执行释放/反引用：模块循环复用一个 `MakeString` 槽调用即第二次读已 free 缓冲（UAF 读 + double free）。
2. 消费式转换（STRING/BYTES/FUNCTION 三臂）不查 `s_freedLangResources` 直接 free（设计注释声称"每个助手跳过已存在指针"，仅 OBJECT 臂查）：`CallFunction` 复用含字符串/函数的参数数组即 double free。
3. `ApiFreeFunction` 不查 freed 集：`SetAttr(obj,"cb",f)`（转换已释放 ref）后模块调 `api->FreeFunction(f)` → 引用计数二次释放 + double delete。

## 影响

头文件无"参数会被消费"声明，模块按直觉复用即堆破坏；树内模块恰好未复用所以未爆。

## 修复方向

三处对齐"查询 freed 集再释放"的既有守卫；`CallModuleFunction` 语义定案（推荐：不消费调用者数组，复制进 VM 槽后按现行清理）并在头文件写明各入口所有权；`CallFunction` 参数消费行为写入头注释。守卫：api_probe 增加"同数组循环调用""SetAttr 后 FreeFunction"两探针 + ASan。
