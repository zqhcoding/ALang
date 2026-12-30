# tofix_issue_474 — 标准库五项（#474）

- **状态**: resolved（2026-12-30 审计方验收通过）
- **原状态记录**: tofix（2026-12-21 开发方实现，待审计方验收）
- **对应缺陷单**: `reviews/issues/issue_474_missing_feature_families_20261210.md`

本轮实施甄别结论采纳的五项，每项都写入了 SPEC 第 16 章（中英文同步）。语法类的缺口按甄别结论不做。

## `time.strptime` 和 `time.mkTime`（SPEC §16.9）

- `time.strptime(text, format)` 按格式解析文本，返回字段与 `time.localTime` 相同的字典。支持的格式符是
  `%Y`、`%y`、`%m`、`%d`、`%H`、`%M`、`%S`、`%j`、`%b`、`%B`、`%a`、`%A`、`%p`、`%z`、`%%`。
- 格式里没有出现的字段取默认值：年 1900，月 1，日 1，其余为 0。`wday` 和 `yday` 由日期计算，与
  `localTime` 一样从 0 开始计数。格式给出完整日期时，其中的星期名称必须与日期相符；没有给出完整日期时，
  `wday` 取自星期名称。
- `%z` 解析时区偏移，结果按该偏移换算成同一时刻的本地时间，因此随后的 `mkTime` 得到这个时刻的纪元秒。
- 文本与格式不符，或者字段不是有效的日期和时间时，抛出 `ValueError`，消息里给出出错的位置或原因。
- `time.mkTime(dict)` 把字典当作本地时间，返回纪元秒。它接受 `localTime` 和 `strptime` 的结果，缺少的键
  取同样的默认值。日期无效抛出 `ValueError`，字段不是 `int` 抛出 `TypeError`。
- 解析器在模块里自己实现。Windows 的 C 库没有 `strptime`，自己实现保证三个平台的行为相同。

## `digest` 模块（SPEC §16.18）

`digest.md5`、`digest.sha1`、`digest.sha256`、`digest.sha512`、`digest.hmacSha256(key, data)`、
`digest.hmacSha512(key, data)`。`data` 和 `key` 可以是 `str` 或 `bytes`，结果是小写十六进制字符串。
实现使用 OpenSSL 的 `EVP_Digest` 和 `HMAC`。`http` 模块已经依赖 OpenSSL，没有引入新的第三方库。

构建上的接入：模块的 `CMakeLists.txt` 链接 `OpenSSL::Crypto`；`build.sh` 复制模块文件，并在 macOS 的依赖
扫描、安装名改写和 Linux 的依赖检查里把它与 `http`、`hv` 并列；`build.ps1` 的模块表和导入扫描同样加入。

## `codec` 的 base64 和 hex（SPEC §16.17）

- `codec.encode(name, bytes)` 返回文本，`codec.decode(name, text)` 返回 `bytes`，`name` 是 `"base64"` 或
  `"hex"`。字节编码的参数顺序与字符集转码相反，因为 `encode` 的输入是 `bytes`、`decode` 的输入是文本。
- `codec.names()` 的结果里出现这两个名字。解码的输入不合法时抛出 `ValueError`，消息给出出错的位置。
  base64 解码忽略空白字符。

## `uuid` 模块（SPEC §16.19）

`uuid.v4()`、`uuid.parse(str)`、`uuid.format(bytes)`。随机位来自操作系统的随机源，版本位是 4，变体位是
`10`。`parse` 接受带连字符的规范形式和 32 位十六进制的形式，字母大小写均可。

## `random` 模块（SPEC §16.20）

`random.seed([n])`、`random.int(min, max)`、`random.float()`、`random.bytes(n)`、`random.choice(list)`、
`random.shuffle(list)`。

- 每个线程有一个发生器。发生器是 SplitMix64，算法写进了 SPEC，同一个种子在所有平台上得到同一个序列。
  线程没有设置种子时，第一次使用时用操作系统的随机源初始化。
- `float` 取输出的高 53 位，结果落在 `[0, 1)`。`int` 用拒绝采样，区间内每个整数的概率相同。
- 这个模块的随机数不用于安全用途，需要不可预测的值时使用 `uuid.v4()`。`math.random` 和 `math.seed`
  保持原有的约定，与这个模块的状态互不相干。

## 构建和测试的接入

- 根目录 `CMakeLists.txt`、`build.sh`、`build.ps1` 加入三个新模块。
- `tests/run.sh` 和 `tests/run.ps1` 的类目表加入 `digest`、`random`、`uuid`。
- `README.md` 和 `README_en.md` 的模块清单与模块数量（原生模块 18 个）。
- SPEC 的内置源码模块一节由 16.18 顺延为 16.21，对应的测试目录改名为 `21_logging`。

## 守卫

- `tests/time/test_time_strptime.al`：每个格式符、默认值、与 `localTime` 的往返转换、时区偏移、
  出错位置、无效日期、`mkTime` 的类型检查。
- `tests/digest/test_digest_vectors.al`：公开的测试向量，`str` 与 `bytes` 两种入参，类型错误。
- `tests/codec/test_codec_byte_encodings.al`：三种填充长度的往返、与 `bytes.hex()` 对照、非法输入、
  字符集转码的参数顺序不变。
- `tests/uuid/test_uuid_v4.al`：规范格式、版本位与变体位、解析与格式化的往返、非法输入、不重复。
- `tests/random/test_random_sequences.al`：取值范围、种子可重现、两个半区的分布、`choice` 与
  `shuffle`、空列表与参数错误。
- `tests/SPEC/16_stdlib_modules/` 下 `9_time`、`18_digest`、`19_uuid`、`20_random` 的薄测试。

## 验证记录（macOS arm64，release 构建，2026-12-21）

- 上述守卫直接运行全部通过。摘要的期望值与 `openssl dgst` 的输出逐项核对一致。
- 聚焦套件 `bash tests/run.sh --only gc,array,jit,class,list,operators,time,codec,digest,uuid,random --spec --fresh`
  七轮：新增类目 `digest`、`uuid`、`random` 以及 `time`、`codec` 全部通过。当时的失败只有两类：
  `codec.names()` 的两个既有测试需要随本次改动更新期望值（已更新，之后通过），以及 #529 的
  `fs.walk` 泄漏守卫（与本单无关，2026-12-22 由该单的修复转绿）。

## 审计方验收记录（2026-12-30）

五项新接口的守卫（`tests/time/test_time_strptime.al`、`tests/digest/test_digest_vectors.al`、`tests/codec/test_codec_byte_encodings.al`、`tests/uuid/test_uuid_v4.al`、`tests/random/test_random_sequences.al`）直跑通过；84 条边界探针（无效日期、时区偏移、填充与非法字符、类型错误、区间与种子重现）的结果均与 SPEC §16.9、§16.17 至 §16.20 一致；中英文 SPEC 均有对应章节。
