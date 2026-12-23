import { clamp, evaluateLayerState, pointInQuad } from '../math.js';
import { drawSelectionOverlay, getLayerHitGeometry, renderFrame } from '../renderer.js';
import { iconSvg } from './icons.js';

function formatTimecode(ms) {
  const totalSec = Math.max(0, ms / 1000);
  const mins = Math.floor(totalSec / 60);
  const secs = Math.floor(totalSec % 60);
  const cs = Math.floor((totalSec * 100) % 100);
  return `${String(mins).padStart(2, '0')}:${String(secs).padStart(2, '0')}.${String(cs).padStart(2, '0')}`;
}

function distToSegment(px, py, x1, y1, x2, y2) {
  const vx = x2 - x1;
  const vy = y2 - y1;
  const wx = px - x1;
  const wy = py - y1;
  const c1 = vx * wx + vy * wy;
  const c2 = vx * vx + vy * vy;
  if (c2 < 1e-6) return Math.hypot(px - x1, py - y1);
  const u = clamp(c1 / c2, 0, 1);
  return Math.hypot(px - (x1 + u * vx), py - (y1 + u * vy));
}

export class PreviewController {
  constructor(container, callbacks) {
    this.container = container;
    this.cb = callbacks;
    this.zoom = 1;
    this.panX = 0;
    this.panY = 0;
    this.pointers = new Map();
    this.pinchStart = null;
    this.dragMode = null;
    this.activeReadout = null;

    this.renderShell();
  }

  renderShell() {
    this.container.innerHTML = `
      <div class="preview-stage" id="preview-stage">
        <canvas class="preview-canvas" id="preview-canvas"></canvas>
        <button class="preview-fit-btn" id="preview-fit-btn">Fit</button>
      </div>
      <div class="transport-bar">
        <div style="display:flex; align-items:center; gap:6px;">
          <button class="btn btn-icon btn-sm" id="btn-step-back" title="-1 frame">${iconSvg('stepBack', 14)}</button>
          <button class="btn btn-primary btn-sm" id="btn-play-pause" style="min-width:68px;">${iconSvg('play', 14)} Play</button>
          <button class="btn btn-icon btn-sm" id="btn-step-fwd" title="+1 frame">${iconSvg('stepFwd', 14)}</button>
        </div>
        <div class="timecode" id="preview-timecode">00:00.00 <span>/ 00:08.00</span></div>
      </div>
    `;

    this.stage = this.container.querySelector('#preview-stage');
    this.canvas = this.container.querySelector('#preview-canvas');
    this.ctx = this.canvas.getContext('2d');
    this.playBtn = this.container.querySelector('#btn-play-pause');
    this.timecodeEl = this.container.querySelector('#preview-timecode');

    this.container.querySelector('#preview-fit-btn').onclick = () => {
      this.zoom = 1;
      this.panX = 0;
      this.panY = 0;
      this.cb.onRedraw();
    };
    this.playBtn.onclick = () => this.cb.onTogglePlay();
    this.container.querySelector('#btn-step-back').onclick = () => this.cb.onStepFrame(-1);
    this.container.querySelector('#btn-step-fwd').onclick = () => this.cb.onStepFrame(1);

    this.attachPointerEvents();
  }

  getStageTransform(project) {
    const rect = this.stage.getBoundingClientRect();
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const cw = Math.max(1, Math.round(rect.width * dpr));
    const ch = Math.max(1, Math.round(rect.height * dpr));
    if (this.canvas.width !== cw || this.canvas.height !== ch) {
      this.canvas.width = cw;
      this.canvas.height = ch;
    }
    const pad = 16 * dpr;
    const fitScale = Math.min((cw - pad * 2) / project.width, (ch - pad * 2) / project.height);
    const scale = Math.max(0.05, fitScale * this.zoom);
    const ox = cw * 0.5 - project.width * scale * 0.5 + this.panX * dpr;
    const oy = ch * 0.5 - project.height * scale * 0.5 + this.panY * dpr;
    return { cw, ch, dpr, scale, ox, oy };
  }

  clientToProject(clientX, clientY, project) {
    const rect = this.stage.getBoundingClientRect();
    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const { scale, ox, oy } = this.getStageTransform(project);
    const sx = (clientX - rect.left) * dpr;
    const sy = (clientY - rect.top) * dpr;
    return {
      x: (sx - ox) / scale,
      y: (sy - oy) / scale,
      scale,
    };
  }

