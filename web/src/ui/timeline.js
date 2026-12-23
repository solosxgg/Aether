import { clamp } from '../math.js';
import { iconSvg } from './icons.js';
import { escapeHtml } from './home.js';

export class TimelineController {
  constructor(container, callbacks) {
    this.container = container;
    this.cb = callbacks;
    this.pxPerSec = 72;
    this.pointers = new Map();
    this.pinchStart = null;
    this.dragAction = null;
    this.renderShell();
  }

  renderShell() {
    this.container.innerHTML = `
      <div class="timeline-toolbar">
        <button class="btn btn-primary btn-sm" id="tl-add-btn">${iconSvg('plus', 14)} Add</button>
        <button class="btn btn-sm" id="tl-split-btn">${iconSvg('split', 14)} Split</button>
        <button class="btn btn-sm" id="tl-dup-btn">${iconSvg('copy', 14)} Dup</button>
        <button class="btn btn-sm" id="tl-save-clip-btn" title="Save Clip to Library">Save Clip</button>
        <button class="btn btn-icon btn-sm" id="tl-up-btn" title="Layer Up">${iconSvg('up', 14)}</button>
        <button class="btn btn-icon btn-sm" id="tl-down-btn" title="Layer Down">${iconSvg('down', 14)}</button>
        <button class="btn btn-icon btn-sm btn-danger" id="tl-del-btn" title="Delete Layer">${iconSvg('trash', 14)}</button>
        <div style="flex:1;"></div>
        <button class="btn btn-icon btn-sm" id="tl-zoom-out" title="Zoom Out">&minus;</button>
        <button class="btn btn-icon btn-sm" id="tl-zoom-in" title="Zoom In">+</button>
      </div>
      <div class="timeline-viewport" id="tl-viewport">
        <div class="timeline-canvas-wrap" id="tl-wrap">
          <div class="timeline-ruler" id="tl-ruler"><canvas id="tl-ruler-canvas"></canvas></div>
          <div class="timeline-tracks" id="tl-tracks"></div>
          <div class="playhead-line" id="tl-playhead"><div class="playhead-cap"></div></div>
        </div>
      </div>
    `;

    this.viewport = this.container.querySelector('#tl-viewport');
    this.wrap = this.container.querySelector('#tl-wrap');
    this.ruler = this.container.querySelector('#tl-ruler');
    this.rulerCanvas = this.container.querySelector('#tl-ruler-canvas');
    this.tracks = this.container.querySelector('#tl-tracks');
    this.playhead = this.container.querySelector('#tl-playhead');

    this.container.querySelector('#tl-add-btn').onclick = () => this.openAddSheet();
    this.container.querySelector('#tl-split-btn').onclick = () => this.cb.onSplit();
    this.container.querySelector('#tl-dup-btn').onclick = () => this.cb.onDuplicate();
    this.container.querySelector('#tl-save-clip-btn').onclick = () => this.cb.onSaveClip?.();
    this.container.querySelector('#tl-up-btn').onclick = () => this.cb.onMoveOrder(1);
    this.container.querySelector('#tl-down-btn').onclick = () => this.cb.onMoveOrder(-1);
    this.container.querySelector('#tl-del-btn').onclick = () => this.cb.onDelete();
    this.container.querySelector('#tl-zoom-out').onclick = () => {
      this.pxPerSec = clamp(this.pxPerSec * 0.78, 24, 260);
      this.cb.onRedraw();
    };
    this.container.querySelector('#tl-zoom-in').onclick = () => {
      this.pxPerSec = clamp(this.pxPerSec * 1.28, 24, 260);
      this.cb.onRedraw();
    };

    this.attachEvents();
  }

