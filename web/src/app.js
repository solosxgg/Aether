import { buildInsertableLayer, importMediaToLibrary } from './clipLibrary.js';
import { clamp, getSourceTimeMs } from './math.js';
import {
  HistoryManager,
  cloneProject,
  createLayer,
  exportProjectBackupJSON,
  parseProjectBackupJSON,
  recalculateProjectDuration,
  uid,
  upsertKeyframe,
} from './model.js';
import { renderFrame } from './renderer.js';
import {
  MediaCache,
  cloneMediaForProject,
  deleteProjectAndMedia,
  deleteSpeedPreset,
  getProject,
  listProjects,
  listSpeedPresets,
  probeMediaFile,
  saveMediaRecord,
  saveProject,
  saveSpeedPreset,
} from './storage.js';
import { openClipLibraryModal, openSaveClipModal } from './ui/clipLibraryModal.js';
import { openExportSheet } from './ui/exportSheet.js';
import { escapeHtml, renderHomeView } from './ui/home.js';
import { iconSvg } from './ui/icons.js';
import { InspectorController } from './ui/inspector.js';
import { PreviewController } from './ui/preview.js';
import { TimelineController } from './ui/timeline.js';
import { parseAetherXml, serializeAetherXml } from './xmlBridge.js';

const homeView = document.getElementById('home-view');
const editorView = document.getElementById('editor-view');
const topbarEl = document.getElementById('editor-topbar');
const previewPane = document.getElementById('preview-pane');
const timelinePane = document.getElementById('timeline-pane');
const inspectorPane = document.getElementById('inspector-pane');
const mediaInput = document.getElementById('media-file-input');
const backupInput = document.getElementById('backup-file-input');
const xmlInput = document.getElementById('xml-file-input');
const relinkInput = document.getElementById('relink-file-input');
const clipLibInput = document.getElementById('clip-lib-file-input');
const toastRoot = document.getElementById('toast-root');

const mediaCache = new MediaCache();
const history = new HistoryManager(60);

const appState = {
  projects: [],
  speedPresets: [],
  installBannerDismissed: false,
  project: null,
  selectedLayerId: null,
  timeMs: 0,
  playing: false,
  rafId: 0,
  lastTickWall: 0,
  saveTimer: 0,
};

function showToast(msg) {
  const el = document.createElement('div');
  el.className = 'toast';
  el.textContent = msg;
  toastRoot.appendChild(el);
  setTimeout(() => el.remove(), 2400);
}

function registerSW() {
  if ('serviceWorker' in navigator) {
    navigator.serviceWorker.register('./sw.js').catch(() => {});
  }
}

let previewCtrl;
let timelineCtrl;
let inspectorCtrl;

function scheduleSave() {
  if (!appState.project) return;
  clearTimeout(appState.saveTimer);
  appState.saveTimer = setTimeout(async () => {
    if (!appState.project) return;
    try {
      const thumbCanvas = document.createElement('canvas');
      const aspect = appState.project.width / Math.max(1, appState.project.height);
      thumbCanvas.width = 240;
      thumbCanvas.height = Math.max(90, Math.round(240 / aspect));
      const tctx = thumbCanvas.getContext('2d');
      tctx.scale(thumbCanvas.width / appState.project.width, thumbCanvas.height / appState.project.height);
      renderFrame(tctx, appState.project, Math.min(appState.timeMs, appState.project.durationMs * 0.25), mediaCache.entries);
      appState.project.thumbnailDataUrl = thumbCanvas.toDataURL('image/jpeg', 0.65);
    } catch {}
    await saveProject(appState.project);
  }, 450);
}

