#pragma once
#include <Arduino.h>

/**
 * 单页嵌入式后台管理界面（零外部 CDN 依赖，作为后续各课程通用无线调试与 OTA 底座）
 */
const char ADMIN_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-S3 无线后台管理系统</title>
<style>
:root{
  --bg:#0f172a;--card:#1e293b;--border:#334155;--text:#e2e8f0;--muted:#94a3b8;
  --accent:#38bdf8;--accent-hover:#0ea5e9;--ok:#22c55e;--warn:#f59e0b;--err:#ef4444;
  --term:#020617;
}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--text);line-height:1.5;min-height:100vh}
header{background:var(--card);border-bottom:1px solid var(--border);padding:14px 20px;display:flex;flex-wrap:wrap;align-items:center;justify-content:space-between;gap:10px}
.brand{display:flex;align-items:center;gap:10px;font-weight:700;font-size:1.1rem}
.dot{width:10px;height:10px;border-radius:50%;background:var(--ok);box-shadow:0 0 8px var(--ok)}
.dot.offline{background:var(--err);box-shadow:0 0 8px var(--err)}
.meta{font-size:.82rem;color:var(--muted)}
nav{display:flex;gap:8px;padding:12px 20px;background:#162033;border-bottom:1px solid var(--border);overflow-x:auto}
nav button{background:transparent;color:var(--muted);border:1px solid transparent;padding:8px 14px;border-radius:8px;cursor:pointer;font-size:.9rem;white-space:nowrap;transition:.15s}
nav button:hover{color:var(--text);background:rgba(255,255,255,.05)}
nav button.active{color:#0f172a;background:var(--accent);font-weight:600}
main{max-width:980px;margin:18px auto;padding:0 16px 40px}
.panel{display:none}.panel.active{display:block}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(210px,1fr));gap:12px;margin-bottom:16px}
.card{background:var(--card);border:1px solid var(--border);border-radius:12px;padding:16px;margin-bottom:16px}
.stat-label{font-size:.78rem;color:var(--muted);margin-bottom:4px}
.stat-val{font-size:1.2rem;font-weight:700;word-break:break-all}
.card h3{font-size:1rem;margin-bottom:12px;display:flex;align-items:center;justify-content:space-between}
.row{display:flex;flex-wrap:wrap;gap:10px;align-items:center}
input[type=text],input[type=password],select{background:var(--bg);color:var(--text);border:1px solid var(--border);border-radius:8px;padding:9px 12px;font-size:.9rem;outline:none}
input[type=text]:focus,input[type=password]:focus{border-color:var(--accent)}
.btn{background:var(--accent);color:#0f172a;border:none;border-radius:8px;padding:9px 15px;font-weight:600;cursor:pointer;font-size:.88rem;transition:.15s}
.btn:hover{background:var(--accent-hover)}
.btn:disabled{opacity:.5;cursor:not-allowed}
.btn-ghost{background:transparent;color:var(--text);border:1px solid var(--border)}
.btn-ghost:hover{background:rgba(255,255,255,.07)}
.btn-danger{background:var(--err);color:#fff}
.btn-danger:hover{background:#dc2626}
.chip{background:#0f172a;color:var(--accent);border:1px solid var(--border);border-radius:999px;padding:4px 11px;font-size:.8rem;cursor:pointer}
.chip:hover{border-color:var(--accent)}
.term-box{background:var(--term);border:1px solid var(--border);border-radius:10px;padding:12px;height:390px;overflow-y:auto;font-family:Consolas,"Courier New",monospace;font-size:.84rem;line-height:1.45;white-space:pre-wrap;word-break:break-word}
.term-line{margin-bottom:2px}
.term-ts{color:#64748b;margin-right:8px;user-select:none}
.term-input-row{display:flex;gap:8px;margin-top:10px}
.term-input-row input{flex:1;font-family:Consolas,"Courier New",monospace}
.progress-wrap{background:var(--bg);border:1px solid var(--border);border-radius:999px;height:18px;overflow:hidden;margin:12px 0}
.progress-bar{height:100%;width:0%;background:linear-gradient(90deg,#38bdf8,#22c55e);transition:width .15s}
.dropzone{border:2px dashed var(--border);border-radius:12px;padding:26px;text-align:center;cursor:pointer;transition:.15s;margin-bottom:12px}
.dropzone:hover,.dropzone.drag{border-color:var(--accent);background:rgba(56,189,248,.06)}
.wifi-list{margin-top:12px;display:flex;flex-direction:column;gap:6px;max-height:240px;overflow-y:auto}
.wifi-item{display:flex;justify-content:space-between;align-items:center;padding:8px 12px;background:var(--bg);border:1px solid var(--border);border-radius:8px;cursor:pointer}
.wifi-item:hover{border-color:var(--accent)}
.badge{font-size:.75rem;padding:2px 8px;border-radius:999px;background:#334155;color:var(--text)}
.msg{margin-top:10px;font-size:.88rem;color:var(--muted)}
.msg.ok{color:var(--ok)}.msg.err{color:var(--err)}.msg.warn{color:var(--warn)}
</style>
</head>
<body>
<header>
  <div class="brand"><span id="connDot" class="dot"></span>ESP32-S3 无线后台管理系统</div>
  <div class="meta" id="headerMeta">正在连接设备...</div>
</header>

<nav>
  <button class="active" data-tab="dash">系统总览</button>
  <button data-tab="console">无线串口调试</button>
  <button data-tab="ota">OTA 无线升级</button>
  <button data-tab="wifi">Wi-Fi 配置</button>
</nav>

<main>
  <!-- 1. 系统总览 -->
  <section id="tab-dash" class="panel active">
    <div class="grid">
      <div class="card"><div class="stat-label">芯片与主频</div><div class="stat-val" id="sChip">--</div></div>
      <div class="card"><div class="stat-label">运行时间 / 温度</div><div class="stat-val" id="sUptime">--</div></div>
      <div class="card"><div class="stat-label">空闲 RAM</div><div class="stat-val" id="sRam">--</div></div>
      <div class="card"><div class="stat-label">空闲 PSRAM</div><div class="stat-val" id="sPsram">--</div></div>
      <div class="card"><div class="stat-label">AP 热点地址</div><div class="stat-val" id="sApIp">--</div></div>
      <div class="card"><div class="stat-label">局域网 STA 地址</div><div class="stat-val" id="sStaIp">--</div></div>
    </div>

    <div class="card">
      <h3>板载 RGB 彩灯控制（GPIO48 · Core 1 队列驱动）</h3>
      <div class="row">
        <label>颜色：<input type="color" id="ledColor" value="#00ff80" style="width:46px;height:34px;border:none;background:none;cursor:pointer;vertical-align:middle"></label>
        <label>亮度：<input type="range" id="ledBri" min="0" max="255" value="40" style="vertical-align:middle"> <span id="ledBriVal">40</span></label>
        <button class="btn" onclick="applyLed()">自定义灯光</button>
        <button class="btn btn-ghost" onclick="sendCmd('next')">切换动画模式</button>
        <button class="btn btn-ghost" onclick="sendCmd('p')">暂停/恢复</button>
        <button class="btn btn-ghost" onclick="turnOffLed()">关灯</button>
      </div>
      <div id="ledMsg" class="msg"></div>
    </div>

    <div class="card">
      <h3>当前课程固件与电源管理</h3>
      <div class="msg" id="fwInfo" style="margin:0 0 12px">固件版本：--</div>
      <div class="row">
        <button class="btn btn-ghost" onclick="refreshStatus()">刷新状态</button>
        <button class="btn btn-danger" onclick="rebootDevice()">重启 ESP32</button>
      </div>
    </div>
  </section>

  <!-- 2. 无线串口调试 -->
  <section id="tab-console" class="panel">
    <div class="card">
      <h3>
        <span>无线串口控制台（双核线程安全 · 与 USB 串口双向同步）</span>
        <span class="row" style="gap:6px">
          <label style="font-size:.82rem;color:var(--muted);cursor:pointer">
            <input type="checkbox" id="autoScroll" checked> 自动滚屏
          </label>
          <button class="btn btn-ghost" style="padding:5px 10px;font-size:.8rem" onclick="clearConsole()">清屏</button>
        </span>
      </h3>
      <div class="row" style="margin-bottom:10px;gap:6px">
        <span style="font-size:.8rem;color:var(--muted)">快捷指令：</span>
        <button class="chip" onclick="sendCmd('help')">help</button>
        <button class="chip" onclick="sendCmd('psram')">psram (2MB校验)</button>
        <button class="chip" onclick="sendCmd('next')">next (切灯效)</button>
        <button class="chip" onclick="sendCmd('p')">p (暂停/恢复)</button>
        <button class="chip" onclick="sendCmd('hb')">hb (开关监控日志)</button>
        <button class="chip" onclick="sendCmd('info')">info</button>
        <button class="chip" onclick="sendCmd('wifi')">wifi</button>
        <button class="chip" onclick="sendCmd('off')">off</button>
        <button class="chip" onclick="sendCmd('reboot')">reboot</button>
      </div>
      <div id="termBox" class="term-box"></div>
      <div class="term-input-row">
        <input type="text" id="cmdInput" placeholder="输入指令按回车发送（支持上下键翻看历史指令）..." autocomplete="off">
        <button class="btn" onclick="sendInputCmd()">发送</button>
      </div>
    </div>
  </section>

  <!-- 3. OTA 无线升级 -->
  <section id="tab-ota" class="panel">
    <div class="card">
      <h3>固件无线升级（Web OTA）</h3>
      <p style="font-size:.86rem;color:var(--muted);margin-bottom:12px">
        选择 PlatformIO 编译生成的 <code>.pio/build/esp32-s3-n16r8/firmware.bin</code> 文件，上传完成后开发板会自动校验并重启生效。
      </p>
      <div id="dropzone" class="dropzone" onclick="document.getElementById('otaFile').click()">
        <div id="dropText">点击选择或拖拽 <b>firmware.bin</b> 到此处</div>
        <input type="file" id="otaFile" accept=".bin" style="display:none">
      </div>
      <div class="row">
        <button id="otaBtn" class="btn" onclick="startOta()" disabled>开始无线升级</button>
        <span id="otaFileMeta" class="meta"></span>
      </div>
      <div class="progress-wrap"><div id="otaBar" class="progress-bar"></div></div>
      <div id="otaMsg" class="msg">等待选择固件文件...</div>
    </div>
  </section>

  <!-- 4. Wi-Fi 配置 -->
  <section id="tab-wifi" class="panel">
    <div class="card">
      <h3>连接 2.4GHz 路由 Wi-Fi（STA 模式，支持断电记忆）</h3>
      <p style="font-size:.84rem;color:var(--muted);margin-bottom:12px">
        ESP32-S3 仅支持 2.4GHz Wi-Fi。配置成功后，手机/电脑连同一路由即可通过局域网 IP 或 <b>http://esp32.local/admin</b> 访问；同时板载热点 <b>ESP32-S3-Admin</b> 始终保留防失联。
      </p>
      <div class="row" style="margin-bottom:10px">
        <input type="text" id="wifiSsid" placeholder="Wi-Fi 名称 (SSID)" style="flex:1;min-width:180px">
        <input type="password" id="wifiPass" placeholder="Wi-Fi 密码（开放网络可留空）" style="flex:1;min-width:180px">
      </div>
      <div class="row">
        <button class="btn" onclick="saveWifi()">保存并连接</button>
        <button class="btn btn-ghost" onclick="scanWifi()">扫描周围 Wi-Fi</button>
        <button class="btn btn-danger" onclick="forgetWifi()">清除已保存 Wi-Fi</button>
      </div>
      <div id="wifiMsg" class="msg"></div>
      <div id="wifiList" class="wifi-list"></div>
    </div>
  </section>
</main>

<script>
let lastSeq = 0;
let cmdHistory = [];
let histIdx = -1;
let selectedFile = null;
let pollingPaused = false;

document.querySelectorAll('nav button').forEach(btn => {
  btn.onclick = () => {
    document.querySelectorAll('nav button').forEach(b => b.classList.remove('active'));
    document.querySelectorAll('.panel').forEach(p => p.classList.remove('active'));
    btn.classList.add('active');
    document.getElementById('tab-' + btn.dataset.tab).classList.add('active');
  };
});

const briSlider = document.getElementById('ledBri');
briSlider.oninput = () => document.getElementById('ledBriVal').textContent = briSlider.value;

function setOnline(ok, text) {
  document.getElementById('connDot').className = ok ? 'dot' : 'dot offline';
  if (text) document.getElementById('headerMeta').textContent = text;
}

function fmtBytes(b) {
  return b >= 1048576 ? (b / 1048576).toFixed(2) + ' MB' : (b / 1024).toFixed(1) + ' KB';
}

function fmtUptime(sec) {
  const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60), s = sec % 60;
  return (h > 0 ? h + 'h ' : '') + m + 'm ' + s + 's';
}

async function refreshStatus() {
  if (pollingPaused) return;
  try {
    const r = await fetch('/api/status', {cache: 'no-store'});
    if (!r.ok) throw new Error(r.status);
    const d = await r.json();
    setOnline(true, `在线 · ${d.staConnected ? 'STA ' + d.staIp : 'AP ' + d.apIp} · http://${d.mdns}.local`);
    document.getElementById('sChip').textContent = `${d.chip} @ ${d.cpuMhz}MHz`;
    document.getElementById('sUptime').textContent = `${fmtUptime(d.uptime)} / ${d.tempC.toFixed(1)}°C`;
    document.getElementById('sRam').textContent = fmtBytes(d.freeHeap);
    document.getElementById('sPsram').textContent = fmtBytes(d.freePsram);
    document.getElementById('sApIp').textContent = `${d.apSsid} (${d.apIp})`;
    document.getElementById('sStaIp').textContent = d.staConnected
      ? `${d.staSsid} (${d.staIp}, ${d.rssi}dBm)`
      : (d.staStatus || '未连接');
    document.getElementById('fwInfo').textContent = `固件版本：${d.fwVersion} | 编译时间：${d.buildTime} | Flash：${fmtBytes(d.flashSize)}`;
  } catch (e) {
    setOnline(false, '与设备断开连接，正在自动重连...');
  }
}

async function pollLogs() {
  if (pollingPaused) return;
  try {
    const r = await fetch('/api/logs?since=' + lastSeq, {cache: 'no-store'});
    if (!r.ok) return;
    const d = await r.json();
    if (d.seq < lastSeq) lastSeq = 0;
    if (d.lines && d.lines.length > 0) {
      const box = document.getElementById('termBox');
      const frag = document.createDocumentFragment();
      for (const item of d.lines) {
        const div = document.createElement('div');
        div.className = 'term-line';
        const ts = document.createElement('span');
        ts.className = 'term-ts';
        ts.textContent = '[' + (item.t / 1000).toFixed(2) + 's]';
        const txt = document.createElement('span');
        txt.textContent = item.m;
        div.appendChild(ts);
        div.appendChild(txt);
        frag.appendChild(div);
      }
      box.appendChild(frag);
      if (document.getElementById('autoScroll').checked) {
        box.scrollTop = box.scrollHeight;
      }
    }
    lastSeq = d.seq;
  } catch (e) {}
}

async function sendCmd(cmd) {
  if (!cmd || !cmd.trim()) return;
  const body = new URLSearchParams({cmd: cmd.trim()});
  try {
    await fetch('/api/console/send', {method: 'POST', body});
    pollLogs();
  } catch (e) {}
}

function sendInputCmd() {
  const inp = document.getElementById('cmdInput');
  const val = inp.value.trim();
  if (!val) return;
  cmdHistory.push(val);
  histIdx = cmdHistory.length;
  inp.value = '';
  sendCmd(val);
}

document.getElementById('cmdInput').addEventListener('keydown', e => {
  if (e.key === 'Enter') { sendInputCmd(); }
  else if (e.key === 'ArrowUp') {
    if (histIdx > 0) { histIdx--; e.target.value = cmdHistory[histIdx]; }
    e.preventDefault();
  } else if (e.key === 'ArrowDown') {
    if (histIdx < cmdHistory.length - 1) { histIdx++; e.target.value = cmdHistory[histIdx]; }
    else { histIdx = cmdHistory.length; e.target.value = ''; }
    e.preventDefault();
  }
});

async function clearConsole() {
  document.getElementById('termBox').innerHTML = '';
  await fetch('/api/console/clear', {method: 'POST'});
}

async function applyLed() {
  const hex = document.getElementById('ledColor').value;
  const r = parseInt(hex.slice(1, 3), 16);
  const g = parseInt(hex.slice(3, 5), 16);
  const b = parseInt(hex.slice(5, 7), 16);
  const bri = document.getElementById('ledBri').value;
  const res = await fetch('/api/led', {method: 'POST', body: new URLSearchParams({r, g, b, bri})});
  const msg = document.getElementById('ledMsg');
  msg.className = res.ok ? 'msg ok' : 'msg err';
  msg.textContent = res.ok ? `已通过队列设置 RGB=(${r}, ${g}, ${b}), 亮度=${bri}` : '设置失败';
}

async function turnOffLed() {
  const res = await fetch('/api/led', {method: 'POST', body: new URLSearchParams({off: '1'})});
  const msg = document.getElementById('ledMsg');
  msg.className = res.ok ? 'msg ok' : 'msg err';
  msg.textContent = res.ok ? '已关闭板载 RGB 彩灯' : '操作失败';
}

async function rebootDevice() {
  if (!confirm('确认重启 ESP32-S3 吗？')) return;
  await fetch('/api/reboot', {method: 'POST'});
  setOnline(false, '设备正在重启，约 3 秒后自动重连...');
}

const otaInput = document.getElementById('otaFile');
const dropzone = document.getElementById('dropzone');
function selectOtaFile(f) {
  if (!f) return;
  selectedFile = f;
  document.getElementById('dropText').innerHTML = `已选择：<b>${f.name}</b>`;
  document.getElementById('otaFileMeta').textContent = `${fmtBytes(f.size)} (${f.size} 字节)`;
  document.getElementById('otaBtn').disabled = false;
  document.getElementById('otaBar').style.width = '0%';
  const m = document.getElementById('otaMsg');
  m.className = 'msg';
  m.textContent = '已就绪，点击「开始无线升级」上传固件。';
}
otaInput.onchange = () => selectOtaFile(otaInput.files[0]);
dropzone.ondragover = e => { e.preventDefault(); dropzone.classList.add('drag'); };
dropzone.ondragleave = () => dropzone.classList.remove('drag');
dropzone.ondrop = e => {
  e.preventDefault();
  dropzone.classList.remove('drag');
  if (e.dataTransfer.files.length) selectOtaFile(e.dataTransfer.files[0]);
};

function startOta() {
  if (!selectedFile) return;
  const btn = document.getElementById('otaBtn');
  const bar = document.getElementById('otaBar');
  const msg = document.getElementById('otaMsg');
  btn.disabled = true;
  pollingPaused = true;
  msg.className = 'msg warn';
  msg.textContent = '正在上传并写入 Flash，请勿断电...';

  const fd = new FormData();
  fd.append('firmware', selectedFile, selectedFile.name);
  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/ota', true);
  xhr.upload.onprogress = e => {
    if (e.lengthComputable) {
      const pct = Math.round((e.loaded / e.total) * 100);
      bar.style.width = pct + '%';
      msg.textContent = `正在上传固件：${pct}% (${fmtBytes(e.loaded)} / ${fmtBytes(e.total)})`;
    }
  };
  xhr.onload = () => {
    if (xhr.status === 200) {
      bar.style.width = '100%';
      msg.className = 'msg ok';
      msg.textContent = '固件校验成功！ESP32 正在重启，约 5 秒后将自动刷新页面...';
      setTimeout(() => { pollingPaused = false; location.reload(); }, 5500);
    } else {
      pollingPaused = false;
      btn.disabled = false;
      msg.className = 'msg err';
      msg.textContent = '升级失败：' + (xhr.responseText || ('HTTP ' + xhr.status));
    }
  };
  xhr.onerror = () => {
    pollingPaused = false;
    btn.disabled = false;
    msg.className = 'msg err';
    msg.textContent = '网络中断或上传失败，请检查 Wi-Fi 连接后重试。';
  };
  xhr.send(fd);
}

async function scanWifi() {
  const msg = document.getElementById('wifiMsg');
  const list = document.getElementById('wifiList');
  msg.className = 'msg';
  msg.textContent = '正在扫描周围 2.4GHz Wi-Fi（约需 2~3 秒）...';
  list.innerHTML = '';
  try {
    const r = await fetch('/api/wifi/scan', {cache: 'no-store'});
    const arr = await r.json();
    msg.className = 'msg ok';
    msg.textContent = `扫描完成，共发现 ${arr.length} 个热点（点击可自动填入 SSID）：`;
    arr.forEach(ap => {
      const div = document.createElement('div');
      div.className = 'wifi-item';
      div.innerHTML = `<span><b>${ap.ssid}</b></span><span class="badge">${ap.rssi} dBm · ${ap.enc ? '加密' : '开放'}</span>`;
      div.onclick = () => {
        document.getElementById('wifiSsid').value = ap.ssid;
        document.getElementById('wifiPass').focus();
      };
      list.appendChild(div);
    });
  } catch (e) {
    msg.className = 'msg err';
    msg.textContent = '扫描失败，请重试。';
  }
}

async function saveWifi() {
  const ssid = document.getElementById('wifiSsid').value.trim();
  const pass = document.getElementById('wifiPass').value;
  const msg = document.getElementById('wifiMsg');
  if (!ssid) { msg.className = 'msg err'; msg.textContent = '请输入 Wi-Fi 名称 (SSID)'; return; }
  msg.className = 'msg warn';
  msg.textContent = '已保存配置，正在尝试连接路由...';
  const r = await fetch('/api/wifi/save', {method: 'POST', body: new URLSearchParams({ssid, pass})});
  const t = await r.text();
  msg.className = r.ok ? 'msg ok' : 'msg err';
  msg.textContent = t;
  setTimeout(refreshStatus, 3500);
}

async function forgetWifi() {
  if (!confirm('确认清除已保存的路由 Wi-Fi 配置吗？（板载热点仍保留）')) return;
  const r = await fetch('/api/wifi/forget', {method: 'POST'});
  const msg = document.getElementById('wifiMsg');
  msg.className = r.ok ? 'msg ok' : 'msg err';
  msg.textContent = await r.text();
  setTimeout(refreshStatus, 1000);
}

refreshStatus();
pollLogs();
setInterval(refreshStatus, 3000);
setInterval(pollLogs, 400);
</script>
</body>
</html>
)rawliteral";
