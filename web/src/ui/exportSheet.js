import { computeExportDimensions, exportProjectToMP4 } from '../exporter.js';
import { iconSvg } from './icons.js';

export function openExportSheet(project, mediaMap) {
  let resolution = project.width >= 1080 || project.height >= 1080 ? '1080p' : '720p';
  let fps = project.fps || 30;
  let quality = 'high';
  let abortCtrl = null;
  let exportedResult = null;
  let exportedUrl = null;

  const modalRoot = document.getElementById('modal-root');
  modalRoot.classList.remove('hidden');

  const cleanup = () => {
    if (abortCtrl) abortCtrl.abort();
    if (exportedUrl) URL.revokeObjectURL(exportedUrl);
    modalRoot.classList.add('hidden');
  };

  const renderConfig = () => {
    const dims = computeExportDimensions(project, resolution);
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Export Video</div>
          <button class="btn btn-icon btn-sm" id="exp-close">${iconSvg('close', 16)}</button>
        </div>
        <div>
          <div style="font-size:12px; color:var(--ink-dim); margin-bottom:6px;">Resolution (${dims.width}&times;${dims.height})</div>
          <div style="display:flex; gap:8px;">
            <button class="btn ${resolution === '720p' ? 'btn-primary' : ''}" data-res="720p" style="flex:1;">720p</button>
            <button class="btn ${resolution === '1080p' ? 'btn-primary' : ''}" data-res="1080p" style="flex:1;">1080p</button>
          </div>
        </div>
        <div>
          <div style="font-size:12px; color:var(--ink-dim); margin-bottom:6px;">Frame Rate</div>
          <div style="display:flex; gap:8px;">
            ${[24, 30, 60].map((f) => `
              <button class="btn ${fps === f ? 'btn-primary' : ''}" data-fps="${f}" style="flex:1;">${f} FPS</button>
            `).join('')}
          </div>
        </div>
        <div>
          <div style="font-size:12px; color:var(--ink-dim); margin-bottom:6px;">Bitrate Quality</div>
          <div style="display:flex; gap:8px;">
            <button class="btn ${quality === 'standard' ? 'btn-primary' : ''}" data-qual="standard" style="flex:1;">Standard</button>
            <button class="btn ${quality === 'high' ? 'btn-primary' : ''}" data-qual="high" style="flex:1;">High</button>
          </div>
        </div>
        <button class="btn btn-primary" id="exp-start" style="width:100%; padding:12px;">
          ${iconSvg('export', 16)} Render MP4
        </button>
      </div>
    `;

    modalRoot.querySelector('#exp-close').onclick = cleanup;
    modalRoot.querySelectorAll('[data-res]').forEach((b) => {
      b.onclick = () => { resolution = b.dataset.res; renderConfig(); };
    });
    modalRoot.querySelectorAll('[data-fps]').forEach((b) => {
      b.onclick = () => { fps = Number(b.dataset.fps); renderConfig(); };
    });
    modalRoot.querySelectorAll('[data-qual]').forEach((b) => {
      b.onclick = () => { quality = b.dataset.qual; renderConfig(); };
    });
    modalRoot.querySelector('#exp-start').onclick = startExport;
  };

  const startExport = async () => {
    abortCtrl = new AbortController();
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Exporting MP4…</div>
        </div>
        <div id="exp-phase" style="font-size:12px; color:var(--ink-dim);">Preparing hardware encoder…</div>
        <div class="progress-track"><div class="progress-fill" id="exp-bar"></div></div>
        <div id="exp-stats" style="display:flex; justify-content:space-between; font-size:12px; color:var(--ink-dim);">
          <span>Frame 0 / 0</span>
          <span>ETA --</span>
        </div>
        <button class="btn btn-danger" id="exp-cancel">Cancel Export</button>
      </div>
    `;

    modalRoot.querySelector('#exp-cancel').onclick = () => {
      abortCtrl.abort();
      renderConfig();
    };

    const bar = modalRoot.querySelector('#exp-bar');
    const phaseEl = modalRoot.querySelector('#exp-phase');
    const statsEl = modalRoot.querySelector('#exp-stats');

    try {
      exportedResult = await exportProjectToMP4(project, mediaMap, {
        resolution,
        fps,
        quality,
        signal: abortCtrl.signal,
        onProgress: ({ frame, totalFrames, etaMs, phase }) => {
          const pct = Math.round((frame / Math.max(1, totalFrames)) * 100);
          bar.style.width = `${pct}%`;
          phaseEl.textContent = phase;
          const etaSec = Math.max(0, Math.round(etaMs / 1000));
          statsEl.innerHTML = `<span>Frame ${frame} / ${totalFrames} (${pct}%)</span><span>ETA ${etaSec}s</span>`;
        },
      });
      exportedUrl = URL.createObjectURL(exportedResult.blob);
      renderDone();
    } catch (err) {
      if (err?.name === 'AbortError') return;
      modalRoot.innerHTML = `
        <div class="modal-card">
          <div class="modal-header">
            <div class="modal-title">Export Failed</div>
            <button class="btn btn-icon btn-sm" id="exp-err-close">${iconSvg('close', 16)}</button>
          </div>
          <div style="font-size:13px; color:var(--warning);">${err?.message || 'Unable to export video on this browser.'}</div>
          <button class="btn" id="exp-retry">Back</button>
        </div>
      `;
      modalRoot.querySelector('#exp-err-close').onclick = cleanup;
      modalRoot.querySelector('#exp-retry').onclick = renderConfig;
    }
  };

  const renderDone = () => {
    const fileName = `${project.name.replace(/[^\w\-]+/g, '_') || 'aether_export'}.${exportedResult.ext}`;
    const sizeMb = (exportedResult.blob.size / (1024 * 1024)).toFixed(2);
    const fileObj = new File([exportedResult.blob], fileName, { type: exportedResult.mime });
    const canShare = Boolean(navigator.canShare && navigator.canShare({ files: [fileObj] }));

    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Export Complete (${sizeMb} MB)</div>
          <button class="btn btn-icon btn-sm" id="exp-done-close">${iconSvg('close', 16)}</button>
        </div>
        <video src="${exportedUrl}" controls playsinline webkit-playsinline style="width:100%; max-height:240px; border-radius:12px; background:#000;"></video>
        <div style="display:flex; gap:8px;">
          ${canShare ? `
            <button class="btn btn-primary" id="exp-share-btn" style="flex:1;">
              ${iconSvg('share', 15)} Save / Share to Photos
            </button>
          ` : ''}
          <a class="btn ${canShare ? '' : 'btn-primary'}" href="${exportedUrl}" download="${fileName}" style="flex:1; text-decoration:none;">
            ${iconSvg('download', 15)} Download ${exportedResult.ext.toUpperCase()}
          </a>
        </div>
      </div>
    `;

    modalRoot.querySelector('#exp-done-close').onclick = cleanup;
    modalRoot.querySelector('#exp-share-btn')?.addEventListener('click', async () => {
      try {
        await navigator.share({ files: [fileObj], title: project.name });
      } catch {}
    });
  };

  renderConfig();
}
