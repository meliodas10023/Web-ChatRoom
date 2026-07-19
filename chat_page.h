/**
 * chat_page.h - 聊天应用嵌入式 HTML 前端页面
 *
 * 本文件包含聊天应用的完整前端 HTML/CSS/JS 代码，以 C++ 原始字符串字面量
 * 的形式嵌入。页面功能包括：
 *   - 用户登录/注册界面（auth-overlay）
 *   - 聊天主界面：左侧边栏（用户信息 + 聊天室列表）+ 右侧聊天区
 *   - WebSocket 实时通信：自动连接、断线重连、消息收发
 *   - 响应式布局：适配移动端窄屏
 *
 * UI 风格：现代 SaaS 商业级设计，参考 Slack/Teams，深色侧边栏 + 浅色内容区。
 */
#pragma once

inline const char* HTML_PAGE = R"html(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>CloudChat - Enterprise Messaging</title>
<style>
*{margin:0;padding:0;box-sizing:border-box}
:root{
  --primary:#4f46e5;--primary-dark:#4338ca;--primary-light:#818cf8;
  --accent:#06b6d4;--accent-light:#67e8f9;
  --success:#10b981;--danger:#ef4444;--warning:#f59e0b;
  --gray-50:#f8fafc;--gray-100:#f1f5f9;--gray-200:#e2e8f0;
  --gray-300:#cbd5e1;--gray-400:#94a3b8;--gray-500:#64748b;
  --gray-600:#475569;--gray-700:#334155;--gray-800:#1e293b;--gray-900:#0f172a;
  --sidebar-bg:#0f172a;--sidebar-hover:#1e293b;--sidebar-active:#1e293b;
  --radius:8px;--radius-lg:12px;--shadow:0 1px 3px rgba(0,0,0,.1),0 1px 2px rgba(0,0,0,.06);
  --shadow-lg:0 10px 15px -3px rgba(0,0,0,.1),0 4px 6px -4px rgba(0,0,0,.1);
  --transition:all .2s cubic-bezier(.4,0,.2,1);
}
body{font-family:'Inter',-apple-system,BlinkMacSystemFont,'Segoe UI','PingFang SC','Hiragino Sans GB','Microsoft YaHei',sans-serif;background:var(--gray-100);color:var(--gray-800);min-height:100vh;-webkit-font-smoothing:antialiased}

