const $ = (id) => document.getElementById(id);

let token = localStorage.getItem('token') || '';
let curUser = localStorage.getItem('username') || '';

async function api(path, opts) {
  opts = opts || {};
  opts.headers = Object.assign({ 'Content-Type': 'application/json' }, opts.headers || {});
  if (token) opts.headers['X-Token'] = token;
  const res = await fetch(path, opts);
  let data;
  try { data = await res.json(); } catch (e) { data = { code: res.status, msg: 'bad response' }; }
  data.status = res.status;
  return data;
}

function setAuthMsg(t) { $('auth-msg').textContent = t || ''; }
function setBoardMsg(t) { $('board-msg').textContent = t || ''; }

function showAuth() {
  $('auth').classList.remove('hidden');
  $('board').classList.add('hidden');
}
function showBoard() {
  $('auth').classList.add('hidden');
  $('board').classList.remove('hidden');
  $('cur-user').textContent = curUser;
  loadNotes();
}

async function loadNotes() {
  const r = await api('/api/notes', { method: 'GET' });
  if (r.code !== 0) { setBoardMsg(r.msg || '加载失败'); return; }
  const ul = $('notes');
  ul.innerHTML = '';
  const list = r.data || [];
  if (list.length === 0) {
    const li = document.createElement('li');
    li.className = 'empty';
    li.textContent = '还没有留言，来写第一条吧 ~';
    ul.appendChild(li);
    return;
  }
  for (const n of list) {
    const li = document.createElement('li');
    const div = document.createElement('div');
    div.className = 'content';
    div.textContent = n.content;
    const meta = document.createElement('div');
    meta.className = 'meta';
    meta.textContent = n.username + ' · ' + n.time;
    li.appendChild(div);
    li.appendChild(meta);
    ul.appendChild(li);
  }
}

$('btn-login').onclick = async () => {
  const username = $('username').value.trim();
  const password = $('password').value;
  if (!username || !password) { setAuthMsg('请输入用户名和密码'); return; }
  const r = await api('/api/login', { method: 'POST', body: JSON.stringify({ username, password }) });
  if (r.code === 0) {
    token = r.data.token;
    curUser = r.data.username;
    localStorage.setItem('token', token);
    localStorage.setItem('username', curUser);
    setAuthMsg('');
    showBoard();
  } else {
    setAuthMsg(r.msg || '登录失败');
  }
};

$('btn-register').onclick = async () => {
  const username = $('username').value.trim();
  const password = $('password').value;
  if (!username || !password) { setAuthMsg('请输入用户名和密码'); return; }
  const r = await api('/api/register', { method: 'POST', body: JSON.stringify({ username, password }) });
  setAuthMsg(r.code === 0 ? '注册成功，请点击登录' : (r.msg || '注册失败'));
};

$('btn-logout').onclick = () => {
  token = '';
  curUser = '';
  localStorage.removeItem('token');
  localStorage.removeItem('username');
  showAuth();
};

$('btn-post').onclick = async () => {
  const content = $('note-input').value.trim();
  if (!content) { setBoardMsg('内容不能为空'); return; }
  const r = await api('/api/notes', { method: 'POST', body: JSON.stringify({ content }) });
  if (r.code === 0) {
    $('note-input').value = '';
    setBoardMsg('');
    loadNotes();
  } else {
    setBoardMsg(r.msg || '发布失败');
  }
};

(async function init() {
  if (token) {
    const r = await api('/api/notes', { method: 'GET' });
    if (r.code === 0) { showBoard(); return; }
    token = '';
    localStorage.removeItem('token');
  }
  showAuth();
})();