function renderTopbar() {
  if (!appState.project) return;
  topbarEl.innerHTML = `
    <div class="topbar-group">
      <button class="btn btn-icon btn-sm" id="tb-back" title="Projects">${iconSvg('back', 16)}</button>
      <span class="topbar-title">${escapeHtml(appState.project.name)}</span>
    </div>
    <div class="topbar-group">
      <button class="btn btn-icon btn-sm" id="tb-undo" title="Undo" ${history.canUndo() ? '' : 'disabled'}>${iconSvg('undo', 15)}</button>
      <button class="btn btn-icon btn-sm" id="tb-redo" title="Redo" ${history.canRedo() ? '' : 'disabled'}>${iconSvg('redo', 15)}</button>
      <button class="btn btn-icon btn-sm" id="tb-settings" title="Project Settings">${iconSvg('settings', 15)}</button>
      <button class="btn btn-primary btn-sm" id="tb-export">${iconSvg('export', 14)} Export</button>
    </div>
  `;
  topbarEl.querySelector('#tb-back').onclick = closeEditor;
  topbarEl.querySelector('#tb-undo').onclick = performUndo;
  topbarEl.querySelector('#tb-redo').onclick = performRedo;
  topbarEl.querySelector('#tb-settings').onclick = openProjectSettingsModal;
  topbarEl.querySelector('#tb-export').onclick = () => {
    stopPlayback();
    openExportSheet(appState.project, mediaCache.entries);
  };
}

function syncVideosToTime(timeMs, isPlaying) {
  if (!appState.project) return;
  for (const layer of appState.project.layers) {
    const entry = mediaCache.get(layer.mediaId);
    if (!entry?.element) continue;

    if (layer.type === 'video') {
      const video = entry.element;
      video.playsInline = true;
      const active = layer.visible !== false && timeMs >= layer.startMs && timeMs < layer.endMs;
      if (!active) {
        if (!video.paused) video.pause();
        continue;
      }
      const targetSec = clamp(getSourceTimeMs(layer, timeMs) / 1000, 0, Math.max(0, (video.duration || 60) - 0.02));
      if (isPlaying) {
        video.muted = Boolean(layer.muted);
        video.volume = clamp(layer.audio?.volume ?? 1, 0, 1);
        video.playbackRate = clamp(layer.speed ?? 1, 0.25, 4);
        if (Math.abs(video.currentTime - targetSec) > 0.22) {
          try { video.currentTime = targetSec; } catch {}
        }
        if (video.paused) video.play().catch(() => {});
      } else {
        video.muted = true; // iOS Safari safe scrubbing
        if (!video.paused) video.pause();
        if (Math.abs(video.currentTime - targetSec) > 0.03) {
          try { video.currentTime = targetSec; } catch {}
        }
      }
    } else if (layer.type === 'audio') {
      const audio = entry.element;
      const active = !layer.muted && timeMs >= layer.startMs && timeMs < layer.endMs;
      if (isPlaying && active) {
        const targetSec = clamp(((timeMs - layer.startMs) * (layer.speed ?? 1) + (layer.mediaOffsetMs || 0)) / 1000, 0, audio.duration || 60);
        audio.volume = clamp(layer.audio?.volume ?? 1, 0, 1);
        if (Math.abs(audio.currentTime - targetSec) > 0.22) {
          try { audio.currentTime = targetSec; } catch {}
        }
        if (audio.paused) audio.play().catch(() => {});
      } else if (!audio.paused) {
        audio.pause();
      }
    }
  }
}

function redrawEditor(includeInspector = true) {
  if (!appState.project) return;
  previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, appState.playing);
  timelineCtrl.render(appState.project, appState.timeMs, appState.selectedLayerId);
  if (includeInspector) {
    inspectorCtrl.render(appState.project, appState.timeMs, appState.selectedLayerId, appState.speedPresets);
  }
  renderTopbar();
}

function seekTo(nextMs) {
  if (!appState.project) return;
  appState.timeMs = clamp(Math.round(nextMs), 0, appState.project.durationMs);
  syncVideosToTime(appState.timeMs, appState.playing);
  redrawEditor(true);
}

