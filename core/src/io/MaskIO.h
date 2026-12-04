#ifndef EUVLAB_CORE_SRC_IO_MASKIO_H_
#define EUVLAB_CORE_SRC_IO_MASKIO_H_

/*
 * PR2-08 教学级 L0 掩模 I/O：PGM 位图与 1D GDSII 最小子集，非工程级；2D GDSII 未实现。
 *
 * 交付范围（只做教学闭环所需的最小集合）：
 *   - P5 二进制 PGM（可选 P2 ASCII）[0,1] 网格读写，8-bit 量化。
 *   - 1D GDSII 最小子集：BOUNDARY 轴对齐矩形 <-> 1D 透光率行。
 *   - GDSII 坐标固定 DBU=0.001 um（1 nm），不解析 REAL8 UNITS（按记录长度跳过）。
 *   - 2D GDSII 光栅化不在本轮范围，read_gds_2d 是明确的失败桩。
 *
 * 本模块不依赖第三方 GDSII/图像库，字节序与记录解析均自行实现；不复制任何参考项目代码。
 * 本模块不修改 EuvMaskParams / Mask.*，输出行坐标为 x_min_um + (i+0.5)/width*(x_max-x_min)，
 * 与 PR1-06 网格中心采样约定一致，便于上层对齐 pitch_nm/cd_nm/grid_width。
 */

#include <string>
#include <vector>

/* 教学级 1D GDSII 矩形（单位 um；layer 直接保留 int16 GDSII 层号）。 */
struct EuvGdsRect {
    double x_min_um = 0.0;
    double x_max_um = 0.0;
    double y_min_um = 0.0;
    double y_max_um = 0.0;
    int layer = 0;
};

class EuvMaskIO {
public:
    /* 固定教学约定：1 GDSII DBU = 0.001 um = 1 nm。 */
    static constexpr double kGdsDbuUm = 0.001;

    /* ------------------------------------------------------------------ */
    /* PGM 位图                                                            */
    /* ------------------------------------------------------------------ */

    /*
     * 将 row-major 的 [0,1] double 网格写为 8-bit P5 PGM。
     * v <= 0 -> 0，v >= 1 -> 255，其余最近邻取整；非有限值按 0 处理。
     * 失败返回 false，并把可读原因写入 error（error 可为空指针）。
     */
    static bool write_pgm(const std::string& path,
                          const std::vector<double>& values, int width,
                          int height, std::string* error);

    /*
     * 读取 P5（同时可选支持 P2 ASCII）PGM，像素值 /255 归一化回 [0,1]。
     * 文件不存在、魔数错误、头非法、尺寸不匹配、数据不足/多余均返回 false + error。
     * 失败时不产生可用的部分结果（values 清空，width/height 置 0）。
     */
    static bool read_pgm(const std::string& path, std::vector<double>& values,
                         int& width, int& height, std::string* error);

    /* ------------------------------------------------------------------ */
    /* 1D GDSII 最小子集                                                    */
    /* ------------------------------------------------------------------ */

    /*
     * 读取 1D 教学子集：BOUNDARY 的轴对齐矩形按 min/max 四边界提取。
     * 非轴对齐/非矩形多边形直接失败，不静默给出错误几何。
     * PATH 记录明确跳过（只处理 BOUNDARY）；UNITS 记录按长度跳过（DBU 固定见上）。
     * 错误字符串包含记录类型与文件偏移，便于定位。
     */
    static bool read_gds_1d(const std::string& path,
                            std::vector<EuvGdsRect>& rects,
                            std::string* error);

    /*
     * 写出最小合法 GDSII，仅用于教学往返与示例生成，不是工业级 GDSII 写入器：
     * UNITS 以 16 字节占位写出，REAL8 不解析；仅含固定的记录顺序与矩形 BOUNDARY。
     * 坐标按 kGdsDbuUm 换算为 int32，先做范围与网格对齐检查。
     */
    static bool write_gds_1d(const std::string& path,
                             const std::vector<EuvGdsRect>& rects,
                             std::string* error);

    /*
     * 把矩形 x 区间投影成 1D 透光率行（row，长度 width）：
     * 采样中心 x = x_min + (i+0.5)/width*(x_max-x_min)；
     * 落在任一矩形 x 区间内为 0（吸收区），否则为 1（透光区）。
     */
    static bool rasterize_1d(const std::vector<EuvGdsRect>& rects,
                             double x_min_um, double x_max_um, int width,
                             std::vector<double>& row, std::string* error);

    /*
     * 2D GDSII 不在本轮范围（教学级 L0 未实现）。
     * 该桩只返回 false 与明确 error，不打开文件、不产生任何部分结果，避免误用。
     */
    static bool read_gds_2d(const std::string& path,
                            std::vector<double>& field, int width, int height,
                            std::string* error);
};

#endif  // EUVLAB_CORE_SRC_IO_MASKIO_H_
