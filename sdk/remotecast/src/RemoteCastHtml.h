#pragma once

#include <pgmspace.h>

namespace cardputer_os {

static const char kRemoteCastHtml[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ADV CONSOLE // LIVE CAST</title>
<style>
:root{--peak:#FFCF66;--main:#FFB000;--mid:#C77A19;--dim:#79450C;--grid:#382005;--off:#080604;--blk:#000}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;background:var(--off);color:var(--main);font:13px/1.4 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;display:flex;flex-direction:column;align-items:center;justify-content:center;padding:12px}
.wrap{width:100%;max-width:960px;border:1px solid var(--mid);background:var(--blk)}
.hdr{background:var(--main);color:var(--blk);padding:6px 12px;display:flex;justify-content:space-between;align-items:center;font-weight:700}
.stage{padding:10px;display:flex;justify-content:center;background:#040302}
canvas{width:100%;max-width:920px;aspect-ratio:4/3;image-rendering:pixelated;image-rendering:crisp-edges;border:1px solid var(--mid);outline:none;cursor:pointer;background:#000}
canvas:focus{border-color:var(--peak);box-shadow:0 0 0 1px var(--peak)}
.bar{padding:8px 10px;border-top:1px solid var(--mid);display:flex;flex-wrap:wrap;gap:6px;align-items:center;justify-content:space-between;background:var(--off)}
.keys{display:flex;flex-wrap:wrap;gap:6px}
.typebar{padding:8px 10px;border-top:1px solid var(--grid);display:flex;gap:6px;align-items:center;background:#060402}
input[type=text]{flex:1;min-width:140px;background:var(--blk);color:var(--peak);border:1px solid var(--mid);padding:6px 8px;font:inherit;outline:none}
input[type=text]:focus{border-color:var(--peak)}
button{background:var(--off);color:var(--main);border:1px solid var(--mid);padding:5px 9px;font:inherit;font-weight:700;cursor:pointer}
button:hover,button.active{background:var(--main);color:var(--blk);border-color:var(--peak)}
.hint{color:var(--mid);font-size:12px}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <span>ADV CONSOLE // EXTERNAL SCREEN CAST (320x240)</span>
    <span id="stat">CONNECTING...</span>
  </div>
  <div class="stage">
    <canvas id="screen" width="320" height="240" tabindex="0"></canvas>
  </div>
  <div class="bar">
    <div class="keys">
      <button type="button" id="ctrlBtn">CTRL</button>
      <button type="button" data-a="8">ESC</button>
      <button type="button" data-a="9">TAB</button>
      <button type="button" data-a="4">&lt;</button>
      <button type="button" data-a="2">^</button>
      <button type="button" data-a="3">v</button>
      <button type="button" data-a="5">&gt;</button>
      <button type="button" data-a="6">ENTER</button>
      <button type="button" data-a="7">BACK</button>
      <button type="button" data-a="1" data-c="120">X:FULL</button>
      <button type="button" data-a="1" data-c="113">Q:EXIT</button>
    </div>
    <span class="hint">CLICK SCREEN + TYPE OR PASTE</span>
  </div>
  <div class="typebar">
    <input id="typein" type="text" autocomplete="off" autocorrect="off" autocapitalize="off" spellcheck="false" placeholder="Type or paste text/command here (Enter sends + Enter)...">
    <button type="button" id="sendBtn">SEND</button>
    <button type="button" id="sendEntBtn">SEND+ENT</button>
  </div>
</div>
<script>
(function(){
  var canvas = document.getElementById('screen');
  var ctx = canvas.getContext('2d');
  var stat = document.getElementById('stat');
  var typein = document.getElementById('typein');
  var ctrlBtn = document.getElementById('ctrlBtn');
  var img = ctx.createImageData(320, 240);
  var lutR = new Uint8Array(256);
  var lutG = new Uint8Array(256);
  var lutB = new Uint8Array(256);
  for (var c = 0; c < 256; c++) {
    lutR[c] = Math.round(((c >> 5) & 7) * 255 / 7);
    lutG[c] = Math.round(((c >> 2) & 7) * 255 / 7);
    lutB[c] = Math.round((c & 3) * 255 / 3);
  }

  var ws = null;
  var frames = 0;
  var lastFpsAt = performance.now();
  var ctrlLatched = false;
  var textQueue = [];
  var textTimer = null;

  function setCtrlLatch(on) {
    ctrlLatched = !!on;
    ctrlBtn.className = ctrlLatched ? 'active' : '';
  }

  function decodeRle(buf) {
    var src = new Uint8Array(buf);
    var dst = img.data;
    var si = 0, pi = 0, total = 320 * 240;
    while (si < src.length && pi < total) {
      var hdr = src[si++];
      if (hdr & 0x80) {
        var run = (hdr & 0x7F) + 1;
        var v = src[si++];
        var r = lutR[v], g = lutG[v], b = lutB[v];
        while (run-- > 0 && pi < total) {
          var o = pi * 4;
          dst[o] = r; dst[o+1] = g; dst[o+2] = b; dst[o+3] = 255;
          pi++;
        }
      } else {
        var lit = hdr + 1;
        while (lit-- > 0 && si < src.length && pi < total) {
          var v2 = src[si++];
          var o2 = pi * 4;
          dst[o2] = lutR[v2]; dst[o2+1] = lutG[v2]; dst[o2+2] = lutB[v2]; dst[o2+3] = 255;
          pi++;
        }
      }
    }
    ctx.putImageData(img, 0, 0);
    frames++;
    var now = performance.now();
    if (now - lastFpsAt >= 1000) {
      stat.textContent = 'LIVE (' + frames + ' FPS)';
      frames = 0;
      lastFpsAt = now;
    }
  }

  function sendKey(action, ch, mods) {
    if (!ws || ws.readyState !== 1) return;
    ws.send('K:' + action + ':' + (ch || 0) + ':' + (mods || 0));
  }

  function pumpQueue() {
    if (textQueue.length === 0) {
      clearInterval(textTimer);
      textTimer = null;
      return;
    }
    var item = textQueue.shift();
    sendKey(item[0], item[1], item[2]);
  }

  function queueText(str, withEnter) {
    if (str) {
      for (var i = 0; i < str.length; i++) {
        var code = str.charCodeAt(i);
        if (code === 10) textQueue.push([6, 0, 0]);
        else if (code === 9) textQueue.push([9, 0, 0]);
        else if (code >= 32 && code <= 126) textQueue.push([1, code, 0]);
      }
    }
    if (withEnter) textQueue.push([6, 0, 0]);
    if (!textTimer && textQueue.length > 0) {
      pumpQueue();
      if (textQueue.length > 0) textTimer = setInterval(pumpQueue, 15);
    }
  }

  function connect() {
    stat.textContent = 'CONNECTING...';
    ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws');
    ws.binaryType = 'arraybuffer';
    ws.onopen = function(){ stat.textContent = 'LIVE'; canvas.focus(); };
    ws.onclose = function(){ stat.textContent = 'DISCONNECTED'; setTimeout(connect, 1500); };
    ws.onerror = function(){ try { ws.close(); } catch(e){} };
    ws.onmessage = function(ev){
      if (ev.data instanceof ArrayBuffer) decodeRle(ev.data);
    };
  }

  window.addEventListener('keydown', function(e){
    if (document.activeElement === typein) {
      if (e.key === 'Enter') {
        e.preventDefault();
        queueText(typein.value, true);
        typein.value = '';
      } else if (e.key === 'Escape') {
        typein.blur();
        canvas.focus();
      }
      return;
    }
    if (e.metaKey || e.altKey) return;
    if (e.ctrlKey && (e.key === 'v' || e.key === 'V')) return;
    var mods = ((e.ctrlKey || ctrlLatched) ? 1 : 0) | (e.shiftKey ? 2 : 0);
    var action = 0, ch = 0;
    if (e.key === 'ArrowUp') action = 2;
    else if (e.key === 'ArrowDown') action = 3;
    else if (e.key === 'ArrowLeft') action = 4;
    else if (e.key === 'ArrowRight') action = 5;
    else if (e.key === 'Enter') action = 6;
    else if (e.key === 'Backspace') action = 7;
    else if (e.key === 'Escape') action = 8;
    else if (e.key === 'Tab') action = 9;
    else if (e.key.length === 1) {
      var code = e.key.charCodeAt(0);
      if (code >= 32 && code <= 126) { action = 1; ch = code; }
    }
    if (action) {
      e.preventDefault();
      sendKey(action, ch, mods);
      if (ctrlLatched) setCtrlLatch(false);
    }
  });

  window.addEventListener('paste', function(e){
    if (document.activeElement === typein) return;
    var txt = (e.clipboardData || window.clipboardData).getData('text');
    if (txt) {
      e.preventDefault();
      queueText(txt, false);
    }
  });

  ctrlBtn.addEventListener('click', function(){
    setCtrlLatch(!ctrlLatched);
    canvas.focus();
  });

  document.querySelectorAll('button[data-a]').forEach(function(btn){
    btn.addEventListener('click', function(){
      var mods = ctrlLatched ? 1 : 0;
      sendKey(parseInt(btn.getAttribute('data-a'), 10),
              parseInt(btn.getAttribute('data-c') || '0', 10), mods);
      if (ctrlLatched) setCtrlLatch(false);
      canvas.focus();
    });
  });

  document.getElementById('sendBtn').addEventListener('click', function(){
    queueText(typein.value, false);
    typein.value = '';
    typein.focus();
  });
  document.getElementById('sendEntBtn').addEventListener('click', function(){
    queueText(typein.value, true);
    typein.value = '';
    typein.focus();
  });

  canvas.addEventListener('click', function(){ canvas.focus(); });
  connect();
})();
</script>
</body>
</html>)HTML";

}  // namespace cardputer_os