function startPlayback() {
  if (!appState.project || appState.playing) return;
  if (appState.timeMs >= appState.project.durationMs - 10) {
    appState.timeMs = 0;
  }
  appState.playing = true;
  appState.lastTickWall = performance.now();
  syncVideosToTime(appState.timeMs, true);

  const tick = (now) => {
    if (!appState.playing || !appState.project) return;
    const dt = Math.min(100, now - appState.lastTickWall);
    appState.lastTickWall = now;
    appState.timeMs += dt;
    if (appState.timeMs >= appState.project.durationMs) {
      appState.timeMs = 0;
    }
    syncVideosToTime(appState.timeMs, true);
    previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, true);
    timelineCtrl.playhead.style.left = `${timelineCtrl.msToPx(appState.timeMs)}px`;
    appState.rafId = requestAnimationFrame(tick);
  };
  appState.rafId = requestAnimationFrame(tick);
  redrawEditor(false);
}

function stopPlayback() {
  if (!appState.playing) return;
  appState.playing = false;
  cancelAnimationFrame(appState.rafId);
  syncVideosToTime(appState.timeMs, false);
  redrawEditor(true);
}

function performUndo() {
  if (!appState.project || !history.canUndo()) return;
  stopPlayback();
  appState.project = history.undo(appState.project);
  if (!appState.project.layers.some((l) => l.id === appState.selectedLayerId)) {
    appState.selectedLayerId = appState.project.layers[appState.project.layers.length - 1]?.id || null;
  }
  scheduleSave();
  redrawEditor(true);
}

function performRedo() {
  if (!appState.project || !history.canRedo()) return;
  stopPlayback();
  appState.project = history.redo(appState.project);
  if (!appState.project.layers.some((l) => l.id === appState.selectedLayerId)) {
    appState.selectedLayerId = appState.project.layers[appState.project.layers.length - 1]?.id || null;
  }
  scheduleSave();
  redrawEditor(true);
}

