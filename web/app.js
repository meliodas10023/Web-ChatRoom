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

  // 根据消息类型渲染不同内容
  if(m.type==='image'){
    // 图片消息：显示缩略图，点击可放大
    bbl.innerHTML='<img src="'+esc(m.url)+'" class="msg-image" onclick="window.open(this.src)" alt="image">';
  } else if(m.type==='file'){
    // 文件消息：显示文件名和下载链接
    bbl.innerHTML='<div class="msg-file"><svg viewBox="0 0 24 24" width="20" height="20"><path d="M14 2H6c-1.1 0-1.99.9-1.99 2L4 20c0 1.1.89 2 1.99 2H18c1.1 0 2-.9 2-2V8l-6-6zm4 18H6V4h7v5h5v11z"/></svg><a href="'+esc(m.url)+'" target="_blank" download="'+esc(m.name)+'">'+esc(m.name||'file')+'</a></div>';
  } else {
    // 文本消息
    bbl.textContent=m.text;
  }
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
  if(desc) desc.textContent=m.user+': '+(m.text||(m.type==='image'?'[图片]':'[文件]'));

  const cnt=document.getElementById('onlineCount');
  if(cnt && ws && ws.readyState===1) cnt.textContent='online';
}

// 文件上传处理
async function handleFileSelect(input){
  const file=input.files[0];
  if(!file)return;

  // 文件大小限制 10MB
  if(file.size>10*1024*1024){
    alert('文件过大，最大 10MB');
    input.value='';
    return;
  }

  // 创建 FormData
  const formData=new FormData();
  formData.append('file',file);

  try{
    // 上传文件
    const r=await fetch(API+'/api/upload?token='+token,{method:'POST',body:formData});
    const d=await r.json();

    if(r.ok){
      // 上传成功，通过 WebSocket 发送消息
      const msg={type:'image',url:d.url,name:d.name};
      // 判断是否是图片
      if(!file.type.startsWith('image/')){
        msg.type='file';
      }
      ws.send(JSON.stringify(msg));
    }else{
      alert(d.error||'上传失败');
    }
  }catch(e){
    alert('上传失败: '+e.message);
  }

  // 清空 input
  input.value='';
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