  attachPointerEvents() {
    this.stage.addEventListener('wheel', (e) => {
      e.preventDefault();
      const factor = e.deltaY < 0 ? 1.08 : 0.92;
      this.zoom = clamp(this.zoom * factor, 0.35, 5);
      this.cb.onRedraw();
    }, { passive: false });

    this.stage.addEventListener('pointerdown', (e) => {
      this.stage.setPointerCapture(e.pointerId);
      this.pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });

      if (this.pointers.size === 2) {
        this.dragMode = null;
        this.activeReadout = null;
        const pts = [...this.pointers.values()];
        this.pinchStart = {
          dist: Math.hypot(pts[1].x - pts[0].x, pts[1].y - pts[0].y) || 1,
          midX: (pts[0].x + pts[1].x) * 0.5,
          midY: (pts[0].y + pts[1].y) * 0.5,
          zoom: this.zoom,
          panX: this.panX,
          panY: this.panY,
        };
        return;
      }

      if (this.pointers.size !== 1) return;
      const ctxData = this.cb.getContextData();
      if (!ctxData?.project) return;
      const { project, timeMs, selectedLayerId } = ctxData;
      const pt = this.clientToProject(e.clientX, e.clientY, project);
      const hitRadius = 26 / Math.max(0.1, pt.scale);

      const sel = project.layers.find((l) => l.id === selectedLayerId);
      if (sel && sel.type !== 'audio' && sel.visible !== false && !sel.locked && timeMs >= sel.startMs && timeMs < sel.endMs) {
        const geom = getLayerHitGeometry(project, timeMs, sel);

        if (sel.is3d && geom.axes3d) {
          const { origin, xTip, yTip, zTip } = geom.axes3d;
          const dx = distToSegment(pt.x, pt.y, origin.x, origin.y, xTip.x, xTip.y);
          const dy = distToSegment(pt.x, pt.y, origin.x, origin.y, yTip.x, yTip.y);
          const dz = distToSegment(pt.x, pt.y, origin.x, origin.y, zTip.x, zTip.y);
          const minD = Math.min(dx, dy, dz);
          if (minD < hitRadius) {
            const axis = minD === dx ? 'x' : minD === dy ? 'y' : 'z';
            const tip = axis === 'x' ? xTip : axis === 'y' ? yTip : zTip;
            const dirX = tip.x - origin.x;
            const dirY = tip.y - origin.y;
            const dirLen = Math.hypot(dirX, dirY) || 1;
            this.cb.onBeginGesture();
            this.dragMode = {
              type: '3d-axis',
              axis,
              startPt: pt,
              dir: { x: dirX / dirLen, y: dirY / dirLen },
              startState: geom.state,
            };
            return;
          }
        } else {
          // 2D rotation handle
          if (Math.hypot(pt.x - geom.rotHandle.x, pt.y - geom.rotHandle.y) < hitRadius) {
            this.cb.onBeginGesture();
            this.dragMode = {
              type: 'rotate',
              center: geom.center,
              startAngle: Math.atan2(pt.y - geom.center.y, pt.x - geom.center.x),
              startRot: geom.state.rotation,
            };
            return;
          }
          // 2D corner scale handles
          for (const c of geom.quad) {
            if (Math.hypot(pt.x - c.x, pt.y - c.y) < hitRadius) {
              this.cb.onBeginGesture();
              this.dragMode = {
                type: 'scale',
                center: geom.center,
                startDist: Math.max(12, Math.hypot(pt.x - geom.center.x, pt.y - geom.center.y)),
                startScaleX: geom.state.scaleX,
                startScaleY: geom.state.scaleY,
              };
              return;
            }
          }
        }
      }

      // Hit-test visible layers top-to-bottom
      for (let i = project.layers.length - 1; i >= 0; i--) {
        const layer = project.layers[i];
        if (layer.type === 'audio' || layer.visible === false || timeMs < layer.startMs || timeMs >= layer.endMs) continue;
        const geom = getLayerHitGeometry(project, timeMs, layer);
        if (pointInQuad(pt.x, pt.y, geom.quad)) {
          this.cb.onSelectLayer(layer.id);
          if (!layer.locked) {
            this.cb.onBeginGesture();
            this.dragMode = {
              type: 'move',
              startPt: pt,
              startPosX: geom.state.posX,
              startPosY: geom.state.posY,
            };
          }
          return;
        }
      }

      // Background drag pans zoomed stage or clears selection
      this.dragMode = {
        type: 'pan-stage',
        startX: e.clientX,
        startY: e.clientY,
        panX: this.panX,
        panY: this.panY,
      };
    });

    this.stage.addEventListener('pointermove', (e) => {
      if (!this.pointers.has(e.pointerId)) return;
      this.pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });

      if (this.pointers.size === 2 && this.pinchStart) {
        const pts = [...this.pointers.values()];
        const dist = Math.hypot(pts[1].x - pts[0].x, pts[1].y - pts[0].y) || 1;
        const midX = (pts[0].x + pts[1].x) * 0.5;
        const midY = (pts[0].y + pts[1].y) * 0.5;
        this.zoom = clamp(this.pinchStart.zoom * (dist / this.pinchStart.dist), 0.35, 5);
        this.panX = this.pinchStart.panX + (midX - this.pinchStart.midX);
        this.panY = this.pinchStart.panY + (midY - this.pinchStart.midY);
        this.cb.onRedraw();
        return;
      }

      if (!this.dragMode || this.pointers.size !== 1) return;
      const ctxData = this.cb.getContextData();
      if (!ctxData?.project) return;
      const { project } = ctxData;

      if (this.dragMode.type === 'pan-stage') {
        this.panX = this.dragMode.panX + (e.clientX - this.dragMode.startX);
        this.panY = this.dragMode.panY + (e.clientY - this.dragMode.startY);
        this.cb.onRedraw();
        return;
      }

      const pt = this.clientToProject(e.clientX, e.clientY, project);

      if (this.dragMode.type === 'move') {
        const dx = pt.x - this.dragMode.startPt.x;
        const dy = pt.y - this.dragMode.startPt.y;
        this.cb.onUpdateTransform({
          posX: Math.round(this.dragMode.startPosX + dx),
          posY: Math.round(this.dragMode.startPosY + dy),
        });
      } else if (this.dragMode.type === 'scale') {
        const dist = Math.max(8, Math.hypot(pt.x - this.dragMode.center.x, pt.y - this.dragMode.center.y));
        const ratio = dist / this.dragMode.startDist;
        this.cb.onUpdateTransform({
          scaleX: clamp(Number((this.dragMode.startScaleX * ratio).toFixed(3)), 0.05, 8),
          scaleY: clamp(Number((this.dragMode.startScaleY * ratio).toFixed(3)), 0.05, 8),
        });
      } else if (this.dragMode.type === 'rotate') {
        const ang = Math.atan2(pt.y - this.dragMode.center.y, pt.x - this.dragMode.center.x);
        const deltaDeg = ((ang - this.dragMode.startAngle) * 180) / Math.PI;
        this.cb.onUpdateTransform({
          rotation: Math.round(this.dragMode.startRot + deltaDeg),
        });
      } else if (this.dragMode.type === '3d-axis') {
        const dx = pt.x - this.dragMode.startPt.x;
        const dy = pt.y - this.dragMode.startPt.y;
        const projDelta = dx * this.dragMode.dir.x + dy * this.dragMode.dir.y;
        if (this.dragMode.axis === 'x') {
          const next = Math.round(this.dragMode.startState.posX + projDelta);
          this.activeReadout = `Pos X: ${next}`;
          this.cb.onUpdateTransform({ posX: next });
        } else if (this.dragMode.axis === 'y') {
          const next = Math.round(this.dragMode.startState.posY - projDelta);
          this.activeReadout = `Pos Y: ${next}`;
          this.cb.onUpdateTransform({ posY: next });
        } else {
          const next = clamp(Math.round(this.dragMode.startState.posZ + projDelta * 1.4), -1400, 750);
          this.activeReadout = `Pos Z: ${next}`;
          this.cb.onUpdateTransform({ posZ: next });
        }
      }
    });

    const endPointer = (e) => {
      this.pointers.delete(e.pointerId);
      if (this.pointers.size < 2) this.pinchStart = null;
      if (this.pointers.size === 0) {
        if (this.dragMode && this.dragMode.type !== 'pan-stage') {
          this.cb.onEndGesture();
        }
        this.dragMode = null;
        this.activeReadout = null;
        this.cb.onRedraw();
      }
    };
    this.stage.addEventListener('pointerup', endPointer);
    this.stage.addEventListener('pointercancel', endPointer);
  }

  render(project, timeMs, mediaMap, selectedLayerId, playing) {
    this.playBtn.innerHTML = playing ? `${iconSvg('pause', 14)} Pause` : `${iconSvg('play', 14)} Play`;
    this.timecodeEl.innerHTML = `${formatTimecode(timeMs)} <span>/ ${formatTimecode(project.durationMs)}</span>`;

    const { cw, ch, scale, ox, oy } = this.getStageTransform(project);
    const ctx = this.ctx;
    ctx.save();
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, cw, ch);

    ctx.translate(ox, oy);
    ctx.scale(scale, scale);

    ctx.save();
    ctx.beginPath();
    ctx.rect(0, 0, project.width, project.height);
    ctx.clip();
    renderFrame(ctx, project, timeMs, mediaMap);
    ctx.restore();

    ctx.strokeStyle = 'rgba(255,255,255,0.16)';
    ctx.lineWidth = 1.5 / scale;
    ctx.strokeRect(0, 0, project.width, project.height);

    if (!playing && selectedLayerId) {
      const sel = project.layers.find((l) => l.id === selectedLayerId);
      drawSelectionOverlay(ctx, project, timeMs, sel, scale, this.activeReadout);
    }
    ctx.restore();
  }
}
