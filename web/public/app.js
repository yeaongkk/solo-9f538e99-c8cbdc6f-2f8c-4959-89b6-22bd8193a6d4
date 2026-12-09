// 前端交互：提交参数到 /api/solve，展示结果与收集过程曲线。

const DEFAULTS = {
  segmentLeft: 0.6,
  segmentRight: 0.9,
  dispersion: 0.01,
  targetRightMass: 0.1,
  endTime: 1.1,
  cells: 600,
};

const FIELDS = [
  "segmentLeft", "segmentRight", "dispersion",
  "targetRightMass", "endTime", "cells",
];

const form = document.getElementById("form");
const errorBox = document.getElementById("error");
const resultsCard = document.getElementById("resultsCard");
const chartCard = document.getElementById("chartCard");
const canvas = document.getElementById("chart");
const ctx = canvas.getContext("2d");

function $(id) { return document.getElementById(id); }

function setError(msg) {
  if (!msg) {
    errorBox.hidden = true;
    errorBox.textContent = "";
    return;
  }
  errorBox.hidden = false;
  errorBox.textContent = msg;
}

function fmt(v, digits = 6) {
  if (v === null || v === undefined || !Number.isFinite(v)) return "-";
  if (v !== 0 && Math.abs(v) < 1e-3) {
    return v.toExponential(2);
  }
  return v.toFixed(digits);
}

function resetForm() {
  for (const k of FIELDS) $(k).value = DEFAULTS[k];
  setError(null);
}

document.getElementById("reset").addEventListener("click", resetForm);

form.addEventListener("submit", async (ev) => {
  ev.preventDefault();
  setError(null);

  const payload = {};
  for (const k of FIELDS) {
    const raw = $(k).value.trim();
    const num = Number(raw);
    if (!raw || !Number.isFinite(num)) {
      setError(`参数「${$(k).closest("label").textContent.trim()}」不是有效数字。`);
      return;
    }
    payload[k] = num;
  }
  payload.historySamples = 120;

  const submit = form.querySelector('button[type="submit"]');
  submit.disabled = true;
  submit.textContent = "计算中…";

  try {
    const resp = await fetch("/api/solve", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload),
    });
    const data = await resp.json();
    if (!resp.ok || !data.valid) {
      setError(data.error || `求解失败（HTTP ${resp.status}）。`);
      resultsCard.hidden = true;
      chartCard.hidden = true;
      return;
    }
    render(data);
  } catch (err) {
    setError("无法连接求解服务：" + err.message);
  } finally {
    submit.disabled = false;
    submit.textContent = "计算";
  }
});

function render(r) {
  resultsCard.hidden = false;
  chartCard.hidden = false;

  if (r.switched) {
    $("switchTime").textContent = fmt(r.switchTime, 6);
    $("switchNote").textContent = "";
  } else {
    $("switchTime").textContent = "未换向";
    $("switchNote").textContent = "结束前未达到右桶目标";
  }

  $("rightMass").textContent = fmt(r.rightMass, 6);
  $("leftMass").textContent = fmt(r.leftMass, 6);
  $("pipeMass").textContent = fmt(r.pipeMass, 6);

  $("notSwitched").hidden = r.switched;

  $("initialMass").textContent = `${fmt(r.initialMass, 8)} mg`;
  $("errSwitch").textContent = r.switched
    ? `${fmt(r.massErrorAtSwitch, 8)} mg`
    : "—";
  $("errEnd").textContent = `${fmt(r.massErrorAtEnd, 8)} mg`;
  $("minC").textContent = `${fmt(r.minConcentration, 8)} mg/L`;

  $("metrics").textContent =
    `网格 ${r.cells} 个控制体（Δx = ${fmt(r.cellSize, 5)} m），` +
    `时间步长 ${fmt(r.timeStep, 5)} s，共 ${r.steps} 步；` +
    `求解用时 ${fmt(r.computeSeconds, 4)} s（单线程）。`;

  drawChart(r);
}

