import {
  CLIP_CATEGORIES,
  defaultCategoryForLayer,
  deleteClip,
  detectHasTwixtor,
  duplicateClip,
  listLibraryClips,
  renameClip,
  saveLayerToLibrary,
  toggleClipFavorite,
} from '../clipLibrary.js';
import { getMediaRecord } from '../storage.js';
import { escapeHtml } from './home.js';
import { iconSvg } from './icons.js';

function formatClipDuration(ms) {
  const sec = Math.max(0, (ms || 0) / 1000);
  return `${sec.toFixed(sec >= 10 ? 1 : 2)}s`;
}

export function openSaveClipModal({ project, layer, mediaCache, onSaved, onToast }) {
  if (!layer) return;
  const hasTwx = detectHasTwixtor(layer);
  let category = defaultCategoryForLayer(layer);
  let clipName = layer.name || 'Saved Clip';
  let tagsText = hasTwx ? 'twixtor' : '';

  const modalRoot = document.getElementById('modal-root');
  modalRoot.classList.remove('hidden');

  const draw = () => {
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Save to Clip Library</div>
          <button class="btn btn-icon btn-sm" id="scl-close">${iconSvg('close', 16)}</button>
        </div>
        <div>
          <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:4px;">Clip Name</label>
          <input class="input-dark" id="scl-name" value="${escapeHtml(clipName)}" maxlength="60" />
        </div>
        <div>
          <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:6px;">
            Category ${hasTwx ? '<span class="badge-chip" style="color:var(--accent); border-color:var(--accent); margin-left:6px;">TWX Detected</span>' : ''}
          </label>
          <div style="display:flex; gap:6px; flex-wrap:wrap;">
            ${CLIP_CATEGORIES.map((c) => `
              <button class="pill-toggle ${category === c.id ? 'active' : ''}" data-scl-cat="${c.id}">${c.label}</button>
            `).join('')}
          </div>
        </div>
        <div>
          <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:4px;">Tags (comma separated)</label>
          <input class="input-dark" id="scl-tags" value="${escapeHtml(tagsText)}" placeholder="e.g. velocity, zoom, glow" />
        </div>
        <button class="btn btn-primary" id="scl-save" style="width:100%; padding:10px;">Save Clip</button>
      </div>
    `;

    modalRoot.querySelector('#scl-close').onclick = () => modalRoot.classList.add('hidden');
    modalRoot.querySelector('#scl-name').oninput = (e) => { clipName = e.target.value; };
    modalRoot.querySelector('#scl-tags').oninput = (e) => { tagsText = e.target.value; };
    modalRoot.querySelectorAll('[data-scl-cat]').forEach((btn) => {
      btn.onclick = () => {
        category = btn.dataset.sclCat;
        draw();
      };
    });
    modalRoot.querySelector('#scl-save').onclick = async () => {
      const btn = modalRoot.querySelector('#scl-save');
      btn.disabled = true;
      btn.textContent = 'Saving…';
      try {
        let mediaRec = mediaCache?.get?.(layer.mediaId)?.record || null;
        if (!mediaRec && layer.mediaId) {
          mediaRec = await getMediaRecord(layer.mediaId);
        }
        const tags = tagsText.split(',').map((t) => t.trim()).filter(Boolean);
        const saved = await saveLayerToLibrary(project, layer, mediaRec, {
          name: clipName.trim() || layer.name || 'Saved Clip',
          category,
          tags,
          thumbDataUrl: mediaRec?.thumbDataUrl || null,
        });
        modalRoot.classList.add('hidden');
        onSaved?.(saved);
        onToast?.(`Saved "${saved.name}" to Library`);
      } catch (err) {
        btn.disabled = false;
        btn.textContent = 'Save Clip';
        onToast?.(err?.message || 'Could not save clip');
      }
    };
  };

  draw();
}

export function openClipLibraryModal({ project, timeMs, onInsertClip, onRequestImportMedia, onToast }) {
  let category = 'all';
  let query = '';
  let favoritesOnly = false;
  let sort = 'recent';
  let confirmDeleteId = null;
  let renamingId = null;
  let renameDraft = '';
  let items = [];

  const modalRoot = document.getElementById('modal-root');
  modalRoot.classList.remove('hidden');

  const refresh = async () => {
    items = await listLibraryClips({ category, query, favoritesOnly, sort });
    draw();
  };

  const draw = () => {
    modalRoot.innerHTML = `
      <div class="modal-card" style="max-width:540px;">
        <div class="modal-header">
          <div class="modal-title">Clips &amp; Twixtor Library</div>
          <div style="display:flex; align-items:center; gap:6px;">
            <button class="btn btn-sm" id="clib-import-btn">${iconSvg('upload', 14)} Import</button>
            <button class="btn btn-icon btn-sm" id="clib-close">${iconSvg('close', 16)}</button>
          </div>
        </div>
        <div style="display:flex; gap:8px; align-items:center;">
          <input class="input-dark" id="clib-search" placeholder="Search clips or tags…" value="${escapeHtml(query)}" style="flex:1;" />
          <select class="select-dark" id="clib-sort" style="width:118px; padding:7px 8px; font-size:12px;">
            <option value="recent" ${sort === 'recent' ? 'selected' : ''}>Recent</option>
            <option value="name" ${sort === 'name' ? 'selected' : ''}>Name</option>
            <option value="duration" ${sort === 'duration' ? 'selected' : ''}>Duration</option>
            <option value="mostUsed" ${sort === 'mostUsed' ? 'selected' : ''}>Most Used</option>
          </select>
        </div>
        <div style="display:flex; gap:6px; flex-wrap:wrap;">
          <button class="pill-toggle ${category === 'all' ? 'active' : ''}" data-clib-cat="all">All</button>
          ${CLIP_CATEGORIES.map((c) => `
            <button class="pill-toggle ${category === c.id ? 'active' : ''}" data-clib-cat="${c.id}">${c.label}</button>
          `).join('')}
          <button class="pill-toggle ${favoritesOnly ? 'active' : ''}" id="clib-fav-filter">&#9733; Favorites</button>
        </div>
        <div id="clib-list" style="display:flex; flex-direction:column; gap:8px; max-height:48dvh; overflow-y:auto;">
          ${items.length === 0 ? `
            <div style="padding:28px 14px; text-align:center; color:var(--ink-dim); font-size:12px; border:1px dashed var(--border-strong); border-radius:12px;">
              No saved clips match your filter. Select a layer and tap <b>Save</b> or tap <b>Import</b> above.
            </div>
          ` : items.map((item) => `
            <div style="display:flex; align-items:center; gap:10px; padding:8px 10px; border-radius:12px; background:var(--bg-inset); border:1px solid var(--border-subtle);">
              <div style="width:52px; height:40px; border-radius:8px; background:var(--bg-deepest); overflow:hidden; display:grid; place-items:center; flex-shrink:0;">
                ${item.thumbDataUrl
                  ? `<img src="${item.thumbDataUrl}" alt="" style="width:100%; height:100%; object-fit:cover;" />`
                  : `<span style="font-size:10px; color:var(--ink-faint); text-transform:uppercase;">${escapeHtml(item.layerData?.type || item.category)}</span>`
                }
              </div>
              <div style="flex:1; min-width:0;">
                ${renamingId === item.id ? `
                  <div style="display:flex; gap:4px; align-items:center;">
                    <input class="input-dark" id="clib-rename-input" value="${escapeHtml(renameDraft)}" style="padding:4px 8px; font-size:12px;" />
                    <button class="btn btn-sm btn-primary" data-clib-rename-save="${item.id}">OK</button>
                  </div>
                ` : `
                  <div style="display:flex; align-items:center; gap:6px;">
                    <span style="font-weight:600; color:var(--ink-primary); font-size:13px; white-space:nowrap; overflow:hidden; text-overflow:ellipsis;">${escapeHtml(item.name)}</span>
                    ${item.hasTwixtor ? '<span class="layer-bar-3d">TWX</span>' : ''}
                  </div>
                  <div style="font-size:11px; color:var(--ink-faint); margin-top:2px;">
                    ${escapeHtml(item.category)} &middot; ${formatClipDuration(item.durationMs)} &middot; ${Math.round(item.fps || 30)}fps
                  </div>
                `}
              </div>
              <div style="display:flex; align-items:center; gap:4px; flex-shrink:0;">
                <button class="btn btn-primary btn-sm" data-clib-insert="${item.id}" title="Insert at playhead">Insert</button>
                <button class="btn btn-icon btn-sm" data-clib-fav="${item.id}" title="Favorite" style="color:${item.favorite ? 'var(--gold)' : 'var(--ink-dim)'};">
                  ${item.favorite ? '&#9733;' : '&#9734;'}
                </button>
                <button class="btn btn-icon btn-sm" data-clib-ren="${item.id}" title="Rename">${iconSvg('edit', 13)}</button>
                <button class="btn btn-icon btn-sm" data-clib-dup="${item.id}" title="Duplicate">${iconSvg('copy', 13)}</button>
                <button class="btn btn-sm btn-danger" data-clib-del="${item.id}" title="Delete" style="${confirmDeleteId === item.id ? '' : 'padding:0; width:34px; height:34px;'}">
                  ${confirmDeleteId === item.id ? 'Confirm' : iconSvg('trash', 13)}
                </button>
              </div>
            </div>
          `).join('')}
        </div>
      </div>
    `;

    modalRoot.querySelector('#clib-close').onclick = () => modalRoot.classList.add('hidden');
    modalRoot.querySelector('#clib-import-btn').onclick = () => {
      onRequestImportMedia?.(() => refresh());
    };

    const searchEl = modalRoot.querySelector('#clib-search');
    searchEl.oninput = (e) => {
      query = e.target.value;
      const pos = searchEl.selectionStart;
      refresh().then(() => {
        const nextSearch = modalRoot.querySelector('#clib-search');
        if (nextSearch) {
          nextSearch.focus();
          try { nextSearch.setSelectionRange(pos, pos); } catch {}
        }
      });
    };

    modalRoot.querySelector('#clib-sort').onchange = (e) => {
      sort = e.target.value;
      refresh();
    };
    modalRoot.querySelectorAll('[data-clib-cat]').forEach((btn) => {
      btn.onclick = () => {
        category = btn.dataset.clibCat;
        refresh();
      };
    });
    modalRoot.querySelector('#clib-fav-filter').onclick = () => {
      favoritesOnly = !favoritesOnly;
      refresh();
    };

    modalRoot.querySelectorAll('[data-clib-insert]').forEach((btn) => {
      btn.onclick = async () => {
        const entry = items.find((i) => i.id === btn.dataset.clibInsert);
        if (!entry) return;
        btn.disabled = true;
        try {
          await onInsertClip(entry, timeMs);
          modalRoot.classList.add('hidden');
        } catch (err) {
          btn.disabled = false;
          onToast?.(err?.message || 'Could not insert clip');
        }
      };
    });

    modalRoot.querySelectorAll('[data-clib-fav]').forEach((btn) => {
      btn.onclick = async () => {
        await toggleClipFavorite(btn.dataset.clibFav);
        await refresh();
      };
    });

    modalRoot.querySelectorAll('[data-clib-ren]').forEach((btn) => {
      btn.onclick = () => {
        const item = items.find((i) => i.id === btn.dataset.clibRen);
        renamingId = item?.id || null;
        renameDraft = item?.name || '';
        draw();
      };
    });

    modalRoot.querySelectorAll('[data-clib-rename-save]').forEach((btn) => {
      btn.onclick = async () => {
        const val = modalRoot.querySelector('#clib-rename-input')?.value?.trim();
        if (val) await renameClip(btn.dataset.clibRenameSave, val);
        renamingId = null;
        await refresh();
      };
    });

    modalRoot.querySelectorAll('[data-clib-dup]').forEach((btn) => {
      btn.onclick = async () => {
        await duplicateClip(btn.dataset.clibDup);
        onToast?.('Clip duplicated');
        await refresh();
      };
    });

    modalRoot.querySelectorAll('[data-clib-del]').forEach((btn) => {
      btn.onclick = async () => {
        const id = btn.dataset.clibDel;
        if (confirmDeleteId !== id) {
          confirmDeleteId = id;
          draw();
          return;
        }
        confirmDeleteId = null;
        await deleteClip(id);
        onToast?.('Clip deleted');
        await refresh();
      };
    });
  };

  refresh();
}