/* ===== 登录页 ===== */
.auth-overlay{position:fixed;top:0;left:0;right:0;bottom:0;background:linear-gradient(135deg,#667eea 0%,#764ba2 50%,#f093fb 100%);display:flex;justify-content:center;align-items:center;z-index:100}
.auth-overlay::before{content:'';position:absolute;top:0;left:0;right:0;bottom:0;background:url("data:image/svg+xml,%3Csvg width='60' height='60' viewBox='0 0 60 60' xmlns='http://www.w3.org/2000/svg'%3E%3Cg fill='none' fill-rule='evenodd'%3E%3Cg fill='%23ffffff' fill-opacity='0.05'%3E%3Cpath d='M36 34v-4h-2v4h-4v2h4v4h2v-4h4v-2h-4zm0-30V0h-2v4h-4v2h4v4h2V6h4V4h-4zM6 34v-4H4v4H0v2h4v4h2v-4h4v-2H6zM6 4V0H4v4H0v2h4v4h2V6h4V4H6z'/%3E%3C/g%3E%3C/g%3E%3C/svg%3E")}
.auth-card{width:420px;background:rgba(255,255,255,.95);backdrop-filter:blur(20px);border-radius:16px;padding:48px 40px 40px;box-shadow:0 25px 50px -12px rgba(0,0,0,.25);position:relative;z-index:1;animation:slideUp .5s ease-out}
@keyframes slideUp{from{opacity:0;transform:translateY(30px)}to{opacity:1;transform:translateY(0)}}
.auth-logo{text-align:center;margin-bottom:32px}
.auth-logo .icon{width:64px;height:64px;border-radius:16px;background:linear-gradient(135deg,var(--primary),var(--primary-light));display:inline-flex;align-items:center;justify-content:center;margin-bottom:16px;box-shadow:0 4px 14px rgba(79,70,229,.4)}
.auth-logo .icon svg{width:32px;height:32px;fill:#fff}
.auth-logo h1{font-size:24px;font-weight:700;color:var(--gray-900);letter-spacing:-.5px}
.auth-logo p{font-size:14px;color:var(--gray-500);margin-top:6px;font-weight:400}
.auth-field{margin-bottom:20px}
.auth-field label{display:block;font-size:13px;font-weight:600;color:var(--gray-700);margin-bottom:8px;letter-spacing:.3px}
.auth-field input{width:100%;padding:12px 16px;border:1.5px solid var(--gray-200);border-radius:var(--radius);font-size:14px;outline:none;transition:var(--transition);background:var(--gray-50);color:var(--gray-800)}
.auth-field input:focus{border-color:var(--primary);background:#fff;box-shadow:0 0 0 3px rgba(79,70,229,.1)}
.auth-field input::placeholder{color:var(--gray-400)}
.auth-btn{width:100%;padding:12px;border:none;border-radius:var(--radius);font-size:14px;font-weight:600;cursor:pointer;transition:var(--transition);letter-spacing:.3px}
.auth-btn-primary{background:linear-gradient(135deg,var(--primary),var(--primary-dark));color:#fff;margin-bottom:12px;box-shadow:0 4px 14px rgba(79,70,229,.3)}
.auth-btn-primary:hover{transform:translateY(-1px);box-shadow:0 6px 20px rgba(79,70,229,.4)}
.auth-btn-primary:active{transform:translateY(0)}
.auth-btn-secondary{background:#fff;color:var(--primary);border:1.5px solid var(--primary)}
.auth-btn-secondary:hover{background:var(--gray-50);transform:translateY(-1px)}
.auth-msg{padding:10px 14px;border-radius:var(--radius);margin-top:16px;font-size:13px;display:none;font-weight:500}
.auth-msg.ok{background:#ecfdf5;color:#059669;border:1px solid #a7f3d0;display:block}
.auth-msg.err{background:#fef2f2;color:#dc2626;border:1px solid #fecaca;display:block}

/* ===== 聊天主界面 ===== */
.app{display:none;height:100vh;width:100vw}
.app-layout{display:flex;height:100%;width:100%}

/* 左侧边栏 */
.sidebar{width:280px;background:var(--sidebar-bg);display:flex;flex-direction:column;flex-shrink:0;border-right:1px solid rgba(255,255,255,.06)}
.sidebar-header{padding:20px;display:flex;align-items:center;gap:14px;border-bottom:1px solid rgba(255,255,255,.06)}
.sidebar-avatar{width:42px;height:42px;border-radius:10px;display:flex;align-items:center;justify-content:center;font-size:16px;font-weight:700;color:#fff;flex-shrink:0}
.sidebar-info{flex:1;overflow:hidden}
.sidebar-info .name{font-size:14px;color:#f1f5f9;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.sidebar-info .status{font-size:12px;color:var(--gray-400);margin-top:3px;display:flex;align-items:center;gap:6px}
.sidebar-brand{padding:16px 20px;border-bottom:1px solid rgba(255,255,255,.06)}
.sidebar-brand h3{font-size:11px;font-weight:700;color:var(--gray-500);text-transform:uppercase;letter-spacing:1.2px}
.sidebar-list{flex:1;overflow-y:auto;padding:8px 12px}
.sidebar-list::-webkit-scrollbar{width:4px}
.sidebar-list::-webkit-scrollbar-thumb{background:rgba(255,255,255,.1);border-radius:2px}
.sidebar-item{padding:12px 14px;display:flex;align-items:center;gap:12px;cursor:pointer;transition:var(--transition);border-radius:var(--radius);margin-bottom:2px}
.sidebar-item:hover{background:var(--sidebar-hover)}
.sidebar-item.active{background:var(--sidebar-active);box-shadow:inset 3px 0 0 var(--primary)}
.sidebar-item .room-icon{width:38px;height:38px;border-radius:10px;background:linear-gradient(135deg,var(--primary),var(--accent));display:flex;align-items:center;justify-content:center;flex-shrink:0}
.sidebar-item .room-icon svg{width:20px;height:20px;fill:#fff}
.sidebar-item .room-info{flex:1;overflow:hidden}
.sidebar-item .room-name{font-size:13px;color:#e2e8f0;font-weight:600}
.sidebar-item .room-desc{font-size:11px;color:var(--gray-500);margin-top:2px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.sidebar-item .room-badge{background:var(--primary);color:#fff;font-size:10px;font-weight:700;padding:2px 6px;border-radius:10px;min-width:18px;text-align:center}
.sidebar-footer{padding:16px 20px;border-top:1px solid rgba(255,255,255,.06)}
.sidebar-footer button{width:100%;padding:10px;background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.1);border-radius:var(--radius);color:var(--gray-400);font-size:13px;font-weight:500;cursor:pointer;transition:var(--transition);display:flex;align-items:center;justify-content:center;gap:8px}
.sidebar-footer button:hover{background:rgba(255,255,255,.1);color:#e2e8f0}
.sidebar-footer button svg{width:16px;height:16px;fill:currentColor}

/* 右侧聊天区 */
.chat-main{flex:1;display:flex;flex-direction:column;background:var(--gray-50);min-width:0}
.chat-topbar{height:64px;background:#fff;border-bottom:1px solid var(--gray-200);padding:0 24px;display:flex;align-items:center;justify-content:space-between;flex-shrink:0;box-shadow:0 1px 3px rgba(0,0,0,.04)}
.chat-topbar-left{display:flex;align-items:center;gap:12px}
.chat-topbar h2{font-size:16px;font-weight:700;color:var(--gray-900)}
.chat-topbar .online{font-size:12px;color:var(--gray-500);background:var(--gray-100);padding:4px 10px;border-radius:20px;font-weight:500;display:flex;align-items:center;gap:6px}
.chat-topbar .online::before{content:'';width:6px;height:6px;border-radius:50%;background:var(--success);display:inline-block}
.topbar-btn{background:none;border:none;cursor:pointer;padding:8px;border-radius:var(--radius);transition:var(--transition);color:var(--gray-500)}
.topbar-btn:hover{background:var(--gray-100);color:var(--gray-700)}
.topbar-btn svg{width:20px;height:20px;fill:currentColor}

/* 消息区 */
#messages{flex:1;overflow-y:auto;padding:24px;background:var(--gray-50)}
#messages::-webkit-scrollbar{width:6px}
#messages::-webkit-scrollbar-track{background:transparent}
#messages::-webkit-scrollbar-thumb{background:var(--gray-300);border-radius:3px}
#messages::-webkit-scrollbar-thumb:hover{background:var(--gray-400)}
.msg-row{display:flex;margin-bottom:20px;align-items:flex-start;gap:10px}
.msg-row.me{flex-direction:row-reverse}
.msg-avatar{width:36px;height:36px;border-radius:10px;display:flex;align-items:center;justify-content:center;font-size:13px;font-weight:700;color:#fff;flex-shrink:0;box-shadow:var(--shadow)}
.msg-body{max-width:65%;display:flex;flex-direction:column}
.msg-row.me .msg-body{align-items:flex-end}
.msg-name{font-size:12px;color:var(--gray-500);margin-bottom:4px;font-weight:600;padding:0 4px}
.msg-bubble{padding:12px 16px;border-radius:var(--radius-lg);font-size:14px;line-height:1.6;word-break:break-word;position:relative;box-shadow:var(--shadow)}
.msg-row:not(.me) .msg-bubble{background:#fff;color:var(--gray-800);border-top-left-radius:4px}
.msg-row.me .msg-bubble{background:linear-gradient(135deg,var(--primary),var(--primary-dark));color:#fff;border-top-right-radius:4px}
.msg-time{font-size:11px;color:var(--gray-400);margin-top:4px;padding:0 4px}
.msg-row.me .msg-time{color:var(--gray-400)}

/* 时间分割线 */
.msg-divider{text-align:center;margin:16px 0;font-size:11px;color:var(--gray-400);display:flex;align-items:center;gap:12px}
.msg-divider::before,.msg-divider::after{content:'';flex:1;height:1px;background:var(--gray-200)}
.msg-divider span{background:var(--gray-50);padding:4px 12px;border-radius:20px;font-weight:500}

/* 输入区 */
.chat-footer{background:#fff;border-top:1px solid var(--gray-200);padding:16px 24px;flex-shrink:0}
.chat-footer-inner{display:flex;gap:12px;align-items:flex-end}
.chat-footer textarea{flex:1;resize:none;border:1.5px solid var(--gray-200);border-radius:var(--radius-lg);padding:12px 16px;font-size:14px;font-family:inherit;outline:none;background:var(--gray-50);min-height:44px;max-height:120px;line-height:1.5;transition:var(--transition);color:var(--gray-800)}
.chat-footer textarea:focus{border-color:var(--primary);background:#fff;box-shadow:0 0 0 3px rgba(79,70,229,.08)}
.chat-footer textarea::placeholder{color:var(--gray-400)}
.send-btn{padding:12px 28px;background:linear-gradient(135deg,var(--primary),var(--primary-dark));color:#fff;border:none;border-radius:var(--radius-lg);font-size:14px;font-weight:600;cursor:pointer;transition:var(--transition);white-space:nowrap;align-self:flex-end;box-shadow:0 4px 14px rgba(79,70,229,.3);display:flex;align-items:center;gap:8px}
.send-btn:hover{transform:translateY(-1px);box-shadow:0 6px 20px rgba(79,70,229,.4)}
.send-btn:active{transform:translateY(0)}
.send-btn:disabled{opacity:.5;cursor:not-allowed;transform:none;box-shadow:none}
.send-btn svg{width:18px;height:18px;fill:currentColor}

/* 连接状态指示器 */
.conn-status{display:inline-block;width:8px;height:8px;border-radius:50%;vertical-align:middle}
.conn-status.connected{background:var(--success);box-shadow:0 0 8px rgba(16,185,129,.4)}
.conn-status.disconnected{background:var(--danger);box-shadow:0 0 8px rgba(239,68,68,.4)}
.conn-status.connecting{background:var(--warning);animation:pulse 1.5s infinite}
@keyframes pulse{0%,100%{opacity:1;transform:scale(1)}50%{opacity:.5;transform:scale(.85)}}

/* 欢迎页 */
.welcome{flex:1;display:flex;flex-direction:column;align-items:center;justify-content:center;background:var(--gray-50);padding:40px}
.welcome-icon{width:80px;height:80px;border-radius:20px;background:linear-gradient(135deg,var(--primary),var(--accent));display:flex;align-items:center;justify-content:center;margin-bottom:24px;box-shadow:0 8px 30px rgba(79,70,229,.3)}
.welcome-icon svg{width:40px;height:40px;fill:#fff}
.welcome h3{font-size:20px;font-weight:700;color:var(--gray-900);margin-bottom:8px}
.welcome p{font-size:14px;color:var(--gray-500);text-align:center;max-width:360px;line-height:1.6}

/* 响应式 */
@media(max-width:768px){
  .sidebar{width:0;overflow:hidden;position:fixed;z-index:20;height:100%;transition:width .3s ease}
  .sidebar.show{width:280px;box-shadow:20px 0 40px rgba(0,0,0,.3)}
  .app-layout{position:relative}
  .chat-topbar{padding:0 16px}
  #messages{padding:16px}
  .chat-footer{padding:12px 16px}
  .msg-body{max-width:80%}
}
</style>
</head>
<body>

<!-- 登录页 -->
<div class="auth-overlay" id="authPanel">
<div class="auth-card">
  <div class="auth-logo">
    <div class="icon">
      <svg viewBox="0 0 24 24"><path d="M20 2H4c-1.1 0-2 .9-2 2v18l4-4h14c1.1 0 2-.9 2-2V4c0-1.1-.9-2-2-2zm0 14H5.2L4 17.2V4h16v12z"/></svg>
    </div>
    <h1>CloudChat</h1>
    <p>Enterprise Real-time Messaging Platform</p>
  </div>
  <div class="auth-field">
    <label>Username</label>
    <input type="text" id="username" placeholder="Enter your username" autocomplete="off">
  </div>
  <div class="auth-field">
    <label>Password</label>
    <input type="password" id="password" placeholder="Enter your password" onkeydown="if(event.key==='Enter')doLogin()">
  </div>
  <button class="auth-btn auth-btn-primary" onclick="doLogin()">Sign In</button>
  <button class="auth-btn auth-btn-secondary" onclick="doRegister()">Create Account</button>
  <div class="auth-msg" id="authMsg"></div>
</div>
</div>

<!-- 聊天主界面 -->
<div class="app" id="chatPanel">
<div class="app-layout">
  <!-- 左侧边栏 -->
  <div class="sidebar" id="sidebar">
    <div class="sidebar-header">
      <div class="sidebar-avatar" id="myAvatar"></div>
      <div class="sidebar-info">
        <div class="name" id="myName"></div>
        <div class="status"><span class="conn-status connected" id="connDot"></span><span id="connText">Online</span></div>
      </div>
    </div>
    <div class="sidebar-brand">
      <h3>Channels</h3>
    </div>
    <div class="sidebar-list">
      <div class="sidebar-item active">
        <div class="room-icon">
          <svg viewBox="0 0 24 24"><path d="M20 2H4c-1.1 0-2 .9-2 2v18l4-4h14c1.1 0 2-.9 2-2V4c0-1.1-.9-2-2-2zm0 14H5.2L4 17.2V4h16v12z"/></svg>
        </div>
        <div class="room-info">
          <div class="room-name"># general</div>
          <div class="room-desc" id="roomDesc">Welcome to the chatroom</div>
        </div>
      </div>
    </div>
    <div class="sidebar-footer">
      <button onclick="doLogout()">
        <svg viewBox="0 0 24 24"><path d="M17 7l-1.41 1.41L18.17 11H8v2h10.17l-2.58 2.58L17 17l5-5zM4 5h8V3H4c-1.1 0-2 .9-2 2v14c0 1.1.9 2 2 2h8v-2H4V5z"/></svg>
        Sign Out
      </button>
    </div>
  </div>

  <!-- 右侧聊天区 -->
  <div class="chat-main">
    <div class="chat-topbar">
      <div class="chat-topbar-left">
        <button class="topbar-btn" id="menuBtn" onclick="toggleSidebar()" style="display:none">
          <svg viewBox="0 0 24 24"><path d="M3 18h18v-2H3v2zm0-5h18v-2H3v2zm0-7v2h18V6H3z"/></svg>
        </button>
        <h2># general</h2>
        <span class="online" id="onlineCount">0 online</span>
      </div>
    </div>
    <div id="messages"></div>
    <div class="chat-footer">
      <div class="chat-footer-inner">
        <textarea id="msgInput" rows="1" placeholder="Type a message..." onkeydown="handleKey(event)"></textarea>
        <button class="send-btn" id="sendBtn" onclick="doSend()">
          <svg viewBox="0 0 24 24"><path d="M2.01 21L23 12 2.01 3 2 10l15 2-15 2z"/></svg>
          Send
        </button>
      </div>
    </div>
  </div>
</div>
</div>

<script>
let token='', myUser='', ws=null, reconnTimer=null;
const API='';
const AVATAR_COLORS=['#6366f1','#8b5cf6','#a855f7','#d946ef','#ec4899','#f43f5e','#ef4444','#f97316','#eab308','#22c55e','#14b8a6','#06b6d4','#3b82f6'];

function hashColor(name){
  let h=0;
  for(let i=0;i<name.length;i++) h=name.charCodeAt(i)+((h<<5)-h);
  return AVATAR_COLORS[Math.abs(h)%AVATAR_COLORS.length];
}

function avatarHtml(name,size){
  const c=hashColor(name);
  const ch=name.charAt(0).toUpperCase();
  const r=size>=40?10:8;
  return '<div style="width:'+size+'px;height:'+size+'px;border-radius:'+r+'px;background:'+c+';display:flex;align-items:center;justify-content:center;font-size:'+(size*0.4)+'px;font-weight:700;color:#fff;flex-shrink:0;box-shadow:0 2px 8px '+c+'40">'+ch+'</div>';
}

function showMsg(id,text,ok){
  const el=document.getElementById(id);
  el.textContent=text;
  el.className='auth-msg '+(ok?'ok':'err');
}

function setConnStatus(status){
  const dot=document.getElementById('connDot');
  const txt=document.getElementById('connText');
  dot.className='conn-status '+status;
  const labels={connected:'Online',disconnected:'Offline',connecting:'Connecting...'};
  txt.textContent=labels[status]||status;
}

let lastMsgDate='';
function addBubble(m){
  const el=document.getElementById('messages');
  const isMe=m.user===myUser;

  const row=document.createElement('div');
  row.className='msg-row'+(isMe?' me':'');

  const av=document.createElement('div');
  av.innerHTML=avatarHtml(m.user,36);

  const body=document.createElement('div');
  body.className='msg-body';

  if(!isMe){
    const nm=document.createElement('div');
    nm.className='msg-name';
    nm.textContent=m.user;
    body.appendChild(nm);
  }

  const bbl=document.createElement('div');
  bbl.className='msg-bubble';
  bbl.textContent=m.text;
  body.appendChild(bbl);

  if(m.time){
    const tm=document.createElement('div');
    tm.className='msg-time';
    tm.textContent=m.time;
    body.appendChild(tm);
  }

  row.appendChild(av.firstChild);
  row.appendChild(body);
  el.appendChild(row);
  el.scrollTop=el.scrollHeight;

  const desc=document.getElementById('roomDesc');
  if(desc) desc.textContent=m.user+': '+m.text;

  const cnt=document.getElementById('onlineCount');
  if(cnt && ws && ws.readyState===1) cnt.textContent='online';
}

function connectWebSocket(){
  setConnStatus('connecting');
  const proto=location.protocol==='https:'?'wss:':'ws:';
  ws=new WebSocket(proto+'//'+location.host+'/ws?token='+token);
  ws.onopen=function(){
    setConnStatus('connected');
  };
  ws.onmessage=function(e){
    try{const m=JSON.parse(e.data);addBubble(m);}catch(err){}
  };
  ws.onclose=function(){
    setConnStatus('disconnected');
    ws=null;
    if(token){
      reconnTimer=setTimeout(connectWebSocket,2000);
    }
  };
  ws.onerror=function(){};
}

async function doRegister(){
  const u=document.getElementById('username').value.trim();
  const p=document.getElementById('password').value.trim();
  if(!u||!p){showMsg('authMsg','Please enter username and password',false);return}
  try{
    const r=await fetch(API+'/api/register',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({username:u,password:p})});
    const d=await r.json();
    showMsg('authMsg',d.message||d.error,r.ok);
  }catch(e){showMsg('authMsg','Network error',false)}
}

async function doLogin(){
  const u=document.getElementById('username').value.trim();
  const p=document.getElementById('password').value.trim();
  if(!u||!p){showMsg('authMsg','Please enter username and password',false);return}
  try{
    const r=await fetch(API+'/api/login',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({username:u,password:p})});
    const d=await r.json();
    if(r.ok){
      token=d.token; myUser=u;
      document.getElementById('authPanel').style.display='none';
      document.getElementById('chatPanel').style.display='block';
      document.getElementById('myName').textContent=u;
      document.getElementById('myAvatar').innerHTML='';
      const av=document.createElement('div');
      av.innerHTML=avatarHtml(u,42);
      document.getElementById('myAvatar').replaceWith(av.firstChild);
      av.firstChild&&(av.firstChild.id='myAvatar');
      connectWebSocket();
      autoResize();
    }else{showMsg('authMsg',d.error||'Login failed',false)}
  }catch(e){showMsg('authMsg','Network error',false)}
}

function doLogout(){
  token=''; myUser='';
  if(reconnTimer){clearTimeout(reconnTimer);reconnTimer=null;}
  if(ws){ws.close();ws=null;}
  document.getElementById('chatPanel').style.display='none';
  document.getElementById('authPanel').style.display='';
  document.getElementById('messages').innerHTML='';
  lastMsgDate='';
}

function doSend(){
  const input=document.getElementById('msgInput');
  const text=input.value.trim();
  if(!text||!ws||ws.readyState!==1)return;
  input.value='';
  input.style.height='auto';
  ws.send(text);
}

function handleKey(e){
  if(e.key==='Enter'&&!e.shiftKey){
    e.preventDefault();
    doSend();
  }
}

function autoResize(){
  const ta=document.getElementById('msgInput');
  if(!ta)return;
  ta.addEventListener('input',function(){
    this.style.height='auto';
    this.style.height=Math.min(this.scrollHeight,120)+'px';
  });
}

function toggleSidebar(){
  document.getElementById('sidebar').classList.toggle('show');
}

(function(){
  const mq=window.matchMedia('(max-width:768px)');
  function check(){document.getElementById('menuBtn').style.display=mq.matches?'flex':'none';}
  mq.addEventListener('change',check);check();
})();

function esc(s){return s.replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;')}
</script>
</body>
</html>
)html";