function drawChart(r) {
  const dpr = window.devicePixelRatio || 1;
  const cssWidth = canvas.clientWidth || 900;
  const cssHeight = 320;
  canvas.width = Math.round(cssWidth * dpr);
  canvas.height = Math.round(cssHeight * dpr);
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);

  const W = cssWidth;
  const H = cssHeight;
  const pad = { left: 64, right: 20, top: 18, bottom: 40 };
  const plotW = W - pad.left - pad.right;
  const plotH = H - pad.top - pad.bottom;

  ctx.clearRect(0, 0, W, H);
  ctx.fillStyle = "#ffffff";
  ctx.fillRect(0, 0, W, H);

  const hist = r.history || [];
  if (hist.length < 2) {
    ctx.fillStyle = "#5c6b7c";
    ctx.font = "14px system-ui";
    ctx.fillText("无历史数据", pad.left, pad.top + 20);
    return;
  }

  const tMax = r.finalTime || hist[hist.length - 1].t;
  let mMax = 0;
  for (const p of hist) {
    mMax = Math.max(mMax, p.rightMass, p.leftMass);
  }
  mMax = Math.max(mMax, r.rightMass, r.leftMass, 0.01) * 1.12;

  const x = (t) => pad.left + (t / tMax) * plotW;
  const y = (m) => pad.top + plotH - (m / mMax) * plotH;

  // 网格
  ctx.strokeStyle = "#dce3ec";
  ctx.lineWidth = 1;
  ctx.font = "12px system-ui";
  ctx.fillStyle = "#5c6b7c";

  const yTicks = 5;
  for (let i = 0; i <= yTicks; i++) {
    const val = (mMax / yTicks) * i;
    const yy = y(val);
    ctx.beginPath();
    ctx.moveTo(pad.left, yy);
    ctx.lineTo(W - pad.right, yy);
    ctx.stroke();
    ctx.textAlign = "right";
    ctx.fillText(val.toFixed(3), pad.left - 8, yy + 4);
  }

  const xTicks = 6;
  ctx.textAlign = "center";
  for (let i = 0; i <= xTicks; i++) {
    const val = (tMax / xTicks) * i;
    const xx = x(val);
    ctx.beginPath();
    ctx.moveTo(xx, pad.top);
    ctx.lineTo(xx, pad.top + plotH);
    ctx.stroke();
    ctx.fillText(val.toFixed(3), xx, H - pad.bottom + 18);
  }

  // 换向竖线
  if (r.switched) {
    ctx.strokeStyle = "#a8670a";
    ctx.setLineDash([5, 4]);
    ctx.beginPath();
    ctx.moveTo(x(r.switchTime), pad.top);
    ctx.lineTo(x(r.switchTime), pad.top + plotH);
    ctx.stroke();
    ctx.setLineDash([]);
  }

  // 曲线
  const drawSeries = (key, color) => {
    ctx.strokeStyle = color;
    ctx.lineWidth = 2.2;
    ctx.beginPath();
    hist.forEach((p, i) => {
      const xx = x(p.t);
      const yy = y(p[key]);
      if (i === 0) ctx.moveTo(xx, yy);
      else ctx.lineTo(xx, yy);
    });
    ctx.stroke();
  };
  drawSeries("rightMass", "#c94f2e");
  drawSeries("leftMass", "#1f8a5b");

  // 图例
  const legend = [
    ["右桶累计", "#c94f2e"],
    ["左桶累计", "#1f8a5b"],
  ];
  ctx.textAlign = "left";
  ctx.font = "13px system-ui";
  let lx = pad.left;
  for (const [label, color] of legend) {
    ctx.fillStyle = color;
    ctx.fillRect(lx, pad.top + 2, 16, 3);
    ctx.fillStyle = "#1c2430";
    ctx.fillText(label, lx + 22, pad.top + 9);
    lx += ctx.measureText(label).width + 50;
  }

  // 轴标题
  ctx.fillStyle = "#5c6b7c";
  ctx.font = "12px system-ui";
  ctx.textAlign = "left";
  ctx.fillText("mg", 10, pad.top + 4);
  ctx.textAlign = "center";
  ctx.fillText("时间 t (s)", pad.left + plotW / 2, H - 8);
}

resetForm();
