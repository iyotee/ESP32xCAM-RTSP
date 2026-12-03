#pragma once
#include <Arduino.h>

// Single-page control UI served at GET /. No external resources: it must work
// on a camera with no internet access. Talks only to this server's own HTTP
// API (/status, /ptz, /ptz/home, /flashlight, /settings, /mjpeg).
static const char kIndexHtml[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="fr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ESP32xCAM // UPLINK</title>
<style>
  :root {
    --bg: #000;
    --panel: rgb(5, 5, 8);
    --panel-2: rgb(12, 12, 16);
    --line: rgba(8, 145, 178, 0.22);
    --line-hi: rgba(34, 211, 238, 0.45);
    --cy: #22d3ee;
    --cy-dim: #0891b2;
    --tx: #f3f4f6;
    --tx-dim: #67e8f9;
    --ok: #4ade80;
    --warn: #fbbf24;
    --bad: #f87171;
  }
  * { box-sizing: border-box; margin: 0; }
  body {
    font-family: ui-monospace, "Cascadia Mono", "JetBrains Mono", Menlo, monospace;
    background:
      radial-gradient(1200px 500px at 70% -10%, rgba(8, 145, 178, 0.08), transparent 60%),
      var(--bg);
    color: var(--tx);
    min-height: 100vh;
    padding: 0 14px 14px;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }
  /* First screen = top bar + video: it owns the whole viewport, the control
     cards scroll below it. */
  .screen {
    display: flex; flex-direction: column; gap: 12px; flex: none;
    height: 100vh; height: 100dvh; min-height: 480px; padding-top: 14px;
  }
  ::selection { background: rgba(34, 211, 238, 0.3); }

  /* ---------- top bar ---------- */
  .topbar {
    display: flex; align-items: center; justify-content: space-between;
    gap: 12px; flex-wrap: wrap;
    border: 1px solid var(--line);
    background: linear-gradient(180deg, var(--panel-2), var(--panel));
    border-radius: 8px;
    padding: 10px 14px;
  }
  .brand { font-size: 15px; font-weight: 700; letter-spacing: .18em; color: var(--tx); }
  .brand em { font-style: normal; color: var(--cy); }
  .brand small { font-size: 10px; color: var(--cy-dim); letter-spacing: .3em; margin-left: 10px; }
  .badges { display: flex; gap: 8px; flex-wrap: wrap; }
  .badge {
    font-size: 9px; letter-spacing: .12em; text-transform: uppercase;
    padding: 3px 8px; border-radius: 3px;
    border: 1px solid var(--line); color: var(--cy-dim);
    background: rgba(8, 145, 178, 0.08);
    white-space: nowrap;
  }
  .badge b { color: var(--tx-dim); font-weight: 600; }
  .badge.ok { border-color: rgba(74, 222, 128, 0.4); color: var(--ok); background: rgba(74,222,128,0.07); }
  .badge.warn { border-color: rgba(251, 191, 36, 0.4); color: var(--warn); background: rgba(251,191,36,0.07); }
  .badge.bad { border-color: rgba(248, 113, 113, 0.4); color: var(--bad); background: rgba(248,113,113,0.07); }
  .badge.live { animation: pulse 1.6s ease-in-out infinite; }
  @keyframes pulse { 0%,100% { box-shadow: 0 0 0 rgba(34,211,238,0); } 50% { box-shadow: 0 0 12px rgba(34,211,238,0.35); } }

  /* ---------- layout ---------- */
  .layout {
    display: grid;
    grid-template-columns: minmax(0, 1fr) 300px;
    grid-template-rows: minmax(0, 1fr);
    gap: 12px;
    flex: 1 1 auto;
    min-height: 0;
  }
  .layout > .panel { min-height: 0; }
  .side { display: flex; flex-direction: column; gap: 12px; min-height: 0; overflow-y: auto; }
  .side > .panel { flex: none; }  /* never squeeze the PTZ pad */

  .panel {
    background: var(--panel);
    border: 1px solid var(--line);
    border-radius: 8px;
    display: flex; flex-direction: column;
    overflow: hidden;
    box-shadow: 0 4px 30px rgba(0,0,0,0.4);
  }
  .panel-head {
    display: flex; align-items: center; justify-content: space-between;
    padding: 8px 12px;
    border-bottom: 1px solid var(--line);
    font-size: 10px; letter-spacing: .22em; text-transform: uppercase;
    color: var(--cy-dim);
    background: rgba(8, 145, 178, 0.05);
  }
  .panel-head .tag { font-size: 8px; color: var(--cy-dim); opacity: .8; }
  .panel-head select {
    font: inherit; font-size: 9px; letter-spacing: .1em;
    color: var(--cy); background: #000;
    border: 1px solid var(--line); border-radius: 3px;
    padding: 2px 4px; margin-left: 8px; cursor: pointer;
  }
  .panel-body { padding: 12px; display: flex; flex-direction: column; gap: 12px; }

  /* ---------- scrollbars ---------- */
  * { scrollbar-width: thin; scrollbar-color: rgba(34,211,238,.28) transparent; }
  ::-webkit-scrollbar { width: 8px; height: 8px; }
  ::-webkit-scrollbar-track { background: rgba(255,255,255,.02); }
  ::-webkit-scrollbar-thumb {
    background: rgba(34,211,238,.22); border-radius: 4px;
    border: 2px solid transparent; background-clip: padding-box;
  }
  ::-webkit-scrollbar-thumb:hover { background: rgba(34,211,238,.45); background-clip: padding-box; }
  ::-webkit-scrollbar-corner { background: transparent; }

  /* ---------- log console ---------- */
  .log-box {
    background: #03070c;
    border: 1px solid var(--line);
    border-radius: 6px;
    height: 200px; overflow-y: auto;
    padding: 8px 10px;
    font-family: ui-monospace, Consolas, monospace;
    font-size: 10px; line-height: 1.55;
    color: #9fe8c0;
  }
  .log-box .ll { white-space: pre-wrap; word-break: break-word; }
  .log-box .lE { color: #ff7b72; }
  .log-box .lW { color: #fbbf24; }
  .log-box .lI { color: #9fe8c0; }
  .log-box .lD, .log-box .lV { color: #5b7a8c; }
  .log-empty { color: var(--cy-dim); font-style: italic; }
  .mini-btn {
    font-family: inherit; font-size: 8px; letter-spacing: .15em;
    text-transform: uppercase; color: var(--cy-dim);
    background: transparent; border: 1px solid var(--line);
    border-radius: 3px; padding: 3px 8px; cursor: pointer;
  }
  .mini-btn:hover { color: var(--tx); border-color: var(--line-hi); }
  .mini-btn.on { color: #04121a; background: var(--cy); border-color: var(--cy); }

  /* ---------- video ---------- */
  .video-wrap { position: relative; flex: 1 1 auto; min-height: 0; background: #000; overflow: hidden; }
  #video {
    position: absolute; inset: 0;
    width: 100%; height: 100%;
    object-fit: contain;
    display: block;
  }
  .video-wrap::after {
    content: ""; position: absolute; inset: 0; pointer-events: none;
    background: repeating-linear-gradient(0deg, rgba(0,0,0,0.12) 0 1px, transparent 1px 3px);
    mix-blend-mode: overlay;
  }

  /* ---------- PTZ pad ---------- */
  .pad {
    display: grid;
    grid-template-columns: repeat(3, 64px);
    grid-template-rows: repeat(3, 64px);
    gap: 6px;
    justify-content: center;
    user-select: none;
    -webkit-user-select: none;
    touch-action: none;
  }
  .pad-btn {
    font-family: inherit;
    font-size: 20px;
    color: var(--cy);
    background: rgba(8, 145, 178, 0.08);
    border: 1px solid var(--line);
    border-radius: 6px;
    cursor: pointer;
    transition: all .12s;
    display: flex; align-items: center; justify-content: center;
  }
  .pad-btn:hover { border-color: var(--line-hi); background: rgba(34,211,238,0.12); }
  .pad-btn:active, .pad-btn.held {
    background: rgba(34,211,238,0.22);
    border-color: var(--cy);
    box-shadow: 0 0 14px rgba(34,211,238,0.3);
    color: #fff;
  }
  .pad-btn.home { grid-column: 2; grid-row: 2; font-size: 16px; color: var(--tx-dim); }
  .up { grid-column: 2; grid-row: 1; }
  .left { grid-column: 1; grid-row: 2; }
  .right { grid-column: 3; grid-row: 2; }
  .down { grid-column: 2; grid-row: 3; }
  .readout {
    display: flex; justify-content: space-between;
    font-size: 10px; letter-spacing: .15em; color: var(--cy-dim);
    border-top: 1px dashed var(--line);
    padding-top: 10px;
  }
  .readout b { color: var(--tx); font-weight: 600; }

  /* ---------- telemetry ---------- */
  .tel-row {
    display: flex; align-items: center; justify-content: space-between;
    font-size: 10px; letter-spacing: .12em; color: var(--cy-dim);
  }
  .tel-row b { color: var(--tx); font-weight: 600; }
  #bars { display: flex; align-items: flex-end; gap: 3px; height: 16px; }
  #bars i { width: 5px; background: var(--line); border-radius: 1px; transition: all .2s; }
  #bars i:nth-child(1) { height: 25%; }
  #bars i:nth-child(2) { height: 50%; }
  #bars i:nth-child(3) { height: 75%; }
  #bars i:nth-child(4) { height: 100%; }
  #bars i.on { background: var(--ok); box-shadow: 0 0 6px rgba(74,222,128,0.5); }

  /* ---------- bottom controls ---------- */
  .controls { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 12px; }
  @media (max-width: 900px) { .controls { grid-template-columns: 1fr; } }

  .fld { display: block; font-size: 9px; letter-spacing: .18em; text-transform: uppercase;
         color: var(--cy-dim); margin-bottom: 10px; }
  .fld select, .fld input[type=text], .fld input[type=password], .fld input[type=number] {
    width: 100%; margin-top: 5px;
    background: #000;
    color: var(--tx);
    border: 1px solid var(--line);
    border-radius: 4px;
    padding: 7px 9px;
    font-family: inherit; font-size: 11px; letter-spacing: .05em;
    outline: none;
    transition: border-color .15s;
  }
  .fld select:focus, .fld input:focus { border-color: var(--line-hi); }
  .fld input[type=checkbox] { accent-color: var(--cy); margin-right: 7px; }
  .fld output { color: var(--tx); font-size: 11px; }
  input[type=range] {
    width: 100%; height: 22px; margin-top: 6px;
    accent-color: var(--cy); cursor: pointer;
  }

  .btn {
    font-family: inherit;
    font-size: 10px; letter-spacing: .2em; text-transform: uppercase;
    padding: 9px 14px;
    color: var(--cy);
    background: rgba(34,211,238,0.07);
    border: 1px solid rgba(34,211,238,0.4);
    border-radius: 4px;
    cursor: pointer;
    transition: all .15s;
  }
  .btn:hover { background: rgba(34,211,238,0.16); box-shadow: 0 0 12px rgba(34,211,238,0.2); }
  .btn.ghost {
    color: var(--cy-dim);
    background: transparent;
    border-color: var(--line);
  }
  .btn.ghost:hover { border-color: var(--line-hi); color: var(--tx-dim); box-shadow: none; }
  .btn.on { color: #04121a; background: var(--cy); border-color: var(--cy); font-weight: 700; }
  .btn-row { display: flex; gap: 8px; margin-top: 4px; }
  .btn-row .btn { flex: 1; }

  #status {
    font-size: 9px; letter-spacing: .15em; text-transform: uppercase;
    color: var(--cy-dim); min-height: 12px;
    text-align: center;
  }
  #status.err { color: var(--bad); }

  /* ---------- modal ---------- */
  .modal {
    position: fixed; inset: 0; z-index: 50;
    display: none; align-items: center; justify-content: center;
    background: rgba(0,0,0,0.78);
    backdrop-filter: blur(3px);
    padding: 16px;
  }
  .modal.open { display: flex; }
  .modal-card {
    width: 100%; max-width: 430px; max-height: 86vh;
    display: flex; flex-direction: column;
    background: var(--panel-2);
    border: 1px solid var(--line-hi);
    border-radius: 10px;
    box-shadow: 0 0 44px rgba(34,211,238,0.18);
    overflow: hidden;
  }
  .modal-card > .panel-body {
    flex: 1 1 auto; min-height: 0; overflow-y: auto;
  }
  .modal-x {
    margin-left: auto;
    font-family: inherit; font-size: 14px; line-height: 1;
    color: var(--cy-dim); background: transparent;
    border: 1px solid var(--line); border-radius: 4px;
    padding: 4px 10px; cursor: pointer;
  }
  .modal-x:hover { color: var(--tx); border-color: var(--line-hi); }
  .modal-cam {
    width: 100%; aspect-ratio: 4 / 3; background: #000;
    border-bottom: 1px solid var(--line);
    position: relative; overflow: hidden;
  }
  .modal-cam img {
    position: absolute; inset: 0; width: 100%; height: 100%;
    object-fit: contain; display: block;
  }
  .modal-cam .cam-tag {
    position: absolute; top: 6px; left: 8px; z-index: 2;
    font-size: 8px; letter-spacing: .2em; color: var(--cy);
    background: rgba(0,0,0,.6); padding: 2px 6px; border-radius: 3px;
    border: 1px solid var(--line);
  }

  @media (max-width: 900px) {
    .screen { height: auto; min-height: 0; }
    .layout { grid-template-columns: 1fr; grid-template-rows: auto; }
    .video-wrap { flex: none; aspect-ratio: 4 / 3; }
    .side { overflow: visible; }
    .pad { grid-template-columns: repeat(3, 56px); grid-template-rows: repeat(3, 56px); }
  }
</style>
</head>
<body>

<div class="screen">
<header class="topbar">
  <div class="brand">ESP32xCAM<em>//</em>UPLINK<small id="cam-id">CAM</small></div>
  <div class="badges">
    <span class="badge" id="b-cam">CAM <b>--</b></span>
    <span class="badge" id="b-wifi">WIFI <b>--</b></span>
    <span class="badge" id="b-rtsp">RTSP <b>--</b></span>
    <span class="badge" id="b-up">UP <b>--</b></span>
  </div>
</header>

<main class="layout">
  <section class="panel">
    <div class="panel-head">Video Feed <span class="tag" id="stream-tag">MJPEG /STATUS</span>
      <select id="rot" title="Rotation affichage (CSS, sans coût firmware)">
        <option value="0">0°</option><option value="90">90°</option>
        <option value="180">180°</option><option value="270">270°</option>
      </select>
    </div>
    <div class="video-wrap"><img id="video" src="/mjpeg" alt="camera stream"></div>
  </section>

  <aside class="side">
    <section class="panel">
      <div class="panel-head">PTZ Control <span class="tag">HOLD TO MOVE</span></div>
      <div class="panel-body">
        <div class="pad">
          <button class="pad-btn up"    data-vx="0"  data-vy="-1" aria-label="haut">&#9650;</button>
          <button class="pad-btn left"  data-vx="-1" data-vy="0"  aria-label="gauche">&#9664;</button>
          <button class="pad-btn home"  id="pad-home" aria-label="recentre">&#8962;</button>
          <button class="pad-btn right" data-vx="1"  data-vy="0"  aria-label="droite">&#9654;</button>
          <button class="pad-btn down"  data-vx="0"  data-vy="1"  aria-label="bas">&#9660;</button>
        </div>
        <div class="readout">
          <span>PAN <b id="pan-deg">--</b>&deg;</span>
          <span>TILT <b id="tilt-deg">--</b>&deg;</span>
        </div>
      </div>
    </section>

    <section class="panel">
      <div class="panel-head">Telemetry <span class="tag">LIVE</span></div>
      <div class="panel-body">
        <div class="tel-row"><span>CAPTURE FPS</span><b id="t-fps">--</b></div>
        <div class="tel-row"><span>R&Eacute;SOLUTION</span><b id="t-res">--</b></div>
        <div class="tel-row"><span>SIGNAL</span>
          <span style="display:flex;align-items:center;gap:8px"><span id="bars"><i></i><i></i><i></i><i></i></span><b id="rssi">-- dBm</b></span>
        </div>
        <div class="tel-row"><span>RTSP CLIENTS</span><b id="t-rtsp">--</b></div>
        <div class="tel-row"><span>FRAMES CAPTURED</span><b id="t-frames">--</b></div>
        <div class="tel-row"><span>LAST FRAME</span><b id="t-size">--</b></div>
        <div class="tel-row"><span>FREE HEAP</span><b id="t-heap">--</b></div>
      </div>
    </section>
  </aside>
</main>
</div>

<section class="controls">
  <div class="panel">
    <div class="panel-head">Image <span class="tag">PERSIST NVS</span></div>
    <div class="panel-body">
      <label class="fld">R&eacute;solution
        <select id="res"></select>
      </label>
      <label class="fld">Qualit&eacute; JPEG <output id="q-val">--</output></label>
      <input type="range" id="quality" min="2" max="63" value="10">
      <label class="fld">Port RTSP
        <input type="number" id="rtspport" min="1" max="65535">
      </label>
      <label class="fld">Suffixe URL RTSP
        <input type="text" id="rtsppath" maxlength="48" placeholder="live/ch00_0" autocomplete="off">
      </label>
      <div class="fld" style="margin-bottom:0">STREAM URL<br>
        <span id="stream-url" style="color:var(--tx);font-size:10px;word-break:break-all">--</span>
      </div>
      <div class="fld" style="margin:6px 0 0">Flip / Miroir
        <label style="font-size:11px;color:var(--tx-dim)"><input type="checkbox" id="vflip"> Vertical</label>
        <label style="font-size:11px;color:var(--tx-dim);margin-left:10px"><input type="checkbox" id="hflip"> Horizontal</label>
      </div>
      <div class="btn-row"><button class="btn" id="btn-img">Appliquer</button></div>
      <button class="btn ghost" id="btn-sensor-open" style="width:100%;margin-top:8px">Capteur&hellip;</button>
    </div>
  </div>

  <div class="panel">
    <div class="panel-head">S&eacute;curit&eacute; <span class="tag">HTTP BASIC</span></div>
    <div class="panel-body">
      <label class="fld"><input type="checkbox" id="auth-http"> Protéger la page web / API (Basic)</label>
      <div style="font-size:9px;color:var(--cy-dim);letter-spacing:.08em;margin:-4px 0 4px">
        Le flux RTSP est servi sans authentification.
      </div>
      <form style="display:contents" onsubmit="return false">
        <label class="fld">Utilisateur
          <input type="text" id="user" maxlength="24" autocomplete="off">
        </label>
        <label class="fld">Mot de passe
          <input type="password" id="pass" maxlength="48" autocomplete="new-password">
        </label>
      </form>
      <div class="btn-row"><button class="btn" id="btn-sec">Appliquer</button></div>
    </div>
  </div>

  <div class="panel">
    <div class="panel-head">Contr&ocirc;les <span class="tag">PERIPH&Eacute;RICS</span></div>
    <div class="panel-body">
      <label class="fld">GPIO PAN servo <input type="number" id="panpin" min="-1" max="48"></label>
      <label class="fld">GPIO TILT servo <input type="number" id="tiltpin" min="-1" max="48"></label>
      <div class="btn-row"><button class="btn" id="btn-ctrl">Appliquer GPIO</button></div>
      <div class="btn-row">
        <button class="btn ghost" id="btn-flash">Lampe : OFF</button>
        <button class="btn ghost" id="btn-snap">Snapshot</button>
      </div>
      <div class="btn-row">
        <button class="btn ghost" id="btn-reboot">Red&eacute;marrer</button>
        <button class="btn ghost" id="btn-factory">Reset usine</button>
      </div>
      <div class="btn-row">
        <button class="btn ghost" id="btn-export">Export JSON</button>
        <button class="btn ghost" id="btn-import">Import JSON</button>
        <input type="file" id="import-file" accept=".json" style="display:none">
      </div>
    </div>
  </div>

  <div class="panel">
    <div class="panel-head">Snapshots <span class="tag">SPIFFS</span></div>
    <div class="panel-body">
      <div class="btn-row">
        <button class="btn" id="btn-save">Sauver /snap.jpg</button>
        <button class="btn ghost" id="btn-files">Rafra&icirc;chir</button>
      </div>
      <div id="file-list" style="font-size:10px;color:var(--tx);max-height:160px;overflow:auto;margin-top:6px"></div>
    </div>
  </div>

  <div class="panel">
    <div class="panel-head">Logs <span class="tag">LIVE</span>
      <span style="display:flex;gap:6px">
        <button class="mini-btn" id="btn-logpause">Pause</button>
        <button class="mini-btn" id="btn-logclr">Effacer</button>
      </span>
    </div>
    <div class="panel-body">
      <div class="log-box" id="log-box"><div id="log-lines"></div></div>
      <div class="btn-row">
        <button class="btn ghost" id="btn-logview">Console plein &eacute;cran</button>
      </div>
    </div>
  </div>
</section>

<div class="modal" id="sensor-modal">
  <div class="modal-card">
    <div class="modal-cam">
      <span class="cam-tag">LIVE PREVIEW</span>
      <img id="sensor-cam" alt="">
    </div>
    <div class="panel-head">Capteur <span class="tag">LIVE / NVS</span>
      <button class="modal-x" id="sensor-close" aria-label="fermer">&#10005;</button>
    </div>
    <div class="panel-body">
      <label class="fld">Effet
        <select id="effect">
          <option value="0">Normal</option><option value="1">N&amp;B</option>
          <option value="2">N&eacute;gatif</option><option value="3">S&eacute;pia</option>
          <option value="4">Bleu-ish</option><option value="5">Vert-ish</option>
          <option value="6">Rouge-ish</option>
        </select>
      </label>
      <label class="fld">Luminosit&eacute; <output id="o-bri">--</output></label>
      <input type="range" id="bri" min="-2" max="2" value="0">
      <label class="fld">Contraste <output id="o-con">--</output></label>
      <input type="range" id="con" min="-2" max="2" value="0">
      <label class="fld">Saturation <output id="o-sat">--</output></label>
      <input type="range" id="sat" min="-2" max="2" value="0">
      <label class="fld">Nett&eacute; <output id="o-shr">--</output></label>
      <input type="range" id="shr" min="-2" max="2" value="0">
      <label class="fld">Exposition (ms) <output id="o-expo">--</output></label>
      <input type="range" id="expo" min="0" max="1200" value="0">
      <label class="fld">Gain AGC <output id="o-gain">--</output></label>
      <input type="range" id="gain" min="0" max="255" value="0">
      <label class="fld">Comp. EV <output id="o-ael">--</output></label>
      <input type="range" id="ael" min="-2" max="2" value="0">
      <div style="font-size:9px;color:var(--cy-dim);letter-spacing:.08em;margin:-4px 0 4px">
        Exposition/Gain manuels ⇒ AEC/AGC se d&eacute;cochent automatiquement.
      </div>
      <label class="fld"><input type="checkbox" id="awb"> Balance blancs auto (AWB)</label>
      <label class="fld"><input type="checkbox" id="awbg"> Gain AWB manuel</label>
      <label class="fld"><input type="checkbox" id="aec" checked> Exposition auto (AEC)</label>
      <label class="fld"><input type="checkbox" id="agc" checked> Gain auto (AGC)</label>
      <div class="btn-row">
        <button class="btn" id="btn-sensor">Appliquer</button>
        <button class="btn ghost" id="btn-sensor-reset">D&eacute;fauts</button>
      </div>
    </div>
  </div>
</div>

<div id="status"></div>

<script>
(function () {
  'use strict';
  var $ = function (id) { return document.getElementById(id); };
  var resSel = $('res'), quality = $('quality'), qVal = $('q-val'),
      authHttpCb = $('auth-http'),
      userIn = $('user'), passIn = $('pass'),
      portIn = $('rtspport'), pathIn = $('rtsppath'),
      panIn = $('panpin'), tiltIn = $('tiltpin'),
      vflipCb = $('vflip'), hflipCb = $('hflip'),
      effectSel = $('effect'),
      briIn = $('bri'), conIn = $('con'), satIn = $('sat'), shrIn = $('shr'),
      expoIn = $('expo'), gainIn = $('gain'), aelIn = $('ael'),
      awbCb = $('awb'), awbGainCb = $('awbg'), aecCb = $('aec'), agcCb = $('agc'),
      statusEl = $('status');

  function api(path) {
    return fetch(path, {cache: 'no-store'}).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return r.json();
    });
  }
  function say(msg, err) {
    statusEl.textContent = msg || '';
    statusEl.className = err ? 'err' : '';
  }

  /* ---------- PTZ : pad directionnel, appui long = mouvement continu ---------- */
  var held = {};          // "vx,vy" -> true
  var curPan = 90, curTilt = 90;
  var SPEED = 0.8;

  function sendVel() {
    var vx = 0, vy = 0;
    for (var k in held) {
      var p = k.split(',');
      vx += Number(p[0]); vy += Number(p[1]);
    }
    // clamp diagonal to unit length
    var m = Math.max(Math.abs(vx), Math.abs(vy));
    if (m > 1) { vx /= m; vy /= m; }
    api('/ptz?panvel=' + (vx * SPEED).toFixed(2) + '&tiltvel=' + (vy * SPEED).toFixed(2))
      .catch(function () {});
  }
  function releaseAll() {
    held = {};
    document.querySelectorAll('.pad-btn.held').forEach(function (b) {
      b.classList.remove('held');
    });
    api('/ptz?panvel=0&tiltvel=0').catch(function () {});
  }
  document.querySelectorAll('.pad-btn[data-vx]').forEach(function (btn) {
    var key = btn.dataset.vx + ',' + btn.dataset.vy;
    function down(e) {
      e.preventDefault();
      held[key] = true;
      btn.classList.add('held');
      sendVel();
    }
    function up() {
      if (!held[key]) return;
      delete held[key];
      btn.classList.remove('held');
      sendVel();
    }
    btn.addEventListener('pointerdown', down);
    btn.addEventListener('pointerup', up);
    btn.addEventListener('pointerleave', up);
    btn.addEventListener('pointercancel', up);
    btn.addEventListener('contextmenu', function (e) { e.preventDefault(); });
  });
  window.addEventListener('blur', releaseAll);
  // Re-send the velocity while a direction is held: one lost UDP-free HTTP
  // request must not leave the servo running forever.
  setInterval(function () {
    var any = false;
    for (var k in held) { any = true; break; }
    if (any) sendVel();
  }, 400);
  $('pad-home').addEventListener('click', function () {
    releaseAll();
    api('/ptz/home').then(function (s) {
      if (typeof s.pan === 'number') { curPan = s.pan; $('pan-deg').textContent = s.pan; }
      if (typeof s.tilt === 'number') { curTilt = s.tilt; $('tilt-deg').textContent = s.tilt; }
    }).catch(function () {});
  });

  /* ---------- Rotation d'affichage (CSS uniquement, flux inchangé) ---------- */
  var rotSel = $('rot'), videoEl = $('video');
  function applyRot() {
    var r = parseInt(rotSel.value, 10) || 0;
    var wrap = videoEl.parentElement;
    videoEl.style.width = ''; videoEl.style.height = '';
    videoEl.style.left = ''; videoEl.style.top = '';
    videoEl.style.right = ''; videoEl.style.bottom = '';
    if (r === 90 || r === 270) {
      // Swap the element box so the rotated frame is not clipped.
      var cw = wrap.clientWidth, ch = wrap.clientHeight;
      videoEl.style.width = ch + 'px';
      videoEl.style.height = cw + 'px';
      videoEl.style.left = ((cw - ch) / 2) + 'px';
      videoEl.style.top = ((ch - cw) / 2) + 'px';
      videoEl.style.right = 'auto';
      videoEl.style.bottom = 'auto';
    }
    videoEl.style.transform = 'rotate(' + r + 'deg)';
  }
  rotSel.addEventListener('change', applyRot);
  window.addEventListener('resize', applyRot);
  if (window.ResizeObserver) new ResizeObserver(applyRot).observe(videoEl.parentElement);
  applyRot();  // the browser may restore a previous selection

  /* ---------- Flashlight ---------- */
  var flashOn = false;
  $('btn-flash').addEventListener('click', function () {
    api('/flashlight?on=' + (flashOn ? 0 : 1)).then(function (s) {
      flashOn = !!(s && s.on);
      var b = $('btn-flash');
      b.textContent = 'Lampe : ' + (flashOn ? 'ON' : 'OFF');
      b.className = 'btn ghost' + (flashOn ? ' on' : '');
    }).catch(function () { say('flash KO', true); });
  });
  $('btn-snap').addEventListener('click', function () { window.open('/jpg', '_blank'); });
  $('btn-reboot').addEventListener('click', function () {
    if (!confirm('Redémarrer la caméra ?')) return;
    say('redémarrage…');
    api('/settings?reboot=1').catch(function () {});
  });
  $('btn-factory').addEventListener('click', function () {
    if (!confirm('Effacer TOUS les réglages et revenir aux valeurs usine ?')) return;
    api('/settings?factory=1').then(function () {
      say('reset usine — rechargement…');
      setTimeout(function () { location.reload(); }, 800);
    }).catch(function () { say('reset refusé', true); });
  });
  $('btn-ctrl').addEventListener('click', function () {
    api('/settings?panpin=' + panIn.value + '&tiltpin=' + tiltIn.value)
      .then(function () { say('GPIO servo appliqués'); })
      .catch(function () { say('GPIO refusé (pin caméra ?)', true); });
  });

  /* ---------- Export / import des réglages ---------- */
  $('btn-export').addEventListener('click', function () {
    fetch('/settings?export', {cache: 'no-store'}).then(function (r) {
      return r.json();
    }).then(function (j) {
      var blob = new Blob([JSON.stringify(j, null, 2)], {type: 'application/json'});
      var a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = 'esp32cam-settings.json';
      a.click();
      URL.revokeObjectURL(a.href);
      say('réglages exportés');
    }).catch(function () { say('export KO', true); });
  });
  $('btn-import').addEventListener('click', function () { $('import-file').click(); });
  $('import-file').addEventListener('change', function (e) {
    var f = e.target.files[0];
    if (!f) return;
    f.text().then(function (txt) {
      return fetch('/settings', {method: 'POST', body: txt,
                                 headers: {'Content-Type': 'application/json'}});
    }).then(function (r) { return r.json(); }).then(function (j) {
      say(j.ok ? 'réglages importés' : 'import refusé', !j.ok);
      setTimeout(function () { location.reload(); }, 900);
    }).catch(function () { say('import KO', true); });
    e.target.value = '';
  });

  /* ---------- Snapshots SPIFFS ---------- */
  function fmtBytes(n) {
    return n > 1048576 ? (n / 1048576).toFixed(1) + ' Mo'
         : n > 1024 ? (n / 1024).toFixed(0) + ' Ko' : n + ' o';
  }
  function loadFiles() {
    api('/files').then(function (files) {
      var el = $('file-list');
      el.innerHTML = '';
      if (!files.length) { el.textContent = 'aucun snapshot'; return; }
      files.forEach(function (f) {
        var d = document.createElement('div');
        d.style.cssText = 'display:flex;justify-content:space-between;gap:8px;padding:2px 0';
        var link = document.createElement('a');
        link.href = '/file?name=' + encodeURIComponent(f.name);
        link.textContent = f.name + ' (' + fmtBytes(f.size) + ')';
        link.style.color = 'var(--tx)';
        var del = document.createElement('button');
        del.className = 'btn ghost';
        del.textContent = '×';
        del.style.padding = '0 8px';
        del.addEventListener('click', function () {
          if (!confirm('Supprimer ' + f.name + ' ?')) return;
          api('/file?name=' + encodeURIComponent(f.name) + '&del=1')
            .then(loadFiles).catch(function () {});
        });
        d.appendChild(link); d.appendChild(del);
        el.appendChild(d);
      });
    }).catch(function () {});
  }
  $('btn-save').addEventListener('click', function () {
    say('capture…');
    fetch('/snap', {cache: 'no-store'}).then(function (r) { return r.json(); }).then(function (j) {
      say(j.saved ? 'snapshot ' + j.saved : 'capture impossible', !j.saved);
      loadFiles();
    }).catch(function () { say('snapshot KO', true); });
  });
  $('btn-files').addEventListener('click', loadFiles);

  /* ---------- Logs : console CLI intégrée, polling incrémental ---------- */
  var logPos = 0, logPaused = false;
  var logLines = $('log-lines'), logBox = $('log-box');
  function logClass(s) {
    if (/\[E\]/.test(s)) return 'lE';
    if (/\[W\]/.test(s)) return 'lW';
    if (/\[I\]/.test(s)) return 'lI';
    if (/\[D\]/.test(s) || /\[V\]/.test(s)) return 'lD';
    return '';
  }
  function scrollLog(force) {
    var nearBottom = logBox.scrollHeight - logBox.scrollTop - logBox.clientHeight < 40;
    if (force || nearBottom) logBox.scrollTop = logBox.scrollHeight;
  }
  function pullLogs() {
    if (logPaused || document.hidden) return;
    fetch('/logs?since=' + logPos, {cache: 'no-store'}).then(function (r) {
      return r.text().then(function (t) {
        return {t: t, pos: parseInt(r.headers.get('X-Log-Pos'), 10)};
      });
    }).then(function (j) {
      if (!isNaN(j.pos)) logPos = j.pos;
      if (j.t) {
        var frag = document.createDocumentFragment();
        var any = false;
        j.t.split('\n').forEach(function (s) {
          if (!s) return;
          var d = document.createElement('div');
          d.className = 'll' + (logClass(s) ? ' ' + logClass(s) : '');
          d.textContent = s;
          frag.appendChild(d);
          any = true;
        });
        if (any) {
          logLines.appendChild(frag);
          while (logLines.children.length > 400) logLines.removeChild(logLines.firstChild);
          scrollLog(false);
        }
      }
      if (!logLines.children.length && !logLines.dataset.seeded) {
        logLines.dataset.seeded = '1';
        var e = document.createElement('div');
        e.className = 'log-empty';
        e.textContent = '(aucun log pour le moment)';
        logLines.appendChild(e);
      }
    }).catch(function () {});
  }
  pullLogs();
  setInterval(pullLogs, 2500);
  $('btn-logpause').addEventListener('click', function () {
    logPaused = !logPaused;
    this.classList.toggle('on', logPaused);
    this.textContent = logPaused ? 'Reprendre' : 'Pause';
  });
  $('btn-logclr').addEventListener('click', function () {
    fetch('/logs?clear=1', {cache: 'no-store'}).then(function () {
      logPos = 0;
      logLines.innerHTML = '';
      delete logLines.dataset.seeded;
    }).catch(function () {});
  });
  $('btn-logview').addEventListener('click', function () {
    window.open('/logview', '_blank');
  });

  /* ---------- Modale capteur : mini-flux MJPEG pour prévisualiser ---------- */
  var sensorModal = $('sensor-modal'), sensorCam = $('sensor-cam');
  function openSensor() {
    videoEl.removeAttribute('src');  // one stream at a time: the preview takes over
    sensorCam.src = '/mjpeg';
    sensorModal.classList.add('open');
  }
  function closeSensor() {
    if (!sensorModal.classList.contains('open')) return;
    sensorModal.classList.remove('open');
    sensorCam.removeAttribute('src');  // aborts the MJPEG connection
    videoEl.src = '/mjpeg?t=' + Date.now();
  }
  $('btn-sensor-open').addEventListener('click', openSensor);
  $('sensor-close').addEventListener('click', closeSensor);
  sensorModal.addEventListener('click', function (e) {
    if (e.target === sensorModal) closeSensor();
  });
  document.addEventListener('keydown', function (e) {
    if (e.key === 'Escape') closeSensor();
  });

  /* ---------- Réglages image ---------- */
  quality.addEventListener('input', function () { qVal.textContent = quality.value; });
  $('btn-img').addEventListener('click', function () {
    api('/settings?framesize=' + resSel.value +
        '&quality=' + quality.value +
        '&rtspport=' + portIn.value +
        '&path=' + encodeURIComponent(pathIn.value) +
        '&flip=' + ((vflipCb.checked ? 1 : 0) + (hflipCb.checked ? 2 : 0)))
      .then(function () { say('image appliquée'); })
      .catch(function () { say('réglage refusé', true); });
  });
  function sensorQuery() {
    return '/settings?fx=' + effectSel.value +
        '&bri=' + briIn.value + '&con=' + conIn.value +
        '&sat=' + satIn.value + '&shr=' + shrIn.value +
        '&expo=' + expoIn.value + '&gain=' + gainIn.value +
        '&ael=' + aelIn.value +
        '&awb=' + (awbCb.checked ? 1 : 0) +
        '&awbg=' + (awbGainCb.checked ? 1 : 0) +
        '&aec=' + (aecCb.checked ? 1 : 0) +
        '&agc=' + (agcCb.checked ? 1 : 0);
  }
  function sendSensor(silent) {
    api(sensorQuery()).then(function () {
      if (!silent) say('capteur appliqué');
    }).catch(function () { if (!silent) say('capteur refusé', true); });
  }
  $('btn-sensor').addEventListener('click', function () { sendSensor(false); });
  // Auto-apply: every slider/toggle change is sent after a short debounce so
  // dragging a slider does not flood the device with requests.
  var sensorTimer = null;
  function queueSensor() {
    if (sensorTimer) clearTimeout(sensorTimer);
    sensorTimer = setTimeout(function () { sendSensor(true); }, 350);
  }
  ['effect','bri','con','sat','shr','expo','gain','ael','awb','awbg','aec','agc']
    .forEach(function (id) {
      var el = $(id);
      el.addEventListener('input', function () {
        var o = $('o-' + id);
        if (o) o.textContent = el.value;
        // Manual exposure/gain only take effect with the auto loops off.
        if (id === 'expo' && aecCb.checked) { aecCb.checked = false; queueSensor(); }
        if (id === 'gain' && agcCb.checked) { agcCb.checked = false; queueSensor(); }
        if (id === 'awbg' && awbGainCb.checked && awbCb.checked) { awbCb.checked = false; }
        queueSensor();
      });
      el.addEventListener('change', queueSensor);
    });
  $('btn-sensor-reset').addEventListener('click', function () {
    api('/settings?imgreset=1').then(function () {
      // Mirror the defaults in the UI without reloading the page.
      effectSel.value = '0';
      [['bri',0],['con',0],['sat',0],['shr',0],['expo',0],['gain',0],['ael',0]]
        .forEach(function (p) {
          $(p[0]).value = p[1];
          $('o-' + p[0]).textContent = p[1];
        });
      awbCb.checked = true; awbGainCb.checked = true;
      aecCb.checked = true; agcCb.checked = true;
      say('capteur réinitialisé');
    }).catch(function () { say('reset refusé', true); });
  });

  /* ---------- Sécurité ---------- */
  $('btn-sec').addEventListener('click', function () {
    // pass is only sent when filled: an empty field keeps the stored password
    // instead of silently wiping it.
    var q = '/settings?authhttp=' + (authHttpCb.checked ? 1 : 0) +
            '&user=' + encodeURIComponent(userIn.value);
    if (passIn.value !== '') q += '&pass=' + encodeURIComponent(passIn.value);
    api(q).then(function () {
      passIn.value = '';
      say('sécurité enregistrée');
    }).catch(function () { say('réglage refusé', true); });
  });

  /* ---------- Chargement initial des réglages ---------- */
  api('/settings').then(function (s) {
    if (!resSel.options.length && s.frameSizes) {
      s.frameSizes.forEach(function (f) {
        var o = document.createElement('option');
        o.value = f.v; o.textContent = f.n;
        resSel.appendChild(o);
      });
      if (s.maxFrameSize) {
        for (var i = resSel.options.length - 1; i >= 0; i--) {
          if (parseInt(resSel.options[i].value) > s.maxFrameSize) resSel.remove(i);
        }
      }
    }
    if (typeof s.frameSize === 'number') resSel.value = String(s.frameSize);
    if (typeof s.quality === 'number') { quality.value = s.quality; qVal.textContent = s.quality; }
    if (typeof s.rtspPort === 'number') portIn.value = s.rtspPort;
    if (typeof s.rtspPath === 'string') pathIn.value = s.rtspPath;
    if (typeof s.panPin === 'number') panIn.value = s.panPin;
    if (typeof s.tiltPin === 'number') tiltIn.value = s.tiltPin;
    if (s.ctl) {
      vflipCb.checked = !!s.ctl.flipV; hflipCb.checked = !!s.ctl.flipH;
      effectSel.value = String(s.ctl.effect);
      briIn.value = s.ctl.brightness; conIn.value = s.ctl.contrast;
      satIn.value = s.ctl.saturation; shrIn.value = s.ctl.sharpness;
      expoIn.value = s.ctl.exposure; gainIn.value = s.ctl.gain; aelIn.value = s.ctl.aeLevel;
      awbCb.checked = !!s.ctl.awb; awbGainCb.checked = !!s.ctl.awbGain;
      aecCb.checked = !!s.ctl.aec; agcCb.checked = !!s.ctl.agc;
      [['bri','o-bri'],['con','o-con'],['sat','o-sat'],['shr','o-shr'],
       ['expo','o-expo'],['gain','o-gain'],['ael','o-ael']].forEach(function (p) {
        $(p[1]).textContent = $(p[0]).value;
      });
    }

    if (typeof s.authHttp === 'boolean') authHttpCb.checked = s.authHttp;
    else if (typeof s.auth === 'boolean') authHttpCb.checked = s.auth;
    if (typeof s.user === 'string') userIn.value = s.user;
  }).catch(function () {});

  /* ---------- Poll /status ---------- */
  function fmtUp(sec) {
    var h = Math.floor(sec / 3600), m = Math.floor(sec % 3600 / 60), s = sec % 60;
    return (h < 10 ? '0' : '') + h + ':' + (m < 10 ? '0' : '') + m + ':' + (s < 10 ? '0' : '') + s;
  }
  var lastCap = -1, lastCapT = 0;
  function poll() {
    if (document.hidden) return;
    api('/status').then(function (s) {
      say('');
      if (s.sys && s.sys.host) $('cam-id').textContent = s.sys.host.toUpperCase();
      // fps = delta of the cumulative capture counter between two polls.
      var now = Date.now();
      if (s.frames && typeof s.frames.captured === 'number') {
        if (lastCap >= 0 && now > lastCapT) {
          $('t-fps').textContent =
            ((s.frames.captured - lastCap) * 1000 / (now - lastCapT)).toFixed(1);
        }
        lastCap = s.frames.captured;
        lastCapT = now;
      }
      if (s.image && s.image.w) $('t-res').textContent = s.image.w + 'x' + s.image.h;
      var cam = $('b-cam');
      cam.textContent = 'CAM ';
      cam.className = 'badge ' + (s.camera && s.camera.running ? 'ok live' : 'bad');
      var rb = document.createElement('b'); rb.textContent = s.camera && s.camera.running ? 'LIVE' : 'DOWN';
      cam.appendChild(rb);
      $('b-rtsp').innerHTML = 'RTSP <b>:' + (s.image ? s.image.rtspPort : '--') + '</b>';
      if (s.sys && s.sys.ip && s.image) {
        $('stream-url').textContent = 'rtsp://' + s.sys.ip + ':' + s.image.rtspPort +
          '/' + (s.image.rtspPath || 'live/ch00_0');
      }

      var rssi = s.net && s.net.rssi;
      $('b-wifi').innerHTML = 'WIFI <b>' + (typeof rssi === 'number' ? rssi + ' dBm' : '--') + '</b>';
      var lvl = typeof rssi === 'number'
        ? (rssi >= -50 ? 4 : rssi >= -60 ? 3 : rssi >= -70 ? 2 : rssi >= -80 ? 1 : 0) : 0;
      var bars = $('bars').children;
      for (var i = 0; i < bars.length; i++) bars[i].className = i < lvl ? 'on' : '';
      $('rssi').textContent = typeof rssi === 'number' ? rssi + ' dBm' : '--';

      $('t-rtsp').textContent = s.net ? s.net.rtspSessions : '--';
      $('t-frames').textContent = s.frames ? s.frames.captured : '--';
      $('t-size').textContent = s.frames && s.frames.lastSize ? (s.frames.lastSize / 1024).toFixed(1) + ' KB' : '--';
      $('t-heap').textContent = s.mem ? (s.mem.heap / 1024).toFixed(0) + ' KB' : '--';

      var ub = $('b-up');
      ub.innerHTML = 'UP <b>' + (s.sys ? fmtUp(s.sys.uptimeS) : '--') + '</b>';

      if (s.ptz) {
        curPan = s.ptz.pan; curTilt = s.ptz.tilt;
        $('pan-deg').textContent = s.ptz.pan;
        $('tilt-deg').textContent = s.ptz.tilt;
      }
      if (s.flash) {
        flashOn = !!s.flash.on;
        var b = $('btn-flash');
        b.textContent = 'Lampe : ' + (flashOn ? 'ON' : 'OFF');
        b.className = 'btn ghost' + (flashOn ? ' on' : '');
      }
    }).catch(function () {
      say('camera injoignable', true);
      $('b-cam').className = 'badge bad';
    });
  }
  poll();
  setInterval(poll, 1000);
})();
</script>
</body>
</html>
)rawliteral";