  openAddSheet() {
    const modalRoot = document.getElementById('modal-root');
    modalRoot.classList.remove('hidden');
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Add Layer</div>
          <button class="btn btn-icon btn-sm" id="add-close">${iconSvg('close', 16)}</button>
        </div>
        <div class="option-grid">
          <button class="option-tile" id="add-media-tile">
            <strong>Video / Photo / Audio</strong>
            <span>Import from iPhone Photos or Files</span>
          </button>
          <button class="option-tile" id="add-text-tile">
            <strong>Text Layer</strong>
            <span>Titles, captions &amp; kinetic type</span>
          </button>
          <button class="option-tile" id="add-shape-tile">
            <strong>Shape Layer</strong>
            <span>Rect, Rounded Box, or Circle</span>
          </button>
          <button class="option-tile" id="add-library-tile">
            <strong>Library</strong>
            <span>Saved Clips &amp; Twixtor presets</span>
          </button>
        </div>
      </div>
    `;
    modalRoot.querySelector('#add-close').onclick = () => modalRoot.classList.add('hidden');
    modalRoot.querySelector('#add-media-tile').onclick = () => {
      modalRoot.classList.add('hidden');
      this.cb.onAddMedia();
    };
    modalRoot.querySelector('#add-text-tile').onclick = () => {
      modalRoot.classList.add('hidden');
      this.cb.onAddText();
    };
    modalRoot.querySelector('#add-shape-tile').onclick = () => {
      modalRoot.classList.add('hidden');
      this.cb.onAddShape();
    };
    modalRoot.querySelector('#add-library-tile').onclick = () => {
      modalRoot.classList.add('hidden');
      this.cb.onOpenLibrary?.();
    };
  }

  msToPx(ms) {
    return (ms / 1000) * this.pxPerSec;
  }

  pxToMs(px) {
    return (px / this.pxPerSec) * 1000;
  }

  scrubFromClientX(clientX) {
    const rect = this.wrap.getBoundingClientRect();
    const x = Math.max(0, clientX - rect.left);
    this.cb.onSeek(Math.round(this.pxToMs(x)));
  }

  attachEvents() {
    this.ruler.addEventListener('pointerdown', (e) => {
      e.stopPropagation();
      this.ruler.setPointerCapture(e.pointerId);
      this.dragAction = { type: 'scrub' };
      this.scrubFromClientX(e.clientX);
    });
    this.ruler.addEventListener('pointermove', (e) => {
      if (this.dragAction?.type === 'scrub') {
        this.scrubFromClientX(e.clientX);
      }
    });
    const endRuler = () => {
      if (this.dragAction?.type === 'scrub') this.dragAction = null;
    };
    this.ruler.addEventListener('pointerup', endRuler);
    this.ruler.addEventListener('pointercancel', endRuler);

    // Pinch-to-zoom timeline scale
    this.viewport.addEventListener('pointerdown', (e) => {
      this.pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
      if (this.pointers.size === 2) {
        const pts = [...this.pointers.values()];
        this.pinchStart = {
          dx: Math.abs(pts[1].x - pts[0].x) || 1,
          pxPerSec: this.pxPerSec,
        };
      }
    });
    this.viewport.addEventListener('pointermove', (e) => {
      if (!this.pointers.has(e.pointerId)) return;
      this.pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
      if (this.pointers.size === 2 && this.pinchStart) {
        const pts = [...this.pointers.values()];
        const dx = Math.abs(pts[1].x - pts[0].x) || 1;
        this.pxPerSec = clamp(this.pinchStart.pxPerSec * (dx / this.pinchStart.dx), 24, 260);
        this.cb.onRedraw();
        return;
      }

      if (!this.dragAction || this.dragAction.type === 'scrub') return;
      const deltaPx = e.clientX - this.dragAction.startX;
      const deltaMs = Math.round(this.pxToMs(deltaPx));
      const layer = this.dragAction.layer;

      if (this.dragAction.type === 'move-bar') {
        const dur = this.dragAction.origEnd - this.dragAction.origStart;
        const nextStart = Math.max(0, this.dragAction.origStart + deltaMs);
        this.cb.onTimingChange(layer.id, nextStart, nextStart + dur, this.dragAction.origOffset, false);
      } else if (this.dragAction.type === 'trim-left') {
        const nextStart = clamp(this.dragAction.origStart + deltaMs, 0, this.dragAction.origEnd - 200);
        const shift = nextStart - this.dragAction.origStart;
        const nextOffset = Math.max(0, this.dragAction.origOffset + shift * (layer.speed ?? 1));
        this.cb.onTimingChange(layer.id, nextStart, this.dragAction.origEnd, nextOffset, false);
      } else if (this.dragAction.type === 'trim-right') {
        const nextEnd = Math.max(this.dragAction.origStart + 200, this.dragAction.origEnd + deltaMs);
        this.cb.onTimingChange(layer.id, this.dragAction.origStart, nextEnd, this.dragAction.origOffset, false);
      }
    });

    const endVp = (e) => {
      this.pointers.delete(e.pointerId);
      if (this.pointers.size < 2) this.pinchStart = null;
      if (this.dragAction && this.dragAction.type !== 'scrub') {
        this.cb.onTimingCommit();
        this.dragAction = null;
      }
    };
    this.viewport.addEventListener('pointerup', endVp);
    this.viewport.addEventListener('pointercancel', endVp);
  }

  drawRuler(totalWidthPx, project) {
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const w = Math.max(1, Math.round(totalWidthPx));
    const h = 24;
    if (this.rulerCanvas.width !== w * dpr || this.rulerCanvas.height !== h * dpr) {
      this.rulerCanvas.width = w * dpr;
      this.rulerCanvas.height = h * dpr;
    }
    this.rulerCanvas.style.width = `${w}px`;
    const ctx = this.rulerCanvas.getContext('2d');
    ctx.save();
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, h);

    const stepSec = this.pxPerSec >= 110 ? 0.5 : this.pxPerSec >= 50 ? 1 : 2;
    const totalSec = w / this.pxPerSec;

    ctx.strokeStyle = 'rgba(255,255,255,0.22)';
    ctx.fillStyle = '#A6ACB8';
    ctx.font = '600 10px -apple-system, sans-serif';
    ctx.textBaseline = 'top';

    for (let s = 0; s <= totalSec; s += stepSec) {
      const x = Math.round(s * this.pxPerSec) + 0.5;
      ctx.beginPath();
      ctx.moveTo(x, 12);
      ctx.lineTo(x, 24);
      ctx.stroke();
      ctx.fillText(`${s.toFixed(stepSec < 1 ? 1 : 0)}s`, x + 3, 2);

      // Subticks
      const subs = 4;
      for (let k = 1; k < subs; k++) {
        const sx = Math.round((s + (stepSec * k) / subs) * this.pxPerSec) + 0.5;
        ctx.beginPath();
        ctx.moveTo(sx, 18);
        ctx.lineTo(sx, 24);
        ctx.stroke();
      }
    }
    ctx.restore();
  }

  render(project, timeMs, selectedLayerId) {
    const totalMs = Math.max(project.durationMs + 2500, 10000);
    const totalWidth = Math.max(this.viewport.clientWidth || 320, Math.ceil(this.msToPx(totalMs)));
    this.wrap.style.width = `${totalWidth}px`;
    this.drawRuler(totalWidth, project);

    this.playhead.style.left = `${this.msToPx(timeMs)}px`;

    // Display top layer first (reverse render order)
    const layers = [...(project.layers || [])].reverse();
    this.tracks.innerHTML = layers.map((layer) => {
      const left = this.msToPx(layer.startMs);
      const width = Math.max(26, this.msToPx(layer.endMs - layer.startMs));
      const isSel = layer.id === selectedLayerId;
      const typeClass = layer.type === 'text' ? 'type-text' : layer.type === 'shape' ? 'type-shape' : layer.type === 'audio' ? 'type-audio' : 'type-video';

      // Keyframe diamonds on active layer
      let diamonds = '';
      if (isSel && layer.keyframes) {
        const times = new Set();
        for (const list of Object.values(layer.keyframes)) {
          for (const kf of list) times.add(kf.timeMs);
        }
        diamonds = [...times]
          .map((t) => `<span class="kf-diamond" style="left:${this.msToPx(t)}px;"></span>`)
          .join('');
      }

      return `
        <div class="timeline-row">
          <div class="layer-bar ${typeClass} ${isSel ? 'selected' : ''}" data-layer-id="${layer.id}" style="left:${left}px; width:${width}px;">
            <div class="trim-handle left" data-trim="left" data-layer-id="${layer.id}"></div>
            <span class="layer-bar-label">${escapeHtml(layer.name)}</span>
            ${layer.is3d ? '<span class="layer-bar-3d">3D</span>' : ''}
            ${diamonds}
            <div class="trim-handle right" data-trim="right" data-layer-id="${layer.id}"></div>
          </div>
        </div>
      `;
    }).join('') || `<div style="padding:26px 14px; color:var(--ink-faint); font-size:12px;">Tap <b>+ Add</b> above to add Video, Photo, Text, Shape, or Audio.</div>`;

    this.tracks.querySelectorAll('.layer-bar').forEach((bar) => {
      bar.addEventListener('pointerdown', (e) => {
        if (this.pointers.size >= 2) return;
        const trim = e.target.closest('.trim-handle')?.dataset.trim;
        const layerId = bar.dataset.layerId;
        const layer = project.layers.find((l) => l.id === layerId);
        if (!layer) return;
        this.cb.onSelectLayer(layerId);
        this.cb.onBeginGesture();
        this.dragAction = {
          type: trim === 'left' ? 'trim-left' : trim === 'right' ? 'trim-right' : 'move-bar',
          layer,
          startX: e.clientX,
          origStart: layer.startMs,
          origEnd: layer.endMs,
          origOffset: layer.mediaOffsetMs || 0,
        };
        bar.setPointerCapture(e.pointerId);
        e.stopPropagation();
      });
    });

    const hasSel = Boolean(selectedLayerId);
    this.container.querySelector('#tl-split-btn').disabled = !hasSel;
    this.container.querySelector('#tl-dup-btn').disabled = !hasSel;
    this.container.querySelector('#tl-save-clip-btn').disabled = !hasSel;
    this.container.querySelector('#tl-up-btn').disabled = !hasSel;
    this.container.querySelector('#tl-down-btn').disabled = !hasSel;
    this.container.querySelector('#tl-del-btn').disabled = !hasSel;
  }
}
