import { ASPECT_PRESETS, createProject, exportProjectBackupJSON, uid } from '../model.js';
import { iconSvg } from './icons.js';

function isIOSBrowserMode() {
  const ua = navigator.userAgent || '';
  const isIOS = /iPad|iPhone|iPod/.test(ua) || (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
  const standalone = window.matchMedia?.('(display-mode: standalone)').matches || window.navigator.standalone === true;
  return isIOS && !standalone;
}

function formatDate(ts) {
  if (!ts) return '';
  try {
    return new Date(ts).toLocaleDateString(undefined, { month: 'short', day: 'numeric' });
  } catch {
    return '';
  }
}

export function renderHomeView(container, state, actions) {
  const showBanner = isIOSBrowserMode() && !state.installBannerDismissed;

  container.innerHTML = `
    <header class="home-header">
      <div class="brand-lockup">
        <div class="brand-badge">
          <svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round">
            <path d="M12 3L4 20M12 3l8 17M7.5 14.5h9"/>
          </svg>
        </div>
        <div>
          <div class="brand-title">Aether Studio</div>
          <div class="brand-sub">Offline Web Motion Editor</div>
        </div>
      </div>
      <div class="home-actions">
        <button class="btn btn-sm" id="home-import-xml-btn" title="Import Aether XML">${iconSvg('upload', 15)} Import .xml</button>
        <button class="btn btn-sm" id="home-import-btn" title="Import Backup">${iconSvg('upload', 15)} Import</button>
        <button class="btn btn-primary btn-sm" id="home-new-btn">${iconSvg('plus', 15)} New Project</button>
      </div>
    </header>
    <div class="home-scroll">
      ${showBanner ? `
        <div class="ios-install-banner">
          <div>
            <strong>Install Aether as an iPhone App</strong>
            <span>Tap Safari <b>Share</b> &rarr; <b>Add to Home Screen</b> for full-screen offline editing.</span>
          </div>
          <button class="btn btn-icon btn-sm" id="dismiss-install-btn" aria-label="Dismiss">${iconSvg('close', 14)}</button>
        </div>
      ` : ''}
      ${state.projects.length === 0 ? `
        <div class="empty-state">
          <div style="color: var(--accent);">${iconSvg('cube', 36)}</div>
          <h3>Create your first edit</h3>
          <p>Projects, videos, and speed curves stay saved offline on your device.</p>
          <button class="btn btn-primary" id="empty-new-btn">${iconSvg('plus', 16)} New Project</button>
        </div>
      ` : `
        <div class="project-grid">
          ${state.projects.map((p) => `
            <article class="project-card" data-project-id="${p.id}">
              <div class="project-thumb" data-open-id="${p.id}">
                ${p.thumbnailDataUrl
                  ? `<img src="${p.thumbnailDataUrl}" alt="${escapeHtml(p.name)}" />`
                  : `<div style="color: var(--ink-faint); font-size: 12px;">${p.width}&times;${p.height}</div>`
                }
                <div class="project-badges">
                  <span class="badge-chip">${p.width}&times;${p.height}</span>
                  <span class="badge-chip">${p.fps} FPS</span>
                </div>
              </div>
              <div class="project-body">
                <div class="project-meta">
                  <div class="project-name">${escapeHtml(p.name)}</div>
                  <div class="project-date">${(p.durationMs / 1000).toFixed(1)}s &middot; ${formatDate(p.updatedAt)}</div>
                </div>
                <div class="project-menu-row">
                  <button class="btn btn-icon btn-sm" data-rename-id="${p.id}" title="Rename">${iconSvg('edit', 14)}</button>
                  <button class="btn btn-icon btn-sm" data-dup-id="${p.id}" title="Duplicate">${iconSvg('copy', 14)}</button>
                  <button class="btn btn-icon btn-sm" data-json-id="${p.id}" title="Backup JSON">${iconSvg('download', 14)}</button>
                  <button class="btn btn-icon btn-sm btn-danger" data-del-id="${p.id}" title="Delete">${iconSvg('trash', 14)}</button>
                </div>
              </div>
            </article>
          `).join('')}
        </div>
      `}
    </div>
  `;

  container.querySelector('#home-new-btn')?.addEventListener('click', () => openNewProjectModal(actions));
  container.querySelector('#empty-new-btn')?.addEventListener('click', () => openNewProjectModal(actions));
  container.querySelector('#home-import-xml-btn')?.addEventListener('click', () => actions.importXml?.());
  container.querySelector('#home-import-btn')?.addEventListener('click', () => actions.importBackup());
  container.querySelector('#dismiss-install-btn')?.addEventListener('click', () => actions.dismissInstallBanner());

  container.querySelectorAll('[data-open-id]').forEach((el) => {
    el.addEventListener('click', () => actions.openProject(el.dataset.openId));
  });
  container.querySelectorAll('[data-rename-id]').forEach((el) => {
    el.addEventListener('click', () => openRenameModal(state.projects.find((p) => p.id === el.dataset.renameId), actions));
  });
  container.querySelectorAll('[data-dup-id]').forEach((el) => {
    el.addEventListener('click', () => actions.duplicateProject(el.dataset.dupId));
  });
  container.querySelectorAll('[data-del-id]').forEach((el) => {
    el.addEventListener('click', () => actions.deleteProject(el.dataset.delId));
  });
  container.querySelectorAll('[data-json-id]').forEach((el) => {
    el.addEventListener('click', () => {
      const proj = state.projects.find((p) => p.id === el.dataset.jsonId);
      if (!proj) return;
      const blob = new Blob([exportProjectBackupJSON(proj)], { type: 'application/json' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = `${proj.name.replace(/[^\w\-]+/g, '_') || 'project'}.aetherweb.json`;
      a.click();
      setTimeout(() => URL.revokeObjectURL(url), 1000);
    });
  });
}

export function openNewProjectModal(actions) {
  let name = 'New Edit';
  let aspect = '9:16';
  let quality = '1080p';
  let fps = 30;

  const modalRoot = document.getElementById('modal-root');
  modalRoot.classList.remove('hidden');

  const draw = () => {
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">New Project</div>
          <button class="btn btn-icon btn-sm" id="np-close">${iconSvg('close', 16)}</button>
        </div>
        <div>
          <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:6px;">Project Name</label>
          <input class="input-dark" id="np-name" value="${escapeHtml(name)}" maxlength="60" />
        </div>
        <div>
          <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:6px;">Aspect Ratio</label>
          <div class="option-grid">
            ${ASPECT_PRESETS.map((p) => `
              <button class="option-tile ${aspect === p.id ? 'active' : ''}" data-aspect="${p.id}">
                <strong>${p.label}</strong>
                <span>${p.desc} (${quality === '720p' ? `${p.w720}×${p.h720}` : `${p.w1080}×${p.h1080}`})</span>
              </button>
            `).join('')}
          </div>
        </div>
        <div style="display:flex; gap:10px;">
          <div style="flex:1;">
            <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:6px;">Quality</label>
            <div style="display:flex; gap:6px;">
              <button class="btn btn-sm ${quality === '720p' ? 'btn-primary' : ''}" data-qual="720p" style="flex:1;">720p</button>
              <button class="btn btn-sm ${quality === '1080p' ? 'btn-primary' : ''}" data-qual="1080p" style="flex:1;">1080p</button>
            </div>
          </div>
          <div style="flex:1;">
            <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:6px;">Frame Rate</label>
            <div style="display:flex; gap:6px;">
              ${[24, 30, 60].map((f) => `
                <button class="btn btn-sm ${fps === f ? 'btn-primary' : ''}" data-fps="${f}" style="flex:1;">${f}</button>
              `).join('')}
            </div>
          </div>
        </div>
        <button class="btn btn-primary" id="np-create" style="width:100%; padding:11px;">Create Project</button>
      </div>
    `;

    modalRoot.querySelector('#np-close').onclick = () => modalRoot.classList.add('hidden');
    const nameEl = modalRoot.querySelector('#np-name');
    nameEl.oninput = (e) => { name = e.target.value; };
    modalRoot.querySelectorAll('[data-aspect]').forEach((b) => {
      b.onclick = () => { aspect = b.dataset.aspect; draw(); };
    });
    modalRoot.querySelectorAll('[data-qual]').forEach((b) => {
      b.onclick = () => { quality = b.dataset.qual; draw(); };
    });
    modalRoot.querySelectorAll('[data-fps]').forEach((b) => {
      b.onclick = () => { fps = Number(b.dataset.fps); draw(); };
    });
    modalRoot.querySelector('#np-create').onclick = () => {
      const proj = createProject({ name: name.trim() || 'Untitled Edit', aspect, quality, fps });
      modalRoot.classList.add('hidden');
      actions.createProject(proj);
    };
  };
  draw();
}

function openRenameModal(project, actions) {
  if (!project) return;
  const modalRoot = document.getElementById('modal-root');
  modalRoot.classList.remove('hidden');
  modalRoot.innerHTML = `
    <div class="modal-card">
      <div class="modal-header">
        <div class="modal-title">Rename Project</div>
        <button class="btn btn-icon btn-sm" id="rn-close">${iconSvg('close', 16)}</button>
      </div>
      <input class="input-dark" id="rn-input" value="${escapeHtml(project.name)}" maxlength="60" />
      <button class="btn btn-primary" id="rn-save">Save Name</button>
    </div>
  `;
  modalRoot.querySelector('#rn-close').onclick = () => modalRoot.classList.add('hidden');
  modalRoot.querySelector('#rn-save').onclick = () => {
    const val = modalRoot.querySelector('#rn-input').value.trim();
    modalRoot.classList.add('hidden');
    if (val) actions.renameProject(project.id, val);
  };
}

export function escapeHtml(str) {
  return String(str || '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}
