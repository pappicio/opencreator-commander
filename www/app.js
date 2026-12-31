(() => {
  const $ = (id) => document.getElementById(id);
  const state = { path: '/usr/data/opencreator/', history: [], terminals: [], activeTerminal: null, editPath: null, editProtected: false, warnedProgramDir: false, selectedItem: null };
  const login = $('login'), app = $('app');

  // ---- Languages: one file each, www/languages/<code>.json, and the uploaded ones in the data folder.
  // What a language does not have is shown in English. Texts only ever go to textContent and attributes, never to HTML.
  const LANGUAGE_MAX = 256 * 1024;
  let english = {}, pack = {code: 'en', name: 'English', native_name: 'English', interface: {}}, languages = [], languageChoice = '';

  function t(key, values = {}) {
    const text = pack.interface[key] || english[key] || key;
    return text.replace(/\{(\w+)\}/g, (all, name) => name in values ? values[name] : all);
  }
  // A message of the server: it comes in English, and is looked up by its text.
  function serverText(message) {
    const key = Object.keys(english).find(k => k.startsWith('srv_') && english[k] === message);
    return key ? t(key) : message;
  }
  // Text that changes while the page runs: it follows the language too.
  function setText(el, key, values = {}) {
    el.dataset.i18n = key; el.i18nValues = values; el.textContent = t(key, values);
  }
  function setPlain(el, text) {
    delete el.dataset.i18n; el.textContent = text;
  }
  function translatePage() {
    document.documentElement.lang = pack.code;
    document.querySelectorAll('[data-i18n]').forEach(el => { el.textContent = t(el.dataset.i18n, el.i18nValues); });
    document.querySelectorAll('[data-i18n-title]').forEach(el => { el.title = t(el.dataset.i18nTitle); });
    updateProtectionToolbar();
    if (plData) renderPlugins();
  }
  function wantedLanguage() {
    const has = code => languages.find(l => l.code.toLowerCase() === code.toLowerCase());
    if (languageChoice && has(languageChoice)) return languageChoice;
    for (const tag of navigator.languages || [navigator.language || 'en']) {
      const found = has(tag) || has(tag.split('-')[0]);
      if (found) return found.code;
    }
    return 'en';
  }
  async function loadLanguage() {
    try {
      if (!Object.keys(english).length) english = (await api('/api/languages/en.json')).interface;
      const data = await api('/api/languages');
      languages = data.languages; languageChoice = data.current;
      const code = wantedLanguage();
      const loaded = await api('/api/languages/' + code + '.json');
      if (loaded && loaded.interface) pack = loaded;
    } catch (error) { console.error('Language not loaded:', error); }
    const select = $('language');
    select.replaceChildren();
    [['', t('language_auto')], ...languages.map(l => [l.code, l.native_name])].forEach(([code, name]) => {
      const option = document.createElement('option'); option.value = code; option.textContent = name; select.append(option);
    });
    select.value = languages.some(l => l.code === languageChoice) ? languageChoice : '';
    translatePage();
  }
  async function chooseLanguage(code) {
    await api('/api/language', {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({language: code})});
    await loadLanguage();
    await loadDirectory(state.path);
  }
  // Always Unicode: UTF-8, or UTF-16 with its mark (the "Unicode" of Notepad). Anything else is refused, not guessed.
  function decodeUnicode(bytes) {
    const kind = bytes[0] === 0xff && bytes[1] === 0xfe ? 'utf-16le' : bytes[0] === 0xfe && bytes[1] === 0xff ? 'utf-16be' : 'utf-8';
    try { return new TextDecoder(kind, {fatal: true}).decode(bytes); }
    catch (_) { throw new Error(t('language_not_utf8')); }
  }
  function readLanguage(text) {
    let data;
    try { data = JSON.parse(text); } catch (error) { throw new Error(t('language_not_json', {error: error.message})); }
    const texts = {};
    const source = data && typeof data === 'object' && data.interface && typeof data.interface === 'object' ? data.interface : {};
    Object.keys(english).forEach(key => { if (typeof source[key] === 'string' && source[key]) texts[key] = source[key]; });
    if (data === null || data.version !== 1 || !Object.keys(texts).length || typeof data.name !== 'string' || !data.name.trim()) throw new Error(t('language_not_ours'));
    if (!/^[a-z]{2,3}(-[A-Za-z0-9]{2,8})?$/.test(data.code || '')) throw new Error(t('language_bad_code'));
    const native = typeof data.native_name === 'string' && data.native_name.trim() ? data.native_name : data.name;
    return {code: data.code, name: data.name.trim().slice(0, 60), native_name: native.trim().slice(0, 60), version: 1, interface: texts};
  }

  function toast(message, error = false) {
    const el = $('toast'); el.textContent = message; el.className = 'toast show' + (error ? ' error' : '');
    clearTimeout(toast.timer); toast.timer = setTimeout(() => el.className = 'toast', 2600);
  }
  async function api(url, options = {}) {
    const response = await fetch(url, { credentials: 'same-origin', ...options });
    const type = response.headers.get('content-type') || '';
    if (!response.ok) {
      let message = response.statusText;
      if (type.includes('application/json')) { const data = await response.json(); message = data.error ? serverText(data.error) : message; }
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
    } catch (error) { $('login-error').textContent = error.message || t('connect_failed'); }
  });
  $('logout').addEventListener('click', async () => {
    try { await fetch('/api/logout', {method:'POST', credentials:'same-origin'}); } catch (_) {}
    lockApp();
  });
  restoreSavedCredentials();

  // Restore an existing authenticated session after page reload.
  (async function restoreSession() {
    await loadLanguage();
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
      toast(t('window_save_failed', {error: error.message}), true);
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
      toast(t('settings_load_failed', {error: error.message}), true);
    }
    updateSettingsControls(uiSettings);
    setText($('settings-status'), 'settings_loaded');
  }

  ['color-rw', 'color-ro', 'color-system', 'font-base', 'font-labels', 'font-buttons'].forEach(id => {
    $('setting-' + id).addEventListener('input', () => {
      const current = readSettingsControls();
      ['base', 'labels', 'buttons'].forEach(key => {
        $('setting-font-' + key + '-value').textContent = current['font_' + key] + ' px';
      });
      applyUiSettings(current);
      setText($('settings-status'), 'settings_unsaved');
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
      setText($('settings-status'), 'settings_saved');
      toast(t('settings_saved'));
    } catch (error) {
      toast(t('settings_save_failed', {error: error.message}), true);
    }
  });

  $('settings-reset').addEventListener('click', () => {
    updateSettingsControls({...DEFAULT_UI_SETTINGS});
    setText($('settings-status'), 'settings_defaults');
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
        alert(t('usrprog_warning'));
      }
      state.path = data.path;
      state.selectedItem = null;
      updateProtectionToolbar();
      hideProtectionMenu();
      const currentProtection = data.protection || {protected:false};
      $('path').value = data.path; renderBreadcrumbs(data.path);
      $('new-folder').disabled = !!currentProtection.protected;
      $('upload').disabled = !!currentProtection.protected;
      setText($('file-count'), 'items', {n: data.items.length});
      setPlain($('current-status'), data.path + (currentProtection.protected ? ' · ' + t('readonly_suffix') : ''));
      const body = $('file-list'); body.replaceChildren();
      if (!data.items.length) { const row = document.createElement('tr'); const cell = document.createElement('td'); cell.colSpan = 6; cell.className = 'empty'; setText(cell, 'folder_empty'); row.append(cell); body.append(row); }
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
      ? t('badge_permanent')
      : item.system
        ? t('badge_system')
        : item.custom_root
          ? t('badge_custom')
          : item.protected
            ? t('badge_inherited')
            : t('badge_writable');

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
    type.textContent = english['type_' + item.type] ? t('type_' + item.type) : item.type;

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

    if (item.type === 'directory') addAction(actionWrap, t('open'), () => navigate(item.path));
    else {
      addAction(actionWrap, t('open'), () => openFile(item.path, !!item.protected));
      addAction(actionWrap, t('download'), () => downloadFile(item.path));
    }

    {
      const permanent = !!item.permanent || item.path === '/usr/prog/app_startup.sh';
      const canChangeProtection = !permanent && !item.system && (!item.protected || !!item.custom_root);
      const protectionButton = document.createElement('button');

      protectionButton.textContent = permanent || item.system
        ? t('ro_system')
        : item.custom_root ? t('unprotect') : t('protect');

      protectionButton.disabled = !canChangeProtection;
      protectionButton.title = permanent || item.system
        ? t('prot_permanent')
        : item.custom_root
          ? t('prot_remove')
          : item.protected
            ? t('prot_inherited')
            : t('prot_add');

      protectionButton.addEventListener('click', () => {
        if (canChangeProtection) changeProtection(item.path, !item.custom_root);
      });

      actionWrap.append(protectionButton);
    }

    if (!item.protected) {
      addAction(actionWrap, t('rename'), () => renameItem(item.path, item.name));
      addAction(actionWrap, t('delete'), () => deleteItem(item.path, item.name, item.type));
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
      button.textContent = t('ro_protect');
      button.title = t('select_item');
      return;
    }

    if (item.system || item.permanent) {
      button.disabled = true;
      button.textContent = t('ro_system');
      button.title = t('prot_system_fixed');
    } else if (item.custom_root) {
      button.disabled = false;
      button.textContent = t('ro_remove');
      button.title = t('prot_remove');
    } else if (item.protected) {
      button.disabled = true;
      button.textContent = t('ro_inherited');
      button.title = t('prot_parent');
    } else {
      button.disabled = false;
      button.textContent = t('ro_protect');
      button.title = t('prot_selected');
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
      addMenuItem(t('open'), () => navigate(item.path));
    } else {
      addMenuItem(t('open'), () => openFile(item.path));
      addMenuItem(t('open_image'), () => openMediaViewer(item.path, 'image'));
      addMenuItem(t('open_video'), () => openMediaViewer(item.path, 'video'));
      addMenuItem(t('open_text'), () => openEditor(item.path, !!item.protected));
      addMenuItem(t('open_raw'), () => openRawViewer(item.path));
      addMenuItem(t('download'), () => downloadFile(item.path), false, true);
    }

    addMenuItem(t('rename'), () => renameItem(item.path, item.name), !mutable, true);
    addMenuItem(t('delete'), () => deleteItem(item.path, item.name, item.type), !mutable);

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
      ? t('protect_confirm')
      : t('unprotect_confirm');
    if (!confirm(promptText)) return;
    try {
      await api('/api/fs/' + action, {
        method:'POST',
        headers:{'Content-Type':'application/json'},
        body:JSON.stringify({path})
      });
      toast(enabled ? t('prot_enabled') : t('prot_removed'));
      await loadDirectory(state.path);
    } catch (error) { toast(error.message, true); }
  }
  $('back').addEventListener('click', async () => { const previous = state.history.pop(); if (previous) await loadDirectory(previous); });
  $('up').addEventListener('click', () => navigate(state.path.replace(/\/$/, '').split('/').slice(0, -1).join('/') || '/'));
  $('refresh').addEventListener('click', () => loadDirectory(state.path));
  $('go-path').addEventListener('click', () => navigate($('path').value.trim() || '/'));
  $('path').addEventListener('keydown', e => { if (e.key === 'Enter') navigate($('path').value.trim() || '/'); });
  $('new-folder').addEventListener('click', async () => {
    const name = prompt(t('new_folder_name')); if (!name) return;
    try { await api('/api/fs/mkdir', {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify({path:state.path,name})}); await loadDirectory(state.path); }
    catch (error) { toast(error.message, true); }
  });
  async function renameItem(path, oldName) {
    const name = prompt(t('rename_to'), oldName); if (!name || name === oldName) return;
    try { await api('/api/fs/rename', {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({path,name})}); await loadDirectory(state.path); }
    catch (error) { toast(error.message, true); }
  }
  async function deleteItem(path, name, type) {
    const isDirectory = type === 'directory';

    const message = t(isDirectory ? 'delete_folder_confirm' : 'delete_file_confirm', {name});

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
        if (existing.items.some(item => item.name === file.name) && !confirm(t('overwrite_confirm', {name: file.name}))) continue;
        await api('/api/fs/upload?dir=' + encodeURIComponent(state.path) + '&name=' + encodeURIComponent(file.name), {method:'PUT', body:file});
      } catch (error) { toast(file.name + ': ' + error.message, true); }
    }
    await loadDirectory(state.path); toast(t('upload_done'));
  }
  const dropZone = $('drop-zone');
  ['dragenter','dragover'].forEach(event => dropZone.addEventListener(event, e => { e.preventDefault(); dropZone.classList.add('dragging'); }));
  ['dragleave','drop'].forEach(event => dropZone.addEventListener(event, e => { e.preventDefault(); if (event === 'drop' || !dropZone.contains(e.relatedTarget)) dropZone.classList.remove('dragging'); }));
  dropZone.addEventListener('drop', e => uploadFiles(Array.from(e.dataTransfer.files || [])));

  function mediaUrl(path) {
    return '/api/fs/media?path=' + encodeURIComponent(path);
  }

  function showViewer(title, status) {
    setPlain($('modal-title'), title);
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
        $('editor-status').textContent = t('image_unsupported');
      });
      host.append(image);
      showViewer(path + ' · ' + t('image_title'), t('image_info'));
    } else {
      const video = document.createElement('video');
      video.className = 'video-preview';
      video.controls = true;
      video.preload = 'metadata';
      video.playsInline = true;
      video.src = mediaUrl(path);
      video.addEventListener('error', () => {
        $('editor-status').textContent = t('video_unsupported');
      });
      host.append(video);
      showViewer(path + ' · ' + t('video_title'), t('video_info'));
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
    previous.textContent = t('hex_previous');
    const next = document.createElement('button');
    next.textContent = t('hex_next');
    const offsetInput = document.createElement('input');
    offsetInput.type = 'number';
    offsetInput.min = '0';
    offsetInput.step = '16';
    offsetInput.value = String(initialOffset);
    offsetInput.setAttribute('aria-label', t('hex_offset'));
    const go = document.createElement('button');
    go.textContent = t('go');
    const search = document.createElement('input');
    search.placeholder = t('hex_find_hint');
    search.setAttribute('aria-label', t('hex_find_hint'));
    const searchButton = document.createElement('button');
    searchButton.textContent = t('hex_find');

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
        info.textContent = t('hex_info', {size: formatSize(fileSize), hex: currentOffset.toString(16).toUpperCase(), offset: currentOffset, n: result.length});

        const lines = [];
        for (let i = 0; i < result.length; i += 16) {
          const hex = result.hex.slice(i * 2, (i + 16) * 2);
          const bytes = hex.match(/.{1,2}/g) || [];
          const ascii = result.ascii.slice(i, i + 16);
          const offsetText = (currentOffset + i).toString(16).toUpperCase().padStart(8, '0');
          lines.push(offsetText + '  ' +
            bytes.join(' ').padEnd(47, ' ') + '  ' + ascii);
        }
        output.textContent = lines.join('\n') || t('hex_empty');
      } catch (error) {
        output.textContent = t('hex_failed', {error: error.message});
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
        ? t('hex_found')
        : t('hex_not_found');
    });

    await loadBlock(currentOffset);
    showViewer(path + ' · ' + t('hex_title'), t('hex_status'));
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
        alert(t('startup_warning'));
      }

      $('media-viewer').classList.add('hidden');
      $('editor').classList.remove('hidden');
      $('save-file').classList.remove('hidden');
      setPlain($('modal-title'), permanent
        ? (data.path || path) + ' · ' + t('read_only') + ' · ' + t('system_file')
        : (data.path || path) + (isProtected ? ' · ' + t('read_only') : ''));
      $('editor').value = data.content;
      $('editor').readOnly = isProtected;
      $('save-file').disabled = isProtected;
      $('editor-status').textContent = permanent
        ? t('read_only') + ' · ' + t('system_file')
        : isProtected ? t('read_only_file') : t('editor_info');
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
    try { await api('/api/fs/write?path=' + encodeURIComponent(state.editPath), {method:'PUT',headers:{'Content-Type':'text/plain; charset=utf-8'},body:$('editor').value}); $('editor-status').textContent = t('saved'); toast(t('file_saved')); await loadDirectory(state.path); }
    catch (error) { $('editor-status').textContent = error.message; toast(error.message, true); }
  });

  function createTerminal(mode = 'ssh', tool = '', label = '') {
    if (typeof window.Terminal !== 'function') { toast(t('term_no_library'), true); return; }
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
    const tab = document.createElement('button'); tab.className = 'terminal-tab'; const cross = document.createElement('span'); cross.className = 'close'; cross.textContent = '×'; tab.append((label || (mode === 'tmux' ? 'tmux' : 'SSH')) + ' ', cross);
    tab.addEventListener('click', e => { if (e.target.classList.contains('close')) { closeTerminal(id); return; } activateTerminal(id); });
    $('terminal-tabs').append(tab);
    const wsProto = location.protocol === 'https:' ? 'wss:' : 'ws:';
    const ws = new WebSocket(wsProto + '//' + location.host + '/ws/terminal?cwd=' + encodeURIComponent(state.path) + '&mode=' + encodeURIComponent(mode) + (tool ? '&tool=' + encodeURIComponent(tool) : '')); ws.binaryType = 'arraybuffer';
    const entry = {id,term:terminal,pane,tab,ws,tmux:mode === 'tmux'}; state.terminals.push(entry); activateTerminal(id);
    ws.onopen = () => {
      setText($('terminal-status'), mode === 'tmux' ? 'term_tmux' : 'term_shell');
      terminal.focus();
      sendResize(entry);
    };
    ws.onmessage = event => terminal.write(typeof event.data === 'string' ? event.data : new Uint8Array(event.data));
    ws.onerror = () => setText($('terminal-status'), 'term_error');
    ws.onclose = () => setText($('terminal-status'), 'term_closed');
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
      toast(t('term_select_tmux'), true);
      return false;
    }
    if (item.ws.readyState !== WebSocket.OPEN) {
      toast(t('term_not_connected'), true);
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
    else { state.activeTerminal = null; updateTerminalControls(); setText($('terminal-status'), 'term_not_started'); }
  }
  document.querySelectorAll('.tool-card').forEach(card => card.addEventListener('click', () => {
    // Show the terminal view first (without opening the default shell), so xterm can measure itself.
    document.querySelectorAll('.main-tab').forEach(t => t.classList.toggle('active', t.dataset.view === 'terminal'));
    ['explorer','tools','plugins','settings','terminal'].forEach(v => $(v + '-view').classList.toggle('hidden', v !== 'terminal'));
    createTerminal('ssh', card.dataset.tool, t('tool_' + card.dataset.tool));
  }));
  var plData = null, plFilter = 'all';
  const PL_FILTERS = [
    ['all', 'pl_all', p => true],
    ['inst', 'pl_installed', p => p.installed],
    ['upd', 'pl_to_update', p => p.update === 'update'],
    ['out', 'pl_outside', p => p.installed && !p.catalog],
    ['avail', 'pl_available', p => !p.installed],
    ['broken', 'pl_broken', p => p.state === 'BROKEN']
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
      const tile = plEl('button', 'pl-tile' + (key === plFilter ? ' active' : ''));
      const n = key === 'upd' && !plData.checked ? '?' : plData.plugins.filter(test).length;
      tile.append(plEl('strong', '', n), plEl('small', '', t(label)));
      tile.addEventListener('click', () => { plFilter = key; renderPlugins(); });
      tiles.append(tile);
    });
    plData.plugins.filter(PL_FILTERS.find(x => x[0] === plFilter)[2]).forEach(p => {
      const card = plEl('div', 'pl-card'), badges = plEl('div', 'pl-badges');
      const badge = (text, color) => badges.append(plEl('span', 'pl-badge ' + color, text));
      if (!p.installed) badge(t('pl_not_installed'), 'blue');
      else {
        badge(english['pl_state_' + String(p.state).toLowerCase()] ? t('pl_state_' + p.state.toLowerCase()) : p.state, p.state === 'BROKEN' ? 'red' : p.state === 'enabled' ? 'green' : 'gray');
        if (!p.catalog) badge(t('pl_b_outside'), 'orange');
        if (p.otherOrigin) badge(t('pl_b_origin'), 'orange');
        if (p.update === 'ok') badge(t('pl_b_ok'), 'green');
        if (p.update === 'update') badge(t('pl_b_update'), 'orange');
        if (p.update === 'ahead') badge(t('pl_b_ahead'), 'blue');
        if (p.update === 'unknown') badge(t('pl_b_unknown'), 'gray');
        if (p.dirty) badge(t('pl_b_dirty'), 'red');
      }
      card.append(plEl('h3', '', p.name), badges, plEl('p', '', p.description));
      const meta = p.installed ? p.id + ' · v' + p.version + (p.commit ? ' · ' + p.commit : '') : p.id;
      card.append(plEl('small', '', meta), plEl('small', '', p.url || t('pl_local')));
      card.append(plButtons(p));
      grid.append(card);
    });
  }
  async function loadPlugins(check) {
    setText($('pl-msg'), check ? 'pl_checking' : 'pl_loading');
    $('pl-reload').disabled = $('pl-check').disabled = true;
    try {
      const r = await fetch('/api/plugins' + (check ? '?check=1' : ''), {credentials: 'same-origin'});
      const data = await r.json();
      if (!r.ok) throw new Error(data.error ? serverText(data.error) : r.status);
      plData = data;
      renderPlugins();
      if (data.catalogOk) setPlain($('pl-msg'), ''); else setText($('pl-msg'), 'pl_no_catalog');
    } catch (e) {
      setText($('pl-msg'), 'error_prefix', {error: e.message});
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
    if (!p.installed) { add(t('pl_install'), 'install', 'primary'); return row; }
    if (p.id === 'opencreator-commander') {
      if (p.update === 'update') add(t('pl_update'), 'update', 'primary');
      if (p.dirty) add(t('pl_fix'), 'fix');
      add(t('pl_logs'), 'logs');
      return row;
    }
    if (p.update === 'update') add(t('pl_update'), 'update', 'primary');
    if (p.dirty) add(t('pl_fix'), 'fix');
    if (p.state === 'enabled') add(t('pl_disable'), 'disable');
    if (p.state === 'disabled') add(t('pl_enable'), 'enable');
    add(t('pl_restart'), 'restart');
    add(t('pl_logs'), 'logs');
    add(t('pl_remove'), 'remove', 'pl-danger');
    return row;
  }
  function plOutput(title, text) {
    const back = plEl('div', 'pl-modal'), box = plEl('div', 'pl-box');
    const close = plEl('button', '', t('close'));
    close.addEventListener('click', () => back.remove());
    box.append(plEl('strong', '', title), plEl('pre', '', text), close);
    back.append(box);
    document.body.append(back);
  }
  async function plAction(p, action, label, force) {
    if (plBusy) return;
    if (action !== 'logs' && !force) {
      let msg = t('pl_confirm', {action: label, name: p.name});
      if (action === 'fix') msg += '\n' + t('pl_confirm_fix');
      if (!confirm(msg)) return;
    }
    plBusy = true;
    setText($('pl-msg'), 'pl_running', {action: label, name: p.name});
    let data;
    try {
      const r = await fetch('/api/plugins/action', {method: 'POST', credentials: 'same-origin',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({id: p.id, action: action, force: !!force})});
      data = await r.json();
      if (!r.ok) throw new Error(data.error ? serverText(data.error) : r.status);
    } catch (e) {
      data = {ok: false, output: t('error_prefix', {error: e.message})};
    }
    plBusy = false;
    setPlain($('pl-msg'), '');
    if (data.needForce) {
      if (confirm(t('pl_force'))) plAction(p, action, label, true);
      return;
    }
    plOutput(t(data.ok ? 'pl_result_ok' : 'pl_result_error', {action: label, name: p.name}), serverText(data.output || ''));
    if (data.ok && p.id === 'opencreator-commander' && action !== 'logs') {
      plBusy = true;
      setTimeout(() => location.reload(), 60000);
      return;
    }
    if (action !== 'logs') loadPlugins(plData.checked);
  }
  $('language').addEventListener('change', async event => {
    try { await chooseLanguage(event.target.value); toast(t('language_changed')); }
    catch (error) { toast(error.message, true); }
  });
  $('language-download').addEventListener('click', () => {
    // complete, with English where a text is missing: what is left to translate is in the file
    const data = {code: pack.code, name: pack.name, native_name: pack.native_name, version: 1, interface: {...english}};
    Object.keys(english).forEach(key => { if (pack.interface[key]) data.interface[key] = pack.interface[key]; });
    const url = URL.createObjectURL(new Blob([JSON.stringify(data, null, 2) + '\n'], {type: 'application/json;charset=utf-8'}));
    const a = document.createElement('a'); a.href = url; a.download = 'commander-' + pack.code + '.json';
    document.body.append(a); a.click(); a.remove(); URL.revokeObjectURL(url);
  });
  $('language-upload').addEventListener('click', () => $('language-file').click());
  $('language-file').addEventListener('change', async event => {
    const file = event.target.files[0];
    event.target.value = '';
    if (!file) return;
    try {
      if (file.size > LANGUAGE_MAX * 2) throw new Error(t('language_too_big'));  // UTF-16 takes twice the room
      const language = readLanguage(decodeUnicode(new Uint8Array(await file.arrayBuffer())));
      const body = new TextEncoder().encode(JSON.stringify(language, null, 2) + '\n');
      if (body.length > LANGUAGE_MAX) throw new Error(t('language_too_big'));
      await api('/api/languages', {method: 'POST', headers: {'Content-Type': 'application/json'}, body});
      await chooseLanguage(language.code);
      toast(t('language_uploaded', {name: language.native_name}));
    } catch (error) { toast(error.message, true); }
  });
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