function openProjectSettingsModal() {
  const p = appState.project;
  if (!p) return;
  const modalRoot = document.getElementById('modal-root');
  modalRoot.classList.remove('hidden');
  modalRoot.innerHTML = `
    <div class="modal-card">
      <div class="modal-header">
        <div class="modal-title">Project Settings</div>
        <button class="btn btn-icon btn-sm" id="ps-close">${iconSvg('close', 16)}</button>
      </div>
      <div>
        <label style="font-size:12px; color:var(--ink-dim); display:block; margin-bottom:4px;">Name</label>
        <input class="input-dark" id="ps-name" value="${escapeHtml(p.name)}" />
      </div>
      <div class="prop-row">
        <span class="prop-label">Duration</span>
        <input type="number" class="input-dark" id="ps-dur" min="1" max="300" step="0.5" value="${(p.durationMs / 1000).toFixed(1)}" />
        <span style="font-size:12px; color:var(--ink-dim);">sec</span>
      </div>
      <div class="prop-row">
        <span class="prop-label">Frame Rate</span>
        <select class="select-dark" id="ps-fps">
          ${[24, 30, 60].map((f) => `<option value="${f}" ${p.fps === f ? 'selected' : ''}>${f} FPS</option>`).join('')}
        </select>
      </div>
      <div class="prop-row">
        <span class="prop-label">Canvas BG</span>
        <input type="color" class="color-chip" id="ps-bg" value="${p.bgColor || '#0E0F12'}" />
      </div>
      <div style="display:flex; gap:8px;">
        <button class="btn btn-sm" id="ps-export-json" style="flex:1;">${iconSvg('download', 14)} Backup .json</button>
        <button class="btn btn-sm" id="ps-export-xml" style="flex:1;">${iconSvg('download', 14)} Export .xml</button>
      </div>
      <button class="btn btn-primary" id="ps-save">Save Settings</button>
    </div>
  `;
  modalRoot.querySelector('#ps-close').onclick = () => modalRoot.classList.add('hidden');
  modalRoot.querySelector('#ps-export-json').onclick = () => {
    const blob = new Blob([exportProjectBackupJSON(p)], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `${(p.name || 'project').replace(/[^\w\-]+/g, '_')}.aetherweb.json`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
  };
  modalRoot.querySelector('#ps-export-xml').onclick = () => {
    const xml = serializeAetherXml(p, mediaCache.entries);
    const blob = new Blob([xml], { type: 'application/xml' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `${(p.name || 'project').replace(/[^\w\-]+/g, '_')}.xml`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    showToast('Exported Aether .xml');
  };
  modalRoot.querySelector('#ps-save').onclick = () => {
    history.push(appState.project);
    p.name = modalRoot.querySelector('#ps-name').value.trim() || p.name;
    p.durationMs = Math.max(1000, Math.round(Number(modalRoot.querySelector('#ps-dur').value || 8) * 1000));
    p.fps = Number(modalRoot.querySelector('#ps-fps').value) || 30;
    p.bgColor = modalRoot.querySelector('#ps-bg').value || '#0E0F12';
    modalRoot.classList.add('hidden');
    scheduleSave();
    redrawEditor(true);
  };
}

async function openProject(projectId) {
  const proj = await getProject(projectId);
  if (!proj) return;
  appState.project = proj;
  appState.timeMs = 0;
  appState.playing = false;
  appState.selectedLayerId = proj.layers[proj.layers.length - 1]?.id || null;
  history.reset();

  await mediaCache.loadProjectMedia(proj.id);
  homeView.classList.add('hidden');
  editorView.classList.remove('hidden');

  for (const l of proj.layers) {
    if (l.type === 'video') {
      const entry = mediaCache.get(l.mediaId);
      entry?.element?.addEventListener('loadeddata', () => {
        previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, appState.playing);
      }, { once: true });
    }
  }

  syncVideosToTime(0, false);
  redrawEditor(true);
}

async function closeEditor() {
  stopPlayback();
  clearTimeout(appState.saveTimer);
  if (appState.project) {
    await saveProject(appState.project);
  }
  mediaCache.clear();
  appState.project = null;
  appState.selectedLayerId = null;
  editorView.classList.add('hidden');
  homeView.classList.remove('hidden');
  await refreshHome();
}

async function refreshHome() {
  appState.projects = await listProjects();
  appState.speedPresets = await listSpeedPresets();
  renderHomeView(homeView, appState, {
    createProject: async (proj) => {
      await saveProject(proj);
      await openProject(proj.id);
    },
    openProject,
    renameProject: async (id, name) => {
      const p = await getProject(id);
      if (!p) return;
      p.name = name;
      await saveProject(p);
      await refreshHome();
    },
    duplicateProject: async (id) => {
      const p = await getProject(id);
      if (!p) return;
      const copy = cloneProject(p);
      copy.id = uid('proj');
      copy.name = `${p.name} Copy`;
      copy.updatedAt = Date.now();
      const idMap = await cloneMediaForProject(p.id, copy.id);
      for (const l of copy.layers) {
        if (l.mediaId && idMap.has(l.mediaId)) l.mediaId = idMap.get(l.mediaId);
      }
      await saveProject(copy);
      await refreshHome();
      showToast('Project duplicated');
    },
    deleteProject: async (id) => {
      await deleteProjectAndMedia(id);
      await refreshHome();
      showToast('Project deleted');
    },
    importBackup: () => backupInput.click(),
    importXml: () => xmlInput.click(),
    dismissInstallBanner: () => {
      appState.installBannerDismissed = true;
      refreshHome();
    },
  });
}

function initEditorControllers() {
  previewCtrl = new PreviewController(previewPane, {
    getContextData: () => ({
      project: appState.project,
      timeMs: appState.timeMs,
      selectedLayerId: appState.selectedLayerId,
    }),
    onRedraw: () => previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, appState.playing),
    onTogglePlay: () => (appState.playing ? stopPlayback() : startPlayback()),
    onStepFrame: (dir) => {
      stopPlayback();
      const step = 1000 / Math.max(1, appState.project?.fps || 30);
      seekTo(appState.timeMs + dir * step);
    },
    onSelectLayer: (id) => {
      appState.selectedLayerId = id;
      redrawEditor(true);
    },
    onBeginGesture: () => {
      if (appState.project) history.push(appState.project);
    },
    onUpdateTransform: (patch) => {
      const layer = appState.project?.layers.find((l) => l.id === appState.selectedLayerId);
      if (!layer) return;
      const localTime = Math.max(0, appState.timeMs - layer.startMs);
      for (const [k, v] of Object.entries(patch)) {
        if (layer.keyframes?.[k]?.length > 0) {
          upsertKeyframe(layer, k, localTime, v);
        } else {
          layer.transform[k] = v;
        }
      }
      previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, false);
      inspectorCtrl.render(appState.project, appState.timeMs, appState.selectedLayerId, appState.speedPresets);
    },
    onEndGesture: () => {
      scheduleSave();
      redrawEditor(true);
    },
  });

  timelineCtrl = new TimelineController(timelinePane, {
    onRedraw: () => timelineCtrl.render(appState.project, appState.timeMs, appState.selectedLayerId),
    onSeek: (ms) => {
      stopPlayback();
      seekTo(ms);
    },
    onSelectLayer: (id) => {
      appState.selectedLayerId = id;
      redrawEditor(true);
    },
    onBeginGesture: () => {
      if (appState.project) history.push(appState.project);
    },
    onTimingChange: (layerId, startMs, endMs, offsetMs) => {
      const layer = appState.project?.layers.find((l) => l.id === layerId);
      if (!layer) return;
      layer.startMs = startMs;
      layer.endMs = endMs;
      layer.mediaOffsetMs = offsetMs;
      appState.project.durationMs = recalculateProjectDuration(appState.project);
      syncVideosToTime(appState.timeMs, false);
      previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, false);
      timelineCtrl.render(appState.project, appState.timeMs, appState.selectedLayerId);
    },
    onTimingCommit: () => {
      scheduleSave();
      redrawEditor(true);
    },
    onAddMedia: () => mediaInput.click(),
    onAddText: () => {
      if (!appState.project) return;
      history.push(appState.project);
      const layer = createLayer('text', {
        name: 'Text',
        startMs: appState.timeMs,
        endMs: appState.timeMs + 4000,
      });
      appState.project.layers.push(layer);
      appState.project.durationMs = recalculateProjectDuration(appState.project);
      appState.selectedLayerId = layer.id;
      scheduleSave();
      redrawEditor(true);
    },
    onAddShape: () => {
      if (!appState.project) return;
      history.push(appState.project);
      const layer = createLayer('shape', {
        name: 'Shape',
        startMs: appState.timeMs,
        endMs: appState.timeMs + 4000,
      });
      appState.project.layers.push(layer);
      appState.project.durationMs = recalculateProjectDuration(appState.project);
      appState.selectedLayerId = layer.id;
      scheduleSave();
      redrawEditor(true);
    },
    onSaveClip: () => {
      const p = appState.project;
      const layer = p?.layers.find((l) => l.id === appState.selectedLayerId);
      if (!p || !layer) return;
      stopPlayback();
      openSaveClipModal({
        project: p,
        layer,
        mediaCache,
        onToast: showToast,
      });
    },
    onOpenLibrary: () => {
      const p = appState.project;
      if (!p) return;
      stopPlayback();
      openClipLibraryModal({
        project: p,
        timeMs: appState.timeMs,
        onRequestImportMedia: (onDone) => {
          pendingClipLibImportCallback = onDone;
          clipLibInput.click();
        },
        onInsertClip: async (entry, insertMs) => {
          const existingIds = p.layers.map((l) => l.id);
          const { layer, mediaRecord } = await buildInsertableLayer(entry, insertMs, existingIds, {
            projectId: p.id,
            projectWidth: p.width,
            projectHeight: p.height,
          });
          if (mediaRecord) {
            await mediaCache.hydrateRecord(mediaRecord);
          }
          history.push(p);
          p.layers.push(layer);
          p.durationMs = recalculateProjectDuration(p);
          appState.selectedLayerId = layer.id;
          syncVideosToTime(appState.timeMs, false);
          scheduleSave();
          redrawEditor(true);
          showToast(`Inserted "${entry.name}"`);
        },
        onToast: showToast,
      });
    },
    onSplit: () => {
      const p = appState.project;
      const idx = p?.layers.findIndex((l) => l.id === appState.selectedLayerId) ?? -1;
      if (idx < 0) return;
      const left = p.layers[idx];
      if (appState.timeMs <= left.startMs + 100 || appState.timeMs >= left.endMs - 100) {
        showToast('Move playhead inside layer to split');
        return;
      }
      history.push(p);
      const splitOffsetLocal = appState.timeMs - left.startMs;
      const right = cloneProject(left);
      right.id = uid('layer');
      right.name = `${left.name} (2)`;
      right.startMs = appState.timeMs;
      if (left.type === 'video' || left.type === 'audio') {
        right.mediaOffsetMs = getSourceTimeMs(left, appState.timeMs);
      }
      if (right.keyframes) {
        for (const k of Object.keys(right.keyframes)) {
          right.keyframes[k] = right.keyframes[k]
            .map((kf) => ({ ...kf, id: uid('kf'), timeMs: kf.timeMs - splitOffsetLocal }))
            .filter((kf) => kf.timeMs >= 0);
          if (right.keyframes[k].length === 0) delete right.keyframes[k];
        }
      }
      if (left.keyframes) {
        for (const k of Object.keys(left.keyframes)) {
          left.keyframes[k] = left.keyframes[k].filter((kf) => kf.timeMs <= splitOffsetLocal);
          if (left.keyframes[k].length === 0) delete left.keyframes[k];
        }
      }
      left.endMs = appState.timeMs;
      p.layers.splice(idx + 1, 0, right);
      appState.selectedLayerId = right.id;
      scheduleSave();
      redrawEditor(true);
    },
    onDuplicate: () => {
      const p = appState.project;
      const idx = p?.layers.findIndex((l) => l.id === appState.selectedLayerId) ?? -1;
      if (idx < 0) return;
      history.push(p);
      const copy = cloneProject(p.layers[idx]);
      copy.id = uid('layer');
      copy.name = `${copy.name} Copy`;
      p.layers.splice(idx + 1, 0, copy);
      appState.selectedLayerId = copy.id;
      scheduleSave();
      redrawEditor(true);
    },
    onMoveOrder: (dir) => {
      const p = appState.project;
      const idx = p?.layers.findIndex((l) => l.id === appState.selectedLayerId) ?? -1;
      if (idx < 0) return;
      const nextIdx = idx + dir;
      if (nextIdx < 0 || nextIdx >= p.layers.length) return;
      history.push(p);
      const [item] = p.layers.splice(idx, 1);
      p.layers.splice(nextIdx, 0, item);
      scheduleSave();
      redrawEditor(true);
    },
    onDelete: () => {
      const p = appState.project;
      const idx = p?.layers.findIndex((l) => l.id === appState.selectedLayerId) ?? -1;
      if (idx < 0) return;
      history.push(p);
      p.layers.splice(idx, 1);
      p.durationMs = recalculateProjectDuration(p);
      appState.selectedLayerId = p.layers[Math.min(idx, p.layers.length - 1)]?.id || null;
      syncVideosToTime(appState.timeMs, false);
      scheduleSave();
      redrawEditor(true);
    },
  });

  inspectorCtrl = new InspectorController(inspectorPane, {
    onBeginGesture: () => {
      if (appState.project) history.push(appState.project);
    },
    onEndGesture: () => {
      scheduleSave();
      redrawEditor(true);
    },
    onMutateLayer: (layerId, fn) => {
      const layer = appState.project?.layers.find((l) => l.id === layerId);
      if (!layer) return;
      history.push(appState.project);
      fn(layer);
      scheduleSave();
      redrawEditor(true);
    },
    onLiveTransform: (layerId, patch, channels) => {
      const layer = appState.project?.layers.find((l) => l.id === layerId);
      if (!layer) return;
      const localTime = Math.max(0, appState.timeMs - layer.startMs);
      const chanList = Array.isArray(channels) ? channels : [channels];
      for (const [k, v] of Object.entries(patch)) {
        if (chanList.includes(k) && layer.keyframes?.[k]?.length > 0) {
          upsertKeyframe(layer, k, localTime, v);
        } else {
          layer.transform[k] = v;
        }
      }
      previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, false);
    },
    onLiveEffect: (layerId, fxId, val) => {
      const layer = appState.project?.layers.find((l) => l.id === layerId);
      if (!layer) return;
      const localTime = Math.max(0, appState.timeMs - layer.startMs);
      const ch = `fx_${fxId}`;
      if (layer.keyframes?.[ch]?.length > 0) {
        upsertKeyframe(layer, ch, localTime, val);
      } else {
        layer.effects[fxId] = val;
      }
      previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, false);
    },
    onLiveLayerProp: (layerId, patch) => {
      const layer = appState.project?.layers.find((l) => l.id === layerId);
      if (!layer) return;
      Object.assign(layer, patch);
      syncVideosToTime(appState.timeMs, false);
      previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, false);
    },
    onLiveNested: (layerId, key, patch) => {
      const layer = appState.project?.layers.find((l) => l.id === layerId);
      if (!layer) return;
      layer[key] = { ...(layer[key] || {}), ...patch };
      previewCtrl.render(appState.project, appState.timeMs, mediaCache.entries, appState.selectedLayerId, false);
    },
    onSaveSpeedPreset: async (preset) => {
      const saved = await saveSpeedPreset(preset);
      appState.speedPresets = await listSpeedPresets();
      showToast(`Saved "${saved.name}"`);
      return saved;
    },
    onDeleteSpeedPreset: async (id) => {
      await deleteSpeedPreset(id);
      appState.speedPresets = await listSpeedPresets();
      redrawEditor(true);
      showToast('Preset deleted');
    },
    onRelinkMedia: (layerId) => {
      pendingRelinkLayerId = layerId;
      relinkInput.click();
    },
  });
}

