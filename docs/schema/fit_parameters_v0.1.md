# 可拟合参数 schema v0.1（PR4-03）

本文件描述 `data/examples/params_v0.1.json` 中参数注册表的可拟合标记与边界约定。实现位于 `core/src/api/ParamRegistry.{h,cpp}`，仅扩展 C++ 内部注册表，不修改冻结的 C ABI。

## 诚实性声明

本项目的所有默认值、参考值与拟合结果均为**教学级 L0 / 非工程级**。客户实测数据只在本机/本地工作区使用，未经许可不上传；含客户实测值的 CSV、日志、截图和派生拟合结果不得上传到外部服务或共享给第三方。拟合输出只用于不确定带内的趋势辅助，不构成工程级真值，不可用于工艺签核、量产判定或对外计量声明。

## 可拟合参数表

`fit_flag` 缺省为 `false`：只有显式标记为 `true` 的参数才允许进入拟合。`bounds` 表示闭区间 `[min, max]`，上下界均包含。下表是 `params_v0.1.json` 中**四个且仅四个** `fit_flag:true` 的参数，按注册表顺序排列；`resist.dill.c` 是本卡新增项，插入在 `resist.dill_a` 之后、`resist.peb.diffusion_nm` 之前。

| key | 含义 | 单位 | 默认教学值 | bounds | 来源/理由 |
| --- | --- | --- | --- | --- | --- |
| `source.dose` | 曝光剂量 | mJ/cm^2 | 30.0 | [1.0, 100.0] | `data/examples/config_minimal.json` 的教学默认值；下界排除非物理的零与负值，上界覆盖教学扫描范围 |
| `resist.dill.c` | Dill C 酸生成效率教学占位 | 1/nm | 0.5 | [0.01, 2.0] | 本卡新增；Dill A 描述吸收、B 描述漂白、C 描述酸生成，此处仅取教学可见值便于演示剂量敏感性；不是材料真值 |
| `resist.peb.diffusion_nm` | PEB 扩散长度 | nm | 5.0 | [0.0, 30.0] | 原有 assumption 项且无 ref，保留 `warning_missing_ref=true`；下界允许零扩散，上界为教学可见上限 |
| `resist.develop.threshold` | 归一化显影阈值 | normalized | 0.7 | [0.1, 0.95] | 从原 0.3 调整为教学可见默认值；避开 0/1 极端，保证教学模型有可解释响应 |

其余既有参数（包括 `source.wavelength`、`optics.na`、`optics.defocus`、`mask.pitch`、`mask.cd`、`resist.dill_a`、`metrology.cd.target_nm`）不写 `fit_flag`，按缺省 `false` 处理，不进入拟合。

## 为什么 `optics.defocus` 不作为拟合参数

实测 CSV 的 `defocus_nm` 是量测/扫描轴，用来把同一组工艺条件中的数据按焦面位置分层（例如 Bossung 曲线的横轴）。如果把 `optics.defocus` 当作待拟合参数，会把“自变量分组轴”和“待反演的模型参数”混在一起：同一离焦点的数据被重复解释，拟合结果会与实测分组混淆，失去教学上的可解释性。因此本卡明确让 `optics.defocus` 保持未标记状态，离焦只作为输入轴，不作为拟合对象。

## 字段与加载规则

- `fit_flag`：可缺省，缺省 `false`；若存在必须是 JSON `true`/`false`，字符串 `"true"` 等非 bool 值直接拒绝。
- `bounds`：可缺省；若存在必须是数组 `[min, max]`（恰好两个元素）或对象 `{"min": ..., "max": ...}`。`min`/`max` 接受 JSON number 或数字字符串（例如 `"0.5"`），必须是有限数且满足 `min < max`。
- `fit_flag:true` 但缺少 `bounds` 时整表加载失败。
- 上述任一校验失败时，`load()` 返回 `false`、写入可读错误，并保持注册表原有内容不变（沿用临时 vector 后 `swap` 的方式）。
- `to_json()` 始终输出 `fit_flag`（bool）与 `bounds`：有界时是 `{"min": <double>, "max": <double>}`，无界时是 `null`。

## `validate_fit_value` 错误约定

公共接口签名：

```cpp
bool validate_fit_value(const std::string& key, double value,
                        std::string* error) const;
```

- `key` 不存在：返回 `false`，错误写明该 key 不存在。
- `key` 存在但 `fit_flag=false`：返回 `false`，错误包含 `parameter <key> is not marked fittable`。
- `value` 为 NaN 或 ±inf：返回 `false`，错误写明非有限值。
- 参数无 `bounds`：返回 `false`，错误写明缺少边界。
- `value` 超出闭区间 `[bound_min, bound_max]`：返回 `false`，错误同时包含 key 与上下界。
- 校验通过：返回 `true`；`error` 非空时置为空串。`error` 允许传 `nullptr`。

`fittable_keys()` 按注册表顺序返回所有 `fit_flag==true` 的 key，供后续拟合器枚举候选参数；未标记参数不会出现在该列表中。
