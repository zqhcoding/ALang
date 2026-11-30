# Issue #352: [fs·致命] 路径参数含 NUL 静默截断：删除/写入作用于前缀路径（全接口同型）

- **分类**: fs 模块（参数安全，系统性）
- **风险**: 致命（`writeFile("keep.txt\0.bak", v)` 覆盖 `keep.txt`；`removeTree("build\0-old")` 删 `build`——作用于调用者没有点名的目标，且无任何报错）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码确证；P1 批次）

## 现象

ALang 字符串带显式长度、可含 NUL（VM 侧参数暂存保长，`module_api.cc` 转换段），但 fs 全部接口经 `std::string result(path)`（`ResolvePath` 入口）或各原始拼写探测点的 strlen 语义取参，在首个 NUL 处截断。`fs.writeFile(B + "/keep.txt" + chr(0) + ".bak", "overwritten")` 实际覆盖 `keep.txt` 且正常返回。removeFile/removeTree/removeDir/rename/copyFile/copyTree/open/touch/chmod 全部同型。

## 影响

删除/写入家族作用于错误目标且静默。Python/Node/Go/Rust 均拒绝 NUL 路径（ValueError/InvalidArgumentException）。

## 根因方向

路径字符串一律按 C 字符串消费；VM 侧已有 `LangSlotStrLen` 可取真实长度，fs 层未使用也未校验。

## 修复方向

统一入口拒绝含 NUL 的路径参数（ValueError，消息指明 "path must not contain NUL"），fs 全接口一次收口；同族（os/path/json/re/udp/http 参数、命令串）分别在各自票内处理（#354/#409/#410 等）。守卫：writeFile/removeTree/rename/copyFile 各一条 NUL 注入负向 + 目标零变化断言。
