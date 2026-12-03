# euvcli 使用说明（PR0-07）

`euvcli` 是内核的无 UI 测试入口。它把 `Session.cpp` 与 `Result.cpp` 静态编译进可执行文件，所有计算请求都经冻结的 C ABI（`euv_create` / `euv_exec` / `euv_destroy` / `euv_last_error` / `euv_version`）进入统一命令分发路径，CLI 不另建执行路径。

## 子命令

| 用法 | 行为 |
|---|---|
| `euvcli version` | 输出内核版本字符串，与 `euv_version()` 完全一致。无参数。 |
| `euvcli simulate --config <path>` | 以二进制方式读取配置文件全文，构造 `{"cmd":"simulate","config":<文件内容>}` 交给 `euv_exec`，把返回 JSON 原样写到 stdout。PR0-07 阶段 `simulate` 返回占位结果：`status=placeholder`、`fidelity_level=L0`、`notes` 标注物理未实现（PR1+）。 |
| `euvcli --help`（或 `euvcli` 无参数） | 输出用法说明与退出码语义，成功退出。 |
| 未知子命令 / 参数错误 | stderr 输出可读错误并附用法说明。 |

## 退出码语义

| 退出码 | 含义 |
|---|---|
| 0 | 成功 |
| 2 | 用法错误（未知子命令、缺少/多余参数、`--config` 拼写错误） |
| 3 | 输入文件错误（配置文件不存在或读取失败） |
| 4 | 内核执行错误（`euv_exec` 未返回 `EUV_OK`；stderr 输出 `euv_last_error()` 文本） |

## 编译示例（MSVC，仓库根目录执行）

先运行 `vcvars64.bat` 配置 MSVC 环境，然后：

```bat
cl /nologo /std:c++17 /EHsc /W3 /I core\include /I core\src\api /I 3rdparty /Feuvcli.exe core\src\api\Session.cpp core\src\api\Result.cpp core\cli\main.cpp
cl /nologo /std:c++17 /EHsc /W3 /I core\include /I core\src\api /I 3rdparty /Fetest_cli.exe core\src\api\Session.cpp core\src\api\Result.cpp core\tests\test_cli.cpp
```

`test_cli.exe` 直接调用 C ABI 做契约测试，不启动子进程；验证 version、simulate 占位结果、缺 `config` 的错误一致性，以及 PR0-03 的未知命令/销毁后句柄回归。

## 示例

```bat
euvcli version
euvcli simulate --config data\examples\config_minimal.json
```
