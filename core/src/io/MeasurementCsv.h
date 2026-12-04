#ifndef EUVLAB_CORE_SRC_IO_MEASUREMENTCSV_H_
#define EUVLAB_CORE_SRC_IO_MEASUREMENTCSV_H_

/*
 * PR4-01 教学级 L0 量测数据 CSV schema 与解析，非工程级。
 *
 * 交付范围（只做教学闭环所需的最小集合）：
 *   - dose_mJ_cm2 / defocus_nm / cd_nm / cd_sigma_nm / sample_count 五个必填列；
 *     source 为可选尾列（省略时按空串处理）。
 *   - 严格校验表头、列数、有限数值与取值域；未知额外列直接报错，不静默忽略。
 *   - 解析失败时输出集合清空，不返回部分数据。
 *
 * 精度话术：教学级 L0、非工程级；数据来自客户实测，不承诺绝对精度。
 * 客户实测数据只在本机/本地工作区使用，未经许可不上传。
 * 本模块为自研实现，不依赖第三方 CSV 库，也不引用任何私有项目路径。
 */

#include <string>
#include <vector>

/* 单点量测记录；1σ 不确定度与样本数均为 schema 的必填字段。 */
struct EuvMeasurementPoint {
    double dose_mJ_cm2 = 0.0;
    double defocus_nm = 0.0;
    double cd_nm = 0.0;
    double cd_sigma_nm = 0.0;   /* CD 不确定度（1σ，nm） */
    int sample_count = 0;
    std::string source;         /* 数据来源标识，可空 */
};

struct EuvMeasurementSet {
    std::vector<EuvMeasurementPoint> points;
};

class EuvMeasurementCsv {
public:
    /*
     * 解析 CSV 文本。第一行为表头（允许前置/中间整行 '#' 注释与空行）。
     * 成功返回 true 且 error（非空指针时）为空；失败返回 false，out 清空，
     * error 含物理行号（第N行）与相关列名，便于定位非法 CSV。
     */
    static bool parse(const std::string& text, EuvMeasurementSet& out,
                      std::string* error);

    /*
     * 序列化为带表头与说明注释的 CSV。注释含 fidelity_level=teaching_v0.1 与
     * non-engineering-grade；数值采用 17 位有效数字，保证 double round-trip。
     * source 中的反斜杠、逗号、引号、CR/LF 使用反斜杠转义后写入，parse 可还原。
     */
    static std::string to_csv(const EuvMeasurementSet& set);

    /* 读取文件后调用 parse；失败时 out 清空，error 给出可读原因。 */
    static bool read_file(const std::string& path, EuvMeasurementSet& out,
                          std::string* error);

    /* 校验每个点后写出 CSV；失败时 error 给出可读原因（含字段名或路径）。 */
    static bool write_file(const std::string& path,
                           const EuvMeasurementSet& set, std::string* error);
};

#endif  // EUVLAB_CORE_SRC_IO_MEASUREMENTCSV_H_
