#pragma once

#include <pgmspace.h>

namespace cardputer_os {

static const char kFileServerUnlockHtml[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ADV CONSOLE // FILE SERVER</title>
<style>
:root{--peak:#FFCF66;--main:#FFB000;--mid:#C77A19;--dim:#79450C;--grid:#382005;--off:#080604;--blk:#000}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;background:var(--off);color:var(--main);font:14px/1.45 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;display:flex;align-items:center;justify-content:center;padding:16px}
.box{width:100%;max-width:420px;border:1px solid var(--mid);background:var(--off)}
.bar{background:var(--main);color:var(--blk);padding:8px 12px;font-weight:700;letter-spacing:.04em}
.body{padding:16px}
p{margin:0 0 12px;color:var(--mid)}
label{display:block;margin-bottom:6px;color:var(--main);font-weight:700}
input{width:100%;padding:10px;background:var(--blk);color:var(--peak);border:1px solid var(--mid);font:inherit;font-size:18px;letter-spacing:.18em}
input:focus{outline:1px solid var(--peak);border-color:var(--peak)}
button{margin-top:12px;width:100%;padding:10px;background:var(--main);color:var(--blk);border:1px solid var(--peak);font:inherit;font-weight:700;cursor:pointer}
button:hover{background:var(--peak)}
.err{margin-top:10px;color:var(--peak);border:1px solid var(--mid);padding:8px;display:none}
</style>
</head>
<body>
<div class="box">
  <div class="bar">ADV CONSOLE // FILE SERVER</div>
  <div class="body">
    <p>ENTER THE 8-DIGIT ACCESS CODE SHOWN ON THE EXTERNAL DISPLAY.</p>
    <form method="POST" action="/unlock">
      <label for="code">ACCESS CODE</label>
      <input id="code" name="code" type="text" inputmode="numeric" autocomplete="one-time-code" maxlength="16" autofocus required>
      <button type="submit">[ UNLOCK SESSION ]</button>
    </form>
    <div id="err" class="err"></div>
  </div>
</div>
<script>
if (location.search.indexOf('err=1') !== -1) {
  var e = document.getElementById('err');
  e.textContent = '[ERR] INVALID ACCESS CODE';
  e.style.display = 'block';
}
</script>
</body>
</html>)HTML";

static const char kFileServerIndexHtml[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ADV CONSOLE // FILE SERVER</title>
<style>
:root{--peak:#FFCF66;--main:#FFB000;--mid:#C77A19;--dim:#79450C;--grid:#382005;--off:#080604;--blk:#000}
*{box-sizing:border-box}
body{margin:0;background:var(--off);color:var(--main);font:13px/1.45 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;padding:12px}
.wrap{max-width:920px;margin:0 auto;border:1px solid var(--mid)}
.hdr{background:var(--main);color:var(--blk);padding:8px 12px;display:flex;flex-wrap:wrap;justify-content:space-between;gap:8px;font-weight:700}
.sub{padding:8px 12px;border-bottom:1px solid var(--mid);display:flex;flex-wrap:wrap;justify-content:space-between;gap:8px;color:var(--mid);background:#0c0905}
.crumbs{display:flex;flex-wrap:wrap;align-items:center;gap:4px;color:var(--main)}
.crumbs a{color:var(--peak);text-decoration:none;border:1px solid var(--grid);padding:2px 6px}
.crumbs a:hover{background:var(--main);color:var(--blk)}
.panel{padding:10px 12px;border-bottom:1px solid var(--mid);display:flex;flex-wrap:wrap;gap:8px;align-items:center}
.drop{flex:1 1 280px;border:1px dashed var(--mid);padding:10px 12px;display:flex;flex-wrap:wrap;gap:8px;align-items:center;justify-content:space-between}
.drop.over{border-color:var(--peak);background:#160f06}
.mkdir{display:flex;gap:6px;flex:1 1 240px}
input[type=text],input[type=file]{background:var(--blk);color:var(--peak);border:1px solid var(--mid);padding:6px 8px;font:inherit;min-width:0}
input[type=text]{flex:1}
button,.btn{background:var(--off);color:var(--main);border:1px solid var(--mid);padding:6px 10px;font:inherit;font-weight:700;cursor:pointer;text-decoration:none;display:inline-block}
button:hover,.btn:hover{background:var(--main);color:var(--blk);border-color:var(--peak)}
button.pri{background:var(--main);color:var(--blk);border-color:var(--peak)}
button.pri:hover{background:var(--peak)}
.prog{display:none;padding:8px 12px;border-bottom:1px solid var(--mid);background:#120c05}
.bar-bg{height:12px;border:1px solid var(--mid);background:var(--blk);margin-top:6px}
.bar-fg{height:100%;width:0;background:var(--main)}
.status{padding:7px 12px;border-bottom:1px solid var(--grid);color:var(--peak);min-height:30px}
.confirm{display:none;padding:10px 12px;border-bottom:1px solid var(--peak);background:#1a1004;gap:10px;align-items:center;justify-content:space-between;flex-wrap:wrap}
table{width:100%;border-collapse:collapse}
th,td{text-align:left;padding:7px 12px;border-bottom:1px solid var(--grid)}
th{color:var(--mid);font-weight:700;border-bottom:1px solid var(--mid)}
tr:hover td{background:#120d06}
.tag{display:inline-block;padding:1px 5px;border:1px solid var(--mid);color:var(--mid);font-size:11px}
.tag.dir{border-color:var(--peak);color:var(--peak)}
.name{color:var(--main);text-decoration:none;word-break:break-all}
.name:hover{color:var(--peak);text-decoration:underline}
.sz{text-align:right;white-space:nowrap;color:var(--mid)}
.act{text-align:right;white-space:nowrap}
.act .btn,.act button{padding:3px 7px;font-size:12px;margin-left:4px}
.empty{padding:20px 12px;color:var(--mid);text-align:center}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <span>ADV CONSOLE // SD FILE SERVER</span>
    <span id="cap">SD: --</span>
  </div>
  <div class="sub">
    <div class="crumbs" id="crumbs"></div>
    <div>
      <button type="button" id="btnUp">UP</button>
      <button type="button" id="btnRefresh">REFRESH</button>
      <button type="button" id="btnLock" style="display:none">LOCK</button>
    </div>
  </div>
  <div class="panel">
    <div class="drop" id="dropZone">
      <input type="file" id="fileInput" multiple>
      <button type="button" class="pri" id="btnUpload">UPLOAD</button>
    </div>
    <form class="mkdir" id="mkdirForm">
      <input type="text" id="dirName" placeholder="NEW FOLDER NAME" maxlength="64" required>
      <button type="submit">+ FOLDER</button>
    </form>
  </div>
  <div class="prog" id="progBox">
    <div style="display:flex;justify-content:space-between;align-items:center;gap:8px">
      <span id="progText">UPLOADING...</span>
      <button type="button" id="btnAbort">ABORT</button>
    </div>
    <div class="bar-bg"><div class="bar-fg" id="progBar"></div></div>
  </div>
  <div class="confirm" id="confirmBox">
    <span id="confirmText"></span>
    <div>
      <button type="button" id="btnConfirmCancel">[ CANCEL ]</button>
      <button type="button" class="pri" id="btnConfirmDelete">[ CONFIRM DELETE ]</button>
    </div>
  </div>
  <div class="status" id="statusBar">[OK] READY</div>
  <table>
    <thead>
      <tr>
        <th style="width:68px">TYPE</th>
        <th>NAME</th>
        <th class="sz" style="width:100px">SIZE</th>
        <th class="act" style="width:150px">ACTIONS</th>
      </tr>
    </thead>
    <tbody id="rows"></tbody>
  </table>
</div>
<script>
(function(){
  var currentPath = '/';
  var activeXhr = null;
  var pendingDelete = null;

  var elCrumbs = document.getElementById('crumbs');
  var elCap = document.getElementById('cap');
  var elRows = document.getElementById('rows');
  var elStatus = document.getElementById('statusBar');
  var elProg = document.getElementById('progBox');
  var elProgText = document.getElementById('progText');
  var elProgBar = document.getElementById('progBar');
  var elConfirm = document.getElementById('confirmBox');
  var elConfirmText = document.getElementById('confirmText');
  var elFile = document.getElementById('fileInput');
  var elDrop = document.getElementById('dropZone');
  var elLock = document.getElementById('btnLock');

  function setStatus(msg) { elStatus.textContent = msg; }

  function fmtSize(n) {
    if (n < 1024) return n + ' B';
    var u = ['KB','MB','GB'];
    var v = n / 1024, i = 0;
    while (v >= 1024 && i < u.length - 1) { v /= 1024; i++; }
    return v.toFixed(1) + ' ' + u[i];
  }

  function joinPath(dir, name) {
    return dir === '/' ? '/' + name : dir + '/' + name;
  }

  function renderCrumbs(path) {
    elCrumbs.innerHTML = '';
    var rootLink = document.createElement('a');
    rootLink.href = '#';
    rootLink.textContent = '/';
    rootLink.onclick = function(e){ e.preventDefault(); loadDir('/'); };
    elCrumbs.appendChild(rootLink);
    var parts = path.split('/').filter(Boolean);
    var acc = '';
    parts.forEach(function(p){
      acc += '/' + p;
      var target = acc;
      var sep = document.createElement('span');
      sep.textContent = '>';
      elCrumbs.appendChild(sep);
      var a = document.createElement('a');
      a.href = '#';
      a.textContent = p;
      a.onclick = function(e){ e.preventDefault(); loadDir(target); };
      elCrumbs.appendChild(a);
    });
  }

  function askDelete(entryPath, isDir) {
    pendingDelete = entryPath;
    elConfirmText.textContent = (isDir ? '[!] DELETE FOLDER AND CONTENTS: ' : '[!] DELETE FILE: ') + entryPath;
    elConfirm.style.display = 'flex';
  }

  function clearConfirm() {
    pendingDelete = null;
    elConfirm.style.display = 'none';
  }

  function loadDir(path) {
    clearConfirm();
    setStatus('[--] LOADING ' + path + ' ...');
    fetch('/api/list?path=' + encodeURIComponent(path))
      .then(function(r){
        if (r.status === 401) { location.reload(); throw new Error('Unauthorized'); }
        return r.json();
      })
      .then(function(data){
        if (!data.ok) { setStatus('[ERR] ' + (data.error || 'LIST FAILED')); return; }
        currentPath = data.path || '/';
        renderCrumbs(currentPath);
        if (data.authRequired) elLock.style.display = 'inline-block';
        if (data.totalBytes > 0) {
          elCap.textContent = 'SD: ' + fmtSize(data.usedBytes) + ' / ' + fmtSize(data.totalBytes);
        } else {
          elCap.textContent = 'SD: MOUNTED';
        }
        elRows.innerHTML = '';
        if (!data.entries || data.entries.length === 0) {
          var tr = document.createElement('tr');
          var td = document.createElement('td');
          td.colSpan = 4;
          td.className = 'empty';
          td.textContent = '[--] DIRECTORY IS EMPTY';
          tr.appendChild(td);
          elRows.appendChild(tr);
        } else {
          data.entries.forEach(function(item){
            var tr = document.createElement('tr');
            var tdType = document.createElement('td');
            var tag = document.createElement('span');
            tag.className = 'tag' + (item.isDir ? ' dir' : '');
            tag.textContent = item.isDir ? 'DIR' : 'FILE';
            tdType.appendChild(tag);

            var tdName = document.createElement('td');
            var link = document.createElement('a');
            var itemPath = joinPath(currentPath, item.name);
            link.className = 'name';
            link.textContent = item.name;
            if (item.isDir) {
              link.href = '#';
              link.onclick = function(e){ e.preventDefault(); loadDir(itemPath); };
            } else {
              link.href = '/api/download?path=' + encodeURIComponent(itemPath);
              link.setAttribute('download', item.name);
            }
            tdName.appendChild(link);

            var tdSz = document.createElement('td');
            tdSz.className = 'sz';
            tdSz.textContent = item.isDir ? '--' : fmtSize(item.size);

            var tdAct = document.createElement('td');
            tdAct.className = 'act';
            if (!item.isDir) {
              var dl = document.createElement('a');
              dl.className = 'btn';
              dl.href = '/api/download?path=' + encodeURIComponent(itemPath);
              dl.setAttribute('download', item.name);
              dl.textContent = 'GET';
              tdAct.appendChild(dl);
            } else {
              var op = document.createElement('button');
              op.type = 'button';
              op.textContent = 'OPEN';
              op.onclick = function(){ loadDir(itemPath); };
              tdAct.appendChild(op);
            }
            var del = document.createElement('button');
            del.type = 'button';
            del.textContent = 'DEL';
            del.onclick = function(){ askDelete(itemPath, item.isDir); };
            tdAct.appendChild(del);

            tr.appendChild(tdType);
            tr.appendChild(tdName);
            tr.appendChild(tdSz);
            tr.appendChild(tdAct);
            elRows.appendChild(tr);
          });
        }
        setStatus('[OK] ' + currentPath + (data.truncated ? ' (TRUNCATED)' : ''));
      })
      .catch(function(err){
        setStatus('[ERR] ' + err.message);
      });
  }

  function uploadFiles(fileList) {
    if (!fileList || fileList.length === 0) return;
    var files = Array.prototype.slice.call(fileList);
    var idx = 0;

    function next() {
      if (idx >= files.length) {
        elProg.style.display = 'none';
        elFile.value = '';
        loadDir(currentPath);
        return;
      }
      var f = files[idx++];
      var xhr = new XMLHttpRequest();
      activeXhr = xhr;
      elProg.style.display = 'block';
      elProgBar.style.width = '0%';
      elProgText.textContent = 'UPLOADING ' + f.name + ' (' + idx + '/' + files.length + ')';

      xhr.upload.onprogress = function(ev){
        if (ev.lengthComputable && ev.total > 0) {
          var pct = Math.round((ev.loaded / ev.total) * 100);
          elProgBar.style.width = pct + '%';
          elProgText.textContent = 'UPLOADING ' + f.name + ' ' + pct + '% (' + fmtSize(ev.loaded) + '/' + fmtSize(ev.total) + ')';
        }
      };
      xhr.onload = function(){
        activeXhr = null;
        if (xhr.status >= 200 && xhr.status < 300) {
          setStatus('[OK] UPLOADED ' + f.name);
          next();
        } else {
          elProg.style.display = 'none';
          setStatus('[ERR] UPLOAD FAILED (' + xhr.status + ')');
        }
      };
      xhr.onerror = function(){
        activeXhr = null;
        elProg.style.display = 'none';
        setStatus('[ERR] UPLOAD CONNECTION ERROR');
      };
      xhr.onabort = function(){
        activeXhr = null;
        elProg.style.display = 'none';
        setStatus('[!] UPLOAD ABORTED');
      };
      xhr.open('POST', '/api/upload?path=' + encodeURIComponent(currentPath) +
                          '&filename=' + encodeURIComponent(f.name));
      xhr.setRequestHeader('Content-Type', 'application/octet-stream');
      xhr.send(f);
    }
    next();
  }

  document.getElementById('btnUp').onclick = function(){
    if (currentPath === '/') return;
    var parts = currentPath.split('/').filter(Boolean);
    parts.pop();
    loadDir(parts.length ? '/' + parts.join('/') : '/');
  };
  document.getElementById('btnRefresh').onclick = function(){ loadDir(currentPath); };
  document.getElementById('btnUpload').onclick = function(){ uploadFiles(elFile.files); };
  document.getElementById('btnAbort').onclick = function(){ if (activeXhr) activeXhr.abort(); };
  document.getElementById('btnConfirmCancel').onclick = clearConfirm;
  document.getElementById('btnConfirmDelete').onclick = function(){
    if (!pendingDelete) return;
    var target = pendingDelete;
    clearConfirm();
    var body = 'path=' + encodeURIComponent(target);
    fetch('/api/delete', {
      method: 'POST',
      headers: {'Content-Type':'application/x-www-form-urlencoded'},
      body: body
    })
    .then(function(r){ return r.json(); })
    .then(function(d){
      if (d.ok) { setStatus('[OK] DELETED ' + target); loadDir(currentPath); }
      else setStatus('[ERR] ' + (d.error || 'DELETE FAILED'));
    })
    .catch(function(e){ setStatus('[ERR] ' + e.message); });
  };
  document.getElementById('mkdirForm').onsubmit = function(e){
    e.preventDefault();
    var nameInput = document.getElementById('dirName');
    var name = nameInput.value.trim();
    if (!name) return;
    var body = 'path=' + encodeURIComponent(currentPath) + '&name=' + encodeURIComponent(name);
    fetch('/api/mkdir', {
      method: 'POST',
      headers: {'Content-Type':'application/x-www-form-urlencoded'},
      body: body
    })
    .then(function(r){ return r.json(); })
    .then(function(d){
      if (d.ok) { nameInput.value = ''; setStatus('[OK] CREATED ' + name); loadDir(currentPath); }
      else setStatus('[ERR] ' + (d.error || 'MKDIR FAILED'));
    })
    .catch(function(err){ setStatus('[ERR] ' + err.message); });
  };
  elLock.onclick = function(){
    fetch('/lock', {method:'POST'}).then(function(){ location.reload(); });
  };

  elDrop.addEventListener('dragover', function(e){ e.preventDefault(); elDrop.classList.add('over'); });
  elDrop.addEventListener('dragleave', function(){ elDrop.classList.remove('over'); });
  elDrop.addEventListener('drop', function(e){
    e.preventDefault();
    elDrop.classList.remove('over');
    if (e.dataTransfer && e.dataTransfer.files) uploadFiles(e.dataTransfer.files);
  });

  loadDir('/');
})();
</script>
</body>
</html>)HTML";

}  // namespace cardputer_os
