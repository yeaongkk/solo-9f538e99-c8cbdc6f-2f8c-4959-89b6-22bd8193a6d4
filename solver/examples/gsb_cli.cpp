#include "gsb_tracer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

static void usage(const char* prog) {
    std::printf(
        "用法: %s [选项]\n"
        "  --left X        液段左端位置 (m, 默认 0.6)\n"
        "  --right X       液段右端位置 (m, 默认 0.9)\n"
        "  --disp X        轴向弥散系数 (m^2/s, 默认 0.01)\n"
        "  --target X      右桶目标质量 (mg, 默认 0.1)\n"
        "  --end X         收集结束时刻 (s, 默认 1.1)\n"
        "  --cells N       控制体数 (默认 600)\n"
        "  --profile       打印结束时管内浓度分布\n"
        "  -h, --help      显示帮助\n",
        prog);
}

int main(int argc, char** argv) {
    gsb::Params p;
    bool printProfile = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&](double& dst) {
            if (i + 1 < argc) dst = std::atof(argv[++i]);
        };
        if (a == "--left") next(p.segmentLeft);
        else if (a == "--right") next(p.segmentRight);
        else if (a == "--disp") next(p.dispersion);
        else if (a == "--target") next(p.targetRightMass);
        else if (a == "--end") next(p.endTime);
        else if (a == "--cells" && i + 1 < argc) p.cells = std::atoi(argv[++i]);
        else if (a == "--profile") printProfile = true;
        else if (a == "-h" || a == "--help") {
            usage(argv[0]);
            return 0;
        } else {
            std::fprintf(stderr, "未知参数: %s\n", a.c_str());
            usage(argv[0]);
            return 2;
        }
    }
    p.recordProfile = printProfile;

    gsb::Result r = gsb::simulate(p);
    if (!r.valid) {
        std::fprintf(stderr, "错误: %s\n", r.error.c_str());
        return 1;
    }

    if (r.switched)
        std::printf("换向时刻      : %.6f s\n", r.switchTime);
    else
        std::printf("换向时刻      : 未换向（结束前未达到右桶目标）\n");
    std::printf("右桶收集量    : %.6f mg\n", r.rightMass);
    std::printf("左桶收集量    : %.6f mg\n", r.leftMass);
    std::printf("管内余量      : %.6f mg\n", r.pipeMass);
    std::printf("初始总质量    : %.6f mg\n", r.initialMass);
    if (r.switched)
        std::printf("换向时收支误差: %.3e mg\n", r.massErrorAtSwitch);
    std::printf("结束时收支误差: %.3e mg\n", r.massErrorAtEnd);
    std::printf("最小浓度      : %.3e mg/L\n", r.minConcentration);
    std::printf("网格/步数/用时: %d / %lld / %.4f s\n", r.cells, r.steps,
                r.computeSeconds);

    if (printProfile) {
        std::printf("\n# x(m)\tc(mg/L)\n");
        for (const auto& pt : r.finalProfile)
            std::printf("%.6f\t%.9g\n", pt.first, pt.second);
    }
    return 0;
}