let pendingRelinkLayerId = null;
let pendingClipLibImportCallback = null;

mediaInput.addEventListener('change', async () => {
  const files = [...(mediaInput.files || [])];
  mediaInput.value = '';
  if (files.length === 0 || !appState.project) return;

  history.push(appState.project);
  for (const file of files) {
    try {
      const meta = await probeMediaFile(file);
      const rec = await saveMediaRecord({
        projectId: appState.project.id,
        ...meta,
      });
      await mediaCache.hydrateRecord(rec);

      // Fit visual media cleanly inside project canvas
      let w = rec.width || appState.project.width;
      let h = rec.height || appState.project.height;
      if (rec.type !== 'audio') {
        const fit = Math.min(appState.project.width / w, appState.project.height / h);
        w = Math.round(w * fit);
        h = Math.round(h * fit);
      }

      const layer = createLayer(rec.type, {
        name: rec.name.replace(/\.[^.]+$/, ''),
        mediaId: rec.id,
        startMs: appState.timeMs,
        endMs: appState.timeMs + Math.min(30000, Math.max(1000, rec.durationMs)),
        mediaDurationMs: rec.durationMs,
        width: w,
        height: h,
      });
      appState.project.layers.push(layer);
      appState.selectedLayerId = layer.id;
    } catch (err) {
      showToast(err?.message || `Failed to import ${file.name}`);
    }
  }

  appState.project.durationMs = recalculateProjectDuration(appState.project);
  syncVideosToTime(appState.timeMs, false);
  scheduleSave();
  redrawEditor(true);
});

