# CLI 输出示例（PR2-10 / PR2-11）

本目录三份 JSON 均由 `euvcli` **真实运行**产出，原样入库，未手写或改写任何数值。每份文件为单行纯 JSON（UTF-8，无 BOM），可直接用 `ConvertFrom-Json` 复核。

## 文件与生成命令

在仓库根目录执行（先 `powershell -ExecutionPolicy Bypass -File scripts\build_msvc.ps1 -SkipUi` 构建；沙箱下把 `euvcli.exe` 拷到系统临时目录运行）：

| 文件 | 生成命令 |
|---|---|
| `simulate.json` | `euvcli simulate --config data\examples\config_fullchain.json` |
| `sweep_dose.json` | `euvcli sweep --config data\examples\config_fullchain.json --axis dose --from 24 --to 36 --steps 7` |
| `process_window.json` | `euvcli process-window --config data\examples\config_fullchain.json` |

配置文件来源：`data\examples\config_fullchain.json`。三条命令退出码均为 `0`，输出顶层 `ok=true`、`result.status=ok`。

## 内容说明

- `simulate.json`：`result.metrics` 含 `cd_nm=49.80348895`、`nils=8.332517913`、`epe_nm=-0.19651105`、`ler_3sigma_nm=3`；`result.fidelity_level=teaching_v0.1`；`notes` 带 `teaching-scale / non-engineering-grade` 与合成边缘 LER 说明。
- `sweep_dose.json`：`axis=dose`、`steps=7`，CD 序列为 `48.04142149 / 48.73325615 / 49.28143844 / 49.80348895 / 50.3048023 / 50.78926142 / 51.25973468` nm。
- `process_window.json`：`dof_nm=200`、`el_percent=40`；`result.csv` 为 Bossung CSV 字符串，表头含 `defocus_nm`，首行注释含 `fidelity_level=teaching_v0.1`。

## 精度边界

以上均为教学级 L0 结果：标量 Hopkins、薄掩模近似、13.5 nm EUV，忽略吸收层相位与三维掩模效应；M3D 不在范围；LER 来自合成边缘，非工程级、非真值、不作可流片结论。

验收入口：`powershell -ExecutionPolicy Bypass -File scripts\acceptance_pr2.ps1`（只检查三份文件存在且非空，不覆盖内容）。
