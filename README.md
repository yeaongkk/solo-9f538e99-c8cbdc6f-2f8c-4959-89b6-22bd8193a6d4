# 往返冲洗示踪台架（GSB tracer bench）

一维对流-弥散求解器 + 网页前端 + C++ HTTP/JSON 服务。用于计算管式台架
「右向冲洗 → 收足目标质量换向 → 左向冲洗」过程中：

- 换向时刻；
- 左桶、右桶各自收集的示踪剂质量；
- 收集结束时管内余量；
- 全过程质量收支误差与浓度非负性。

## 标准算例

液段 0.6～0.9 m、轴向弥散系数 0.01 m²/s、右桶目标 0.1 mg、收集至 1.1 s：

| 指标 | 参考值 | 本实现（600 控制体） | 允许偏差 |
| --- | --- | --- | --- |
| 换向时刻 | 0.1987 s | 0.198708 s | 0.002 s |
| 左桶收集量 | 0.1058 mg | 0.105802 mg | 0.002 mg |

质量收支误差：换向时约 `4.4e-16` mg，结束时约 `7.4e-15` mg，均远低于
`1e-8` mg 上限。单核（-O2）求解耗时约 **0.03 s**，低于 0.5 s 上限。

## 物理模型

1 米长管，每米容积 1 L。初始示踪液段（默认 1 mg/L）位于
`[segmentLeft, segmentRight]`，其余为清水。管内满足

```
∂c/∂t + u ∂c/∂x = D ∂²c/∂x²
```

- 流速 `u`：先向右 `+1 m/s`；右桶累计质量达到目标时立即换向，此后
  `u = -1 m/s`，直到 `endTime`。
- 进水端（当前流向的入口）示踪剂净通量为零；两端出口无弥散通量
  （零 Neumann）。
- 浓度保持非负。

## 数值方法

- **对流**：有限体积 MUSCL/minmod 重构 + SSP-RK2，CFL = 0.4。
- **弥散**：全隐式（向后 Euler）三对角求解，零弥散边界通量，严格守恒。
- **算子分裂**：Strang 分裂（半步弥散 → 整步对流 → 半步弥散）。
- **换向时刻**：在发生跨越的时间步内用二分法精确定位（60 次迭代）。
- **桶内质量**：按「管内质量减少量」核算，收支在浮点意义上严格闭合。

网格收敛（换向时刻 / 左桶收集量）：

| 控制体 | 换向时刻 (s) | 左桶 (mg) |
| --- | --- | --- |
| 300 | 0.198682 | 0.105848 |
| 600 | 0.198708 | 0.105802 |
| 1200 | 0.198714 | 0.105790 |
| 2000 | 0.198715 | 0.105788 |

## 目录结构

```
solver/
  include/gsb_tracer.hpp      # 求解库公共接口（Params / Result / simulate）
  src/gsb_tracer.cpp          # 有限体积 + 隐式弥散实现
  examples/gsb_cli.cpp        # 命令行示例
  tests/gsb_tests.cpp         # 回归测试（标准算例、守恒、边界、收敛）
server/
  gsb_server.cpp              # 静态文件 + POST /api/solve 的 HTTP 服务
web/public/                   # 网页（index.html / app.js / style.css）
CMakeLists.txt                # CMake 构建
Dockerfile / docker-compose.yml
```

## 命令行构建与运行

无需 CMake 也可直接编译：

```bash
g++ -O2 -std=c++17 -I solver/include \
    solver/examples/gsb_cli.cpp solver/src/gsb_tracer.cpp -o gsb_cli

./gsb_cli --left 0.6 --right 0.9 --disp 0.01 --target 0.1 --end 1.1
```

输出：

```
换向时刻      : 0.198708 s
右桶收集量    : 0.100000 mg
左桶收集量    : 0.105802 mg
管内余量      : 0.094198 mg
初始总质量    : 0.300000 mg
换向时收支误差: 4.441e-16 mg
结束时收支误差: 7.383e-15 mg
最小浓度      : 7.350e-137 mg/L
网格/步数/用时: 600 / 1651 / 0.0303 s
```

用 CMake：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## 在自家程序中调用求解库

```cpp
#include "gsb_tracer.hpp"

gsb::Params p;
p.segmentLeft = 0.6;       // m
p.segmentRight = 0.9;      // m
p.dispersion = 0.01;       // m²/s
p.targetRightMass = 0.1;   // mg
p.endTime = 1.1;           // s

gsb::Result r = gsb::simulate(p);
if (r.valid) {
    // r.switched  是否换向
    // r.switchTime 换向时刻（s）
    // r.rightMass / r.leftMass / r.pipeMass（mg）
    // r.massErrorAtSwitch / r.massErrorAtEnd（mg）
}
```

构建库：

```bash
g++ -O2 -std=c++17 -c solver/src/gsb_tracer.cpp -I solver/include
# 得到 gsb_tracer.o，链接到你的程序即可（仅依赖 C++17 标准库）
```

线程安全：`simulate()` 无全局状态，可在多个线程中并行调用不同参数。

## 网页（Docker Compose）

```bash
docker compose up --build
```

服务启动后打开 <http://localhost:8080/>。

页面可填写：

- 液段左/右端位置（m）；
- 轴向弥散系数（0～0.05 m²/s）；
- 右桶目标质量（mg）；
- 收集结束时刻（s）；
- 数值分辨率（控制体数，100～2000）。

显示换向时刻、右桶/左桶收集量、管内余量、质量收支误差、最小浓度，
以及右桶/左桶累计收集曲线；未到目标时标注「未换向」。

`docker-compose.yml` 用 `cpus: "1.0"` 将容器限制为单核，验证对应
时间预算。

## HTTP API

`POST /api/solve`，请求体为 JSON：

```json
{
  "segmentLeft": 0.6,
  "segmentRight": 0.9,
  "dispersion": 0.01,
  "targetRightMass": 0.1,
  "endTime": 1.1,
  "cells": 600,
  "historySamples": 120
}
```

字段均可选，缺省用库默认值。返回字段见 `solver/include/gsb_tracer.hpp`
中的 `Result`（JSON 采用同名键）。非法输入返回 `"valid": false` 与中文
`"error"`。

`GET /api/health` 返回 `{"ok":true,...}`。

## 测试

```bash
g++ -O2 -std=c++17 -I solver/include \
    solver/tests/gsb_tests.cpp solver/src/gsb_tracer.cpp -o gsb_tests
./gsb_tests
```

测试涵盖：标准算例容差、零弥散平流解析解、未达目标、弥散上限、
全管守恒、网格收敛、非法输入拒绝，共 30 项。

## 已知边界

- 求解器假定流速大小恒定（默认 1 m/s，可在 `Params::velocity` 调整），
  换向立即完成，无加速段。
- 数值分辨率越高越精确，但耗时按约 `N²` 增长（步数 ∝ N）；600 个控制体
  已足以满足本台架的全部指标，2000 个控制体为允许上限（约 0.32 s）。
- 网页前端已用 DOM 桩在 Node 中做逻辑核验；本仓库 CI 环境无法安装
  无头浏览器，未做像素级截图测试。
