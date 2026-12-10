# 452 — [缓存·高] 模块路径导入不参与字节码缓存依赖级联：基类槽表变更后子类缓存陈旧

- **分类**: 字节码缓存（依赖失效指纹 × 类实例布局）
- **风险**: 高（经 `AL_MODULE_PATH` 解析依赖的任何多根模块布局，基类结构变更即触发；陈旧布局在同族写路径可静默写错槽——`tests/class/test_attr_imm_layout_fallback.al` 守卫记载的 fuse 写错位即此家族）
- **日期**: 2026-12-09
- **状态**: resolved（2026-12-10 验证，修复记录见 `reviews/issues/tofix_issue_452.md`）。

## 观测行为（实测）

最小复现（平铺模块、stdlib only、经 `AL_MODULE_PATH` 解析）：基线 `Base { a=1; Describe()->a }` + 带自有槽子类 `Child(Base) { own=9 }`，入口调用两个方法输出 `19`；基类增槽 `b=2` 与 `Extra()->b`、入口增调 `Extra()`、`child.al` 不动，重跑：

```
期望：192
实测：[AL3001] <repro>/liba/base.al:9:16: AttributeError: class 'Child' has no attribute 'b'
            return b
  at Base::Extra (<repro>/liba/base.al:9)
  at <main> (<repro>/main.al:5)
```

缓存取证（多根形态）：变更后入口与基类模块重编译（`.alc` 时间戳刷新），子类模块的 `.alc` 保留基线时间戳——**基类变更未级联失效子类缓存**。

## 隔离矩阵（三形态直跑核实）

| 导入解析形态 | 基类增槽 | 级联失效 |
|---|---|---|
| 入口目录相对（同目录平铺名） | 是 | **是**（正确重编译） |
| `AL_MODULE_PATH` 模块路径，平铺名（单根） | 是 | **否**——子类缓存陈旧，AttributeError |
| `AL_MODULE_PATH`，层级名（单根） | 是 | **否**——同上 |
| `AL_MODULE_PATH`，层级名（模块分属两个根） | 是 | **否**——同上（缓存取证确证） |

缺口=模块路径解析形态本身（平铺经模块路径同样复现），层级/多根只是叠加形态。

## 守卫

`tests/cache/test_cache_consistency.sh`：

- **Test 13**（修复前红）：基类增槽经模块路径导入级联——当前 `19≠192` 断言失败（AttributeError 走 stderr，`run_alang` 静默捕获 exit≠0）；
- **Test 14**（对照，绿）：同目录相对导入的同一变更正确级联——钉住缺口边界。

Test 1-12 保持绿。修复落地后两测转绿。

## 根因方向

导入方的缓存依赖指纹只记录入口目录相对解析的依赖；经 `AL_MODULE_PATH` 解析的模块依赖未入指纹。基类变更后仅基类与入口重编译，子类缓存命中的类布局仍烘焙旧基类槽集合；新基类方法体内的裸槽名读取按实例陈旧布局解析缺名即抛 AttributeError（无类链回退）。既有 `test_attr_imm_layout_fallback.al` 只守同族陈旧布局的**写**路径回退（入口缓存形态），本单是同一陈旧布局家族经模块路径依赖缺口到达的**读**路径形态。

范围注记（分析，未逐一验证）：指纹盲区应同样覆盖基类槽删除/重排与方法表变更，不止增槽。

## 影响

导入依赖经 `AL_MODULE_PATH` 解析的布局（多根模块布局尤甚）下，任何基类结构变更都会让未改动子模块的缓存陈旧：轻则运行即崩（AttributeError），重则同族写路径静默写错槽位。

## 验收

- Test 13 转绿（Test 14 对照保持绿），`bash tests/cache/test_cache_consistency.sh` 全绿。

修复记录中的 68/68 缓存一致性套件和 cache、module、class 聚焦回归证据满足上述验收条件。
