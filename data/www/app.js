(() => {
  'use strict';

  const DEFAULT_COLOR_PALETTE = [
    { value: '#38bdf8', label: { en: 'Sky Blue', ca: 'Blau cel' } },
    { value: '#f8fafc', label: { en: 'White', ca: 'Blanc' } },
    { value: '#fbbf24', label: { en: 'Warm Amber', ca: 'Ambre' } },
    { value: '#34d399', label: { en: 'Emerald', ca: 'Verd' } },
    { value: '#f43f5e', label: { en: 'Coral Red', ca: 'Vermell' } },
    { value: '#a78bfa', label: { en: 'Violet', ca: 'Violeta' } }
  ];

  const state = {
    lang: 'en',
    activeTab: 'dashboard',
    status: null,
    config: null,
    apps: [],
    expandedAppConfig: {},
    selectedSsid: '',
    selectedSecured: false,
    settingsDirty: false,
    savingLanguage: false,
    toastTimer: null,
    trackMode: 'flight',
    trackRouteResults: [],
    otaInstalling: false,
    preOtaVersion: null,
    otaStartedAt: 0
  };

  const $ = (id) => document.getElementById(id);

  function t(key, vars = {}) {
    const dict = (window.MOSAIC_I18N && window.MOSAIC_I18N[state.lang]) || window.MOSAIC_I18N.en;
    let str = dict[key] ?? window.MOSAIC_I18N.en[key] ?? key;
    for (const [k, v] of Object.entries(vars)) {
      str = str.replaceAll(`{${k}}`, String(v));
    }
    return str;
  }

  function applyTranslations() {
    document.documentElement.lang = state.lang;
    document.querySelectorAll('[data-i18n]').forEach((el) => {
      const key = el.getAttribute('data-i18n');
      el.textContent = t(key);
    });
    document.querySelectorAll('[data-i18n-placeholder]').forEach((el) => {
      const key = el.getAttribute('data-i18n-placeholder');
      el.setAttribute('placeholder', t(key));
    });
    $('langBtnEn').classList.toggle('active', state.lang === 'en');
    $('langBtnCa').classList.toggle('active', state.lang === 'ca');
    updateHostnameHint();
    if (state.status) renderStatus();
    if (state.apps.length) renderApps();
    renderTrackFlightCard();
  }

  function showToast(msg, isError = false) {
    const el = $('toast');
    el.textContent = msg;
    el.classList.toggle('error', isError);
    el.classList.remove('hidden');
    clearTimeout(state.toastTimer);
    state.toastTimer = setTimeout(() => el.classList.add('hidden'), 2600);
  }

  async function api(path, options = {}) {
    const opts = {
      headers: { 'Content-Type': 'application/json' },
      ...options
    };
    const res = await fetch(path, opts);
    const text = await res.text();
    let data = {};
    try {
      data = text ? JSON.parse(text) : {};
    } catch {
      data = { error: text || `HTTP ${res.status}` };
    }
    if (!res.ok) {
      throw new Error(data.error || `HTTP ${res.status}`);
    }
    return data;
  }

  function minsToTimeStr(mins) {
    const m = ((Number(mins) || 0) % 1440 + 1440) % 1440;
    const h = String(Math.floor(m / 60)).padStart(2, '0');
    const mm = String(m % 60).padStart(2, '0');
    return `${h}:${mm}`;
  }

  function timeStrToMins(str) {
    const [h, m] = String(str || '00:00').split(':').map(Number);
    return (Math.max(0, Math.min(23, h || 0)) * 60) + Math.max(0, Math.min(59, m || 0));
  }

  function rssiToBars(rssi) {
    if (rssi >= -55) return 4;
    if (rssi >= -67) return 3;
    if (rssi >= -78) return 2;
    return 1;
  }

  function updateHostnameHint() {
    const host = ($('apHostname')?.value || 'mosaicos').trim() || 'mosaicos';
    if ($('apHostnameHint')) {
      $('apHostnameHint').textContent = t('hostnameHint', { host });
    }
  }

  async function setLanguage(newLang) {
    state.lang = newLang === 'ca' ? 'ca' : 'en';
    state.savingLanguage = true;
    applyTranslations();
    try {
      await api('/api/system/config', {
        method: 'POST',
        body: JSON.stringify({ language: state.lang })
      });
      await refreshAll();
    } catch (err) {
      showToast(t('errorPrefix') + err.message, true);
    } finally {
      state.savingLanguage = false;
    }
  }

  function updateUnsavedBar() {
    const show = Boolean(
      state.settingsDirty &&
      state.status &&
      state.status.mode === 'sta' &&
      state.activeTab === 'settings'
    );
    $('unsavedBar').classList.toggle('hidden', !show);
  }

  function switchTab(tabName) {
    state.activeTab = tabName;
    document.querySelectorAll('.tab-panel').forEach((p) => {
      p.classList.toggle('hidden', p.id !== `tab-${tabName}`);
    });
    document.querySelectorAll('.nav-btn').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.tab === tabName);
    });
    if (tabName === 'settings' && systemMapState.draw) {
      systemMapState.draw();
    }
    updateUnsavedBar();
  }

  function renderStatus() {
    const s = state.status;
    if (!s) return;

    const isAp = s.mode === 'ap';
    $('apView').classList.toggle('hidden', !isAp);
    $('staView').classList.toggle('hidden', isAp);
    $('bottomNav').classList.toggle('hidden', isAp);
    updateUnsavedBar();

    if (!isAp) {
      $('dashPower').checked = Boolean(s.display_power);
      const ceiling = Number(s.brightness_ceiling_pct || 45);
      $('dashBrightness').max = String(ceiling);
      $('dashBrightness').value = String(Math.min(ceiling, Number(s.brightness_pct ?? 35)));
      $('dashBrightnessVal').textContent = `${$('dashBrightness').value}%`;

      $('infoTime').textContent = `${s.current_time_hhmm || '--:--'}:${s.current_seconds || '00'}`;
      $('infoUrl').textContent = `http://${s.hostname}.local`;
      $('infoIp').textContent = s.ip || '—';
      $('infoRssi').textContent = s.rssi ? `${s.rssi} dBm` : '—';
      $('otaCurrentVersion').textContent = `v${s.firmware_version || '0.1.0'}`;
      $('wifiCurrentSsid').textContent = s.wifi_ssid || '—';

      const checkBtn = $('checkOtaBtn');
      const confirmWrap = $('otaConfirmActions');
      const installBtn = $('installOtaBtn');
      if (s.overlay && s.overlay.type === 'ota') {
        state.otaInstalling = true;
        if (!state.preOtaVersion) state.preOtaVersion = s.firmware_version || null;
        if (!state.otaStartedAt) state.otaStartedAt = Date.now();
        const pct = Math.max(0, Math.min(100, Number(s.overlay.progress ?? 0)));
        const rebootIn = Number(s.overlay.reboot_in_s || 0);
        if (rebootIn > 0) {
          renderOtaBanner('ok', t('otaRebootingMsg', { sec: rebootIn }), '', false);
        } else {
          const target = s.overlay.target_version ? `v${s.firmware_version || ''} → v${s.overlay.target_version}` : '';
          renderOtaBanner('checking', t('installingUpdatePct', { pct }), target, false);
        }
        if (checkBtn) checkBtn.disabled = true;
        if (confirmWrap) confirmWrap.classList.add('hidden');
      } else if (state.otaInstalling) {
        if (s.ota_error) {
          state.otaInstalling = false;
          state.otaStartedAt = 0;
          renderOtaBanner('error', t('otaCheckFailedMsg', { error: s.ota_error }), '', false);
          if (checkBtn) checkBtn.disabled = false;
          if (installBtn) {
            installBtn.disabled = false;
            installBtn.textContent = t('confirmInstallBtn');
          }
        } else if (
          (state.preOtaVersion && s.firmware_version && s.firmware_version !== state.preOtaVersion) ||
          (state.otaStartedAt && (Date.now() - state.otaStartedAt) > 5000)
        ) {
          state.otaInstalling = false;
          state.otaStartedAt = 0;
          showToast(t('otaUpdatedToast', { version: s.firmware_version || '' }));
          setTimeout(() => window.location.reload(), 900);
        }
      }

      renderTrackFlightCard();
    }
  }

  function renderApps() {
    const s = state.status;
    const enabledApps = state.apps.filter((a) => a.enabled);

    // Dashboard Active App selector
    const grid = $('activeAppGrid');
    grid.innerHTML = '';
    enabledApps.forEach((app) => {
      const label = (app.name && (app.name[state.lang] || app.name.en)) || app.id;
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = `app-tile ${s && s.active_app === app.id ? 'active' : ''}`;
      btn.innerHTML = `<div class="app-tile-title">${escapeHtml(label)}</div><div class="app-tile-sub mono">v${escapeHtml(app.version || '0.1.0')}</div>`;
      btn.addEventListener('click', () => activateApp(app.id));
      grid.appendChild(btn);
    });

    // Apps tab list
    const list = $('appsList');
    list.innerHTML = '';
    state.apps.forEach((app) => {
      const card = document.createElement('div');
      card.className = 'card';

      const name = (app.name && (app.name[state.lang] || app.name.en)) || app.id;
      const desc = (app.description && (app.description[state.lang] || app.description.en)) || '';
      const isActive = s && s.active_app === app.id;
      const isExpanded = Boolean(state.expandedAppConfig[app.id]);
      const isAlwaysEnabled = Boolean(app.always_enabled || app.id === 'clock');

      const header = document.createElement('div');
      header.className = 'card-header';
      header.innerHTML = `
        <div>
          <div style="display:flex;align-items:center;gap:8px;flex-wrap:wrap;">
            <span class="card-title">${escapeHtml(name)}</span>
            <span class="badge mono">v${escapeHtml(app.version || '0.1.0')}</span>
            ${isAlwaysEnabled ? `<span class="badge">${escapeHtml(t('defaultAppBadge'))}</span>` : ''}
            ${isActive ? `<span class="badge accent">${escapeHtml(t('showingNow'))}</span>` : ''}
          </div>
          <p class="card-desc">${escapeHtml(desc)}</p>
        </div>
        ${isAlwaysEnabled ? '' : `
          <label class="switch" title="${escapeHtml(t('enabledLabel'))}">
            <input type="checkbox" ${app.enabled ? 'checked' : ''} data-toggle-app="${escapeHtml(app.id)}">
            <span class="slider"></span>
          </label>
        `}
      `;
      card.appendChild(header);

      const actions = document.createElement('div');
      actions.style.cssText = 'display:flex;gap:8px;flex-wrap:wrap;margin-top:8px;';

      if (app.enabled && !isActive) {
        const showBtn = document.createElement('button');
        showBtn.type = 'button';
        showBtn.className = 'btn btn-primary btn-sm';
        showBtn.textContent = t('showOnDisplay');
        showBtn.addEventListener('click', () => activateApp(app.id));
        actions.appendChild(showBtn);
      }

      const cfgBtn = document.createElement('button');
      cfgBtn.type = 'button';
      cfgBtn.className = 'btn btn-sm';
      cfgBtn.textContent = isExpanded ? t('hideConfigBtn') : t('configureBtn');
      cfgBtn.addEventListener('click', () => {
        state.expandedAppConfig[app.id] = !state.expandedAppConfig[app.id];
        renderApps();
      });
      actions.appendChild(cfgBtn);
      card.appendChild(actions);

      if (isExpanded) {
        card.appendChild(buildAppConfigForm(app));
      }

      list.appendChild(card);
    });

    list.querySelectorAll('[data-toggle-app]').forEach((input) => {
      input.addEventListener('change', async (e) => {
        const id = e.target.getAttribute('data-toggle-app');
        const enabled = e.target.checked;
        try {
          await api('/api/apps/toggle', {
            method: 'POST',
            body: JSON.stringify({ id, enabled })
          });
          await refreshAll();
        } catch (err) {
          e.target.checked = !enabled;
          showToast(t('errorPrefix') + err.message, true);
        }
      });
    });
  }

  function buildAppConfigForm(app) {
    const wrap = document.createElement('form');
    wrap.style.cssText = 'margin-top:14px;padding-top:12px;border-top:1px solid var(--border);';

    const schema = Array.isArray(app.schema) ? app.schema : [];
    if (!schema.length) {
      const empty = document.createElement('div');
      empty.className = 'field-hint';
      empty.textContent = t('noAppSettings');
      wrap.appendChild(empty);
      return wrap;
    }

    const cfg = app.config || {};
    const depWrappers = [];
    const locText = (obj) => (obj && (obj[state.lang] || obj.en)) || '';
    schema.forEach((field) => {
      const labelText = locText(field.label) || field.key;
      const hintText = locText(field.hint);
      const sectionText = locText(field.section);
      const val = cfg[field.key] !== undefined ? cfg[field.key] : field.default;

      if (sectionText) {
        const sec = document.createElement('div');
        sec.className = 'field-section';
        sec.textContent = sectionText;
        wrap.appendChild(sec);
      }

      let fieldEl = null;

      if (field.type === 'boolean') {
        const block = document.createElement('div');
        block.className = 'field';
        const row = document.createElement('div');
        row.className = 'row';
        row.style.padding = '2px 0';
        row.innerHTML = `
          <span>${escapeHtml(labelText)}</span>
          <label class="switch">
            <input type="checkbox" name="${escapeHtml(field.key)}" ${val ? 'checked' : ''}>
            <span class="slider"></span>
          </label>
        `;
        block.appendChild(row);
        if (hintText) {
          const hint = document.createElement('div');
          hint.className = 'field-hint';
          hint.textContent = hintText;
          block.appendChild(hint);
        }
        wrap.appendChild(block);
        fieldEl = block;
      } else if (field.type === 'color') {
        const palette = (Array.isArray(field.options) && field.options.length > 0)
          ? field.options
          : DEFAULT_COLOR_PALETTE;
        const div = document.createElement('div');
        div.className = 'field';
        const hiddenInput = document.createElement('input');
        hiddenInput.type = 'hidden';
        hiddenInput.name = field.key;
        hiddenInput.value = String(val || field.default || palette[0].value);

        const label = document.createElement('label');
        label.className = 'field-label';
        label.textContent = labelText;

        const swatches = document.createElement('div');
        swatches.className = 'color-swatches';
        palette.forEach((opt) => {
          const colorVal = String(opt.value);
          const optLabel = (opt.label && (opt.label[state.lang] || opt.label.en)) || colorVal;
          const btn = document.createElement('button');
          btn.type = 'button';
          btn.className = `color-swatch ${hiddenInput.value.toLowerCase() === colorVal.toLowerCase() ? 'selected' : ''}`;
          btn.style.backgroundColor = colorVal;
          btn.title = optLabel;
          btn.setAttribute('aria-label', optLabel);
          btn.addEventListener('click', () => {
            hiddenInput.value = colorVal;
            swatches.querySelectorAll('.color-swatch').forEach((s) => s.classList.remove('selected'));
            btn.classList.add('selected');
          });
          swatches.appendChild(btn);
        });

        div.appendChild(label);
        div.appendChild(hiddenInput);
        div.appendChild(swatches);
        wrap.appendChild(div);
        fieldEl = div;
      } else if (field.type === 'location') {
        fieldEl = buildLocationPicker(cfg);
        wrap.appendChild(fieldEl);
      } else if (field.type === 'select') {
        const div = document.createElement('div');
        div.className = 'field';
        const opts = (field.options || []).map((o) => {
          const oLabel = (o.label && (o.label[state.lang] || o.label.en)) || o.value;
          return `<option value="${escapeHtml(o.value)}" ${String(val) === String(o.value) ? 'selected' : ''}>${escapeHtml(oLabel)}</option>`;
        }).join('');
        div.innerHTML = `
          <label class="field-label">${escapeHtml(labelText)}</label>
          <select name="${escapeHtml(field.key)}">${opts}</select>
        `;
        if (hintText) {
          const hint = document.createElement('div');
          hint.className = 'field-hint';
          hint.textContent = hintText;
          div.appendChild(hint);
        }
        wrap.appendChild(div);
        fieldEl = div;
      } else if (field.type === 'password') {
        const div = document.createElement('div');
        div.className = 'field';
        const label = document.createElement('label');
        label.className = 'field-label';
        label.textContent = labelText;
        const group = document.createElement('div');
        group.className = 'input-group';
        const input = document.createElement('input');
        input.type = 'password';
        input.name = field.key;
        input.value = String(val ?? '');
        input.autocomplete = 'off';
        const toggleBtn = document.createElement('button');
        toggleBtn.type = 'button';
        toggleBtn.className = 'btn btn-secondary btn-sm';
        toggleBtn.style.whiteSpace = 'nowrap';
        toggleBtn.textContent = t('showPass');
        toggleBtn.addEventListener('click', () => {
          const showing = input.type === 'text';
          input.type = showing ? 'password' : 'text';
          toggleBtn.textContent = showing ? t('showPass') : t('hidePass');
        });
        group.appendChild(input);
        group.appendChild(toggleBtn);
        div.appendChild(label);
        div.appendChild(group);
        if (hintText) {
          const hint = document.createElement('div');
          hint.className = 'field-hint';
          hint.textContent = hintText;
          div.appendChild(hint);
        }
        wrap.appendChild(div);
        fieldEl = div;
      } else {
        const div = document.createElement('div');
        div.className = 'field';
        const inputType = field.type === 'number' ? 'number' : 'text';
        const minAttr = field.min !== undefined ? `min="${escapeHtml(field.min)}"` : '';
        const maxAttr = field.max !== undefined ? `max="${escapeHtml(field.max)}"` : '';
        div.innerHTML = `
          <label class="field-label">${escapeHtml(labelText)}</label>
          <input type="${inputType}" ${minAttr} ${maxAttr} name="${escapeHtml(field.key)}" value="${escapeHtml(String(val ?? ''))}" autocomplete="off">
        `;
        if (field.key === 'aeroapi_daily_limit') {
          const usageEl = document.createElement('div');
          usageEl.className = 'usage-hint';
          const numInput = div.querySelector('input');
          const usedToday = Number(cfg.aeroapi_daily_used ?? 0);
          const updateUsage = () => {
            const lim = Math.max(0, Number(numInput.value) || 0);
            const daily = (lim * 0.005).toFixed(2);
            const monthly = (lim * 0.005 * 30).toFixed(2);
            usageEl.textContent = t('aeroUsageFmt', { used: usedToday, limit: lim, daily, monthly });
          };
          updateUsage();
          numInput.addEventListener('input', updateUsage);
          div.appendChild(usageEl);
        }
        if (hintText) {
          const hint = document.createElement('div');
          hint.className = 'field-hint';
          hint.textContent = hintText;
          div.appendChild(hint);
        }
        wrap.appendChild(div);
        fieldEl = div;
      }

      if (field.depends_on && fieldEl) {
        fieldEl.classList.add('field-dependent');
        depWrappers.push({ el: fieldEl, key: field.depends_on });
      }
    });

    const syncDependents = () => {
      depWrappers.forEach(({ el, key }) => {
        const ctrl = wrap.elements.namedItem(key);
        const on = ctrl ? Boolean(ctrl.checked) : true;
        el.classList.toggle('is-hidden', !on);
      });
    };
    depWrappers.forEach(({ key }) => {
      const ctrl = wrap.elements.namedItem(key);
      if (ctrl && !ctrl._depBound) {
        ctrl._depBound = true;
        ctrl.addEventListener('change', syncDependents);
      }
    });
    syncDependents();

    const saveWrap = document.createElement('div');
    saveWrap.className = 'field';
    const saveBtn = document.createElement('button');
    saveBtn.type = 'submit';
    saveBtn.className = 'btn btn-primary btn-sm';
    saveBtn.textContent = t('saveAppConfigBtn');
    saveWrap.appendChild(saveBtn);
    wrap.appendChild(saveWrap);

    wrap.addEventListener('submit', async (e) => {
      e.preventDefault();
      const payload = {};
      schema.forEach((field) => {
        if (field.type === 'location') {
          const latEl = wrap.elements.namedItem('home_lat');
          const lonEl = wrap.elements.namedItem('home_lon');
          const radEl = wrap.elements.namedItem('radius_km');
          if (latEl) payload.home_lat = Number(latEl.value);
          if (lonEl) payload.home_lon = Number(lonEl.value);
          if (radEl) payload.radius_km = Number(radEl.value);
          return;
        }
        const input = wrap.elements.namedItem(field.key);
        if (!input) return;
        if (field.type === 'boolean') payload[field.key] = Boolean(input.checked);
        else if (field.type === 'number') payload[field.key] = Number(input.value);
        else payload[field.key] = input.value;
      });
      try {
        await api('/api/apps/config', {
          method: 'POST',
          body: JSON.stringify({ id: app.id, config: payload })
        });
        showToast(t('appUpdatedToast'));
        await refreshAll();
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      }
    });

    return wrap;
  }

  const TILE_CACHE = new Map();

  function buildLocationPicker(cfg) {
    let lat = Number(cfg.home_lat ?? 41.3874);
    let lon = Number(cfg.home_lon ?? 2.1686);
    let radiusKm = Number(cfg.radius_km ?? 15);
    let zoom = radiusKm >= 60 ? 8 : (radiusKm >= 25 ? 9 : (radiusKm >= 10 ? 10 : 11));

    const container = document.createElement('div');
    container.className = 'field';
    container.innerHTML = `
      <div class="field-label">
        <span>${escapeHtml(t('radiusKmLabel'))}</span>
        <span class="mono" data-rad-val>${radiusKm} km</span>
      </div>
      <div class="map-picker">
        <div class="map-canvas-wrap">
          <canvas class="map-canvas" width="440" height="200"></canvas>
          <div class="map-zoom-controls">
            <button type="button" class="map-zoom-btn" data-zoom="in" aria-label="Zoom in">+</button>
            <button type="button" class="map-zoom-btn" data-zoom="out" aria-label="Zoom out">−</button>
          </div>
          <div class="map-attribution">© OpenStreetMap contributors</div>
        </div>
        <div class="field-hint" style="margin-top:0;">${escapeHtml(t('mapHint'))}</div>
        <div class="field" style="margin-top:0;">
          <label class="field-label" style="margin-bottom:4px;">${escapeHtml(t('radiusKmLabel'))} (km)</label>
          <input type="number" inputmode="numeric" name="radius_km" min="2" max="150" step="1" value="${radiusKm}">
        </div>
        <div class="grid-2">
          <div>
            <label class="field-label">${escapeHtml(t('latitudeLabel'))}</label>
            <input type="number" step="0.0001" min="-90" max="90" name="home_lat" value="${lat.toFixed(4)}">
          </div>
          <div>
            <label class="field-label">${escapeHtml(t('longitudeLabel'))}</label>
            <input type="number" step="0.0001" min="-180" max="180" name="home_lon" value="${lon.toFixed(4)}">
          </div>
        </div>
        <button type="button" class="btn btn-sm" data-geo>${escapeHtml(t('useMyLocation'))}</button>
      </div>
    `;

    const canvas = container.querySelector('canvas');
    const ctx = canvas.getContext('2d');
    const radValEl = container.querySelector('[data-rad-val]');
    const radInput = container.querySelector('input[name="radius_km"]');
    const latInput = container.querySelector('input[name="home_lat"]');
    const lonInput = container.querySelector('input[name="home_lon"]');
    const geoBtn = container.querySelector('[data-geo]');

    const lonToX = (ln, z) => ((ln + 180) / 360) * Math.pow(2, z) * 256;
    const latToY = (lt, z) => {
      const clamped = Math.max(-85.05, Math.min(85.05, lt));
      const rad = (clamped * Math.PI) / 180;
      return ((1 - Math.log(Math.tan(rad) + 1 / Math.cos(rad)) / Math.PI) / 2) * Math.pow(2, z) * 256;
    };
    const xToLon = (px, z) => (px / (Math.pow(2, z) * 256)) * 360 - 180;
    const yToLat = (py, z) => {
      const n = Math.PI - (2 * Math.PI * py) / (Math.pow(2, z) * 256);
      return (180 / Math.PI) * Math.atan(0.5 * (Math.exp(n) - Math.exp(-n)));
    };

    function drawMap() {
      const w = canvas.width;
      const h = canvas.height;
      const centerPx = lonToX(lon, zoom);
      const centerPy = latToY(lat, zoom);
      const topLeftPx = centerPx - w / 2;
      const topLeftPy = centerPy - h / 2;

      ctx.fillStyle = '#0b1528';
      ctx.fillRect(0, 0, w, h);

      // Subtle offline grid fallback
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.08)';
      ctx.lineWidth = 1;
      for (let gx = (256 - ((topLeftPx % 64) + 64) % 64); gx < w; gx += 64) {
        ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, h); ctx.stroke();
      }
      for (let gy = (256 - ((topLeftPy % 64) + 64) % 64); gy < h; gy += 64) {
        ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(w, gy); ctx.stroke();
      }

      const maxTiles = Math.pow(2, zoom);
      const startTx = Math.floor(topLeftPx / 256);
      const endTx = Math.floor((topLeftPx + w) / 256);
      const startTy = Math.floor(topLeftPy / 256);
      const endTy = Math.floor((topLeftPy + h) / 256);

      for (let ty = startTy; ty <= endTy; ty++) {
        if (ty < 0 || ty >= maxTiles) continue;
        for (let tx = startTx; tx <= endTx; tx++) {
          const wrappedTx = ((tx % maxTiles) + maxTiles) % maxTiles;
          const tileKey = `${zoom}/${wrappedTx}/${ty}`;
          const dx = Math.round(tx * 256 - topLeftPx);
          const dy = Math.round(ty * 256 - topLeftPy);
          let tile = TILE_CACHE.get(tileKey);
          if (!tile) {
            tile = { img: new Image(), status: 'loading' };
            tile.img.onload = () => {
              tile.status = 'ok';
              drawMap();
            };
            tile.img.onerror = () => {
              tile.status = 'err';
            };
            tile.img.src = `https://tile.openstreetmap.org/${tileKey}.png`;
            TILE_CACHE.set(tileKey, tile);
          }
          if (tile.status === 'ok') {
            ctx.drawImage(tile.img, dx, dy, 256, 256);
          }
        }
      }

      // Subtle dark tint so blue search circle and red pin remain high-contrast
      ctx.fillStyle = 'rgba(11, 17, 32, 0.24)';
      ctx.fillRect(0, 0, w, h);

      // Draw search radius circle at Web Mercator scale
      const metersPerPx = (156543.03392 * Math.cos((lat * Math.PI) / 180)) / Math.pow(2, zoom);
      const radiusPx = Math.max(4, (radiusKm * 1000) / metersPerPx);

      ctx.beginPath();
      ctx.arc(w / 2, h / 2, radiusPx, 0, Math.PI * 2);
      ctx.fillStyle = 'rgba(56, 189, 248, 0.18)';
      ctx.fill();
      ctx.lineWidth = 2;
      ctx.strokeStyle = '#38bdf8';
      ctx.stroke();

      // Home pin
      ctx.beginPath();
      ctx.arc(w / 2, h / 2, 6, 0, Math.PI * 2);
      ctx.fillStyle = '#f43f5e';
      ctx.fill();
      ctx.lineWidth = 2;
      ctx.strokeStyle = '#ffffff';
      ctx.stroke();
    }

    function syncInputs() {
      latInput.value = lat.toFixed(4);
      lonInput.value = lon.toFixed(4);
      radInput.value = String(radiusKm);
      radValEl.textContent = `${radiusKm} km`;
      drawMap();
    }

    let dragging = false;
    let moved = false;
    let lastX = 0;
    let lastY = 0;
    let startX = 0;
    let startY = 0;

    canvas.addEventListener('pointerdown', (e) => {
      dragging = true;
      moved = false;
      startX = lastX = e.clientX;
      startY = lastY = e.clientY;
      canvas.setPointerCapture(e.pointerId);
    });

    canvas.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      const dx = e.clientX - lastX;
      const dy = e.clientY - lastY;
      lastX = e.clientX;
      lastY = e.clientY;
      if (Math.hypot(e.clientX - startX, e.clientY - startY) > 4) moved = true;

      const scaleX = canvas.width / canvas.clientWidth;
      const scaleY = canvas.height / canvas.clientHeight;
      const nextPx = lonToX(lon, zoom) - dx * scaleX;
      const nextPy = latToY(lat, zoom) - dy * scaleY;
      lon = Math.max(-180, Math.min(180, xToLon(nextPx, zoom)));
      lat = Math.max(-85, Math.min(85, yToLat(nextPy, zoom)));
      syncInputs();
    });

    canvas.addEventListener('pointerup', (e) => {
      if (!dragging) return;
      dragging = false;
      if (!moved) {
        const rect = canvas.getBoundingClientRect();
        const clickX = ((e.clientX - rect.left) / rect.width) * canvas.width;
        const clickY = ((e.clientY - rect.top) / rect.height) * canvas.height;
        const nextPx = lonToX(lon, zoom) + (clickX - canvas.width / 2);
        const nextPy = latToY(lat, zoom) + (clickY - canvas.height / 2);
        lon = Math.max(-180, Math.min(180, xToLon(nextPx, zoom)));
        lat = Math.max(-85, Math.min(85, yToLat(nextPy, zoom)));
        syncInputs();
      }
    });

    container.querySelector('[data-zoom="in"]').addEventListener('click', () => {
      zoom = Math.min(15, zoom + 1);
      drawMap();
    });

    container.querySelector('[data-zoom="out"]').addEventListener('click', () => {
      zoom = Math.max(4, zoom - 1);
      drawMap();
    });

    radInput.addEventListener('input', () => {
      if (radInput.value.trim() === '') return;
      const v = Number(radInput.value);
      if (!Number.isNaN(v) && v >= 2 && v <= 150) {
        radiusKm = v;
        radValEl.textContent = `${radiusKm} km`;
        drawMap();
      }
    });

    radInput.addEventListener('change', () => {
      const v = Number(radInput.value);
      radiusKm = Number.isNaN(v) ? 15 : Math.min(150, Math.max(2, Math.round(v)));
      radInput.value = String(radiusKm);
      radValEl.textContent = `${radiusKm} km`;
      drawMap();
    });

    latInput.addEventListener('input', () => {
      const v = Number(latInput.value);
      if (!Number.isNaN(v)) {
        lat = Math.max(-85, Math.min(85, v));
        drawMap();
      }
    });

    lonInput.addEventListener('input', () => {
      const v = Number(lonInput.value);
      if (!Number.isNaN(v)) {
        lon = Math.max(-180, Math.min(180, v));
        drawMap();
      }
    });

    geoBtn.addEventListener('click', () => {
      if (!navigator.geolocation) {
        showToast(t('locationError'), true);
        return;
      }
      geoBtn.disabled = true;
      geoBtn.textContent = t('locating');
      navigator.geolocation.getCurrentPosition(
        (pos) => {
          lat = pos.coords.latitude;
          lon = pos.coords.longitude;
          syncInputs();
          geoBtn.disabled = false;
          geoBtn.textContent = t('useMyLocation');
        },
        () => {
          showToast(t('locationError'), true);
          geoBtn.disabled = false;
          geoBtn.textContent = t('useMyLocation');
        },
        { enableHighAccuracy: false, timeout: 8000 }
      );
    });

    drawMap();
    return container;
  }

  const systemMapState = {
    lat: 41.3874,
    lon: 2.1686,
    zoom: 10,
    draw: null
  };

  function lonToX(ln, z) {
    return ((ln + 180) / 360) * Math.pow(2, z) * 256;
  }

  function latToY(lt, z) {
    const clamped = Math.max(-85.05, Math.min(85.05, lt));
    const rad = (clamped * Math.PI) / 180;
    return ((1 - Math.log(Math.tan(rad) + 1 / Math.cos(rad)) / Math.PI) / 2) * Math.pow(2, z) * 256;
  }

  function xToLon(px, z) {
    return (px / (Math.pow(2, z) * 256)) * 360 - 180;
  }

  function yToLat(py, z) {
    const n = Math.PI - (2 * Math.PI * py) / (Math.pow(2, z) * 256);
    return (180 / Math.PI) * Math.atan(0.5 * (Math.exp(n) - Math.exp(-n)));
  }

  function initSystemLocationMap() {
    const canvas = $('cfgMapCanvas');
    const latInput = $('cfgHomeLat');
    const lonInput = $('cfgHomeLon');
    const geoBtn = $('cfgGeoBtn');
    if (!canvas || !latInput || !lonInput) return;
    const ctx = canvas.getContext('2d');

    function drawSystemMap() {
      const w = canvas.width;
      const h = canvas.height;
      const centerPx = lonToX(systemMapState.lon, systemMapState.zoom);
      const centerPy = latToY(systemMapState.lat, systemMapState.zoom);
      const topLeftPx = centerPx - w / 2;
      const topLeftPy = centerPy - h / 2;

      ctx.fillStyle = '#0b1528';
      ctx.fillRect(0, 0, w, h);

      ctx.strokeStyle = 'rgba(56, 189, 248, 0.08)';
      ctx.lineWidth = 1;
      for (let gx = (256 - ((topLeftPx % 64) + 64) % 64); gx < w; gx += 64) {
        ctx.beginPath(); ctx.moveTo(gx, 0); ctx.lineTo(gx, h); ctx.stroke();
      }
      for (let gy = (256 - ((topLeftPy % 64) + 64) % 64); gy < h; gy += 64) {
        ctx.beginPath(); ctx.moveTo(0, gy); ctx.lineTo(w, gy); ctx.stroke();
      }

      const maxTiles = Math.pow(2, systemMapState.zoom);
      const startTx = Math.floor(topLeftPx / 256);
      const endTx = Math.floor((topLeftPx + w) / 256);
      const startTy = Math.floor(topLeftPy / 256);
      const endTy = Math.floor((topLeftPy + h) / 256);

      for (let ty = startTy; ty <= endTy; ty++) {
        if (ty < 0 || ty >= maxTiles) continue;
        for (let tx = startTx; tx <= endTx; tx++) {
          const wrappedTx = ((tx % maxTiles) + maxTiles) % maxTiles;
          const tileKey = `${systemMapState.zoom}/${wrappedTx}/${ty}`;
          const dx = Math.round(tx * 256 - topLeftPx);
          const dy = Math.round(ty * 256 - topLeftPy);
          let tile = TILE_CACHE.get(tileKey);
          if (!tile) {
            tile = { img: new Image(), status: 'loading' };
            tile.img.onload = () => {
              tile.status = 'ok';
              drawSystemMap();
            };
            tile.img.onerror = () => {
              tile.status = 'err';
            };
            tile.img.src = `https://tile.openstreetmap.org/${tileKey}.png`;
            TILE_CACHE.set(tileKey, tile);
          }
          if (tile.status === 'ok') {
            ctx.drawImage(tile.img, dx, dy, 256, 256);
          }
        }
      }

      ctx.fillStyle = 'rgba(11, 17, 32, 0.22)';
      ctx.fillRect(0, 0, w, h);

      ctx.beginPath();
      ctx.arc(w / 2, h / 2, 16, 0, Math.PI * 2);
      ctx.fillStyle = 'rgba(56, 189, 248, 0.16)';
      ctx.fill();
      ctx.lineWidth = 1.5;
      ctx.strokeStyle = 'rgba(56, 189, 248, 0.7)';
      ctx.stroke();

      ctx.beginPath();
      ctx.arc(w / 2, h / 2, 6, 0, Math.PI * 2);
      ctx.fillStyle = '#f43f5e';
      ctx.fill();
      ctx.lineWidth = 2;
      ctx.strokeStyle = '#ffffff';
      ctx.stroke();
    }

    systemMapState.draw = drawSystemMap;

    function syncSystemMapInputs(dirty) {
      latInput.value = systemMapState.lat.toFixed(4);
      lonInput.value = systemMapState.lon.toFixed(4);
      if (dirty) {
        state.settingsDirty = true;
        updateUnsavedBar();
      }
      drawSystemMap();
    }

    let dragging = false;
    let moved = false;
    let lastX = 0;
    let lastY = 0;
    let startX = 0;
    let startY = 0;

    canvas.addEventListener('pointerdown', (e) => {
      dragging = true;
      moved = false;
      startX = lastX = e.clientX;
      startY = lastY = e.clientY;
      canvas.setPointerCapture(e.pointerId);
    });

    canvas.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      const dx = e.clientX - lastX;
      const dy = e.clientY - lastY;
      lastX = e.clientX;
      lastY = e.clientY;
      if (Math.hypot(e.clientX - startX, e.clientY - startY) > 4) moved = true;

      const scaleX = canvas.width / canvas.clientWidth;
      const scaleY = canvas.height / canvas.clientHeight;
      const nextPx = lonToX(systemMapState.lon, systemMapState.zoom) - dx * scaleX;
      const nextPy = latToY(systemMapState.lat, systemMapState.zoom) - dy * scaleY;
      systemMapState.lon = Math.max(-180, Math.min(180, xToLon(nextPx, systemMapState.zoom)));
      systemMapState.lat = Math.max(-85, Math.min(85, yToLat(nextPy, systemMapState.zoom)));
      syncSystemMapInputs(true);
    });

    canvas.addEventListener('pointerup', (e) => {
      if (!dragging) return;
      dragging = false;
      if (!moved) {
        const rect = canvas.getBoundingClientRect();
        const clickX = ((e.clientX - rect.left) / rect.width) * canvas.width;
        const clickY = ((e.clientY - rect.top) / rect.height) * canvas.height;
        const nextPx = lonToX(systemMapState.lon, systemMapState.zoom) + (clickX - canvas.width / 2);
        const nextPy = latToY(systemMapState.lat, systemMapState.zoom) + (clickY - canvas.height / 2);
        systemMapState.lon = Math.max(-180, Math.min(180, xToLon(nextPx, systemMapState.zoom)));
        systemMapState.lat = Math.max(-85, Math.min(85, yToLat(nextPy, systemMapState.zoom)));
        syncSystemMapInputs(true);
      }
    });

    $('cfgMapZoomIn').addEventListener('click', () => {
      systemMapState.zoom = Math.min(15, systemMapState.zoom + 1);
      drawSystemMap();
    });

    $('cfgMapZoomOut').addEventListener('click', () => {
      systemMapState.zoom = Math.max(4, systemMapState.zoom - 1);
      drawSystemMap();
    });

    latInput.addEventListener('input', () => {
      const v = Number(latInput.value);
      if (!Number.isNaN(v)) {
        systemMapState.lat = Math.max(-85, Math.min(85, v));
        drawSystemMap();
      }
    });

    lonInput.addEventListener('input', () => {
      const v = Number(lonInput.value);
      if (!Number.isNaN(v)) {
        systemMapState.lon = Math.max(-180, Math.min(180, v));
        drawSystemMap();
      }
    });

    geoBtn.addEventListener('click', () => {
      if (!navigator.geolocation) {
        showToast(t('locationError'), true);
        return;
      }
      geoBtn.disabled = true;
      geoBtn.textContent = t('locating');
      navigator.geolocation.getCurrentPosition(
        (pos) => {
          systemMapState.lat = pos.coords.latitude;
          systemMapState.lon = pos.coords.longitude;
          syncSystemMapInputs(true);
          geoBtn.disabled = false;
          geoBtn.textContent = t('useMyLocation');
        },
        () => {
          showToast(t('locationError'), true);
          geoBtn.disabled = false;
          geoBtn.textContent = t('useMyLocation');
        },
        { enableHighAccuracy: false, timeout: 8000 }
      );
    });

    drawSystemMap();
  }

  function populateSettingsForm(cfg) {
    if (!cfg || state.settingsDirty) return;
    $('cfgLanguage').value = cfg.language || 'en';
    $('cfgHostname').value = cfg.hostname || 'mosaicos';

    const presetEl = $('cfgTzPreset');
    const knownTz = Array.from(presetEl.options).map((o) => o.value);
    if (knownTz.includes(cfg.timezone_posix) && cfg.timezone_posix !== '__custom__') {
      presetEl.value = cfg.timezone_posix;
      $('customTzWrap').classList.add('hidden');
    } else {
      presetEl.value = '__custom__';
      $('customTzWrap').classList.remove('hidden');
      $('cfgTzCustom').value = cfg.timezone_posix || 'UTC0';
    }

    $('cfgNightEnabled').checked = Boolean(cfg.night_enabled);
    $('cfgNightStart').value = minsToTimeStr(cfg.night_start_min);
    $('cfgNightEnd').value = minsToTimeStr(cfg.night_end_min);
    $('cfgNightBehavior').value = cfg.night_behavior || 'OFF';
    $('cfgNightDimPct').value = String(cfg.night_dim_pct ?? 5);
    $('cfgNightDimVal').textContent = `${$('cfgNightDimPct').value}%`;
    $('nightDimWrap').classList.toggle('hidden', $('cfgNightBehavior').value !== 'DIM');
    $('cfgNightAllowOverride').checked = cfg.night_allow_override !== false;

    const lat = Number(cfg.home_lat ?? 41.3874);
    const lon = Number(cfg.home_lon ?? 2.1686);
    if ($('cfgHomeLat')) $('cfgHomeLat').value = Number.isFinite(lat) ? lat.toFixed(4) : '41.3874';
    if ($('cfgHomeLon')) $('cfgHomeLon').value = Number.isFinite(lon) ? lon.toFixed(4) : '2.1686';
    systemMapState.lat = Number.isFinite(lat) ? Math.max(-85, Math.min(85, lat)) : 41.3874;
    systemMapState.lon = Number.isFinite(lon) ? Math.max(-180, Math.min(180, lon)) : 2.1686;
    if (systemMapState.draw) systemMapState.draw();

    $('cfgCeiling').value = String(cfg.brightness_ceiling_pct ?? 45);
    $('cfgCeilingVal').textContent = `${$('cfgCeiling').value}%`;
    $('cfgDriver').value = cfg.panel_driver || 'GENERIC';
    $('cfgColorOrder').value = cfg.color_order || 'BRG';
  }

  async function activateApp(id) {
    try {
      await api('/api/apps/active', {
        method: 'POST',
        body: JSON.stringify({ id })
      });
      showToast(t('appActiveToast'));
      await refreshAll();
    } catch (err) {
      showToast(t('errorPrefix') + err.message, true);
    }
  }

  async function scanWifi() {
    const btn = $('scanBtn');
    const list = $('wifiList');
    btn.disabled = true;
    btn.textContent = t('scanning');
    list.innerHTML = `<div class="field-hint">${escapeHtml(t('scanningHint'))}</div>`;
    try {
      let data = await api('/api/wifi/scan');
      for (let attempt = 0; data.scanning && attempt < 20; attempt++) {
        await new Promise((r) => setTimeout(r, 700));
        data = await api('/api/wifi/scan');
      }
      const networks = data.networks || [];
      list.innerHTML = '';
      if (!networks.length) {
        list.innerHTML = `<div class="field-hint">${escapeHtml(t('noNetworks'))}</div>`;
        return;
      }
      networks.forEach((net) => {
        const item = document.createElement('button');
        item.type = 'button';
        item.className = `wifi-item ${state.selectedSsid === net.ssid ? 'selected' : ''}`;
        const bars = rssiToBars(net.rssi);
        const barHtml = [1, 2, 3, 4]
          .map((n) => `<span class="${n <= bars ? 'on' : ''}" style="height:${3 + n * 2.5}px;"></span>`)
          .join('');
        item.innerHTML = `
          <span class="wifi-name">${escapeHtml(net.ssid)}</span>
          <span class="wifi-meta">
            <span>${net.secured ? '🔒' : escapeHtml(t('openNetwork'))}</span>
            <span class="signal-bars">${barHtml}</span>
            <span class="mono">${net.rssi}</span>
          </span>
        `;
        item.addEventListener('click', () => {
          state.selectedSsid = net.ssid;
          state.selectedSecured = Boolean(net.secured);
          $('apSsid').value = net.ssid;
          list.querySelectorAll('.wifi-item').forEach((el) => el.classList.remove('selected'));
          item.classList.add('selected');
          if (net.secured) {
            $('apPass').focus();
          }
        });
        list.appendChild(item);
      });
    } catch (err) {
      showToast(t('errorPrefix') + err.message, true);
    } finally {
      btn.disabled = false;
      btn.textContent = t('scanBtn');
    }
  }

  async function refreshStatus() {
    const prevMode = state.status?.mode;
    const s = await api('/api/status');
    state.status = s;
    if (s.language && s.language !== state.lang && !state.savingLanguage && !state.settingsDirty) {
      state.lang = s.language;
      applyTranslations();
    } else {
      renderStatus();
    }
    if (prevMode && prevMode !== s.mode && s.mode === 'sta') {
      await refreshAll();
    }
  }

  async function refreshAll() {
    await refreshStatus();
    if (state.status && state.status.mode === 'sta') {
      const [cfg, appsData] = await Promise.all([
        api('/api/system/config'),
        api('/api/apps')
      ]);
      state.config = cfg;
      state.apps = appsData.apps || [];
      populateSettingsForm(cfg);
      renderApps();
    }
  }

  function showTrackError(msg) {
    const el = $('trackError');
    if (!el) return;
    if (!msg) {
      el.classList.add('hidden');
      el.textContent = '';
    } else {
      el.textContent = msg;
      el.classList.remove('hidden');
    }
  }

  function renderTrackRouteResults() {
    const box = $('trackRouteResults');
    if (!box) return;
    box.innerHTML = '';
    state.trackRouteResults.forEach((f) => {
      const btn = document.createElement('button');
      btn.type = 'button';
      btn.className = 'track-result-item';
      const origCity = (f.origin_city && (f.origin_city[state.lang] || f.origin_city.en)) || f.origin_iata;
      const destCity = (f.dest_city && (f.dest_city[state.lang] || f.dest_city.en)) || f.dest_iata;
      btn.innerHTML = `
        <div>
          <div style="font-weight:700;"><span class="mono">${escapeHtml(f.flight)}</span> · ${escapeHtml(f.origin_iata)} → ${escapeHtml(f.dest_iata)}</div>
          <div class="card-desc">${escapeHtml(f.airline_name || f.airline_icao || '')} · ${escapeHtml(origCity)} – ${escapeHtml(destCity)} · ${escapeHtml(f.scheduled_dep_hhmm || '--:--')}</div>
        </div>
        <span class="badge accent">${escapeHtml(t('trackSelectHint'))}</span>
      `;
      btn.addEventListener('click', async () => {
        showTrackError('');
        try {
          const res = await api('/api/flights/track', {
            method: 'POST',
            body: JSON.stringify({ flight_data: f })
          });
          if (res.status) state.status = res.status;
          state.trackRouteResults = [];
          renderTrackRouteResults();
          showToast(t('trackStartedToast', { flight: f.flight }));
          renderStatus();
        } catch (err) {
          showTrackError(err.message);
        }
      });
      box.appendChild(btn);
    });
  }

  function renderTrackFlightCard() {
    const card = $('trackFlightCard');
    if (!card) return;
    const flightsApp = state.apps.find((a) => a.id === 'flights');
    const flightsEnabled = Boolean((state.status && state.status.flights_enabled) || (flightsApp && flightsApp.enabled));
    card.classList.toggle('hidden', !flightsEnabled);
    if (!flightsEnabled) return;

    const tf = state.status && state.status.tracked_flight;
    const badge = $('trackStatusBadge');
    const activeView = $('trackActiveView');
    const formView = $('trackFormView');

    if (tf) {
      activeView.classList.remove('hidden');
      formView.classList.add('hidden');
      badge.classList.remove('hidden', 'accent', 'warn', 'success');

      let statusText = t('trackStatusScheduled');
      let timingText = t('trackInfoScheduled', { time: tf.scheduled_dep_hhmm || '--:--' });
      if (tf.status === 'delayed') {
        badge.classList.add('warn');
        statusText = t('trackStatusDelayed');
        timingText = t('trackInfoDelayed', { time: tf.estimated_dep_hhmm || '--:--' });
      } else if (tf.status === 'in_air') {
        badge.classList.add('accent');
        statusText = t('trackStatusInAir');
        timingText = t('trackInfoInAir', { time: tf.eta_hhmm || '--:--' });
      } else if (tf.status === 'landed') {
        badge.classList.add('success');
        statusText = t('trackStatusLanded');
        timingText = t('trackInfoLanded', { time: tf.landed_hhmm || '--:--' });
      }
      badge.textContent = statusText;
      $('trackActiveFlight').textContent = tf.flight || tf.callsign || '—';
      $('trackActiveRoute').textContent = (tf.origin_iata && tf.dest_iata) ? `${tf.origin_iata} → ${tf.dest_iata}` : '—';
      const origCity = (tf.origin_city && (tf.origin_city[state.lang] || tf.origin_city.en)) || '';
      const destCity = (tf.dest_city && (tf.dest_city[state.lang] || tf.dest_city.en)) || '';
      const citySub = (origCity && destCity) ? ` · ${origCity} – ${destCity}` : '';
      $('trackActiveSub').textContent = `${tf.airline_name || tf.airline_icao || ''}${citySub}`;
      $('trackActiveTiming').textContent = timingText;
    } else {
      activeView.classList.add('hidden');
      formView.classList.remove('hidden');
      badge.classList.add('hidden');
      $('trackModeFlight').classList.toggle('active', state.trackMode === 'flight');
      $('trackModeRoute').classList.toggle('active', state.trackMode === 'route');
      $('trackByFlightPane').classList.toggle('hidden', state.trackMode !== 'flight');
      $('trackByRoutePane').classList.toggle('hidden', state.trackMode !== 'route');
      const hintEl = $('trackSourceHint');
      if (hintEl) {
        const hasAero = Boolean(state.status && state.status.aeroapi_configured);
        hintEl.textContent = hasAero ? t('trackSourceAeroApi') : t('trackSourceOpenAdsb');
      }
    }
  }

  function renderOtaBanner(kind, title, detailLines = [], showConfirm = false) {
    const box = $('otaStatusBox');
    const actions = $('otaConfirmActions');
    if (box) {
      box.className = `ota-status ${kind}`;
      const details = Array.isArray(detailLines)
        ? detailLines.filter(Boolean)
        : (detailLines ? [String(detailLines)] : []);
      box.innerHTML = `<div class="ota-status-title">${escapeHtml(title)}</div>` +
        details.map((line) => `<div class="ota-status-detail">${escapeHtml(line)}</div>`).join('');
    }
    if (actions) {
      actions.classList.toggle('hidden', !showConfirm);
    }
  }

  function escapeHtml(str) {
    return String(str)
      .replaceAll('&', '&amp;')
      .replaceAll('<', '&lt;')
      .replaceAll('>', '&gt;')
      .replaceAll('"', '&quot;');
  }

  function bindEvents() {
    $('langBtnEn').addEventListener('click', () => setLanguage('en'));
    $('langBtnCa').addEventListener('click', () => setLanguage('ca'));

    document.querySelectorAll('.nav-btn').forEach((btn) => {
      btn.addEventListener('click', () => switchTab(btn.dataset.tab));
    });

    $('scanBtn').addEventListener('click', scanWifi);
    $('apHostname').addEventListener('input', updateHostnameHint);
    $('apSsid').addEventListener('input', () => {
      if ($('apSsid').value.trim() !== state.selectedSsid) {
        state.selectedSecured = false;
      }
    });

    $('togglePassBtn').addEventListener('click', () => {
      const input = $('apPass');
      const showing = input.type === 'text';
      input.type = showing ? 'password' : 'text';
      $('togglePassBtn').textContent = showing ? t('showPass') : t('hidePass');
    });

    $('apForm').addEventListener('submit', async (e) => {
      e.preventDefault();
      const ssid = $('apSsid').value.trim();
      if (!ssid) {
        showToast(t('enterSsidError'), true);
        return;
      }
      if (state.selectedSecured && !$('apPass').value) {
        showToast(t('enterPassError'), true);
        $('apPass').focus();
        return;
      }
      const hostname = ($('apHostname').value.trim() || 'mosaicos').toLowerCase();
      const btn = $('connectBtn');
      btn.disabled = true;
      btn.textContent = t('connectingBtn');
      try {
        await api('/api/wifi/connect', {
          method: 'POST',
          body: JSON.stringify({
            ssid,
            password: $('apPass').value,
            hostname,
            language: state.lang
          })
        });
        showToast(t('apConnectedSuccess', { host: hostname }));
        setTimeout(() => refreshAll().catch(() => {}), 800);
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      } finally {
        btn.disabled = false;
        btn.textContent = t('connectBtn');
      }
    });

    $('dashPower').addEventListener('change', async (e) => {
      try {
        await api('/api/system/config', {
          method: 'POST',
          body: JSON.stringify({ display_power: e.target.checked })
        });
        await refreshStatus();
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      }
    });

    $('dashBrightness').addEventListener('input', (e) => {
      $('dashBrightnessVal').textContent = `${e.target.value}%`;
    });

    $('dashBrightness').addEventListener('change', async (e) => {
      try {
        await api('/api/system/config', {
          method: 'POST',
          body: JSON.stringify({ brightness_pct: Number(e.target.value) })
        });
        await refreshStatus();
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      }
    });

    if ($('trackDate') && !$('trackDate').value) {
      const d = new Date();
      $('trackDate').value = `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
    }

    $('trackModeFlight').addEventListener('click', () => {
      state.trackMode = 'flight';
      showTrackError('');
      renderTrackFlightCard();
    });

    $('trackModeRoute').addEventListener('click', () => {
      state.trackMode = 'route';
      showTrackError('');
      renderTrackFlightCard();
    });

    $('trackByFlightPane').addEventListener('submit', async (e) => {
      e.preventDefault();
      showTrackError('');
      const flightNum = $('trackFlightInput').value.trim().toUpperCase();
      const date = $('trackDate').value || '';
      if (!flightNum) {
        showTrackError(t('enterFlightError'));
        return;
      }
      const btn = $('trackFlightSubmitBtn');
      btn.disabled = true;
      try {
        const res = await api('/api/flights/track', {
          method: 'POST',
          body: JSON.stringify({ flight_number: flightNum, date })
        });
        if (res.status) state.status = res.status;
        $('trackFlightInput').value = '';
        showToast(t('trackStartedToast', { flight: res.tracked_flight?.flight || flightNum }));
        renderStatus();
      } catch (err) {
        showTrackError(err.message);
      } finally {
        btn.disabled = false;
      }
    });

    $('trackRouteSearchBtn').addEventListener('click', async () => {
      showTrackError('');
      const origin = $('trackOriginInput').value.trim().toUpperCase();
      const destination = $('trackDestInput').value.trim().toUpperCase();
      const date = $('trackDate').value || '';
      if (!origin || !destination) {
        showTrackError(t('enterRouteError'));
        return;
      }
      const btn = $('trackRouteSearchBtn');
      btn.disabled = true;
      btn.textContent = t('searchingFlights');
      try {
        const qs = new URLSearchParams({ mode: 'route', origin, destination, date }).toString();
        const res = await api(`/api/flights/search?${qs}`);
        state.trackRouteResults = Array.isArray(res.flights) ? res.flights : [];
        renderTrackRouteResults();
      } catch (err) {
        state.trackRouteResults = [];
        renderTrackRouteResults();
        showTrackError(err.message);
      } finally {
        btn.disabled = false;
        btn.textContent = t('searchFlightsBtn');
      }
    });

    $('trackStopBtn').addEventListener('click', async () => {
      showTrackError('');
      try {
        const res = await api('/api/flights/track', { method: 'DELETE' });
        if (res.status) state.status = res.status;
        showToast(t('trackStoppedToast'));
        renderStatus();
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      }
    });

    const markSettingsDirty = () => {
      state.settingsDirty = true;
      updateUnsavedBar();
    };
    $('settingsForm').addEventListener('input', markSettingsDirty);
    $('settingsForm').addEventListener('change', markSettingsDirty);

    $('applySettingsBtn').addEventListener('click', () => {
      $('settingsForm').requestSubmit();
    });

    $('cancelSettingsBtn').addEventListener('click', () => {
      state.settingsDirty = false;
      populateSettingsForm(state.config);
      updateUnsavedBar();
      showToast(t('discardedToast'));
    });

    $('cfgTzPreset').addEventListener('change', () => {
      $('customTzWrap').classList.toggle('hidden', $('cfgTzPreset').value !== '__custom__');
    });

    $('cfgNightBehavior').addEventListener('change', () => {
      $('nightDimWrap').classList.toggle('hidden', $('cfgNightBehavior').value !== 'DIM');
    });

    $('cfgNightDimPct').addEventListener('input', (e) => {
      $('cfgNightDimVal').textContent = `${e.target.value}%`;
    });

    $('cfgCeiling').addEventListener('input', (e) => {
      $('cfgCeilingVal').textContent = `${e.target.value}%`;
    });

    $('settingsForm').addEventListener('submit', async (e) => {
      e.preventDefault();
      const tz = $('cfgTzPreset').value === '__custom__'
        ? ($('cfgTzCustom').value.trim() || 'UTC0')
        : $('cfgTzPreset').value;

      const payload = {
        language: $('cfgLanguage').value,
        hostname: ($('cfgHostname').value.trim() || 'mosaicos').toLowerCase(),
        timezone_posix: tz,
        home_lat: Number($('cfgHomeLat')?.value ?? 41.3874),
        home_lon: Number($('cfgHomeLon')?.value ?? 2.1686),
        night_enabled: $('cfgNightEnabled').checked,
        night_start_min: timeStrToMins($('cfgNightStart').value),
        night_end_min: timeStrToMins($('cfgNightEnd').value),
        night_behavior: $('cfgNightBehavior').value,
        night_dim_pct: Number($('cfgNightDimPct').value),
        night_allow_override: $('cfgNightAllowOverride').checked,
        brightness_ceiling_pct: Number($('cfgCeiling').value),
        panel_driver: $('cfgDriver').value,
        color_order: $('cfgColorOrder').value
      };

      try {
        await api('/api/system/config', {
          method: 'POST',
          body: JSON.stringify(payload)
        });
        state.settingsDirty = false;
        state.lang = payload.language;
        updateUnsavedBar();
        applyTranslations();
        showToast(t('savedToast'));
        await refreshAll();
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      }
    });

    $('wifiResetBtn').addEventListener('click', async () => {
      if (!window.confirm(t('wifiResetConfirm'))) return;
      try {
        await api('/api/wifi/reset', { method: 'POST', body: '{}' });
        await refreshAll();
      } catch (err) {
        showToast(t('errorPrefix') + err.message, true);
      }
    });

    $('checkOtaBtn').addEventListener('click', async () => {
      const btn = $('checkOtaBtn');
      btn.disabled = true;
      btn.textContent = t('checkingUpdates');
      renderOtaBanner('checking', t('checkingGithubMsg'), '', false);
      try {
        let res = await api('/api/ota/check', { method: 'POST', body: '{}' });
        for (let attempt = 0; res.state === 'checking' && attempt < 40; attempt++) {
          await new Promise((r) => setTimeout(r, 600));
          res = await api('/api/ota/check');
        }
        if (res.state === 'update_available' || res.update_available) {
          const title = t('updateAvailableTitle', {
            current: res.current_version || (state.status && state.status.firmware_version) || '0.0.0',
            latest: res.latest_version || ''
          });
          const details = [];
          if (res.notes) details.push(res.notes);
          details.push(t('updateConfirmPrompt'));
          renderOtaBanner('update', title, details, true);
        } else if (res.state === 'up_to_date') {
          renderOtaBanner('ok', t('upToDateTitle'), t('upToDateMsg', { version: res.current_version || '' }), false);
        } else if (res.state === 'checking') {
          renderOtaBanner('error', t('otaCheckFailedMsg', { error: 'Timed out waiting for GitHub Releases' }), '', false);
        } else {
          const errMsg = res.error || 'Unknown error';
          renderOtaBanner('error', t('otaCheckFailedMsg', { error: errMsg }), '', false);
          showToast(t('errorPrefix') + errMsg, true);
        }
      } catch (err) {
        renderOtaBanner('error', t('otaCheckFailedMsg', { error: err.message }), '', false);
        showToast(t('errorPrefix') + err.message, true);
      } finally {
        btn.disabled = false;
        btn.textContent = t('checkUpdatesBtn');
      }
    });

    $('cancelOtaBtn').addEventListener('click', () => {
      $('otaConfirmActions').classList.add('hidden');
      $('otaStatusBox').classList.add('hidden');
    });

    $('installOtaBtn').addEventListener('click', async () => {
      const btn = $('installOtaBtn');
      const checkBtn = $('checkOtaBtn');
      btn.disabled = true;
      checkBtn.disabled = true;
      $('otaConfirmActions').classList.add('hidden');
      state.preOtaVersion = state.status ? state.status.firmware_version : null;
      renderOtaBanner('checking', t('installingUpdatePct', { pct: 0 }), '', false);
      try {
        await api('/api/ota/install', { method: 'POST', body: '{}' });
        state.otaInstalling = true;
        state.otaStartedAt = Date.now();
        showToast(t('installingUpdate'));
      } catch (err) {
        state.otaInstalling = false;
        state.otaStartedAt = 0;
        btn.disabled = false;
        checkBtn.disabled = false;
        renderOtaBanner('error', t('otaCheckFailedMsg', { error: err.message }), '', false);
        showToast(t('errorPrefix') + err.message, true);
      }
    });
  }

  async function init() {
    if ('serviceWorker' in navigator && !location.pathname.startsWith('/app/')) {
      navigator.serviceWorker.register('./sw.js').catch(() => {});
    }
    bindEvents();
    initSystemLocationMap();
    applyTranslations();
    try {
      await refreshAll();
      if (state.status && state.status.mode === 'ap') {
        scanWifi().catch(() => {});
      }
    } catch (err) {
      showToast(t('errorPrefix') + err.message, true);
    }
    setInterval(() => {
      refreshStatus().catch(() => {
        if (!state.otaInstalling) return;
      });
    }, 2000);
  }

  init();
})();