backupInput.addEventListener('change', async () => {
  const file = backupInput.files?.[0];
  backupInput.value = '';
  if (!file) return;
  try {
    const text = await file.text();
    const proj = parseProjectBackupJSON(text);
    await saveProject(proj);
    await refreshHome();
    showToast('Project backup imported');
  } catch (err) {
    showToast(err?.message || 'Invalid backup file');
  }
});

xmlInput.addEventListener('change', async () => {
  const file = xmlInput.files?.[0];
  xmlInput.value = '';
  if (!file) return;
  try {
    const text = await file.text();
    const { project, warnings } = parseAetherXml(text);
    await saveProject(project);
    await openProject(project.id);
    if (warnings.length > 0) {
      showToast(`Imported XML (${warnings.length} notice${warnings.length > 1 ? 's' : ''})`);
    } else {
      showToast('Aether .xml project imported');
    }
  } catch (err) {
    showToast(err?.message || 'Invalid Aether XML file');
  }
});

relinkInput.addEventListener('change', async () => {
  const file = relinkInput.files?.[0];
  relinkInput.value = '';
  const targetId = pendingRelinkLayerId;
  pendingRelinkLayerId = null;
  if (!file || !appState.project || !targetId) return;
  const layer = appState.project.layers.find((l) => l.id === targetId);
  if (!layer) return;
  try {
    const meta = await probeMediaFile(file);
    const rec = await saveMediaRecord({
      projectId: appState.project.id,
      ...meta,
    });
    await mediaCache.hydrateRecord(rec);
    history.push(appState.project);
    layer.mediaId = rec.id;
    layer.missingMediaName = null;
    layer.mediaDurationMs = rec.durationMs || layer.mediaDurationMs;
    if (rec.type !== 'audio' && rec.width && rec.height) {
      const fit = Math.min(appState.project.width / rec.width, appState.project.height / rec.height);
      layer.width = Math.round(rec.width * fit);
      layer.height = Math.round(rec.height * fit);
    }
    syncVideosToTime(appState.timeMs, false);
    scheduleSave();
    redrawEditor(true);
    showToast(`Relinked "${rec.name}"`);
  } catch (err) {
    showToast(err?.message || 'Failed to relink media');
  }
});

clipLibInput.addEventListener('change', async () => {
  const files = [...(clipLibInput.files || [])];
  clipLibInput.value = '';
  const doneCb = pendingClipLibImportCallback;
  pendingClipLibImportCallback = null;
  if (files.length === 0) return;
  let count = 0;
  for (const file of files) {
    try {
      const meta = await probeMediaFile(file);
      await importMediaToLibrary(meta, { fps: appState.project?.fps || 30 });
      count++;
    } catch (err) {
      showToast(err?.message || `Failed to import ${file.name}`);
    }
  }
  if (count > 0) showToast(`Added ${count} clip${count > 1 ? 's' : ''} to Library`);
  doneCb?.();
});

// Desktop keyboard shortcuts
window.addEventListener('keydown', (e) => {
  if (!appState.project) return;
  if (e.target.tagName === 'INPUT' || e.target.tagName === 'TEXTAREA' || e.target.tagName === 'SELECT') return;
  if (e.code === 'Space') {
    e.preventDefault();
    appState.playing ? stopPlayback() : startPlayback();
  } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'z') {
    e.preventDefault();
    e.shiftKey ? performRedo() : performUndo();
  }
});

registerSW();
initEditorControllers();
refreshHome();
