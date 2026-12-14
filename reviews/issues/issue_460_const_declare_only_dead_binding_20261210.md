# Issue 460: [语言语法/中] const 只声明不赋值后永不可写

- **分类**: 语言语法（const 语义）。A 类真离群。
- **风险**: 中。`const x : T` 声明后任何写入（含 extern 写）都是编译错误，该名字永久不可初始化。
- **日期**: 2026-12-10
- **状态**: open

## 现状

SPEC §3.5 允许 `const x : T` 只声明不赋值，但之后任何写入都是编译错误——声明即死绑定。主流：Java final/Swift let/Rust let 允许"先声明、后单次赋值"（definite assignment）。

## 修复方向

对齐 definite-assignment：允许恰好一次初始化赋值（编译期跟踪赋值前使用），或拒绝只声明形态并引导"声明即初始化"。

## 验收建议

`tests/functions/` 契约测试：先声明后单次赋值通过、二次赋值拒绝、赋值前读取按未定义处理、extern 写路径。
