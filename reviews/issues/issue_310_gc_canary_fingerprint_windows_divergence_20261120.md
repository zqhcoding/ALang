# Issue #310 — [gc/取证·低] GC 泄漏金丝雀守卫的 Windows 可移植性三连缺陷（CRLF/字面量漂移/路径分隔符）——金丝雀本体两平台形态全等，无 Windows 滞留面

- **分类**: 测试可移植性（守卫 × Windows 文本形态）——守卫缺陷非解释器缺陷
- **风险**: **低**——守卫自身三处可移植缺陷使 Windows 泄漏门禁不可用；金丝雀
  本体（报告生成）两平台完全一致（leak=2 基线逐字全等），无 Windows 专属
  滞留面。三处修正已落树并经 macOS + Windows 主机双平台实测转绿。
- **日期**: 2026-11-20（蓝军 Windows 实机门禁）
- **状态**: **closed（non-issue——守卫可移植性修复当日落树，双平台 rc=0；
  金丝雀本体无缺陷面）**

## 观测与三连修（实测，HEAD `4f6573c71`，macOS release + Windows 主机 MSVC release）

1. **CRLF 残留**：`rep.split("\n")` 在 Windows 文本形态下每行带尾部 `\r`，
   与 LF 基线比对 line 0 即假漂移（want/got 打印视觉全等）——修
   `ln.replace(chr(13), "")`；
2. **字面量漂移（第一版修复自咬）**：修复用 `"\r"` 字面量 → 守卫脚本新增
   1 条驻留串常量 → child（同文件）指纹 live+1/interned+1（84/59 vs 基线
   83/58），macOS 与 Windows 主机同时假分叉——改 `chr(13)`（零新字面量）后双平台
   回到基线全等。教训：**指纹类守卫的任何脚本行变更都会移动指纹**，编辑
   必须用无字面量的构造；
3. **路径分隔符**：Windows site 行 `tests\gc\...`（反斜杠）vs 基线
   `tests/gc/...`——修 `ln.replace(chr(92), chr(47))` 归一。

终验：macOS release rc=0 + Windows 主机 MSVC rc=0（`gc canary fingerprint OK`）。

## 复现命令（修复前）

```powershell
# Windows 主机：output\bin\al tests\gc\test_gc_canary_baseline.al   # rc=1（三形态先后可见）
# macOS：output/bin/al tests/gc/test_gc_canary_baseline.al  # rc=0（原版仅 Windows 触发 1/3；第一版修复后 2/3 两平台触发）
```

## 复现测试用例

`tests/gc/test_gc_canary_baseline.al`（守卫本体即修复对象，双平台转绿）。

## SPEC 引用

SPEC §22.5（GC 退出金丝雀契约——本体无变更）。

## 源码证据

`tests/gc/test_gc_canary_baseline.al`（守卫自身；三处可移植修正在案）。

