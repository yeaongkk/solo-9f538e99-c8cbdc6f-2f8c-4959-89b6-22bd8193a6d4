// gsb_tests.cpp — 求解库自检与标准算例回归
//
// 编译：g++ -O2 -std=c++17 -Iinclude tests/gsb_tests.cpp src/gsb_tracer.cpp -o gsb_tests
// 运行：./gsb_tests

#include "gsb_tracer.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static int failures = 0;

static void check(bool ok, const char* what, double detail = 0.0) {
    if (ok) {
        std::printf("PASS  %s\n", what);
    } else {
        std::printf("FAIL  %s  (%.12g)\n", what, detail);
        ++failures;
    }
}

static void checkNear(double got, double want, double tol, const char* what) {
    bool ok = std::isfinite(got) && std::fabs(got - want) <= tol;
    std::printf("%s  %s  got=%.12g want=%.12g tol=%.3g\n",
                ok ? "PASS" : "FAIL", what, got, want, tol);
    if (!ok) ++failures;
}

int main() {
    // ---- 1. 标准算例 ----
    {
        gsb::Params p;
        p.segmentLeft = 0.6;
        p.segmentRight = 0.9;
        p.dispersion = 0.01;
        p.targetRightMass = 0.1;
        p.endTime = 1.1;
        auto r = gsb::simulate(p);
        check(r.valid, "标准算例返回有效结果");
        check(r.switched, "标准算例发生换向");
        checkNear(r.switchTime, 0.1987, 0.002, "标准算例换向时刻");
        checkNear(r.leftMass, 0.1058, 0.002, "标准算例左桶收集量");
        checkNear(r.rightMass, 0.1, 1e-9, "标准算例右桶收集量达到目标");
        check(r.massErrorAtSwitch <= 1e-8, "换向时质量收支误差 <= 1e-8 mg",
              r.massErrorAtSwitch);
        check(r.massErrorAtEnd <= 1e-8, "结束时质量收支误差 <= 1e-8 mg",
              r.massErrorAtEnd);
        check(r.minConcentration >= 0.0, "浓度非负", r.minConcentration);
        check(r.computeSeconds <= 0.5, "标准算例单核用时 <= 0.5 s",
              r.computeSeconds);
        std::printf("       (实际用时 %.4f s, 网格 %d, 步数 %lld)\n",
                    r.computeSeconds, r.cells, r.steps);
    }

    // ---- 2. 零弥散：纯平流解析结果 ----
    // 液段 0.6~0.9 m、u=1 m/s。右桶收 0.1 mg 恰在 t=0.2 s（液段前端 0.9 m
    // 抵达出口需 0.1 s，之后以 1 mg/s 出流 0.1 s）。换向后再向左，
    // 剩余 0.2 mg 中 0.1 mg 于 t=0.3 s 抵达左端，本算例收集至 1.1 s，
    // 故左桶应收 0.1 mg，管内余 0.1 mg。
    {
        gsb::Params p;
        p.dispersion = 0.0;
        auto r = gsb::simulate(p);
        checkNear(r.switchTime, 0.2, 1e-9, "零弥散换向时刻");
        checkNear(r.leftMass, 0.1, 1e-4, "零弥散左桶收集量");
        checkNear(r.pipeMass, 0.1, 1e-4, "零弥散管内余量");
        check(r.massErrorAtEnd <= 1e-8, "零弥散结束时收支");
        check(r.minConcentration >= 0.0, "零弥散浓度非负",
              r.minConcentration);
    }

    // ---- 3. 未达目标：右桶应恰好收到全部可收质量，且标未换向 ----
    {
        gsb::Params p;
        p.targetRightMass = 0.4;  // 总质量仅 0.3 mg，不可能达到
        auto r = gsb::simulate(p);
        check(r.valid, "未达目标算例有效");
        check(!r.switched, "未达目标时标未换向");
        checkNear(r.rightMass, 0.3, 1e-3, "未达目标右桶收全部质量");
        checkNear(r.leftMass, 0.0, 1e-9, "未达目标左桶为 0");
        check(r.massErrorAtEnd <= 1e-8, "未达目标结束时收支");
    }

    // ---- 4. 弥散系数上限 0.05 ----
    {
        gsb::Params p;
        p.dispersion = 0.05;
        auto r = gsb::simulate(p);
        check(r.valid && r.switched, "D=0.05 有效并换向");
        check(r.leftMass > 0.0, "D=0.05 左桶有收集");
        check(r.massErrorAtSwitch <= 1e-8 && r.massErrorAtEnd <= 1e-8,
              "D=0.05 质量收支");
        check(r.computeSeconds <= 0.5, "D=0.05 用时 <= 0.5 s",
              r.computeSeconds);
    }

    // ---- 5. 全管示踪：各守恒 ----
    {
        gsb::Params p;
        p.segmentLeft = 0.0;
        p.segmentRight = 1.0;
        p.targetRightMass = 0.5;
        auto r = gsb::simulate(p);
        check(r.valid && r.switched, "全管算例有效");
        checkNear(r.rightMass, 0.5, 1e-9, "全管右桶达到目标");
        checkNear(r.rightMass + r.leftMass + r.pipeMass, 1.0, 1e-9,
                  "全管总质量守恒");
    }

    // ---- 6. 网格收敛（与细网格解对比） ----
    {
        gsb::Params p;
        auto ref = gsb::simulate(p);
        gsb::Params p2 = p;
        p2.cells = 2000;
        auto fine = gsb::simulate(p2);
        checkNear(ref.switchTime, fine.switchTime, 1e-2,
                  "换向时刻网格收敛（600 vs 2000）");
        checkNear(ref.leftMass, fine.leftMass, 2e-3,
                  "左桶收集量网格收敛（600 vs 2000）");
    }

    // ---- 7. 非法输入被拒绝 ----
    {
        gsb::Params p;
        p.dispersion = -0.01;
        auto r = gsb::simulate(p);
        check(!r.valid && !r.error.empty(), "负弥散系数被拒绝");
        p = gsb::Params();
        p.segmentRight = 1.2;
        r = gsb::simulate(p);
        check(!r.valid, "液段超出管长被拒绝");
        p = gsb::Params();
        p.endTime = -1.0;
        r = gsb::simulate(p);
        check(!r.valid, "负结束时刻被拒绝");
    }

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL TESTS PASSED"
                                                     : "SOME TESTS FAILED",
                failures);
    return failures == 0 ? 0 : 1;
}
