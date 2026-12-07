# Issue #238: [vm/内存安全·高] File 对象方法调用接收者被过早释放：readLine 走 ApiGetAttr 读已毒化 attrs（双平台 ASan 确定性）

- **分类**: 运行时（GC × 原生方法调用接收者引用记账，内存安全）
- **风险**: 高（接收者的 rc 计数少一个单位：对象赋值给局部变量后，方法调用期间即可能被回收；ASan 构建确定性 use-after-poison，release 构建静默悬垂读；fs/fileobj 形态可确定性复现）
- **日期**: 2026-10-31
- **状态**: resolved（2026-12-07 审计方复核：缺陷不再复现——release 与 ASan 构建下 tests/fs/test_fileobj_behavior.al 各 3/3 rc=0（原双平台 ASan 确定性 use-after-poison 与 release 侧 "file is not open" 均消失）；由原生持有引用生命周期批次（#356 `a61e75c3`）及其后的 Make*/freed-guard 与迭代器助手修复顺带闭合，根因方向的引用记账缺口已被堵住。原 newborn 释放路径专项（#234）继续按其自身节奏推进
- **关联**: `issue_234_newborn_registry_erase_on_release_invariant`（同路径设计单）/ `6f73b534`（fs SPEC 批 = 最后绿点）/ `0fdc7a05`（红点）

## 观测行为（实测，macOS arm64 ASan + Linux x86-64 ASan，同签名）

`tests/fs/test_fileobj_behavior.al`（2026-08-24 老用例）rc=134：

```
ERROR: AddressSanitizer: use-after-poison ... READ of size 8
  #1 FlatHashMap<unsigned int, Slot, ..., SlabAlloc>::Find
  #2 ApiGetAttr (module_api.cc:848)
  #3 GetFileCtx (fs_adapter.cc:279)
  #4 FsFileReadline (fs_adapter.cc:977)
  #5 VM::CallNative → CallNativeKw → InstCallMethodKw → RunCoroSlice
```

File 对象的 attrs FlatHashMap 桶数组（SlabAlloc 槽位）已释放并被毒化；方法调用仍在
读接收者属性。release 构建的同一测试另有 `file.readLine: file is not open` 错误
（line 70 strip 块；同一记账缺口的另一种表现，见附注）。

## 引用轨迹（AL_REF_REC=1，crash 对象 0x107fbd810）

```
ref   rc=1→2  ConvertLangSlotToVmSlot → Slot::MakeObject   ← fs.open 返回 dock（唯一真实引用）
unref rc=2→1  ReleaseNewbornPin → GcUnrefNoCandidate        ← 出生钉释放（正常）
unref rc=1→0  Slot::SlotDestroySlow → GcUnref（slot=0x625...7928, malloc 区）← 致命
```

赋值 `f = fs.open(...)` 没有产生新增的引用单位：dock 的引用就是全部存活持有；
接收者 dock（MakeObject rc=2）之后任何一次 Slot 销毁（调用尾临时/寄存器重用）
都会把计数降到 0 并释放。后续 `f.readLine()` 读已毒化 attrs。第二次 MakeObject 落在
freed 对象上，即本崩溃的形态。

## 二分窗口（ASan 构建，1117 提交窗口 git bisect）

- 最后绿点 `6f73b534`（2026-08-26，fs SPEC 批，rc=0）
- 首个红点不晚于 `aba7f2a9~150`（2026-10-24，trial-deletion 收集器实现期间）。
  10-24 至 08-26 之间另有 ~1060 提交未逐点验证；近期门禁未跑 fs 类别，故长期漏检。
- 修复责任路径：`GcCollector::ReleaseNewbornPin`（gc.cc:352-370 "释放即擦除"）与
  原生返回 dock/赋值的引用交接，与 #234 无锁化设计同路径。修复须与该设计
  合并考虑（不变量：dock 引用必须在赋值点被局部槽位接续持有）。

## 复现命令

```bash
# 任一 ASan 构建（macOS/Linux 同现）：
rm -rf tests/fs/.alc && rm -f /tmp/test_fo_*
timeout 90 output/bin/al tests/fs/test_fileobj_behavior.al   # rc=134, UAP
# release 构建：同测试 rc=1（line 70 file is not open——另一张脸）
```

## 附注

- 10-31 的会话曾以 release 工作树做二分，结果无效：毒化只在 ASan 构建下才会暴露。
  ASan 二分收敛到上述窗口后，转为引用轨迹排查。
- 修复判据：本用例 ASan rc=0，fs 类别双平台门禁转绿，且与 `#234` 设计单的不变量
  兼容（锁free 方案不得复现本缺口语义）。
