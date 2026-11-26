# Issue #310 — [gc 现场排查·低] GC 泄漏金丝雀守卫的 Windows 可移植性三连缺陷（CRLF/字面量漂移/路径分隔符）：金丝雀本体两平台形态全等，无 Windows 对象未回收差异

- **分类**: 测试可移植性（守卫 × Windows 文本形态），是守卫自身的缺陷，不是解释器缺陷
- **风险**: **低**。守卫自身有三处可移植性缺陷，导致 Windows 泄漏门禁不可用；金丝雀
  本体（报告生成）两平台完全一致（leak=2 基线逐字全等），不存在 Windows 专属的
  对象未回收驻留差异。三处修正已提交入库，并经 macOS + Windows 主机双平台实测转绿。
- **日期**: 2026-11-20（蓝军 Windows 实机门禁）
- **状态**: **closed（non-issue：守卫可移植性修复当日入库，双平台 rc=0；金丝雀本体没有缺陷）**

## 观测与三连修（实测，HEAD `4f6573c71`，macOS release + Windows 主机 MSVC release）

1. **CRLF 残留**：`rep.split("\n")` 在 Windows 文本形态下每行带尾部 `\r`，
   与 LF 基线比对 line 0 即出现假漂移（want/got 打印视觉全等）。修正：
   `ln.replace(chr(13), "")`；
2. **字面量漂移（第一版修复自身引入新问题）**：修复用了 `"\r"` 字面量，守卫脚本因此
   新增 1 条驻留串常量，child（同文件）指纹变为 live+1/interned+1（84/59，基线
   83/58），macOS 与 Windows 主机同时出现假分叉。改用 `chr(13)`（零新字面量）后，双平台
   回到与基线全等。教训：指纹类守卫的任何脚本行变更都会移动指纹，
   修改只能使用不引入新字面量的写法；
3. **路径分隔符**：Windows 的 site 行是 `tests\gc\...`（反斜杠），基线是
   `tests/gc/...`。修正：`ln.replace(chr(92), chr(47))` 归一。

终验：macOS release rc=0 + Windows 主机 MSVC rc=0（`gc canary fingerprint OK`）。

## 复现命令（修复前）

```powershell
# Windows 主机：output\bin\al tests\gc\test_gc_canary_baseline.al   # rc=1（三形态先后可见）
# macOS：output/bin/al tests/gc/test_gc_canary_baseline.al  # rc=0（原版仅 Windows 触发 1/3；第一版修复后 2/3 两平台触发）
```

## 复现测试用例

`tests/gc/test_gc_canary_baseline.al`（守卫本体即修复对象，双平台转绿）。

## SPEC 引用

SPEC §22.5（GC 退出金丝雀契约，本体无变更）。

## 源码证据

`tests/gc/test_gc_canary_baseline.al`（守卫自身；三处可移植修正在案）。

