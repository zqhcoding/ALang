# Issue #412: [fs·低] fs SPEC/错误型对齐家族（errno 缺失/FIFO 读/isLink tilde/isWritable/chmod/错误类型族/truncate 缓冲）

- **分类**: fs 模块（SPEC 对齐批量）
- **风险**: 低（契约细节与 SPEC 表不一致；错误属性缺失妨碍调用方分支）
- **日期**: 2026-11-30
- **状态**: tofix（2026-11-30，读码发现；P5 批次，以 SPEC 为准修实现）

## 家族清单

1. 协程 worker 路径错误缺 `.errno`/`.path`（同步路径有）：`co { fs.readFile("/tmp") }` 的 OSError `.errno == 0`；copyFile I/O 错误两属性皆缺。
2. `open` 在 `EndNativeWait` 之后读 errno 定错误类型：窗口内 GC 轮可改变错误类。
3. to-EOF 读（句柄 read/readBytes 无参形式、fs.readBytes）先 seek 探大小：FIFO/管道抛 "seek failed"——readFile 有流式分支，其余没有（SPEC：读到 EOF）。
4. `isLink`/`stat["isLink"]` 对 `~/x` 不展开（fs 其它接口全展开）：与 isFile 对同一拼写的答案互相矛盾。
5. `isWritable` 仅 access(W_OK)：0200 无执行位目录返回 true；`chmod` 接受负值/超 07777。
6. 父目录为文件时 open/writeFile/readFile/touch 错误类型族不一致（OSError(ENOTDIR) vs FileNotFoundError）。
7. 句柄 `truncate` 后 stdio 读缓冲陈旧（读旧数据）；`mkDir("")` 递归/非递归错误类型分叉。
8. SPEC §16.7 f.write 的 NUL 截断行与实现相反（实现按长度写全部字节，有守卫钉住）：改 SPEC 行。

## 修复方向

逐项对齐 SPEC（worker 错误补属性、流式读、isLink 展开、类型统一、truncate 同步缓冲）；#8 改 SPEC 文字。守卫：每项一守卫（worker 错误属性矩阵、FIFO 读、tilde isLink、truncate 后读）。
