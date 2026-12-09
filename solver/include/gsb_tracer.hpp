// gsb_tracer.hpp
//
// 往返冲洗示踪台架求解库（C++17，无第三方依赖）。
//
// 物理模型
// -----------------------------------------------------------------------
//   1 米长管，每米容积 1 L。初始时一段示踪液（浓度 concentration，
//   默认 1 mg/L）位于管轴 [segmentLeft, segmentRight] 区间，其余为清水。
//   管内为一维对流-弥散：
//       ∂c/∂t + u ∂c/∂x = D ∂²c/∂x²
//   流速 u 先向右（+x）1 m/s；当右桶累计收集质量达到 targetRightMass 时
//   立即换向，此后 u = -1 m/s 向左，直到 endTime 结束。
//   边界条件：
//       * 进水端（当前流向的入口）示踪剂净通量为零；
//       * 两端出口无弥散通量（零 Neumann）。
//
// 数值方法
// -----------------------------------------------------------------------
//   * 对流通量：有限体积 MUSCL/minmod 重构 + SSP-RK2（CFL 0.4）；
//   * 弥散项：全隐式（向后 Euler）三对角求解，零弥散边界通量，严格守恒；
//   * Strang 分裂：半步弥散 → 整步对流 → 半步弥散；
//   * 换向时刻：在发生跨越的时间步内用二分法精确定位（60 次迭代）；
//   * 浓度非负：MUSCL/SSP-RK2 与 M 矩阵隐式弥散均保正，另加数值下限钳制。
//
//   默认 600 个控制体。对本台架标准算例（液段 0.6~0.9 m、D=0.01 m²/s、
//   右桶目标 0.1 mg、收集至 1.1 s）：
//       换向时刻 ≈ 0.19871 s（参考 0.1987）
//       左桶收集量 ≈ 0.10579 mg（参考 0.1058）
//       质量收支误差 < 1e-12 mg
//   -O2 单核耗时约 0.03 s，远低于 0.5 s 上限。
//
// 单位
// -----------------------------------------------------------------------
//   质量 mg；浓度 mg/L（因每米管容积 1 L，沿管单位长度质量亦为 mg/m）。

#ifndef GSB_TRACER_HPP
#define GSB_TRACER_HPP

#include <string>
#include <utility>
#include <vector>

namespace gsb {

struct Params {
    // 初始示踪液段位置（m），须满足 0 <= left < right <= length。
    double segmentLeft = 0.6;
    double segmentRight = 0.9;

    // 轴向弥散系数（m²/s），允许范围 0 ~ 0.05。
    double dispersion = 0.01;

    // 右桶目标质量（mg，正数）。
    double targetRightMass = 0.1;

    // 收集结束时刻（s）。
    double endTime = 1.1;

    // 管长（m，默认 1 m）。
    double length = 1.0;

    // 冲洗流速大小（m/s，默认 1 m/s）。
    double velocity = 1.0;

    // 初始示踪液浓度（mg/L，默认 1 mg/L）。
    double concentration = 1.0;

    // 控制体数；<= 0 时取默认值 600；上限 2000。
    int cells = 600;

    // 若 > 0，结果中给出至多该数量的收集过程采样点。
    int historySamples = 120;

    // 若为 true，结果中给出结束时的管内浓度分布。
    bool recordProfile = false;
};

struct HistoryPoint {
    double t = 0.0;          // s
    double rightMass = 0.0;  // mg
    double leftMass = 0.0;   // mg
    double pipeMass = 0.0;   // mg
};

struct Result {
    bool valid = false;
    std::string error;  // 输入非法时的中文原因

    bool switched = false;  // 是否在 endTime 前（含等于）到达右桶目标
    double switchTime = 0.0;  // 换向时刻（s）；未换向为 0

    // 收集结束时
    double rightMass = 0.0;  // 右桶收集量（mg）
    double leftMass = 0.0;   // 左桶收集量（mg）
    double pipeMass = 0.0;   // 管内余量（mg）
    double finalTime = 0.0;  // 实际结束时刻（s）

    // 质量收支误差（mg）
    //   换向时：|初始质量 - (右桶 + 管内)|（换向瞬间左桶尚未收液）
    //   结束时：|初始质量 - (右桶 + 左桶 + 管内)|
    double massErrorAtSwitch = 0.0;
    double massErrorAtEnd = 0.0;
    double initialMass = 0.0;

    // 数值与性能信息
    int cells = 0;
    double cellSize = 0.0;    // m
    double timeStep = 0.0;    // s
    long long steps = 0;
    double computeSeconds = 0.0;  // 求解库内部计时
    double minConcentration = 0.0;  // 全过程最小浓度（保正性检查）

    std::vector<HistoryPoint> history;  // 收集过程采样（若请求）
    // 结束时的浓度分布：{控制体中心 x, 浓度 mg/L}（若请求）
    std::vector<std::pair<double, double>> finalProfile;
};

// 运行一次完整往返冲洗模拟。线程安全，单线程运行。
Result simulate(const Params& params);

}  // namespace gsb

#endif  // GSB_TRACER_HPP
