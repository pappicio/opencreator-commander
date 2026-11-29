(() => {
  const $ = (id) => document.getElementById(id);
  const state = { path: '/usr/data/opencreator/', history: [], terminals: [], activeTerminal: null, editPath: null, editProtected: false, warnedProgramDir: false, selectedItem: null };
  const login = $('login'), app = $('app');

  function toast(message, error = false) {
    const el = $('toast'); el.textContent = message; el.className = 'toast show' + (error ? ' error' : '');
    clearTimeout(toast.timer); toast.timer = setTimeout(() => el.className = 'toast', 2600);
  }
  async function api(url, options = {}) {
    const response = await fetch(url, { credentials: 'same-origin', ...options });
    const type = response.headers.get('content-type') || '';
    if (!response.ok) {
      let message = response.statusText;
      if (type.includes('application/json')) { const data = await response.json(); message = data.error || message; }
      if (response.status === 401 && url !== '/api/login' && url !== '/api/session') lockApp();
      throw new Error(message);
    }
    return type.includes('application/json') ? response.json() : response;
  }
  function lockApp() {
    state.terminals.forEach(t => { try { t.ws.close(); t.term.dispose(); } catch (_) {} t.pane.remove(); t.tab.remove(); });
    state.terminals = []; state.activeTerminal = null;
    app.classList.add('hidden'); login.classList.remove('hidden'); restoreSavedCredentials();
  }
  function restoreSavedCredentials() {
    const username = localStorage.getItem('oc_commander_username') || '';
    const password = localStorage.getItem('oc_commander_password') || '';
    $('username').value = username;
    $('password').value = password;
    $('remember-username').checked = !!username || !!password;
    $('remember-password').checked = !!password;
  }
  $('remember-password').addEventListener('change', (event) => {
    if (event.target.checked) $('remember-username').checked = true;
  });
  $('remember-username').addEventListener('change', (event) => {
    if (!event.target.checked) $('remember-password').checked = false;
  });
  $('login-form').addEventListener('submit', async (event) => {
    event.preventDefault(); $('login-error').textContent = '';
    const username = $('username').value.trim(), password = $('password').value;
    try {
      await api('/api/login', { method: 'POST', headers: {'Content-Type':'application/json'}, body: JSON.stringify({username, password}) });
      if ($('remember-username').checked || $('remember-password').checked) localStorage.setItem('oc_commander_username', username);
      else localStorage.removeItem('oc_commander_username');
      if ($('remember-password').checked) localStorage.setItem('oc_commander_password', password);
      else localStorage.removeItem('oc_commander_password');
      login.classList.add('hidden'); app.classList.remove('hidden'); await loadDirectory('/usr/data/opencreator/');
      await loadUiSettings();
    } catch (error) { $('login-error').textContent = error.message || 'Unable to connect'; }
  });
  $('logout').addEventListener('click', async () => {
    try { await fetch('/api/logout', {method:'POST', credentials:'same-origin'}); } catch (_) {}
    lockApp();
  });
  restoreSavedCredentials();

  // Restore an existing authenticated session after page reload.
  (async function restoreSession() {
    try {
      await api('/api/session');
      login.classList.add('hidden');
      app.classList.remove('hidden');
      await loadDirectory('/usr/data/opencreator/');
      await loadUiSettings();
    } catch (error) {
      app.classList.add('hidden');
      login.classList.remove('hidden');
    }
  })();

  // Persistent editor window: position and size are stored on the printer.
  const editorCard = document.querySelector('.modal-card');
  let editorGeometry = null;
  let editorPointer = null;

  function clampEditorGeometry(g) {
    const vw = window.innerWidth, vh = window.innerHeight;
    const width = Math.max(420, Math.min(Math.round(g.width), vw - 24));
    const height = Math.max(300, Math.min(Math.round(g.height), vh - 24));
    return {
      width, height,
      x: Math.max(0, Math.min(Math.round(g.x), vw - width)),
      y: Math.max(0, Math.min(Math.round(g.y), vh - height))
    };
  }

  function applyEditorGeometry(g) {
    editorGeometry = clampEditorGeometry(g);
    Object.assign(editorCard.style, {
      left: editorGeometry.x + 'px',
      top: editorGeometry.y + 'px',
      width: editorGeometry.width + 'px',
      height: editorGeometry.height + 'px'
    });
  }

  async function prepareEditorWindow() {
    if (!editorGeometry) {
      try {
        const result = await api('/api/editor-window');
        editorGeometry = result.geometry;
      } catch (_) {}
    }

    if (!editorGeometry) {
      const width = Math.min(1000, window.innerWidth - 40);
      const height = Math.min(760, window.innerHeight - 40);
      editorGeometry = {
        x: Math.round((window.innerWidth - width) / 2),
        y: Math.round((window.innerHeight - height) / 2),
        width, height
      };
    }
    applyEditorGeometry(editorGeometry);
  }

  async function saveEditorWindow() {
    try {
      await api('/api/editor-window', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({geometry: editorGeometry})
      });
    } catch (error) {
      toast('Unable to save editor window settings: ' + error.message, true);
    }
  }

  // Eight resize handles: four edges and four corners.
  ['n','s','e','w','ne','nw','se','sw'].forEach(edge => {
    const handle = document.createElement('div');
    handle.className = 'editor-resize ' + edge;
    handle.dataset.edge = edge;
    editorCard.append(handle);
  });

  editorCard.addEventListener('pointerdown', event => {
    const handle = event.target.closest('.editor-resize');
    const header = event.target.closest('.modal-head');

    if (handle) {
      event.preventDefault();
      event.stopPropagation();
      editorPointer = {
        mode: 'resize',
        edge: handle.dataset.edge,
        startX: event.clientX,
        startY: event.clientY,
        geometry: {...editorGeometry}
      };
    } else if (header && !event.target.closest('button')) {
      event.preventDefault();
      editorPointer = {
        mode: 'move',
        startX: event.clientX,
        startY: event.clientY,
        geometry: {...editorGeometry}
      };
    } else {
      return;
    }
    editorCard.setPointerCapture(event.pointerId);
  });

  editorCard.addEventListener('pointermove', event => {
    if (!editorPointer) return;
    const p = editorPointer;
    const dx = event.clientX - p.startX;
    const dy = event.clientY - p.startY;
    const g = {...p.geometry};

    if (p.mode === 'move') {
      g.x += dx;
      g.y += dy;
    } else {
      const edge = p.edge;
      if (edge.includes('e')) g.width += dx;
      if (edge.includes('s')) g.height += dy;
      if (edge.includes('w')) {
        g.width -= dx;
        g.x += dx;
      }
      if (edge.includes('n')) {
        g.height -= dy;
        g.y += dy;
      }
      if (g.width < 420) {
        if (edge.includes('w')) g.x -= 420 - g.width;
        g.width = 420;
      }
      if (g.height < 300) {
        if (edge.includes('n')) g.y -= 300 - g.height;
        g.height = 300;
      }
    }
    applyEditorGeometry(g);
  });

  editorCard.addEventListener('pointerup', () => {
    if (!editorPointer) return;
    editorPointer = null;
    saveEditorWindow();
  });
  editorCard.addEventListener('pointercancel', () => {
    if (!editorPointer) return;
    editorPointer = null;
    saveEditorWindow();
  });

  window.addEventListener('resize', () => {
    if (!$('modal').classList.contains('hidden') && editorGeometry) {
      applyEditorGeometry(editorGeometry);
    }
  });

  const DEFAULT_UI_SETTINGS = {
    color_rw: '#91a0b2',
    color_ro: '#ffb15c',
    color_system: '#ff9f43',
    font_base: 16,
    font_labels: 14,
    font_buttons: 16
  };
  let uiSettings = {...DEFAULT_UI_SETTINGS};

  function applyUiSettings(settings) {
    const root = document.documentElement;
    root.style.setProperty('--oc-color-rw', settings.color_rw);
    root.style.setProperty('--oc-color-ro', settings.color_ro);
    root.style.setProperty('--oc-color-system', settings.color_system);
    root.style.setProperty('--oc-font-base', settings.font_base + 'px');
    root.style.setProperty('--oc-font-labels', settings.font_labels + 'px');
    root.style.setProperty('--oc-font-buttons', settings.font_buttons + 'px');
  }

  function readSettingsControls() {
    return {
      color_rw: $('setting-color-rw').value,
      color_ro: $('setting-color-ro').value,
      color_system: $('setting-color-system').value,
      font_base: Number($('setting-font-base').value),
      font_labels: Number($('setting-font-labels').value),
      font_buttons: Number($('setting-font-buttons').value)
    };
  }

  function updateSettingsControls(settings) {
    $('setting-color-rw').value = settings.color_rw;
    $('setting-color-ro').value = settings.color_ro;
    $('setting-color-system').value = settings.color_system;
    $('setting-font-base').value = settings.font_base;
    $('setting-font-labels').value = settings.font_labels;
    $('setting-font-buttons').value = settings.font_buttons;
    ['base', 'labels', 'buttons'].forEach(key => {
      $('setting-font-' + key + '-value').textContent = settings['font_' + key] + ' px';
    });
    applyUiSettings(settings);
  }

  async function loadUiSettings() {
    try {
      const data = await api('/api/settings');
      uiSettings = {...DEFAULT_UI_SETTINGS, ...(data.settings || {})};
    } catch (error) {
      uiSettings = {...DEFAULT_UI_SETTINGS};
      toast('Unable to load settings: ' + error.message, true);
    }
    updateSettingsControls(uiSettings);
    $('settings-status').textContent = 'Saved settings loaded';
  }

  ['color-rw', 'color-ro', 'color-system', 'font-base', 'font-labels', 'font-buttons'].forEach(id => {
    $('setting-' + id).addEventListener('input', () => {
      const current = readSettingsControls();
      ['base', 'labels', 'buttons'].forEach(key => {
        $('setting-font-' + key + '-value').textContent = current['font_' + key] + ' px';
      });
      applyUiSettings(current);
      $('settings-status').textContent = 'Unsaved changes';
    });
  });

  $('settings-save').addEventListener('click', async () => {
    const settings = readSettingsControls();
    try {
      const result = await api('/api/settings', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify(settings)
      });
      uiSettings = {...DEFAULT_UI_SETTINGS, ...(result.settings || settings)};
      updateSettingsControls(uiSettings);
      $('settings-status').textContent = 'Settings saved';
      toast('Settings saved');
    } catch (error) {
      toast('Unable to save settings: ' + error.message, true);
    }
  });

  $('settings-reset').addEventListener('click', () => {
    updateSettingsControls({...DEFAULT_UI_SETTINGS});
    $('settings-status').textContent = 'Default values — not saved';
  });

  document.querySelectorAll('.main-tab').forEach(button => button.addEventListener('click', () => {
    document.querySelectorAll('.main-tab').forEach(b => b.classList.toggle('active', b === button));
    $('explorer-view').classList.toggle('hidden', button.dataset.view !== 'explorer');
    $('terminal-view').classList.toggle('hidden', button.dataset.view !== 'terminal');
    $('tools-view').classList.toggle('hidden', button.dataset.view !== 'tools');
    $('plugins-view').classList.toggle('hidden', button.dataset.view !== 'plugins');
    if (button.dataset.view === 'plugins' && !plData) loadPlugins(false);
    $('settings-view').classList.toggle('hidden', button.dataset.view !== 'settings');
    if (button.dataset.view === 'terminal' && !state.terminals.length) createTerminal();
    if (button.dataset.view === 'terminal') fitActiveTerminal();
  }));

  function formatSize(bytes) {
    if (bytes < 1024) return bytes + ' B';
    const units = ['KB','MB','GB','TB']; let value = bytes / 1024, i = 0;
    while (value >= 1024 && i < units.length - 1) { value /= 1024; i++; }
    return value.toFixed(value >= 10 ? 1 : 2) + ' ' + units[i];
  }
  function formatDate(timestamp) {
    if (!timestamp) return '—';
    try { return new Date(timestamp * 1000).toLocaleString(); } catch (_) { return '—'; }
  }
  function joinPath(base, name) { return (base === '/' ? '' : base.replace(/\/$/, '')) + '/' + name; }
  function renderBreadcrumbs(path) {
    const host = $('breadcrumbs'); host.replaceChildren();
    const parts = path.split('/').filter(Boolean); let current = '';
    const root = document.createElement('button'); root.textContent = '/'; root.addEventListener('click', () => navigate('/')); host.append(root);
    parts.forEach(part => {
      current += '/' + part; const target = current;
      const sep = document.createElement('span'); sep.textContent = '›'; sep.className = 'muted'; host.append(sep);
      const button = document.createElement('button'); button.textContent = part; button.addEventListener('click', () => navigate(target)); host.append(button);
    });
  }
  async function navigate(path) {
    if (path !== state.path) state.history.push(state.path);
    await loadDirectory(path);
  }
  async function loadDirectory(path) {
    try {
      const data = await api('/api/fs/list?path=' + encodeURIComponent(path));
      const normalizedPath = String(data.path || path).replace(/\/+$/, '') || '/';
      const previousPath = String(state.path || '').replace(/\/+$/, '') || '/';
      if (normalizedPath === '/usr/prog' && previousPath !== '/usr/prog') {
        alert('SYSTEM PROTECTION: /usr/prog contains critical printer startup files. This directory is permanently read-only in OpenCreator Commander.');
      }
      state.path = data.path;
      state.selectedItem = null;
      updateProtectionToolbar();
      hideProtectionMenu();
      const currentProtection = data.protection || {protected:false};
      $('path').value = data.path; renderBreadcrumbs(data.path);
      $('new-folder').disabled = !!currentProtection.protected;
      $('upload').disabled = !!currentProtection.protected;
      $('file-count').textContent = data.items.length + ' items';
      $('current-status').textContent = data.path + (currentProtection.protected ? ' · Read-only protected' : '');
      const body = $('file-list'); body.replaceChildren();
      if (!data.items.length) { const row = document.createElement('tr'); row.innerHTML = '<td colspan="6" class="empty">This folder is empty</td>'; body.append(row); }
      data.items.forEach(item => body.append(makeFileRow(item)));
    } catch (error) { toast(error.message, true); }
  }
  function makeFileRow(item) {
    const row = document.createElement('tr');

    if (item.path === '/usr/prog' && item.type === 'directory') {
      row.classList.add('caution-row');
    }

    if (item.permanent) row.classList.add('permanent-protected-row');
    else if (item.system) row.classList.add('system-protected-row');
    else if (item.protected) row.classList.add('protected-row');

    const nameCell = document.createElement('td');
    const nameWrap = document.createElement('div');
    nameWrap.className = 'file-name';

    const icon = document.createElement('span');
    icon.className = 'file-icon';
    icon.textContent = item.type === 'directory' ? '▰' : item.type === 'symlink' ? '↗' : '▤';

    const status = document.createElement('span');
    status.className = 'protection-badge ' + (
      item.permanent ? 'badge-system' :
      item.protected ? 'badge-ro' : 'badge-rw'
    );
    status.textContent = item.protected ? 'RO' : 'RW';
    status.title = item.permanent
      ? 'Permanently protected system file'
      : item.system
        ? 'System-protected location'
        : item.custom_root
          ? 'Custom read-only protection'
          : item.protected
            ? 'Read-only protection inherited from a parent'
            : 'Writable in Commander';

    const name = document.createElement('button');
    name.textContent = item.name;
    name.title = item.path;

    name.addEventListener('dblclick', () =>
      item.type === 'directory'
        ? navigate(item.path)
        : openFile(item.path, !!item.protected)
    );

    name.addEventListener('click', () => {
      document.querySelectorAll('.file-table tr.selected').forEach(r => r.classList.remove('selected'));
      row.classList.add('selected');
      state.selectedItem = item;
      updateProtectionToolbar();
    });

    nameWrap.append(icon, status, name);
    nameCell.append(nameWrap);

    const type = document.createElement('td');
    type.className = 'muted';
    type.textContent = item.type;

    const size = document.createElement('td');
    size.className = 'muted';
    size.textContent = item.type === 'directory' ? '—' : formatSize(item.size);

    const date = document.createElement('td');
    date.className = 'muted';
    date.textContent = formatDate(item.mtime);

    const mode = document.createElement('td');
    mode.className = 'muted';
    mode.textContent = item.mode;

    const actions = document.createElement('td');
    const actionWrap = document.createElement('div');
    actionWrap.className = 'file-actions';

    if (item.type === 'directory') addAction(actionWrap, 'Open', () => navigate(item.path));
    else {
      addAction(actionWrap, 'Open', () => openFile(item.path, !!item.protected));
      addAction(actionWrap, 'Download', () => downloadFile(item.path));
    }

    {
      const permanent = !!item.permanent || item.path === '/usr/prog/app_startup.sh';
      const canChangeProtection = !permanent && !item.system && (!item.protected || !!item.custom_root);
      const protectionButton = document.createElement('button');

      protectionButton.textContent = permanent || item.system
        ? 'RO System'
        : item.custom_root ? 'Unprotect' : 'Protect';

      protectionButton.disabled = !canChangeProtection;
      protectionButton.title = permanent || item.system
        ? 'Permanent system protection'
        : item.custom_root
          ? 'Remove custom read-only protection'
          : item.protected
            ? 'Protection is inherited and cannot be removed here'
            : 'Protect selected item and its contents';

      protectionButton.addEventListener('click', () => {
        if (canChangeProtection) changeProtection(item.path, !item.custom_root);
      });

      actionWrap.append(protectionButton);
    }

    if (!item.protected) {
      addAction(actionWrap, 'Rename', () => renameItem(item.path, item.name));
      addAction(actionWrap, 'Delete', () => deleteItem(item.path, item.name, item.type));
    }

    actions.append(actionWrap);
    row.append(nameCell, type, size, date, mode, actions);

    row.addEventListener('contextmenu', event => {
      event.preventDefault();
      document.querySelectorAll('.file-table tr.selected').forEach(r => r.classList.remove('selected'));
      row.classList.add('selected');
      state.selectedItem = item;
      updateProtectionToolbar();
      showContextMenu(item, event.clientX, event.clientY);
    });

    return row;
  }

  function addAction(parent, label, callback) { const button = document.createElement('button'); button.textContent = label; button.addEventListener('click', callback); parent.append(button); }
  function updateProtectionToolbar() {
    const button = $('protect-selected');
    if (!button) return;

    const item = state.selectedItem;
    if (!item) {
      button.disabled = true;
      button.textContent = 'RO Protect';
      button.title = 'Select a file or folder';
      return;
    }

    if (item.system || item.permanent) {
      button.disabled = true;
      button.textContent = 'RO System';
      button.title = 'System protection cannot be removed';
    } else if (item.custom_root) {
      button.disabled = false;
      button.textContent = 'RO Remove';
      button.title = 'Remove custom read-only protection';
    } else if (item.protected) {
      button.disabled = true;
      button.textContent = 'RO Inherited';
      button.title = 'Protection is inherited from a parent folder';
    } else {
      button.disabled = false;
      button.textContent = 'RO Protect';
      button.title = 'Protect selected file or folder';
    }
  }

  function hideProtectionMenu() {
    const menu = $('protection-menu');
    if (menu) menu.classList.add('hidden');
  }

  function showContextMenu(item, x, y) {
    const menu = $('protection-menu');
    menu.replaceChildren();

    const addMenuItem = (label, callback, disabled = false, separator = false) => {
      if (separator) {
        const line = document.createElement('div');
        line.className = 'context-menu-separator';
        menu.append(line);
      }
      const button = document.createElement('button');
      button.type = 'button';
      button.textContent = label;
      button.disabled = disabled;
      button.addEventListener('click', () => {
        hideProtectionMenu();
        callback();
      });
      menu.append(button);
    };

    const folder = item.type === 'directory';
    const mutable = !item.protected && !item.system && !item.permanent;

    if (folder) {
      addMenuItem('Open', () => navigate(item.path));
    } else {
      addMenuItem('Open', () => openFile(item.path));
      addMenuItem('Open as Image', () => openMediaViewer(item.path, 'image'));
      addMenuItem('Open as Video', () => openMediaViewer(item.path, 'video'));
      addMenuItem('Open as Text', () => openEditor(item.path, !!item.protected));
      addMenuItem('Open as Raw (HEX)', () => openRawViewer(item.path));
      addMenuItem('Download', () => downloadFile(item.path), false, true);
    }

    addMenuItem('Rename', () => renameItem(item.path, item.name), !mutable, true);
    addMenuItem('Delete', () => deleteItem(item.path, item.name, item.type), !mutable);

    menu.classList.remove('hidden');
    const left = Math.max(8, Math.min(x, window.innerWidth - menu.offsetWidth - 8));
    const top = Math.max(8, Math.min(y, window.innerHeight - menu.offsetHeight - 8));
    menu.style.left = left + 'px';
    menu.style.top = top + 'px';
  }

  $('protect-selected').addEventListener('click', () => {
    const item = state.selectedItem;
    if (!item || item.system || item.permanent) return;
    if (item.protected && !item.custom_root) return;
    changeProtection(item.path, !item.custom_root);
  });

  document.addEventListener('click', event => {
    if (!event.target.closest('#protection-menu')) hideProtectionMenu();
  });

  document.addEventListener('keydown', event => {
    if (event.key === 'Escape') hideProtectionMenu();
  });

  async function changeProtection(path, enabled) {
    const action = enabled ? 'protect' : 'unprotect';
    const promptText = enabled
      ? 'Protect this item and all its contents as read-only in Commander?'
      : 'Remove the custom protection from this item?';
    if (!confirm(promptText)) return;
    try {
      await api('/api/fs/' + action, {
        method:'POST',
        headers:{'Content-Type':'application/json'},
        body:JSON.stringify({path})
      });
      toast(enabled ? 'Protection enabled' : 'Protection removed');
      await loadDirectory(state.path);
    } catch (error) { toast(error.message, true); }
  }
  $('back').addEventListener('click', async () => { const previous = state.history.pop(); if (previous) await loadDirectory(previous); });
  $('up').addEventListener('click', () => navigate(state.path.replace(/\/$/, '').split('/').slice(0, -1).join('/') || '/'));
  $('refresh').addEventListener('click', () => loadDirectory(state.path));
  $('go-path').addEventListener('click', () => navigate($('path').value.trim() || '/'));
  $('path').addEventListener('keydown', e => { if (e.key === 'Enter') navigate($('path').value.trim() || '/'); });
  $('new-folder').addEventListener('click', async () => {
    const name = prompt('New folder name:'); if (!name) return;
    try { await api('/api/fs/mkdir', {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify({path:state.path,name})}); await loadDirectory(state.path); }
    catch (error) { toast(error.message, true); }
  });
  async function renameItem(path, oldName) {
    const name = prompt('Rename to:', oldName); if (!name || name === oldName) return;
    try { await api('/api/fs/rename', {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({path,name})}); await loadDirectory(state.path); }
    catch (error) { toast(error.message, true); }
  }
  async function deleteItem(path, name, type) {
    const isDirectory = type === 'directory';

    const message = isDirectory
      ? 'WARNING: You are about to PERMANENTLY DELETE the folder "' + name + '" and ALL its contents, including every subfolder and file.\\n\\nThis operation is UNRECOVERABLE and CANNOT BE UNDONE.\\n\\nAre you absolutely sure?'
      : 'WARNING: You are about to PERMANENTLY DELETE the file "' + name + '".\\n\\nThis operation is UNRECOVERABLE and CANNOT BE UNDONE.\\n\\nAre you absolutely sure?';

    if (!confirm(message)) return;

    try {
      await api('/api/fs/delete', {
        method:'POST',
        headers:{'Content-Type':'application/json'},
        body:JSON.stringify({path})
      });
      await loadDirectory(state.path);
    } catch (error) {
      toast(error.message, true);
    }
  }
  async function downloadFile(path) {
    try {
      const response = await api('/api/fs/download?path=' + encodeURIComponent(path));
      const blob = await response.blob(); const url = URL.createObjectURL(blob); const a = document.createElement('a');
      a.href = url; a.download = path.split('/').pop(); document.body.append(a); a.click(); a.remove(); URL.revokeObjectURL(url);
    } catch (error) { toast(error.message, true); }
  }
  $('upload').addEventListener('click', () => $('file-input').click());
  $('file-input').addEventListener('change', async e => { await uploadFiles(Array.from(e.target.files || [])); e.target.value = ''; });
  async function uploadFiles(files) {
    for (const file of files) {
      try {
        const existing = await api('/api/fs/list?path=' + encodeURIComponent(state.path));
        if (existing.items.some(item => item.name === file.name) && !confirm(file.name + ' already exists. Overwrite it?')) continue;
        await api('/api/fs/upload?dir=' + encodeURIComponent(state.path) + '&name=' + encodeURIComponent(file.name), {method:'PUT', body:file});
      } catch (error) { toast(file.name + ': ' + error.message, true); }
    }
    await loadDirectory(state.path); toast('Upload complete');
  }
  const dropZone = $('drop-zone');
  ['dragenter','dragover'].forEach(event => dropZone.addEventListener(event, e => { e.preventDefault(); dropZone.classList.add('dragging'); }));
  ['dragleave','drop'].forEach(event => dropZone.addEventListener(event, e => { e.preventDefault(); if (event === 'drop' || !dropZone.contains(e.relatedTarget)) dropZone.classList.remove('dragging'); }));
  dropZone.addEventListener('drop', e => uploadFiles(Array.from(e.dataTransfer.files || [])));

  function mediaUrl(path) {
    return '/api/fs/media?path=' + encodeURIComponent(path);
  }

  function showViewer(title, status) {
    $('modal-title').textContent = title;
    $('editor').classList.add('hidden');
    $('media-viewer').classList.remove('hidden');
    $('save-file').classList.add('hidden');
    $('editor-status').textContent = status || '';
    $('modal').classList.remove('hidden');
    prepareEditorWindow();
  }

  async function openMediaViewer(path, kind) {
    const host = $('media-viewer');
    host.replaceChildren();
    $('editor').classList.add('hidden');
    $('editor').readOnly = true;
    $('save-file').classList.add('hidden');

    const heading = document.createElement('div');
    heading.className = 'viewer-heading';
    heading.textContent = path;
    host.append(heading);

    if (kind === 'image') {
      const image = document.createElement('img');
      image.className = 'image-preview';
      image.alt = path.split('/').pop();
      image.src = mediaUrl(path);
      image.addEventListener('error', () => {
        $('editor-status').textContent = 'This image format is not supported by the browser.';
      });
      host.append(image);
      showViewer(path + ' · IMAGE', 'Image preview · Browser-supported formats');
    } else {
      const video = document.createElement('video');
      video.className = 'video-preview';
      video.controls = true;
      video.preload = 'metadata';
      video.playsInline = true;
      video.src = mediaUrl(path);
      video.addEventListener('error', () => {
        $('editor-status').textContent = 'This video or codec is not supported by the browser.';
      });
      host.append(video);
      showViewer(path + ' · VIDEO', 'Video · Native browser playback · HTTP byte-range streaming');
    }
  }

  async function openRawViewer(path, initialOffset = 0) {
    const host = $('media-viewer');
    host.replaceChildren();
    $('editor').classList.add('hidden');
    $('save-file').classList.add('hidden');

    const heading = document.createElement('div');
    heading.className = 'viewer-heading';
    heading.textContent = path;
    host.append(heading);

    const toolbar = document.createElement('div');
    toolbar.className = 'hex-toolbar';

    const previous = document.createElement('button');
    previous.textContent = 'Previous block';
    const next = document.createElement('button');
    next.textContent = 'Next block';
    const offsetInput = document.createElement('input');
    offsetInput.type = 'number';
    offsetInput.min = '0';
    offsetInput.step = '16';
    offsetInput.value = String(initialOffset);
    offsetInput.setAttribute('aria-label', 'Byte offset');
    const go = document.createElement('button');
    go.textContent = 'Go';
    const search = document.createElement('input');
    search.placeholder = 'Find ASCII in current block';
    search.setAttribute('aria-label', 'Search current block');
    const searchButton = document.createElement('button');
    searchButton.textContent = 'Find';

    toolbar.append(previous, next, offsetInput, go, search, searchButton);
    host.append(toolbar);

    const info = document.createElement('div');
    info.className = 'hex-info';
    host.append(info);

    const output = document.createElement('pre');
    output.className = 'hex-output';
    host.append(output);

    let currentOffset = Math.max(0, Number(initialOffset) || 0);
    let fileSize = 0;

    async function loadBlock(offset) {
      try {
        const result = await api('/api/fs/hex?path=' + encodeURIComponent(path) +
          '&offset=' + encodeURIComponent(offset) + '&length=4096');
        currentOffset = result.offset;
        fileSize = result.size;
        offsetInput.value = String(currentOffset);
        info.textContent = 'Size: ' + formatSize(fileSize) +
          ' · Offset: 0x' + currentOffset.toString(16).toUpperCase() +
          ' (' + currentOffset + ') · ' + result.length + ' bytes';

        const lines = [];
        for (let i = 0; i < result.length; i += 16) {
          const hex = result.hex.slice(i * 2, (i + 16) * 2);
          const bytes = hex.match(/.{1,2}/g) || [];
          const ascii = result.ascii.slice(i, i + 16);
          const offsetText = (currentOffset + i).toString(16).toUpperCase().padStart(8, '0');
          lines.push(offsetText + '  ' +
            bytes.join(' ').padEnd(47, ' ') + '  ' + ascii);
        }
        output.textContent = lines.join('\n') || '(Empty file)';
      } catch (error) {
        output.textContent = 'Unable to read this block: ' + error.message;
      }
    }

    previous.addEventListener('click', () => loadBlock(Math.max(0, currentOffset - 4096)));
    next.addEventListener('click', () => {
      if (currentOffset + 4096 < fileSize) loadBlock(currentOffset + 4096);
    });
    go.addEventListener('click', () => loadBlock(Math.max(0, Number(offsetInput.value) || 0)));
    offsetInput.addEventListener('keydown', event => {
      if (event.key === 'Enter') loadBlock(Math.max(0, Number(offsetInput.value) || 0));
    });
    searchButton.addEventListener('click', () => {
      const needle = search.value;
      if (!needle) return;
      const index = output.textContent.toLowerCase().indexOf(needle.toLowerCase());
      info.textContent = index >= 0
        ? 'Text found in the displayed block.'
        : 'Text not found in the displayed block.';
    });

    await loadBlock(currentOffset);
    showViewer(path + ' · RAW HEX', 'Read-only binary viewer · 4 KB blocks');
  }

  function openFile(path, protectedFile = false) {
    const ext = path.split('.').pop().toLowerCase();
    const images = ['jpg','jpeg','png','gif','webp','bmp','svg','ico','avif','apng','tif','tiff'];
    const videos = ['mp4','m4v','mov','webm','ogv','ogg','mkv','avi','mpeg','mpg','m2v','3gp','ts'];
    const text = [
      'txt','log','cfg','conf','ini','json','js','mjs','cjs','css','html','htm',
      'xml','yaml','yml','toml','py','sh','bash','zsh','md','csv','tsv','sql',
      'c','h','cpp','hpp','rs','go','java','properties','service','socket'
    ];

    if (images.includes(ext)) return openMediaViewer(path, 'image');
    if (videos.includes(ext)) return openMediaViewer(path, 'video');
    if (text.includes(ext)) return openEditor(path, protectedFile);
    return openRawViewer(path);
  }

  async function openEditor(path, protectedFile = false) {
    try {
      const data = await api('/api/fs/read?path=' + encodeURIComponent(path));
      const protection = data.protection || {};
      const normalizedPath = String(data.path || path).replace(/\/+$/, '');
      const permanent = !!protection.permanent || normalizedPath === '/usr/prog/app_startup.sh';
      const isProtected = permanent || protectedFile || !!protection.protected;

      state.editPath = data.path || path;
      state.editProtected = isProtected;

      if (permanent) {
        alert('PERMANENT SYSTEM PROTECTION: app_startup.sh is a critical printer startup file. It can only be viewed, never modified through Commander.');
      }

      $('media-viewer').classList.add('hidden');
      $('editor').classList.remove('hidden');
      $('save-file').classList.remove('hidden');
      $('modal-title').textContent = permanent
        ? (data.path || path) + ' · READ ONLY · SYSTEM FILE'
        : (data.path || path) + (isProtected ? ' · READ ONLY' : '');
      $('editor').value = data.content;
      $('editor').readOnly = isProtected;
      $('save-file').disabled = isProtected;
      $('editor-status').textContent = permanent
        ? 'READ ONLY · SYSTEM FILE'
        : isProtected ? 'Read-only protected file' : 'UTF-8 · 2 MB limit';
      await prepareEditorWindow();
      $('modal').classList.remove('hidden');
    } catch (error) { toast(error.message, true); }
  }
  $('modal-close').addEventListener('click', () => {
    $('modal').classList.add('hidden');
    $('editor').classList.remove('hidden');
    $('media-viewer').classList.add('hidden');
    $('media-viewer').replaceChildren();
    $('editor').readOnly = false;
    $('save-file').classList.remove('hidden');
    $('save-file').disabled = false;
    state.editPath = null; state.editProtected = false;
  });
  $('save-file').addEventListener('click', async () => {
    if (!state.editPath || state.editProtected) return;
    try { await api('/api/fs/write?path=' + encodeURIComponent(state.editPath), {method:'PUT',headers:{'Content-Type':'text/plain; charset=utf-8'},body:$('editor').value}); $('editor-status').textContent = 'Saved'; toast('File saved'); await loadDirectory(state.path); }
    catch (error) { $('editor-status').textContent = error.message; toast(error.message, true); }
  });

  function createTerminal(mode = 'ssh', tool = '', label = '') {
    if (typeof window.Terminal !== 'function') { toast('Terminal library could not load. Check browser internet access.', true); return; }
    const id = 'term-' + Date.now() + '-' + Math.floor(Math.random() * 10000);
    const terminal = new window.Terminal({cursorBlink:true,convertEol:true,scrollback:5000,fontFamily:'Consolas, "Liberation Mono", monospace',fontSize:15,theme:{background:'#090d12',foreground:'#d7e0ea',cursor:'#e7edf5',green:'#50d890',blue:'#6aaeff'}});
    const pane = document.createElement('div'); pane.className = 'terminal-pane'; pane.id = id;
    $('terminal-host').append(pane); terminal.open(pane);
    // Windows-like clipboard keys. Returning false lets the browser fire its native
    // copy/paste events, which xterm handles (works over plain HTTP too).
    terminal.attachCustomKeyEventHandler(e => {
      if (!e.ctrlKey || e.altKey || e.metaKey) return true;
      const key = e.key.toLowerCase();
      if (key === 'v') return false;
      if (key === 'c' && terminal.hasSelection()) {
        if (e.shiftKey) { if (e.type === 'keydown') { e.preventDefault(); document.execCommand('copy'); } }
        // Clear afterwards, so the next Ctrl+C interrupts the running command.
        if (e.type === 'keydown') setTimeout(() => terminal.clearSelection(), 100);
        return false;
      }
      return true;
    });
    pane.addEventListener('mousedown', () => terminal.focus());
    // tmux draws its own right-click menu: suppress the browser one.
    if (mode === 'tmux') pane.addEventListener('contextmenu', e => e.preventDefault());
    pane.addEventListener('click', () => terminal.focus());
    const tab = document.createElement('button'); tab.className = 'terminal-tab'; tab.innerHTML = (label || (mode === 'tmux' ? 'tmux' : 'SSH')) + ' <span class="close">×</span>';
    tab.addEventListener('click', e => { if (e.target.classList.contains('close')) { closeTerminal(id); return; } activateTerminal(id); });
    $('terminal-tabs').append(tab);
    const wsProto = location.protocol === 'https:' ? 'wss:' : 'ws:';
    const ws = new WebSocket(wsProto + '//' + location.host + '/ws/terminal?cwd=' + encodeURIComponent(state.path) + '&mode=' + encodeURIComponent(mode) + (tool ? '&tool=' + encodeURIComponent(tool) : '')); ws.binaryType = 'arraybuffer';
    const entry = {id,term:terminal,pane,tab,ws,tmux:mode === 'tmux'}; state.terminals.push(entry); activateTerminal(id);
    ws.onopen = () => {
      $('terminal-status').textContent = mode === 'tmux' ? 'Connected · tmux session' : 'Connected · local shell';
      terminal.focus();
      sendResize(entry);
    };
    ws.onmessage = event => terminal.write(typeof event.data === 'string' ? event.data : new Uint8Array(event.data));
    ws.onerror = () => $('terminal-status').textContent = 'Terminal connection error';
    ws.onclose = () => $('terminal-status').textContent = 'Terminal disconnected';
    terminal.onData(data => { if (ws.readyState === WebSocket.OPEN) ws.send(data); });
    terminal.onResize(() => sendResize(entry));
    return entry;
  }
  function activeTerminalEntry() {
    return state.terminals.find(t => t.id === state.activeTerminal);
  }
  function updateTerminalControls() {
    const item = activeTerminalEntry();
    const enabled = !!(item && item.tmux);
    ['split-vertical','split-horizontal','close-split','detach-tmux'].forEach(id => {
      $(id).disabled = !enabled;
    });
  }
  function sendTmuxKey(key) {
    const item = activeTerminalEntry();
    if (!item || !item.tmux) {
      toast('Select an attached tmux terminal first.', true);
      return false;
    }
    if (item.ws.readyState !== WebSocket.OPEN) {
      toast('Terminal is not connected.', true);
      return false;
    }
    if (!['%', '"', 'd', 'x'].includes(key)) return false;
    item.ws.send('\x02');
    setTimeout(() => {
      if (item.ws.readyState === WebSocket.OPEN) item.ws.send(key);
    }, 100);
    return true;
  }
  function sendResize(entry) {
    if (!entry || entry.ws.readyState !== WebSocket.OPEN) return;
    entry.ws.send(JSON.stringify({type:'resize', rows:entry.term.rows, cols:entry.term.cols}));
  }
  function fitActiveTerminal() {
    // Deferred so the pane is visible and has its final size.
    requestAnimationFrame(() => {
      const item = activeTerminalEntry();
      if (!item || !item.pane.clientWidth || !item.pane.clientHeight) return;
      const screen = item.pane.querySelector('.xterm-screen');
      if (!screen || !screen.clientWidth || !screen.clientHeight) return;
      const cellWidth = screen.clientWidth / item.term.cols;
      const cellHeight = screen.clientHeight / item.term.rows;
      const cols = Math.max(20, Math.floor((item.pane.clientWidth - 16) / cellWidth));
      const rows = Math.max(5, Math.floor(item.pane.clientHeight / cellHeight));
      if (cols !== item.term.cols || rows !== item.term.rows) item.term.resize(cols, rows);
      sendResize(item);
    });
  }
  function activateTerminal(id) {
    state.activeTerminal = id;
    state.terminals.forEach(t => {
      t.pane.classList.toggle('active', t.id === id);
      t.tab.classList.toggle('active', t.id === id);
    });
    updateTerminalControls(); fitActiveTerminal();
    const item = activeTerminalEntry();
    if (item) item.term.focus();
  }
  function closeTerminal(id) {
    const index = state.terminals.findIndex(t => t.id === id);
    if (index < 0) return;
    const [item] = state.terminals.splice(index, 1);
    try { item.ws.close(); } catch (_) {}
    item.term.dispose(); item.pane.remove(); item.tab.remove();
    if (state.activeTerminal !== id) return;
    const next = state.terminals[Math.min(index, state.terminals.length - 1)];
    if (next) activateTerminal(next.id);
    else { state.activeTerminal = null; updateTerminalControls(); $('terminal-status').textContent = 'Terminal not started'; }
  }
  document.querySelectorAll('.tool-card').forEach(card => card.addEventListener('click', () => {
    // Show the terminal view first (without opening the default shell), so xterm can measure itself.
    document.querySelectorAll('.main-tab').forEach(t => t.classList.toggle('active', t.dataset.view === 'terminal'));
    ['explorer','tools','plugins','settings','terminal'].forEach(v => $(v + '-view').classList.toggle('hidden', v !== 'terminal'));
    createTerminal('ssh', card.dataset.tool, card.dataset.label);
  }));
  var plData = null, plFilter = 'all';
  const PL_FILTERS = [
    ['all', 'Tutti', p => true],
    ['inst', 'Installati', p => p.installed],
    ['upd', 'Da aggiornare', p => p.update === 'update'],
    ['out', 'Fuori catalogo', p => p.installed && !p.catalog],
    ['avail', 'Disponibili', p => !p.installed],
    ['broken', 'Rotti', p => p.state === 'BROKEN']
  ];
  function plEl(tag, cls, text) {
    const e = document.createElement(tag);
    if (cls) e.className = cls;
    if (text !== undefined) e.textContent = text;
    return e;
  }
  function renderPlugins() {
    const tiles = $('pl-tiles'), grid = $('pl-grid');
    tiles.replaceChildren(); grid.replaceChildren();
    PL_FILTERS.forEach(([key, label, test]) => {
      const t = plEl('button', 'pl-tile' + (key === plFilter ? ' active' : ''));
      const n = key === 'upd' && !plData.checked ? '?' : plData.plugins.filter(test).length;
      t.append(plEl('strong', '', n), plEl('small', '', label));
      t.addEventListener('click', () => { plFilter = key; renderPlugins(); });
      tiles.append(t);
    });
    plData.plugins.filter(PL_FILTERS.find(x => x[0] === plFilter)[2]).forEach(p => {
      const card = plEl('div', 'pl-card'), badges = plEl('div', 'pl-badges');
      const badge = (text, color) => badges.append(plEl('span', 'pl-badge ' + color, text));
      if (!p.installed) badge('Non installato', 'blue');
      else {
        badge(p.state, p.state === 'BROKEN' ? 'red' : p.state === 'enabled' ? 'green' : 'gray');
        if (!p.catalog) badge('Fuori catalogo', 'orange');
        if (p.otherOrigin) badge('Origine diversa', 'orange');
        if (p.update === 'ok') badge('Aggiornato', 'green');
        if (p.update === 'update') badge('Da aggiornare', 'orange');
        if (p.update === 'ahead') badge('Locale avanti', 'blue');
        if (p.update === 'unknown') badge('Non verificabile', 'gray');
        if (p.dirty) badge('Modificato in locale', 'red');
      }
      card.append(plEl('h3', '', p.name), badges, plEl('p', '', p.description));
      const meta = p.installed ? p.id + ' · v' + p.version + (p.commit ? ' · ' + p.commit : '') : p.id;
      card.append(plEl('small', '', meta), plEl('small', '', p.url || 'Solo locale'));
      card.append(plButtons(p));
      grid.append(card);
    });
  }
  async function loadPlugins(check) {
    $('pl-msg').textContent = check ? 'Controllo i repo...' : 'Carico...';
    $('pl-reload').disabled = $('pl-check').disabled = true;
    try {
      const r = await fetch('/api/plugins' + (check ? '?check=1' : ''), {credentials: 'same-origin'});
      const data = await r.json();
      if (!r.ok) throw new Error(data.error || r.status);
      plData = data;
      renderPlugins();
      $('pl-msg').textContent = data.catalogOk ? '' : 'Catalogo non leggibile';
    } catch (e) {
      $('pl-msg').textContent = 'Errore: ' + e.message;
    }
    $('pl-reload').disabled = $('pl-check').disabled = false;
  }
  var plBusy = false;
  function plButtons(p) {
    const row = plEl('div', 'pl-actions');
    const add = (label, action, cls) => {
      const b = plEl('button', cls || '', label);
      b.addEventListener('click', () => plAction(p, action, label));
      row.append(b);
    };
    if (!p.installed) { add('Installa', 'install', 'primary'); return row; }
    if (p.id === 'opencreator-commander') {
      if (p.update === 'update') add('Aggiorna', 'update', 'primary');
      if (p.dirty) add('Ripristina e aggiorna', 'fix');
      add('Log', 'logs');
      return row;
    }
    if (p.update === 'update') add('Aggiorna', 'update', 'primary');
    if (p.dirty) add('Ripristina e aggiorna', 'fix');
    if (p.state === 'enabled') add('Disattiva', 'disable');
    if (p.state === 'disabled') add('Attiva', 'enable');
    add('Riavvia', 'restart');
    add('Log', 'logs');
    add('Rimuovi', 'remove', 'pl-danger');
    return row;
  }
  function plOutput(title, text) {
    const back = plEl('div', 'pl-modal'), box = plEl('div', 'pl-box');
    const close = plEl('button', '', 'Chiudi');
    close.addEventListener('click', () => back.remove());
    box.append(plEl('strong', '', title), plEl('pre', '', text), close);
    back.append(box);
    document.body.append(back);
  }
  async function plAction(p, action, label, force) {
    if (plBusy) return;
    if (action !== 'logs' && !force) {
      let msg = label + ' ' + p.name + '?\nPotrebbe riavviare Klipper e Moonraker.';
      if (action === 'fix') msg += '\nLe modifiche locali finiscono in git stash.';
      if (!confirm(msg)) return;
    }
    plBusy = true;
    $('pl-msg').textContent = label + ' ' + p.name + ' in corso...';
    let data;
    try {
      const r = await fetch('/api/plugins/action', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({id: p.id, action: action, force: !!force})});
      data = await r.json();
      if (!r.ok) throw new Error(data.error || r.status);
    } catch (e) {
      data = {ok: false, output: 'Errore: ' + e.message};
    }
    plBusy = false;
    $('pl-msg').textContent = '';
    if (data.needForce) {
      if (confirm('Non riesco a leggere lo stato della stampa.\nSei sicuro che la stampante sia ferma?')) plAction(p, action, label, true);
      return;
    }
    plOutput((data.ok ? 'OK - ' : 'ERRORE - ') + label + ' ' + p.name, data.output || '');
    if (data.ok && p.id === 'opencreator-commander' && action !== 'logs') {
      plBusy = true;
      setTimeout(() => location.reload(), 60000);
      return;
    }
    if (action !== 'logs') loadPlugins(plData.checked);
  }
  $('pl-reload').addEventListener('click', () => loadPlugins(false));
  $('pl-check').addEventListener('click', () => loadPlugins(true));
  $('new-terminal').addEventListener('click', () => createTerminal('ssh'));
  $('new-tmux').addEventListener('click', () => createTerminal('tmux'));
  $('split-vertical').addEventListener('click', () => sendTmuxKey('%'));
  $('split-horizontal').addEventListener('click', () => sendTmuxKey('"'));
  // Ctrl+B x: tmux asks y/n in the terminal, so give it back the keyboard focus.
  $('close-split').addEventListener('click', () => { if (sendTmuxKey('x')) activeTerminalEntry().term.focus(); });
  $('detach-tmux').addEventListener('click', () => sendTmuxKey('d'));
  $('clear-terminal').addEventListener('click', () => { const item = activeTerminalEntry(); if (item) item.term.clear(); });
  window.addEventListener('resize', fitActiveTerminal);
})();
