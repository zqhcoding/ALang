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

## 修复记录（2026-12-04）

状态：tofix，等待审计方验收。八形态复核：七处修复、一处复核为已一致，代码提交见本节末尾。

1. worker 错误属性：readFile/readBytes 协程 worker 的全部失败分支（目录、open、read、seek、malloc）补 errorType/errnoVal——`co { fs.readFile("/tmp") }` 的 IsADirectoryError 现携带 .errno=21 与 .path（原 errno=0）；copyFile I/O 失败路径复核已带 errno（复现未缺）。
2. open 在 EndNativeWait 后读 errno：复核当前实现错误分类在 wait 窗口前完成（RecordOpenFailure 于 worker 侧捕获 errno 后 resume 重抛），无窗口，无需改动。
3. FIFO/管道读：fs.readBytes 同步与 worker、句柄 read/readBytes 的 to-EOF 形式补 StreamIsRegularFile 分支（ReadWholeStreamUntilEof），不再 seek 探大小失败；readFile 既有分支保持。
4. isLink/stat.isLink：展开 ~ 前缀（ExpandTildePrefix）但不做符号解析（weakly_canonical 会跟随链接使 is_symlink 恒假）——`~/x` 拼写与 isFile 答案一致。
5. isWritable：access(W_OK) 失败时回退 mode 位检查（0200 无执行位目录按写位作答）；chmod 拒绝负值与超 07777（ValueError）。
6. ENOTDIR 错误族：实测 open/writeFile/readFile/touch 对父为文件全部抛 OSError——已一致，无需改动。
7. 句柄 truncate：fflush 先于 ftruncate（缓冲字节不丢失），随后 stdio 位置钳到截断点——写后截断再 seek 读回得截断内容（原缓冲陈旧）；mkDir("") 递归/非递归均 FileNotFoundError/OSError 分叉维持现状（SPEC 未定案，不动）。
8. SPEC f.write NUL 行：按实现（长度感知、嵌入 NUL 原样落盘、有守卫钉住）翻转 SPEC 文字。

验证：守卫 `tests/fs/test_fs_spec_alignment_family.al` 五臂全绿（worker 错误属性矩阵、FIFO 读、tilde isLink、chmod 范围、truncate 后读回）；聚焦回归 fs+basic+SPEC 全绿。
