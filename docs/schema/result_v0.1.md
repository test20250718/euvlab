# 结果 JSON 规范 v0.1（PR0-06）

适用范围：`euv_exec` 返回的 JSON 结果字符串。错误码枚举定义在冻结的
`core/include/euv/api.h`（`EuvStatus`），本卡不修改该头文件。
`EuvResult` 是 C++ 内部工具（`core/src/api/Result.{h,cpp}`），不跨越 C ABI。

## 错误码表

| 符号 | 数值 | 含义 | `error` 字符串 |
|---|---:|---|---|
| `EUV_OK` | 0 | 成功 | `""`（空串；成功结果不含 `error` 字段） |
| `EUV_ERR_INVALID_ARG` | -1 | 参数错误 / 非法请求 | `invalid argument` |
| `EUV_ERR_NOT_IMPLEMENTED` | -2 | 命令或功能未实现 | `not implemented` |
| `EUV_ERR_IO` | -3 | 文件 / 设备 IO 失败 | `io error` |
| `EUV_ERR_DIVERGENCE` | -4 | 数值发散 | `numerical divergence` |
| `EUV_ERR_CANCELLED` | -5 | 用户取消 | `cancelled` |
| `EUV_ERR_INTERNAL` | -99 | 内部错误（兜底） | `internal error` |
| 其他未定义码 | 任意 | 未知错误 | `unknown error` |

当 `detail` 非空时，`error` 文本为 `error_message(code) + ": " + detail`；
`detail` 为空时仅使用 `error_message(code)`。`euv_last_error(handle)` 返回
的字符串与该 `error` 字段文本逐字一致（由同一份 JSON 回读写入）。

## 字段约定

| 字段 | 类型 | 出现位置 | 约定 |
|---|---|---|---|
| `ok` | bool | 必填 | `true` 表示成功，`false` 表示失败 |
| `result` | JSON 值（通常为 object） | 仅成功 | 命令的业务结果；`version` 命令为 `{"version":"..."}` |
| `error` | string | 仅失败 | 见上表；成功结果中不存在该字段 |
| `notes` | string 数组 | 必填 | 警示、来源标记等附加说明；无说明时为 `[]` |

所有字符串按 JSON 规则转义（引号、反斜杠、换行等控制字符），因此结果始终
是可被 `EuvJson` 重新解析的合法 JSON。字段顺序固定为 `ok / result|error / notes`。

## 成功示例

```json
{"ok":true,"result":{"version":"0.1.0-pr0"},"notes":[]}
```

带说明的成功结果：

```json
{"ok":true,"result":{"cd_nm":45.2,"fidelity_level":"teaching"},"notes":["薄掩模近似"]}
```

## 失败示例

带明细（`EUV_ERR_INVALID_ARG`，`detail = "null command request"`）：

```json
{"ok":false,"error":"invalid argument: null command request","notes":[]}
```

未知命令（`EUV_ERR_NOT_IMPLEMENTED`，`detail = "unknown command: foo"`）：

```json
{"ok":false,"error":"not implemented: unknown command: foo","notes":[]}
```

无明细（`EUV_ERR_IO`）：

```json
{"ok":false,"error":"io error","notes":[]}
```

对应 C ABI 调用方：`euv_exec(handle, ...)` 返回错误码，`*result` 指向上述
JSON，`euv_last_error(handle)` 返回的字符串等于其中的 `error` 文本。
