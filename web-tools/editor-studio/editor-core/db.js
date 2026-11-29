(() => {
  const cssEscape = (...args) => window.EditorCore?.utils?.cssEscape?.(...args) ?? String(args[0] ?? '');
  const DEFAULT_ENDPOINT = 'api/db.php';
  const MAINT_ENDPOINT = 'api/db-maintenance.php';

  /**
   * Ответ сервера в форме, привычной этому модулю: `{ ok, error, ...поля }`.
   * Сеть, таймаут и 401 обрабатывает editor-core/http.js.
   */
  const fetchJson = async (url, options = {}) => {
    const res = await window.EditorCore.Http.json(url, options);
    if (!res.ok) return { ok: false, error: res.error, details: res.data };
    return res.data ?? { ok: true };
  };

  const cache = window.EditorCore.utils.createRequestCache({
    ttl: 5 * 60 * 1000,
    max: 200,
    sharedKey: 'db:lookup',
  });
  const initScopes = new WeakMap();
  const initElements = new WeakMap();
  const claimElement = (element, root, scope) => {
    const previous = initElements.get(element);
    // A page-wide pass must not steal controls owned by an active nested form.
    if (previous && !previous.signal.aborted && previous.root !== root && root.contains?.(previous.root)) return null;
    previous?.controller.abort();
    const controller = new AbortController();
    const abort = () => controller.abort();
    scope.signal.addEventListener('abort', abort, { once: true });
    controller.signal.addEventListener('abort', () => scope.signal.removeEventListener('abort', abort), { once: true });
    const entry = { scope, root, controller, signal: controller.signal };
    initElements.set(element, entry);
    if (scope.signal.aborted) controller.abort();
    return entry;
  };
  const cacheOptions = (signal) => ({
    dedupe: !signal,
    shouldCache: response => !!response?.ok,
  });

  // Change-request creates have temporary IDs until approval. DB-backed
  // selectors use the compact db.php API (value + label), so adapt overlays
  // from the full editor rows before returning lookup options.
  const LOOKUP_RESOURCES = {
    quests: { resource: 'quests', id: 'ID', label: 'Name' },
    items: { resource: 'items', id: 'ID', label: 'Name' },
    worlds: { resource: 'worlds', id: 'ID', label: 'Name' },
    bots: { resource: 'bots_info', id: 'ID', label: 'Name' },
  };
  const LOOKUP_CHANGE_KIND = '__editorChangeKind';
  const lookupOperationId = (op, request = null) => {
    const previewId = Number(op?.previewId);
    if (Number.isSafeInteger(previewId) && previewId > 0) return previewId;
    if (op?.type === 'create') {
      const id = Number(request?.review?.idMap?.[op.tempId]) || Number(op.tempId);
      return Number.isSafeInteger(id) && id > 0 ? id : null;
    }
    if (op?.id === null || op?.id === undefined || String(op.id).trim() === '') return null;
    const id = Number(op.id);
    return Number.isSafeInteger(id) && id >= 0 ? id : null;
  };

  const lookupOverlay = async (source) => {
    const spec = LOOKUP_RESOURCES[source];
    if (!spec) return null;

    const preview = window.EditorCore?.RequestContext;
    if (preview?.active?.()) {
      try {
        await preview.ready?.();
        if (preview.hasResource?.(spec.resource)) {
          const request = preview.request?.() || null;
          const operations = (request?.operations || []).filter((op) => op?.resource === spec.resource);
          return {
            type: 'request', spec, request, operations,
            overlayRows: (rows) => preview.overlayRows(spec.resource, rows),
          };
        }
      } catch {
        // A lookup must remain usable even if an optional preview snapshot fails.
      }
    }

    const guest = window.EditorCore?.Guest;
    if (guest?.ready && guest?.Draft) {
      try {
        if (await guest.ready() === 'guest') {
          const operations = (guest.Draft.get()?.ops || []).filter((op) => op?.resource === spec.resource);
          if (operations.length) {
            return {
              type: 'guest', spec, operations,
              overlayRows: (rows, { search = '', offset = 0 } = {}) => guest.Draft.overlayRows(
                spec.resource, rows, { search, offset },
              ),
            };
          }
        }
      } catch {
        // Do not block ordinary database lookups on local draft storage errors.
      }
    }
    return null;
  };

  const lookupOperationMap = (overlay) => {
    const minId = overlay?.spec?.resource === 'worlds' ? 0 : 1;
    const byId = new Map();
    for (const op of overlay?.operations || []) {
      const id = lookupOperationId(op, overlay.request);
      if (id !== null && Number.isSafeInteger(id) && id >= minId) byId.set(String(id), op);
    }
    return byId;
  };

  const lookupOperationRow = (op, overlay) => {
    if (!op) return null;
    const minId = overlay?.spec?.resource === 'worlds' ? 0 : 1;
    const id = lookupOperationId(op, overlay?.request);
    if (id === null || !Number.isSafeInteger(id) || id < minId) return null;
    const before = op.before && typeof op.before === 'object' ? op.before : {};
    const data = op.data && typeof op.data === 'object' ? op.data : {};
    const row = { ...before, [overlay.spec.id]: id, ...data };
    if (!(overlay.spec.label in data) && !(overlay.spec.label in before) && op.label) {
      row[overlay.spec.label] = op.label;
    }
    return row;
  };

  const lookupChangeKind = (op, overlay) => {
    if (op?.type !== 'create') return '';
    if (overlay.type === 'request') return overlay.request?.status === 'pending' ? 'request' : '';
    return op.reqId ? 'request' : 'draft';
  };

  const lookupMatches = (row, spec, { search = '', filterKey = '', filterValue = '', filterValues = [] } = {}) => {
    const values = Array.isArray(filterValues)
      ? filterValues.map((value) => String(value ?? '').trim()).filter(Boolean)
      : [];
    if (!values.length && filterValue !== '') values.push(String(filterValue));
    if (filterKey && values.length && !values.includes(String(row?.[filterKey] ?? ''))) return false;

    const needle = String(search || '').trim().toLowerCase();
    if (!needle) return true;
    const id = String(row?.[spec.id] ?? '');
    const label = String(row?.[spec.label] ?? '').toLowerCase();
    if (/^\d+$/.test(needle)) return id === needle || label.includes(needle);
    return label.includes(needle);
  };

  const lookupItem = (row, spec, op = null, overlay = null) => {
    const item = {
      value: String(row?.[spec.id] ?? ''),
      label: String(row?.[spec.label] ?? ''),
    };
    const changeKind = lookupChangeKind(op, overlay);
    if (changeKind) {
      item[LOOKUP_CHANGE_KIND] = changeKind;
      if (changeKind === 'request') item.__editorRequestId = String(op?.reqId || overlay?.request?.id || '');
    }
    return item;
  };

  const overlayLookupList = async (source, response, options = {}) => {
    const overlay = await lookupOverlay(source);
    if (!overlay || !Array.isArray(response?.items)) return response;

    const spec = overlay.spec;
    const minId = source === 'worlds' ? 0 : 1;
    const baseRows = response.items.map((item) => ({
      [spec.id]: Number(item?.value),
      [spec.label]: String(item?.label ?? ''),
    })).filter((row) => Number.isSafeInteger(row[spec.id]) && row[spec.id] >= minId);
    const baseIds = new Set(baseRows.map((row) => String(row[spec.id])));
    const byId = lookupOperationMap(overlay);
    let rows = overlay.overlayRows(baseRows, { search: '', offset: Number(options.offset) || 0 }) || baseRows;
    rows = rows.slice();

    // If a pending rename makes a row match the current search while its old
    // database label does not, the API will not return it. Use the operation's
    // before snapshot (or the guest's local label) as a lightweight fallback.
    if (!(Number(options.offset) > 0)) {
      for (const op of overlay.operations) {
        if (op?.type !== 'update') continue;
        const row = lookupOperationRow(op, overlay);
        if (!row || rows.some((entry) => Number(entry?.[spec.id]) === Number(row[spec.id]))) continue;
        if (lookupMatches(row, spec, options)) rows.push(row);
      }
    }

    const seen = new Set();
    const items = [];
    for (const row of rows) {
      const id = Number(row?.[spec.id]);
      if (!Number.isSafeInteger(id) || id < minId) continue;
      const key = String(id);
      if (seen.has(key)) continue;
      seen.add(key);
      const op = byId.get(key) || null;
      if (op?.type === 'delete') continue;
      // Base DB results have already passed the API's search/filter. Re-check
      // only rows touched by the request/draft because their label may change.
      if (op && !lookupMatches(row, spec, options)) continue;
      if (!baseIds.has(key) && !lookupMatches(row, spec, options)) continue;
      items.push(lookupItem(row, spec, op, overlay));
    }

    // Lookup APIs are ordered by ID; put newly created temporary IDs after the
    // persisted rows without disturbing the database's stable order.
    items.sort((a, b) => Number(a.value) - Number(b.value));

    let totalDelta = 0;
    if (overlay.type !== 'request' || overlay.request?.status === 'pending') {
      for (const op of overlay.operations) {
        const id = lookupOperationId(op, overlay.request);
        const after = lookupOperationRow(op, overlay);
        const before = op?.before && typeof op.before === 'object'
          ? op.before
          : (op?.label ? { [spec.id]: id, [spec.label]: op.label } : null);
        if (op?.type === 'create' && !baseIds.has(String(id)) && after && lookupMatches(after, spec, options)) totalDelta++;
        else if (op?.type === 'delete' && before && lookupMatches(before, spec, options)) totalDelta--;
        else if (op?.type === 'update' && op.before) {
          const wasListed = lookupMatches(before, spec, options);
          const isListed = after && lookupMatches(after, spec, options);
          totalDelta += Number(isListed) - Number(wasListed);
        }
      }
    }

    const hasNumericTotal = response.total !== null && response.total !== undefined
      && Number.isFinite(Number(response.total));
    return {
      ...response,
      items,
      ...(hasNumericTotal ? { total: Math.max(0, Number(response.total) + totalDelta) } : {}),
    };
  };

  const overlayLookupOne = async (source, response, id, overlay = null) => {
    overlay = overlay || await lookupOverlay(source);
    if (!overlay) return response;
    const spec = overlay.spec;
    const numericId = Number(id) || 0;
    const op = lookupOperationMap(overlay).get(String(numericId)) || null;
    if (!op) return response;
    if (op.type === 'delete') return { ...response, ok: true, item: null };

    const row = lookupOperationRow(op, overlay);
    if (op.type === 'create') return { ok: true, item: lookupItem(row, spec, op, overlay) };
    if (op.type === 'update' && row) {
      const item = response?.item ? { ...response.item } : { value: String(numericId), label: '' };
      item.value = String(numericId);
      item.label = String(row[spec.label] ?? '');
      const changeKind = lookupChangeKind(op, overlay);
      if (changeKind) item[LOOKUP_CHANGE_KIND] = changeKind;
      return { ...response, ok: true, item };
    }
    return response;
  };

  const readFilter = (el) => {
    if (!el) return null;
    const key = String(el.dataset.dbFilterKey || '').trim();
    if (!key) return null;
    const rawValues = el.dataset.dbFilterValues;
    if (rawValues) {
      try {
        const parsed = JSON.parse(rawValues);
        if (Array.isArray(parsed)) {
          const values = parsed.map(v => String(v ?? '').trim()).filter(Boolean);
          if (values.length) return { key, values };
        }
      } catch {}
    }
    const value = String(el.dataset.dbFilterValue ?? '').trim();
    if (value === '') return null;
    return { key, values: [value] };
  };

  const isAllowZeroSelect = (el) => el?.dataset?.allowZero === '1'
    || String(el?.dataset?.datasource || '').toLowerCase() === 'worlds'
    || String(el?.dataset?.dbSelect || '').toLowerCase() === 'world';

  const getSelectedValue = (el, { bindInputPath, root }) => {
    const allowZero = isAllowZeroSelect(el);
    if (bindInputPath) {
      const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
      const v = input ? String(input.value ?? '') : '';
      return (!allowZero && v === '0') ? '' : v;
    }
    // direct binding select
    const v = String(el.value || el.dataset.currentValue || '');
    return (!allowZero && v === '0') ? '' : v;
  };

  const ensureCurrentOption = async (db, source, el, { root, bindInputPath, labelMode, signal } = {}) => {
    const cur = getSelectedValue(el, { bindInputPath, root });
    if (!cur) return;
    if (Array.from(el.options).some(o => o.value === cur)) return;

    const one = await db.getOne(source, cur, { signal });
    if (!one?.ok || !one.item) return;

    const val = String(one.item.value);
    const baseLabel = String(one.item.label || '');
    const label = labelMode === 'name' ? baseLabel : `${val}: ${baseLabel}`;
    const opt = new Option(label, val, false, false);
    el.appendChild(opt);
    if (el.multiple) {
      opt.selected = true;
    } else {
      el.value = val;
    }
  };

  const initSearchableSelect = async (db, source, el, root, signal) => {
    const wrapper = el.closest('.editor-dbselect');
    if (wrapper) wrapper.setAttribute('data-db-state', 'connected');

    const searchInput = wrapper ? wrapper.querySelector('.editor-dbselect-search') : null;
    const moreBtn = wrapper ? wrapper.querySelector('.editor-dbselect-more') : null;
    const metaEl = wrapper ? wrapper.querySelector('.editor-dbselect-meta') : null;

    const bindInputPath = el.dataset.bindInputPath || '';
    const placeholder = el.dataset.placeholder || '— select —';
    const labelMode = (el.dataset.labelMode || 'id_name').toLowerCase();
    const pageSize = Number(el.dataset.dbLimit || 300);
    const multiple = !!el.multiple;
    const filter = readFilter(el);

    const state = { q: '', loaded: 0, total: null, hasMore: false, seq: 0, controller: null };

    const updateMeta = () => {
      if (!metaEl) return;
      if (!state.loaded) { metaEl.textContent = ''; return; }
      if (state.total == null) metaEl.textContent = `Shown: ${state.loaded}`;
      else metaEl.textContent = `Shown: ${state.loaded} of ${state.total}`;
    };

    const renderOptions = (items, { append = false } = {}) => {
      const selectedVal = getSelectedValue(el, { bindInputPath, root });

      if (!append) {
        el.innerHTML = '';
        if (!multiple) el.appendChild(new Option(placeholder, '', false, !selectedVal));
      }

      const existing = new Set(Array.from(el.options, option => option.value));
      const fragment = document.createDocumentFragment();
      for (const it of (items || [])) {
        const val = String(it.value);
        if (existing.has(val)) continue;
        const baseLabel = String(it.label || '');
        const label = labelMode === 'name' ? baseLabel : `${val}: ${baseLabel}`;
        const opt = new Option(label, val);
        if (!multiple && selectedVal && val === String(selectedVal)) opt.selected = true;
        fragment.appendChild(opt);
        existing.add(val);
      }
      el.appendChild(fragment);
    };

    const allowZero = isAllowZeroSelect(el);

    const syncSelectToInput = () => {
      if (!bindInputPath) return;
      const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
      if (!input) return;
      input.value = (el.value === '' ? (allowZero ? '' : '0') : String(el.value));
      input.dispatchEvent(new Event('input', { bubbles: true }));
      input.dispatchEvent(new Event('change', { bubbles: true }));
    };

    const syncInputToSelect = () => {
      if (!bindInputPath) return;
      const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
      if (!input) return;
      const v = allowZero ? String(input.value ?? '').trim() : String(input.value || '0');
      const has = v !== '' && Array.from(el.options).some(o => o.value === v);
      if (has) el.value = v;
      else if (v === '' || (!allowZero && v === '0')) el.value = '';
    };

    if (bindInputPath && el.dataset.dbBindInit !== '1') {
      el.dataset.dbBindInit = '1';
      el.addEventListener('change', syncSelectToInput);

      const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
      if (input && input.dataset.dbSelectSync !== '1') {
        input.dataset.dbSelectSync = '1';
        input.addEventListener('input', syncInputToSelect);
        input.addEventListener('change', syncInputToSelect);
      }
    }

    const loadPage = async ({ reset = false } = {}) => {
      if (signal.aborted || !el.isConnected) return;
      const seq = ++state.seq;
      state.controller?.abort();
      state.controller = new AbortController();
      signal.addEventListener('abort', () => state.controller.abort(), { once: true, signal: state.controller.signal });
      const q = (searchInput ? searchInput.value : '').trim();

      if (reset || q !== state.q) {
        state.q = q;
        state.loaded = 0;
        state.total = null;
        state.hasMore = false;
      }

      el.disabled = true;
      const res = await db.list(source, {
        search: state.q,
        limit: pageSize,
        offset: state.loaded,
        withTotal: true,
        filterKey: filter?.key,
        filterValues: filter?.values,
        signal: state.controller.signal,
      });
      if (seq !== state.seq || signal.aborted || !el.isConnected) return;
      if (!res?.ok) {
        el.dataset.dbFailed = '1';
        el.dataset.dbLoaded = '0';
        el.innerHTML = '';
        el.appendChild(new Option('Loading failed', '', true, true));
        el.disabled = true;
        if (moreBtn) moreBtn.classList.add('hidden');
        if (metaEl) metaEl.textContent = '';
        return;
      }

      el.dataset.dbFailed = '0';
      // Mark as loaded so UIManager can reliably switch the wrapper to "connected" state.
      // (Searchable selects load pages incrementally, but from UX standpoint they are "ready".)
      el.dataset.dbLoaded = '1';

      renderOptions(res.items || [], { append: state.loaded > 0 });
      state.loaded += (res.items || []).length;
      state.total = (typeof res.total === 'number') ? res.total : null;
      state.hasMore = !!res.has_more;

      await ensureCurrentOption(db, source, el, { root, bindInputPath, labelMode, signal: state.controller.signal });
      if (seq !== state.seq || signal.aborted || !el.isConnected) return;

      if (moreBtn) moreBtn.classList.toggle('hidden', !state.hasMore);
      updateMeta();
      el.disabled = false;
    };

    // Debounced search
    let t = null;
    const debounced = () => {
      if (t) clearTimeout(t);
      t = setTimeout(() => { t = null; loadPage({ reset: true }).catch(() => {}); }, 200);
    };

    if (searchInput && el.dataset.dbSearchBind !== '1') {
      el.dataset.dbSearchBind = '1';
      searchInput.addEventListener('input', debounced, { signal });
      searchInput.addEventListener('focus', debounced, { signal });
    }
    if (moreBtn && moreBtn.dataset.dbMoreBind !== '1') {
      moreBtn.dataset.dbMoreBind = '1';
      moreBtn.addEventListener('click', () => loadPage({ reset: false }).catch(() => {}), { signal });
    }

    signal.addEventListener('abort', () => {
      if (t) clearTimeout(t);
      state.seq += 1;
      state.controller?.abort();
      delete el.dataset.dbSearchBind;
      delete el.dataset.dbMoreBind;
      delete el.dataset.dbBindInit;
      const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
      if (input) delete input.dataset.dbSelectSync;
    }, { once: true });
    await loadPage({ reset: true });
  };

  const initBulkSelect = (source, els, root, items) => {
    for (const el of els) {
      const signal = initElements.get(el)?.signal;
      el.dataset.dbFailed = '0';
      const wrapper = el.closest('.editor-dbselect');
      if (wrapper) wrapper.setAttribute('data-db-state', 'connected');

      const multiple = !!el.multiple;
      const placeholder = el.dataset.placeholder || '— select —';
      const labelMode = (el.dataset.labelMode || 'id_name').toLowerCase();
      const bindInputPath = el.dataset.bindInputPath || '';

      const prev = multiple
        ? (() => {
            const selected = Array.from(el.selectedOptions).map(o => String(o.value)).filter(v => v !== '');
            if (selected.length) return selected;
            // If options are not yet loaded but we rendered initial selected placeholders:
            const curRaw = el.dataset.currentValues;
            if (curRaw) {
              try {
                const arr = JSON.parse(curRaw);
                if (Array.isArray(arr)) return arr.map(x => String(x)).filter(v => v !== '' && v !== '0');
              } catch {}
            }
            return [];
          })()
        : getSelectedValue(el, { bindInputPath, root });

      el.innerHTML = '';
      if (!multiple) el.appendChild(new Option(placeholder, '', false, !prev));

      const previous = Array.isArray(prev) ? new Set(prev) : null;
      const fragment = document.createDocumentFragment();
      for (const it of (items || [])) {
        const val = String(it.value);
        const baseLabel = String(it.label || '');
        const label = labelMode === 'name' ? baseLabel : `${val}: ${baseLabel}`;
        const opt = new Option(label, val);
        if (multiple) opt.selected = previous?.has(val) || false;
        else opt.selected = !!prev && String(prev) === val;
        fragment.appendChild(opt);
      }
      el.appendChild(fragment);

      // fallback for unknown id
      if (!multiple && prev && !Array.from(el.options).some(o => o.value === String(prev))) {
        el.appendChild(new Option(`${prev}: (not found)`, String(prev), true, true));
      }

      el.disabled = false;
      el.dataset.dbLoaded = '1';

      // client filter
      const searchInput = wrapper ? wrapper.querySelector('.editor-dbselect-search') : null;
      const metaEl = wrapper ? wrapper.querySelector('.editor-dbselect-meta') : null;
      const moreBtn = wrapper ? wrapper.querySelector('.editor-dbselect-more') : null;
      if (moreBtn) moreBtn.classList.add('hidden');
      if (metaEl) {
        const cnt = multiple ? el.options.length : Math.max(0, el.options.length - 1);
        metaEl.textContent = cnt ? `Shown: ${cnt}` : '';
      }

      if (searchInput && el.dataset.dbClientFilter !== '1') {
        el.dataset.dbClientFilter = '1';
        const runFilter = () => {
          const q = (searchInput.value || '').trim().toLowerCase();
          const opts = el.options;
          for (let i = 0; i < opts.length; i++) {
            const opt = opts[i];
            if (opt.value === '' || !q) {
              opt.hidden = false;
            } else {
              opt.hidden = !String(opt.text || '').toLowerCase().includes(q);
            }
          }
        };
        searchInput.addEventListener('input', runFilter, { signal });
        searchInput.addEventListener('focus', runFilter, { signal });
      }

      // helper bind sync
      if (bindInputPath && el.dataset.dbBindInit !== '1') {
        el.dataset.dbBindInit = '1';
        const allowZero = isAllowZeroSelect(el);
        const syncToInput = () => {
          const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
          if (!input) return;
          input.value = (el.value === '' ? (allowZero ? '' : '0') : String(el.value));
          input.dispatchEvent(new Event('input', { bubbles: true }));
          input.dispatchEvent(new Event('change', { bubbles: true }));
        };
        el.addEventListener('change', syncToInput, { signal });

        const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
        if (input && input.dataset.dbSelectSync !== '1') {
          input.dataset.dbSelectSync = '1';
          const syncToSelect = () => {
            const v = allowZero ? String(input.value ?? '').trim() : String(input.value || '0');
            const has = v !== '' && Array.from(el.options).some(o => o.value === v);
            if (has) el.value = v;
            else if (v === '' || (!allowZero && v === '0')) el.value = '';
          };
          input.addEventListener('input', syncToSelect, { signal });
          input.addEventListener('change', syncToSelect, { signal });
        }
      }
      signal?.addEventListener('abort', () => {
        delete el.dataset.dbClientFilter;
        delete el.dataset.dbBindInit;
        const input = root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`);
        if (input) delete input.dataset.dbSelectSync;
      }, { once: true });
    }
  };

  // New UI: single searchable input + dropdown ("combo") for db_select.
  // It binds to an underlying numeric input via data-bind-input-path.
  const initDbCombo = async (db, combo, root, signal) => {
    if (!combo || combo.dataset.dbComboInited === '1') return;
    combo.dataset.dbComboInited = '1';

    const source = combo.dataset.datasource || '';
    if (!source) return;

    const input = combo.querySelector('.editor-dbcombo-input');
    const clearBtn = combo.querySelector('.editor-dbcombo-clear');
    const dropdownLocal = combo.querySelector('.editor-dbcombo-dropdown');

    // The portal is created only while open. This keeps document.body and the
    // global listener set bounded when forms are repeatedly rerendered.
    let dropdown = dropdownLocal;
    let portal = null;
    let removalObserver = null;
    if (dropdownLocal) dropdownLocal.style.display = 'none';
    const bindInputPath = combo.dataset.bindInputPath || '';
    const placeholder = combo.dataset.placeholder || '— select —';
    const labelMode = (combo.dataset.labelMode || 'id_name').toLowerCase();
    const pageSize = Number(combo.dataset.dbLimit || 300);
    const searchable = combo.dataset.dbSearchable === '1';
    const filter = readFilter(combo);
    const extraOptions = (() => {
      const raw = String(combo.dataset.extraOptions || '').trim();
      if (!raw) return [];
      try {
        const parsed = JSON.parse(raw);
        if (!Array.isArray(parsed)) return [];
        return parsed
          .filter((opt) => opt && typeof opt === 'object' && opt.value !== undefined)
          .map((opt) => ({ value: String(opt.value), label: String(opt.label ?? opt.value) }));
      } catch {
        return [];
      }
    })();

    const bound = bindInputPath
      ? root.querySelector(`[data-path="${cssEscape(bindInputPath)}"]`)
      : combo.querySelector('input[data-path]');

    const allowZero = combo.dataset.allowZero === '1' || source.toLowerCase() === 'worlds';
    const coerceSelected = (v) => {
      const s = String(v ?? '').trim();
      if (!s || (!allowZero && s === '0')) return '';
      return s;
    };

    const setDbState = (state) => {
      combo.setAttribute('data-db-state', state);
      // The numeric fallback remains available while the visual combo is down.
      if (input) input.disabled = state === 'disconnected';
    };

    const formatLabel = (val, baseLabel) => {
      const v = String(val);
      const l = String(baseLabel || '');
      return labelMode === 'name' ? l : `${v}: ${l}`;
    };

    const findExtraOption = (val) => {
      const key = String(val ?? '');
      return extraOptions.find((opt) => String(opt.value) === key) || null;
    };

    const filterExtraOptions = (query) => {
      if (!extraOptions.length) return [];
      const q = String(query || '').trim().toLowerCase();
      if (!q) return extraOptions;
      return extraOptions.filter((opt) => {
        const value = String(opt.value || '').toLowerCase();
        const label = String(opt.label || '').toLowerCase();
        return value.includes(q) || label.includes(q);
      });
    };

    let blurTimer = null;
    const state = {
      open: false,
      q: '',
      items: null,      // for client filter mode
      activeIndex: -1,
      lastResults: [],
      querySeq: 0,
      queryController: null,
    };

    const placeDropdown = () => {
      if (!portal || !input || !dropdown) return;
      const rect = input.getBoundingClientRect();
      const margin = 6;
      const viewport = window.visualViewport;
      const vw = viewport?.width || window.innerWidth || document.documentElement.clientWidth || 0;
      const vh = viewport?.height || window.innerHeight || document.documentElement.clientHeight || 0;
      const viewportTop = viewport?.offsetTop || 0;
      const availBelow = viewportTop + vh - rect.bottom - margin - 12;
      const availAbove = rect.top - viewportTop - margin - 12;
      const preferAbove = availBelow < 160 && availAbove > availBelow;
      const maxHeight = Math.max(40, Math.min(320, preferAbove ? availAbove : availBelow));

      const width = Math.min(Math.max(140, rect.width), Math.max(40, vw - 16));
      const left = Math.max(8, Math.min(rect.left, Math.max(8, vw - width - 8)));

      dropdown.style.position = 'fixed';
      dropdown.style.left = `${left}px`;
      dropdown.style.right = 'auto';
      dropdown.style.width = `${width}px`;
      dropdown.style.zIndex = '10000';
      dropdown.style.maxHeight = `${maxHeight}px`;

      if (preferAbove) {
        dropdown.style.bottom = '';
        dropdown.style.top = `${Math.max(viewportTop + 8, rect.top - margin - maxHeight)}px`;
      } else {
        const top = Math.min(Math.max(8, rect.bottom + margin), Math.max(viewportTop + 8, viewportTop + vh - maxHeight - 8));
        dropdown.style.bottom = '';
        dropdown.style.top = `${top}px`;
      }
    };

    const onViewport = () => {
      if (state.open) placeDropdown();
    };
    const onOutside = (event) => {
      if (!combo.isConnected || (!combo.contains(event.target) && !(portal && portal.contains(event.target)))) close();
    };

    const close = () => {
      if (!state.open && !portal) { debouncedQuery.cancel(); state.queryController?.abort(); return; }
      state.open = false;
      state.activeIndex = -1;
      state.querySeq += 1;
      state.queryController?.abort?.();
      state.queryController = null;
      debouncedQuery.cancel();
      removalObserver?.disconnect();
      removalObserver = null;
      window.visualViewport?.removeEventListener('resize', onViewport);
      window.visualViewport?.removeEventListener('scroll', onViewport);
      window.removeEventListener('resize', onViewport);
      window.removeEventListener('scroll', onViewport, true);
      document.removeEventListener('mousedown', onOutside);
      dropdown?.classList.remove('open');
      if (portal) {
        portal.removeEventListener('click', onDropdownClick);
        portal.remove();
        portal = null;
        dropdown = dropdownLocal;
      }
    };

    const open = () => {
      if (signal.aborted || !combo.isConnected) return;
      if (state.open) {
        placeDropdown();
        return;
      }
      if (dropdownLocal && !portal) {
        try {
          portal = document.createElement('div');
          portal.className = 'editor-dbcombo-dropdown editor-dbcombo-dropdown-portal';
          portal.setAttribute('role', 'listbox');
          portal.addEventListener('click', onDropdownClick);
          document.body.appendChild(portal);
          dropdown = portal;
        } catch {
          portal = null;
          dropdown = dropdownLocal;
          dropdownLocal.style.display = '';
        }
      }
      state.open = true;
      if (portal && state.lastResults.length) renderList(state.lastResults);
      dropdown?.classList.add('open');
      window.visualViewport?.addEventListener('resize', onViewport);
      window.visualViewport?.addEventListener('scroll', onViewport);
      window.addEventListener('resize', onViewport);
      window.addEventListener('scroll', onViewport, { capture: true, passive: true });
      document.addEventListener('mousedown', onOutside);
      if (typeof MutationObserver === 'function' && document.body) {
        removalObserver?.disconnect();
        removalObserver = new MutationObserver(() => {
          if (!combo.isConnected) close();
        });
        removalObserver.observe(document.body, { childList: true, subtree: true });
      }
      placeDropdown();
    };

    const dispatchBound = () => {
      if (!bound) return;
      bound.dispatchEvent(new Event('input', { bubbles: true }));
      bound.dispatchEvent(new Event('change', { bubbles: true }));
    };

    const syncClearButton = () => {
      if (!clearBtn) return;
      const hasVal = !!readBoundValue() || !!(input && String(input.value || '').trim());
      const disabled = !!(input && input.disabled);
      clearBtn.hidden = !hasVal || disabled;
    };

    const writeBoundValue = (val) => {
      if (!bound) return;
      const str = val !== undefined && val !== null ? String(val).trim() : '';
      bound.value = str ? str : (allowZero ? '' : '0');
      dispatchBound();
      syncClearButton();
    };

    const readBoundValue = () => {
      if (!bound) return '';
      return coerceSelected(bound.value);
    };

    const renderList = (items, { emptyText = 'No options' } = {}) => {
      if (!dropdown) return;
      const arr = Array.isArray(items) ? items : [];
      const combined = [];
      const seen = new Set();
      const extras = filterExtraOptions(state.q);
      extras.forEach((opt) => {
        const value = String(opt.value);
        if (seen.has(value)) return;
        combined.push({ ...opt, value, label: opt.label, isExtra: true });
        seen.add(value);
      });
      arr.forEach((it) => {
        const value = String(it.value);
        if (seen.has(value)) return;
        combined.push({ ...it, value, label: it.label, isExtra: false });
        seen.add(value);
      });
      state.lastResults = combined;
      state.activeIndex = -1;

      dropdown.replaceChildren();
      if (!combined.length) {
        const empty = document.createElement('div');
        empty.className = 'editor-dbcombo-empty';
        empty.textContent = emptyText;
        dropdown.appendChild(empty);
        return;
      }

      const fragment = document.createDocumentFragment();
      combined.forEach((item, index) => {
        const button = document.createElement('button');
        button.type = 'button';
        const changeKind = item[LOOKUP_CHANGE_KIND] || '';
        button.className = `editor-dbcombo-option${changeKind ? ` editor-dbcombo-option--${changeKind}` : ''}`;
        button.setAttribute('role', 'option');
        button.dataset.value = String(item.value);
        button.dataset.index = String(index);
        const label = document.createElement('span');
        label.className = 'editor-dbcombo-option-label';
        label.textContent = formatLabel(item.value, item.label);
        button.appendChild(label);
        if (changeKind) {
          const status = document.createElement('span');
          status.className = `editor-dbcombo-option-badge editor-dbcombo-option-badge--${changeKind}`;
          status.textContent = changeKind === 'request' ? 'In request' : 'Draft';
          button.appendChild(status);
          button.title = changeKind === 'request'
            ? `In request${item.__editorRequestId ? ` ${item.__editorRequestId}` : ''}`
            : 'Draft';
          button.setAttribute('aria-label', `${formatLabel(item.value, item.label)} · ${status.textContent}`);
        } else {
          button.setAttribute('aria-label', formatLabel(item.value, item.label));
        }
        fragment.appendChild(button);
      });
      dropdown.appendChild(fragment);
    };

    // One delegated handler replaces a listener per option. Values and labels
    // are assigned through DOM properties, so DB content cannot inject HTML.
    const onDropdownClick = (event) => {
      const button = event.target?.closest?.('.editor-dbcombo-option');
      if (!button || !dropdown?.contains(button)) return;
      const value = String(button.dataset.value || '');
      if (!value) return;
      const picked = state.lastResults[Number(button.dataset.index)];
      writeBoundValue(value);
      if (input) {
        input.value = picked ? formatLabel(picked.value, picked.label) : value;
        input.dataset.lookupChangeKind = picked?.[LOOKUP_CHANGE_KIND] || '';
        input.title = picked?.[LOOKUP_CHANGE_KIND] === 'request'
          ? `In request${picked.__editorRequestId ? ` ${picked.__editorRequestId}` : ''}`
          : picked?.[LOOKUP_CHANGE_KIND] === 'draft' ? 'Draft' : '';
      }
      syncClearButton();
      close();
    };
    dropdownLocal?.addEventListener('click', onDropdownClick, { signal });

    let displaySeq = 0;
    const ensureDisplay = async () => {
      const seq = ++displaySeq;
      if (!input) return;
      const cur = readBoundValue();
      if (!cur) {
        input.value = '';
        input.placeholder = placeholder;
        syncClearButton();
        return;
      }
      const extra = findExtraOption(cur);
      if (extra) {
        input.value = formatLabel(extra.value, extra.label);
        syncClearButton();
        return;
      }
      try {
        const one = await db.getOne(source, cur, { signal });
        if (signal.aborted || !combo.isConnected || seq !== displaySeq || readBoundValue() !== cur || state.open) return;
        if (one?.ok && one.item) {
          input.value = formatLabel(one.item.value, one.item.label);
          input.dataset.lookupChangeKind = one.item[LOOKUP_CHANGE_KIND] || '';
          input.title = one.item[LOOKUP_CHANGE_KIND] === 'request'
            ? `In request${one.item.__editorRequestId ? ` ${one.item.__editorRequestId}` : ''}`
            : one.item[LOOKUP_CHANGE_KIND] === 'draft' ? 'Draft' : '';
          syncClearButton();
          return;
        }
      } catch {}
      // A slow lookup must not replace a newer selection or a search query.
      if (signal.aborted || !combo.isConnected || seq !== displaySeq || readBoundValue() !== cur || state.open) return;
      // Fallback: show raw id
      input.value = cur;
      syncClearButton();
    };

    if (clearBtn) {
      clearBtn.addEventListener('mousedown', (event) => {
        event.preventDefault();
      }, { signal });
      clearBtn.addEventListener('click', (event) => {
        event.preventDefault();
        event.stopPropagation();
        if (input) {
          input.value = '';
          input.placeholder = placeholder;
        }
        writeBoundValue('');
        close();
      }, { signal });
    }

    const loadClientItemsIfNeeded = async () => {
      if (state.items) return true;
      const res = await db.list(source, { limit: 5000, offset: 0, filterKey: filter?.key, filterValues: filter?.values, signal });
      if (!res?.ok) return false;
      state.items = res.items || [];
      return true;
    };

    const query = async (qRaw) => {
      if (!input) return;
      const q = String(qRaw ?? '').trim();
      state.q = q;
      const querySeq = ++state.querySeq;
      state.queryController?.abort?.();
      state.queryController = new AbortController();
      const signal = state.queryController.signal;

      // If DB is down -> show fallback
      try {
        if (searchable) {
          const res = await db.list(source, {
            search: q,
            limit: pageSize,
            offset: 0,
            withTotal: false,
            filterKey: filter?.key,
            filterValues: filter?.values,
            signal
          });
          if (querySeq !== state.querySeq || signal.aborted) return;
          if (!res?.ok) {
            setDbState('disconnected');
            close();
            return;
          }
          setDbState('connected');
          renderList(res.items || [], { emptyText: q ? 'Nothing found' : 'No options' });
          return;
        }

        const ok = await loadClientItemsIfNeeded();
        if (querySeq !== state.querySeq || signal.aborted) return;
        if (!ok) {
          setDbState('disconnected');
          close();
          return;
        }
        setDbState('connected');
        const needle = q.toLowerCase();
        const filtered = !needle
          ? state.items.slice(0, pageSize)
          : state.items.filter((it) => {
              const v = String(it.value).toLowerCase();
              const l = String(it.label || '').toLowerCase();
              return v.includes(needle) || l.includes(needle) || `${v}: ${l}`.includes(needle);
            }).slice(0, pageSize);
        renderList(filtered, { emptyText: q ? 'Nothing found' : 'No options' });
      } catch (err) {
        if (signal.aborted || querySeq !== state.querySeq) return;
        setDbState('disconnected');
        close();
      }
    };

    // Events
    const debouncedQuery = window.EditorCore.utils.debounce(query, 150);

    if (input) {
      input.addEventListener('focus', () => {
        open();
        debouncedQuery(input.value);
      }, { signal });
      input.addEventListener('click', () => {
        open();
        debouncedQuery(input.value);
      }, { signal });
      input.addEventListener('input', () => {
        const raw = String(input.value || '').trim();
        if (!raw) {
          writeBoundValue('');
        } else {
          syncClearButton();
        }
        open();
        debouncedQuery(input.value);
      }, { signal });
      input.addEventListener('keydown', (e) => {
        if (!dropdown) return;
        const opts = Array.from(dropdown.querySelectorAll('.editor-dbcombo-option'));

        if (e.key === 'Escape') {
          close();
          return;
        }
        if (e.key === 'ArrowDown') {
          if (!opts.length) return;
          e.preventDefault();
          state.activeIndex = Math.min(opts.length - 1, state.activeIndex + 1);
          opts.forEach(b => b.classList.remove('active'));
          opts[state.activeIndex]?.classList.add('active');
          opts[state.activeIndex]?.scrollIntoView?.({ block: 'nearest' });
          return;
        }
        if (e.key === 'ArrowUp') {
          if (!opts.length) return;
          e.preventDefault();
          state.activeIndex = Math.max(0, state.activeIndex - 1);
          opts.forEach(b => b.classList.remove('active'));
          opts[state.activeIndex]?.classList.add('active');
          opts[state.activeIndex]?.scrollIntoView?.({ block: 'nearest' });
          return;
        }
        if (e.key === 'Enter') {
          // If option is highlighted -> pick it.
          if (state.activeIndex >= 0 && opts[state.activeIndex]) {
            e.preventDefault();
            opts[state.activeIndex].click();
            return;
          }
          // If user typed a pure numeric id -> accept.
          const raw = String(input.value || '').trim();
          if (/^\d+$/.test(raw)) {
            e.preventDefault();
            writeBoundValue(raw);
            ensureDisplay();
            close();
          }
        }
      }, { signal });
      input.addEventListener('blur', () => {
        // Small delay so click on option works.
        clearTimeout(blurTimer);
        blurTimer = setTimeout(() => {
          const ae = document.activeElement;
          if (!combo.contains(ae) && !(portal && portal.contains(ae))) close();
        }, 150);
      }, { signal });
    }

    // Keep display synced when underlying input changes
    if (bound && bound.dataset.dbComboSync !== '1') {
      bound.dataset.dbComboSync = '1';
      bound.addEventListener('input', ensureDisplay, { signal });
      bound.addEventListener('change', ensureDisplay, { signal });
    }

    combo.addEventListener('editor-db:refresh', () => {
      state.items = null;
      if (!state.open) ensureDisplay();
    }, { signal });

    signal.addEventListener('abort', () => {
      close();
      clearTimeout(blurTimer);
      delete combo.dataset.dbComboInited;
      if (bound) delete bound.dataset.dbComboSync;
    }, { once: true });
    // Initial label
    await ensureDisplay();
  };

  const DB = {
    endpoint: DEFAULT_ENDPOINT,

    invalidateCache() {
      cache.clear();
      document.querySelectorAll('.editor-dbcombo').forEach((combo) => {
        combo.dispatchEvent(new Event('editor-db:refresh'));
      });
    },

    resolveSource(dbKey) {
      const map = window.EditorCore?.DBMap || {};
      return map?.[dbKey]?.source || null;
    },

    async getConfig() {
      return fetchJson(`${this.endpoint}?action=get_config`);
    },

    async saveConfig(payload) {
      cache.clear();
      return fetchJson(`${this.endpoint}?action=save_config`, { method: 'POST', body: payload });
    },

    // Проверка соединения ждёт ответа сервера игровой БД — 20 секунд.
    async testConnection() {
      return fetchJson(`${this.endpoint}?action=test`, { method: 'POST', body: {}, timeout: 20000 });
    },

    async testSkins({ url = '' } = {}) {
      return fetchJson(`${this.endpoint}?action=test_skins`, { method: 'POST', body: { url }, timeout: 20000 });
    },

    // Мост к картам игрового сервера: адрес можно проверить до сохранения.
    async testMapApi({ url = '', token = '' } = {}) {
      return fetchJson(`${this.endpoint}?action=test_map_api`, { method: 'POST', body: { url, token }, timeout: 20000 });
    },

    async listDumps() {
      return fetchJson(`${MAINT_ENDPOINT}?action=list_dumps`);
    },

    // Дамп большой базы пишется и восстанавливается минутами — таймаут на вызов.
    async createDump(payload) {
      return fetchJson(`${MAINT_ENDPOINT}?action=create_dump`, { method: 'POST', body: payload, timeout: 300000 });
    },

    async restoreDump(payload) {
      return fetchJson(`${MAINT_ENDPOINT}?action=restore_dump`, { method: 'POST', body: payload, timeout: 900000 });
    },

    async deleteDump(payload) {
      return fetchJson(`${MAINT_ENDPOINT}?action=delete_dump`, { method: 'POST', body: payload });
    },

    async getOne(source, id, { signal } = {}) {
      const overlay = await lookupOverlay(source);
      const numericId = Number(id) || 0;
      const localOperation = overlay
        ? lookupOperationMap(overlay).get(String(numericId)) || null
        : null;
      if (localOperation?.type === 'create') {
        return { ok: true, item: lookupItem(lookupOperationRow(localOperation, overlay), overlay.spec, localOperation, overlay) };
      }
      if (localOperation?.type === 'delete') return { ok: true, item: null };

      const key = `one:${source}:${id}`;
      const qs = new URLSearchParams({ action: 'get_one', source, id: String(id) }).toString();
      const response = await cache.load(key, () => fetchJson(`${this.endpoint}?${qs}`, { signal }), cacheOptions(signal));
      return overlayLookupOne(source, response, id, overlay);
    },

    async list(source, { search = '', limit = 1000, offset = 0, withTotal = false, filterKey = '', filterValue = '', filterValues = [], signal = null } = {}) {
      const resolvedFilterKey = String(filterKey || '');
      const normalizedValues = Array.isArray(filterValues)
        ? filterValues.map(v => String(v ?? '').trim()).filter(Boolean)
        : (filterValue ? [String(filterValue)] : []);
      const resolvedFilterValue = normalizedValues.join('|');
      const key = `list:${source}:${search}:${limit}:${offset}:${withTotal ? 1 : 0}:${resolvedFilterKey}:${resolvedFilterValue}`;
      const params = { action: 'list', source, search, limit: String(limit), offset: String(offset) };
      if (withTotal) params.with_total = '1';
      if (resolvedFilterKey && normalizedValues.length) {
        params.filter_key = resolvedFilterKey;
        if (normalizedValues.length > 1) {
          params.filter_values = JSON.stringify(normalizedValues);
        } else {
          params.filter_value = normalizedValues[0];
        }
      }
      const qs = new URLSearchParams(params).toString();
      const response = await cache.load(key, () => fetchJson(`${this.endpoint}?${qs}`, { signal }), cacheOptions(signal));
      return overlayLookupList(source, response, { search, offset, filterKey, filterValue, filterValues });
    },

    isInitOwner(root, element) {
      const entry = initElements.get(element);
      return !!entry && entry.scope === initScopes.get(root) && !entry.signal.aborted;
    },

    cancelInit(root = document) {
      initScopes.get(root)?.abort();
      initScopes.delete(root);
    },

    async init(root = document) {
      this.cancelInit(root);
      const controller = new AbortController();
      const signal = controller.signal;
      initScopes.set(root, controller);
      const active = (el) => !signal.aborted && initElements.get(el)?.scope === controller
        && !initElements.get(el)?.signal.aborted && el.isConnected && (root.contains?.(el) ?? true);
      const list = (source, options) => this.list(source, { ...options, signal });
      window.EditorCore.RelatedRecords?.init(root);
      const selects = Array.from(root.querySelectorAll('select[data-datasource]'));
      const combos = Array.from(root.querySelectorAll('.editor-dbcombo[data-datasource]'));
      if (!selects.length && !combos.length) return;
      for (const element of [...selects, ...combos]) claimElement(element, root, controller);

      const bySource = new Map();
      for (const el of selects) {
        const source = el.dataset.datasource;
        if (!source) continue;
        const filter = readFilter(el);
        const filterKey = filter ? `${filter.key}=${filter.values.join('|')}` : '';
        const groupKey = `${source}::${filterKey}`;
        if (!bySource.has(groupKey)) {
          bySource.set(groupKey, { source, filter, els: [] });
        }
        bySource.get(groupKey).els.push(el);
      }

      // Mark all selects loading synchronously before issuing parallel fetches.
      for (const { els } of bySource.values()) {
        for (const el of els) {
          if (!active(el)) continue;
          const current = el.value || el.dataset.currentValue || '';
          if (!el.dataset.dbLoaded) {
            const hasMeaningful = !!current && (isAllowZeroSelect(el) || current !== '0');
            // If FieldRenderer already rendered a selected placeholder option, keep it so the user sees the value.
            // Otherwise show a loading marker.
            if (!hasMeaningful && (!el.options || el.options.length <= 1)) {
              el.innerHTML = '';
              el.appendChild(new Option('Loading…', '', true, true));
            }
          }
          el.disabled = true;
        }
      }

      const loadSelectGroup = async ({ source, filter, els }) => {
        const anySearchable = els.some(e => e.dataset.dbSearchable === '1');

        if (anySearchable) {
          const tasks = [];
          for (const el of els) {
            if (el.dataset.dbSearchable === '1' && active(el)) {
              tasks.push(initSearchableSelect(this, source, el, root, initElements.get(el).signal));
            }
          }
          const bulkEls = els.filter(e => e.dataset.dbSearchable !== '1');
          if (bulkEls.length) {
            tasks.push((async () => {
              const res = await list(source, { limit: 5000, offset: 0, filterKey: filter?.key, filterValues: filter?.values });
              if (signal.aborted) return;
              if (!res?.ok) {
                for (const el of bulkEls.filter(active)) {
                  el.disabled = true;
                  el.innerHTML = '';
                  el.appendChild(new Option('No database connection', '', true, true));
                  const wrapper = el.closest('.editor-dbselect');
                  if (wrapper) wrapper.setAttribute('data-db-state', 'disconnected');
                }
              } else {
                initBulkSelect(source, bulkEls.filter(active), root, res.items || []);
              }
            })());
          }
          await Promise.all(tasks);
          return;
        }

        // Bulk mode
        const PAGE = 1000;
        const CAP = 5000;
        let items = [];
        let offset = 0;
        let ok = true;

        while (true) {
          const res = await list(source, { limit: PAGE, offset, filterKey: filter?.key, filterValues: filter?.values });
          if (signal.aborted) return;
          if (!res?.ok) { ok = false; break; }
          const page = res.items || [];
          items = items.concat(page);
          if (!res.has_more) break;
          offset += page.length;
          if (items.length >= CAP) break;
          if (!page.length) break;
        }

        if (!ok) {
          for (const el of els.filter(active)) {
            el.dataset.dbFailed = '1';
            el.disabled = true;
            el.innerHTML = '';
            el.appendChild(new Option('No database connection', '', true, true));
            const wrapper = el.closest('.editor-dbselect');
            if (wrapper) wrapper.setAttribute('data-db-state', 'disconnected');
          }
          return;
        }

        initBulkSelect(source, els.filter(active), root, items);
      };

      // Load all lookup selects and dbcombo widgets concurrently in one wave.
      await Promise.all([
        ...Array.from(bySource.values()).map(loadSelectGroup),
        ...combos.filter(active).map((combo) => initDbCombo(this, combo, root, initElements.get(combo).signal)),
      ]);
      if (!signal.aborted) window.EditorCore.RelatedRecords?.init(root);
    }
  };

  window.EditorCore = window.EditorCore || {};
  window.EditorCore.DB = DB;
})();
