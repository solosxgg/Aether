import {
  EASING_PRESETS,
  SPEED_PRESETS,
  clamp,
  evaluateLayerState,
  sampleSpeedCurve,
  solveCubicBezier,
} from '../math.js';
import {
  BLEND_MODES,
  EFFECT_DEFS,
  FLOW_BLUR_LEVELS,
  FLOW_QUALITY_LEVELS,
  TIME_INTERP_MODES,
  findKeyframeNear,
  removeKeyframeNear,
  upsertKeyframe,
} from '../model.js';
import { iconSvg } from './icons.js';
import { escapeHtml } from './home.js';

function curveSvgPath(points, width = 70, height = 28) {
  const samples = 22;
  let d = '';
  for (let i = 0; i <= samples; i++) {
    const t = i / samples;
    const spd = sampleSpeedCurve(points, t);
    const x = t * width;
    const normY = clamp(1 - (spd - 0.15) / 2.85, 0.08, 0.92);
    const y = normY * height;
    d += `${i === 0 ? 'M' : 'L'}${x.toFixed(1)},${y.toFixed(1)} `;
  }
  return d;
}

export class InspectorController {
  constructor(container, callbacks) {
    this.container = container;
    this.cb = callbacks;
    this.activeTab = 'transform';
  }

  render(project, timeMs, selectedLayerId, savedSpeedPresets = []) {
    const layer = project?.layers?.find((l) => l.id === selectedLayerId) || null;
    if (!layer) {
      this.container.innerHTML = `
        <div class="inspector-tabs">
          <button class="inspector-tab active">Studio</button>
        </div>
        <div class="inspector-body" style="justify-content:center; align-items:center; text-align:center; color:var(--ink-faint);">
          Select a layer on the timeline or preview canvas to animate transforms, 3D depth, speed curves, and effects.
        </div>
      `;
      return;
    }

    const tabs = [];
    if (layer.type !== 'audio') tabs.push({ id: 'transform', label: 'Transform' });
    if (layer.type === 'video') tabs.push({ id: 'speed', label: 'Speed' });
    if (layer.type !== 'audio') tabs.push({ id: 'effects', label: 'Effects' });
    if (layer.type === 'text') tabs.push({ id: 'text', label: 'Text' });
    if (layer.type === 'shape') tabs.push({ id: 'shape', label: 'Shape' });
    if (layer.type === 'audio' || layer.type === 'video') tabs.push({ id: 'audio', label: 'Audio' });

    if (!tabs.some((t) => t.id === this.activeTab)) {
      this.activeTab = tabs[0]?.id || 'transform';
    }

    const localTime = Math.max(0, timeMs - layer.startMs);
    const evalState = evaluateLayerState(layer, timeMs);

    this.container.innerHTML = `
      <div class="inspector-tabs">
        ${tabs.map((t) => `
          <button class="inspector-tab ${t.id === this.activeTab ? 'active' : ''}" data-tab="${t.id}">${t.label}</button>
        `).join('')}
      </div>
      <div class="inspector-body" id="inspector-body"></div>
    `;

    this.container.querySelectorAll('[data-tab]').forEach((btn) => {
      btn.onclick = () => {
        this.activeTab = btn.dataset.tab;
        this.render(project, timeMs, selectedLayerId, savedSpeedPresets);
      };
    });

    const body = this.container.querySelector('#inspector-body');
    if (layer.missingMediaName && !layer.mediaId) {
      const relinkBar = document.createElement('div');
      relinkBar.style.cssText = 'display:flex; align-items:center; justify-content:space-between; gap:8px; padding:7px 10px; border-radius:8px; background:rgba(255,107,122,0.12); border:1px solid rgba(255,107,122,0.35);';
      relinkBar.innerHTML = `
        <span style="font-size:12px; color:var(--warning); overflow:hidden; text-overflow:ellipsis; white-space:nowrap;">
          Missing: ${escapeHtml(layer.missingMediaName)}
        </span>
        <button class="btn btn-sm btn-primary" id="relink-media-btn">Relink Media</button>
      `;
      relinkBar.querySelector('#relink-media-btn').onclick = () => this.cb.onRelinkMedia?.(layer.id);
      body.appendChild(relinkBar);
    }
    if (this.activeTab === 'transform') this.renderTransformTab(body, layer, evalState, localTime);
    else if (this.activeTab === 'speed') this.renderSpeedTab(body, layer, savedSpeedPresets);
    else if (this.activeTab === 'effects') this.renderEffectsTab(body, layer, evalState, localTime);
    else if (this.activeTab === 'text') this.renderTextTab(body, layer);
    else if (this.activeTab === 'shape') this.renderShapeTab(body, layer);
    else if (this.activeTab === 'audio') this.renderAudioTab(body, layer);
  }

  bindSliderWithKeyframe(body, { label, channel, value, min, max, step, fmt, onChange, onCommit, layer, localTime, extraBtnHtml = '' }) {
    const row = document.createElement('div');
    row.className = 'prop-row';
    const kfList = layer.keyframes?.[channel] || [];
    const atKf = Boolean(findKeyframeNear(layer, channel, localTime));
    const hasKf = kfList.length > 0;

    row.innerHTML = `
      <span class="prop-label">${label}</span>
      <input type="range" class="prop-slider" min="${min}" max="${max}" step="${step}" value="${value}" />
      <span class="prop-val">${fmt ? fmt(value) : value}</span>
      ${extraBtnHtml}
      ${channel ? `<button class="kf-btn ${atKf ? 'at-kf' : hasKf ? 'has-kf' : ''}" title="Toggle Keyframe">◆</button>` : ''}
      ${kfList.length >= 2 ? `<button class="kf-btn" data-easing-btn title="Easing Graph">∿</button>` : ''}
    `;

    const slider = row.querySelector('.prop-slider');
    const valEl = row.querySelector('.prop-val');
    let gestureStarted = false;

    slider.addEventListener('pointerdown', () => {
      if (!gestureStarted) {
        gestureStarted = true;
        this.cb.onBeginGesture();
      }
    });
    slider.addEventListener('input', () => {
      if (!gestureStarted) {
        gestureStarted = true;
        this.cb.onBeginGesture();
      }
      const next = Number(slider.value);
      valEl.textContent = fmt ? fmt(next) : next;
      onChange(next);
    });
    const finish = () => {
      if (gestureStarted) {
        gestureStarted = false;
        onCommit?.();
      }
    };
    slider.addEventListener('change', finish);
    slider.addEventListener('pointerup', finish);

    if (channel) {
      const kfBtn = row.querySelector('.kf-btn[title="Toggle Keyframe"]');
      kfBtn.onclick = () => {
        this.cb.onMutateLayer(layer.id, (l) => {
          if (findKeyframeNear(l, channel, localTime)) {
            removeKeyframeNear(l, channel, localTime);
          } else {
            upsertKeyframe(l, channel, localTime, Number(slider.value));
          }
        });
      };
    }

    const easingBtn = row.querySelector('[data-easing-btn]');
    if (easingBtn) {
      easingBtn.onclick = () => this.openEasingModal(layer, channel, localTime);
    }

    body.appendChild(row);
    return row;
  }

  renderTransformTab(body, layer, evalState, localTime) {
    const topBar = document.createElement('div');
    topBar.style.cssText = 'display:flex; align-items:center; justify-content:space-between; gap:8px; flex-wrap:wrap;';
    topBar.innerHTML = `
      <div style="display:flex; align-items:center; gap:6px;">
        <button class="pill-toggle ${layer.is3d ? 'active' : ''}" id="toggle-3d-btn">
          ${iconSvg('cube', 13)} 3D Mode ${layer.is3d ? 'ON' : 'OFF'}
        </button>
        <button class="pill-toggle ${layer.scaleLinked !== false ? 'active' : ''}" id="toggle-link-btn" title="Lock Scale Aspect">
          ${iconSvg('link', 12)} Scale Lock
        </button>
      </div>
      <select class="select-dark" id="blend-select" style="width:auto; padding:5px 8px; font-size:12px;">
        ${BLEND_MODES.map((m) => `<option value="${m.id}" ${layer.blendMode === m.id ? 'selected' : ''}>${m.label}</option>`).join('')}
      </select>
    `;
    topBar.querySelector('#toggle-3d-btn').onclick = () => {
      this.cb.onMutateLayer(layer.id, (l) => {
        l.is3d = !l.is3d;
      });
    };
    topBar.querySelector('#toggle-link-btn').onclick = () => {
      this.cb.onMutateLayer(layer.id, (l) => {
        l.scaleLinked = l.scaleLinked === false;
      });
    };
    topBar.querySelector('#blend-select').onchange = (e) => {
      const mode = e.target.value;
      this.cb.onMutateLayer(layer.id, (l) => {
        l.blendMode = mode;
      });
    };
    body.appendChild(topBar);

    const setChannel = (channel, propKey, v) => {
      this.cb.onLiveTransform(layer.id, { [propKey]: v }, channel);
    };

    this.bindSliderWithKeyframe(body, {
      label: 'Pos X',
      channel: 'posX',
      value: Math.round(evalState.posX),
      min: -1200,
      max: 1200,
      step: 1,
      fmt: (v) => `${Math.round(v)}`,
      onChange: (v) => setChannel('posX', 'posX', v),
      onCommit: () => this.cb.onEndGesture(),
      layer,
      localTime,
    });
    this.bindSliderWithKeyframe(body, {
      label: 'Pos Y',
      channel: 'posY',
      value: Math.round(evalState.posY),
      min: -1600,
      max: 1600,
      step: 1,
      fmt: (v) => `${Math.round(v)}`,
      onChange: (v) => setChannel('posY', 'posY', v),
      onCommit: () => this.cb.onEndGesture(),
      layer,
      localTime,
    });

    if (layer.is3d) {
      this.bindSliderWithKeyframe(body, {
        label: 'Pos Z',
        channel: 'posZ',
        value: Math.round(evalState.posZ),
        min: -1200,
        max: 700,
        step: 2,
        fmt: (v) => `${Math.round(v)}`,
        onChange: (v) => setChannel('posZ', 'posZ', v),
        onCommit: () => this.cb.onEndGesture(),
        layer,
        localTime,
      });
    }

    this.bindSliderWithKeyframe(body, {
      label: layer.is3d ? 'Rot Z' : 'Rotation',
      channel: 'rotation',
      value: Math.round(evalState.rotation),
      min: -360,
      max: 360,
      step: 1,
      fmt: (v) => `${Math.round(v)}°`,
      onChange: (v) => setChannel('rotation', 'rotation', v),
      onCommit: () => this.cb.onEndGesture(),
      layer,
      localTime,
    });

    if (layer.is3d) {
      this.bindSliderWithKeyframe(body, {
        label: 'Rot X',
        channel: 'rotX',
        value: Math.round(evalState.rotX),
        min: -180,
        max: 180,
        step: 1,
        fmt: (v) => `${Math.round(v)}°`,
        onChange: (v) => setChannel('rotX', 'rotX', v),
        onCommit: () => this.cb.onEndGesture(),
        layer,
        localTime,
      });
      this.bindSliderWithKeyframe(body, {
        label: 'Rot Y',
        channel: 'rotY',
        value: Math.round(evalState.rotY),
        min: -180,
        max: 180,
        step: 1,
        fmt: (v) => `${Math.round(v)}°`,
        onChange: (v) => setChannel('rotY', 'rotY', v),
        onCommit: () => this.cb.onEndGesture(),
        layer,
        localTime,
      });
    }

    this.bindSliderWithKeyframe(body, {
      label: 'Scale X',
      channel: 'scaleX',
      value: Number(evalState.scaleX.toFixed(2)),
      min: 0.05,
      max: 4,
      step: 0.01,
      fmt: (v) => `${Math.round(v * 100)}%`,
      onChange: (v) => {
        if (layer.scaleLinked !== false) {
          this.cb.onLiveTransform(layer.id, { scaleX: v, scaleY: v }, ['scaleX', 'scaleY']);
        } else {
          setChannel('scaleX', 'scaleX', v);
        }
      },
      onCommit: () => this.cb.onEndGesture(),
      layer,
      localTime,
    });

    if (layer.scaleLinked === false) {
      this.bindSliderWithKeyframe(body, {
        label: 'Scale Y',
        channel: 'scaleY',
        value: Number(evalState.scaleY.toFixed(2)),
        min: 0.05,
        max: 4,
        step: 0.01,
        fmt: (v) => `${Math.round(v * 100)}%`,
        onChange: (v) => setChannel('scaleY', 'scaleY', v),
        onCommit: () => this.cb.onEndGesture(),
        layer,
        localTime,
      });
    }

    this.bindSliderWithKeyframe(body, {
      label: 'Opacity',
      channel: 'opacity',
      value: Number(evalState.opacity.toFixed(2)),
      min: 0,
      max: 1,
      step: 0.01,
      fmt: (v) => `${Math.round(v * 100)}%`,
      onChange: (v) => setChannel('opacity', 'opacity', v),
      onCommit: () => this.cb.onEndGesture(),
      layer,
      localTime,
    });
  }

  renderSpeedTab(body, layer, savedSpeedPresets) {
    this.bindSliderWithKeyframe(body, {
      label: 'Base Speed',
      channel: null,
      value: Number((layer.speed ?? 1).toFixed(2)),
      min: 0.25,
      max: 4,
      step: 0.05,
      fmt: (v) => `${Number(v).toFixed(2)}x`,
      onChange: (v) => this.cb.onLiveLayerProp(layer.id, { speed: v }),
      onCommit: () => this.cb.onEndGesture(),
      layer,
      localTime: 0,
    });

    const header = document.createElement('div');
    header.style.cssText = 'display:flex; align-items:center; justify-content:space-between;';
    header.innerHTML = `
      <span style="font-size:12px; color:var(--ink-dim); font-weight:600;">Speed Curve Presets</span>
      <button class="btn btn-sm" id="edit-speed-curve-btn">Edit Curve</button>
    `;
    header.querySelector('#edit-speed-curve-btn').onclick = () => this.openSpeedCurveModal(layer, savedSpeedPresets);
    body.appendChild(header);

    const strip = document.createElement('div');
    strip.className = 'preset-strip';
    const allPresets = [
      ...SPEED_PRESETS,
      ...savedSpeedPresets.map((p) => ({ ...p, isSaved: true })),
    ];

    strip.innerHTML = allPresets.map((p) => {
      const isAct = layer.speedCurveId === p.id;
      return `
        <button class="preset-card ${isAct ? 'active' : ''}" data-preset-id="${p.id}">
          <svg viewBox="0 0 70 28">
            <path d="${curveSvgPath(p.points)}" fill="none" stroke="${isAct ? '#00E89B' : '#A6ACB8'}" stroke-width="2.2" stroke-linecap="round"/>
          </svg>
          <div>${escapeHtml(p.name)}</div>
        </button>
      `;
    }).join('');

    strip.querySelectorAll('[data-preset-id]').forEach((btn) => {
      btn.onclick = () => {
        const preset = allPresets.find((p) => p.id === btn.dataset.presetId);
        if (!preset) return;
        this.cb.onMutateLayer(layer.id, (l) => {
          l.speedCurveId = preset.id;
          l.speedCurve = preset.id === 'none' ? null : preset.points.map((pt) => ({ ...pt }));
        });
      };
    });
    body.appendChild(strip);

    const mode = layer.timeInterp || 'off';
    const interpRow = document.createElement('div');
    interpRow.className = 'prop-row';
    interpRow.innerHTML = `
      <span class="prop-label">Time Interp</span>
      <div style="display:flex; gap:6px; flex:1; flex-wrap:wrap;">
        ${TIME_INTERP_MODES.map((m) => `
          <button class="pill-toggle ${mode === m.id ? 'active' : ''}" data-time-interp="${m.id}">${m.label}</button>
        `).join('')}
      </div>
    `;
    interpRow.querySelectorAll('[data-time-interp]').forEach((btn) => {
      btn.onclick = () => {
        const nextMode = btn.dataset.timeInterp;
        this.cb.onMutateLayer(layer.id, (l) => {
          l.timeInterp = nextMode;
          if (!l.flowQuality) l.flowQuality = 'medium';
          if (!l.flowMotionBlur) l.flowMotionBlur = 'off';
        });
      };
    });
    body.appendChild(interpRow);

    if (mode === 'opticalFlow') {
      const qual = layer.flowQuality || 'medium';
      const qualRow = document.createElement('div');
      qualRow.className = 'prop-row';
      qualRow.innerHTML = `
        <span class="prop-label">Flow Quality</span>
        <div style="display:flex; gap:6px; flex:1; flex-wrap:wrap;">
          ${FLOW_QUALITY_LEVELS.map((q) => `
            <button class="pill-toggle ${qual === q.id ? 'active' : ''}" data-flow-qual="${q.id}">${q.label}</button>
          `).join('')}
        </div>
      `;
      qualRow.querySelectorAll('[data-flow-qual]').forEach((btn) => {
        btn.onclick = () => {
          const nextQ = btn.dataset.flowQual;
          this.cb.onMutateLayer(layer.id, (l) => {
            l.flowQuality = nextQ;
          });
        };
      });
      body.appendChild(qualRow);

      const blur = layer.flowMotionBlur || 'off';
      const blurRow = document.createElement('div');
      blurRow.className = 'prop-row';
      blurRow.innerHTML = `
        <span class="prop-label">Motion Blur</span>
        <div style="display:flex; gap:6px; flex:1; flex-wrap:wrap;">
          ${FLOW_BLUR_LEVELS.map((b) => `
            <button class="pill-toggle ${blur === b.id ? 'active' : ''}" data-flow-blur="${b.id}">${b.label}</button>
          `).join('')}
        </div>
      `;
      blurRow.querySelectorAll('[data-flow-blur]').forEach((btn) => {
        btn.onclick = () => {
          const nextB = btn.dataset.flowBlur;
          this.cb.onMutateLayer(layer.id, (l) => {
            l.flowMotionBlur = nextB;
          });
        };
      });
      body.appendChild(blurRow);
    }
  }

  renderEffectsTab(body, layer, evalState, localTime) {
    const enabled = new Set(layer.enabledEffects || []);
    const chips = document.createElement('div');
    chips.style.cssText = 'display:flex; gap:6px; flex-wrap:wrap;';
    chips.innerHTML = EFFECT_DEFS.map((def) => `
      <button class="pill-toggle ${enabled.has(def.id) ? 'active' : ''}" data-fx="${def.id}">${def.label}</button>
    `).join('');

    chips.querySelectorAll('[data-fx]').forEach((btn) => {
      btn.onclick = () => {
        const id = btn.dataset.fx;
        this.cb.onMutateLayer(layer.id, (l) => {
          const set = new Set(l.enabledEffects || []);
          if (set.has(id)) {
            set.delete(id);
            l.effects[id] = 0;
            if (l.keyframes) delete l.keyframes[`fx_${id}`];
          } else {
            set.add(id);
            if (id === 'blur' && !l.effects.blur) l.effects.blur = 6;
            else if (id === 'glow' && !l.effects.glow) l.effects.glow = 0.45;
            else if (id === 'rgbSplit' && !l.effects.rgbSplit) l.effects.rgbSplit = 5;
            else if (id === 'vignette' && !l.effects.vignette) l.effects.vignette = 0.45;
            else if (id === 'contrast' && !l.effects.contrast) l.effects.contrast = 0.2;
          }
          l.enabledEffects = [...set];
        });
      };
    });
    body.appendChild(chips);

    for (const def of EFFECT_DEFS) {
      if (!enabled.has(def.id)) continue;
      this.bindSliderWithKeyframe(body, {
        label: def.label,
        channel: `fx_${def.id}`,
        value: evalState.effects[def.id] ?? def.def,
        min: def.min,
        max: def.max,
        step: def.step,
        fmt: def.fmt,
        onChange: (v) => this.cb.onLiveEffect(layer.id, def.id, v),
        onCommit: () => this.cb.onEndGesture(),
        layer,
        localTime,
      });
    }
  }

  renderTextTab(body, layer) {
    const t = layer.text || {};
    body.innerHTML = `
      <textarea class="textarea-dark" id="txt-content" rows="2">${escapeHtml(t.content)}</textarea>
      <div class="prop-row">
        <span class="prop-label">Font</span>
        <select class="select-dark" id="txt-font">
          <option value='-apple-system, BlinkMacSystemFont, "SF Pro Display", sans-serif'>SF Pro / System</option>
          <option value='Georgia, "Times New Roman", serif'>Editorial Serif</option>
          <option value='"Courier New", monospace'>Studio Mono</option>
          <option value='Impact, "Arial Black", sans-serif'>Bold Display</option>
        </select>
        <select class="select-dark" id="txt-weight" style="width:92px;">
          <option value="500" ${t.fontWeight === '500' ? 'selected' : ''}>Medium</option>
          <option value="700" ${t.fontWeight === '700' ? 'selected' : ''}>Bold</option>
          <option value="900" ${t.fontWeight === '900' ? 'selected' : ''}>Black</option>
        </select>
      </div>
      <div class="prop-row">
        <span class="prop-label">Size</span>
        <input type="range" class="prop-slider" id="txt-size" min="20" max="220" step="2" value="${t.fontSize || 76}" />
        <span class="prop-val" id="txt-size-val">${t.fontSize || 76}px</span>
      </div>
      <div class="prop-row">
        <span class="prop-label">Colors</span>
        <input type="color" class="color-chip" id="txt-color" value="${t.color || '#FFFFFF'}" title="Fill" />
        <input type="color" class="color-chip" id="txt-stroke-color" value="${t.strokeColor || '#000000'}" title="Stroke" />
        <input type="range" class="prop-slider" id="txt-stroke-w" min="0" max="16" step="0.5" value="${t.strokeWidth || 0}" />
        <span class="prop-val">${t.strokeWidth || 0}px</span>
      </div>
      <div class="prop-row">
        <span class="prop-label">Shadow</span>
        <input type="range" class="prop-slider" id="txt-shadow" min="0" max="40" step="1" value="${t.shadowBlur || 0}" />
        <select class="select-dark" id="txt-align" style="width:96px;">
          <option value="left" ${t.align === 'left' ? 'selected' : ''}>Left</option>
          <option value="center" ${t.align === 'center' ? 'selected' : ''}>Center</option>
          <option value="right" ${t.align === 'right' ? 'selected' : ''}>Right</option>
        </select>
      </div>
    `;

    const fontSel = body.querySelector('#txt-font');
    fontSel.value = t.fontFamily || fontSel.options[0].value;
    const updateText = (patch, commit = true) => {
      if (commit) this.cb.onMutateLayer(layer.id, (l) => Object.assign(l.text, patch));
      else this.cb.onLiveNested(layer.id, 'text', patch);
    };

    body.querySelector('#txt-content').oninput = (e) => updateText({ content: e.target.value }, false);
    body.querySelector('#txt-content').onchange = () => this.cb.onEndGesture();
    fontSel.onchange = (e) => updateText({ fontFamily: e.target.value });
    body.querySelector('#txt-weight').onchange = (e) => updateText({ fontWeight: e.target.value });
    body.querySelector('#txt-align').onchange = (e) => updateText({ align: e.target.value });
    body.querySelector('#txt-color').oninput = (e) => updateText({ color: e.target.value }, false);
    body.querySelector('#txt-stroke-color').oninput = (e) => updateText({ strokeColor: e.target.value }, false);

    body.querySelector('#txt-size').oninput = (e) => {
      const v = Number(e.target.value);
      body.querySelector('#txt-size-val').textContent = `${v}px`;
      updateText({ fontSize: v }, false);
    };
    body.querySelector('#txt-stroke-w').oninput = (e) => updateText({ strokeWidth: Number(e.target.value) }, false);
    body.querySelector('#txt-shadow').oninput = (e) => updateText({ shadowBlur: Number(e.target.value) }, false);
  }

  renderShapeTab(body, layer) {
    const s = layer.shape || {};
    body.innerHTML = `
      <div class="prop-row">
        <span class="prop-label">Shape</span>
        <select class="select-dark" id="shp-kind">
          <option value="roundedRect" ${s.kind === 'roundedRect' ? 'selected' : ''}>Rounded Box</option>
          <option value="rect" ${s.kind === 'rect' ? 'selected' : ''}>Rectangle</option>
          <option value="circle" ${s.kind === 'circle' ? 'selected' : ''}>Circle / Ellipse</option>
        </select>
      </div>
      <div class="prop-row">
        <span class="prop-label">Fill / Edge</span>
        <input type="color" class="color-chip" id="shp-fill" value="${s.fill || '#00E89B'}" />
        <input type="color" class="color-chip" id="shp-stroke-col" value="${s.strokeColor || '#FFFFFF'}" />
        <input type="range" class="prop-slider" id="shp-stroke-w" min="0" max="24" step="1" value="${s.strokeWidth || 0}" />
        <span class="prop-val">${s.strokeWidth || 0}px</span>
      </div>
      <div class="prop-row">
        <span class="prop-label">Radius</span>
        <input type="range" class="prop-slider" id="shp-rad" min="0" max="180" step="2" value="${s.cornerRadius ?? 36}" />
        <span class="prop-val">${s.cornerRadius ?? 36}px</span>
      </div>
    `;
    const updateShape = (patch, commit = true) => {
      if (commit) this.cb.onMutateLayer(layer.id, (l) => Object.assign(l.shape, patch));
      else this.cb.onLiveNested(layer.id, 'shape', patch);
    };
    body.querySelector('#shp-kind').onchange = (e) => updateShape({ kind: e.target.value });
    body.querySelector('#shp-fill').oninput = (e) => updateShape({ fill: e.target.value }, false);
    body.querySelector('#shp-stroke-col').oninput = (e) => updateShape({ strokeColor: e.target.value }, false);
    body.querySelector('#shp-stroke-w').oninput = (e) => updateShape({ strokeWidth: Number(e.target.value) }, false);
    body.querySelector('#shp-rad').oninput = (e) => updateShape({ cornerRadius: Number(e.target.value) }, false);
  }

  renderAudioTab(body, layer) {
    const a = layer.audio || { volume: 1, fadeInMs: 0, fadeOutMs: 0 };
    body.innerHTML = `
      <div class="prop-row">
        <span class="prop-label">Mute</span>
        <button class="pill-toggle ${layer.muted ? 'active' : ''}" id="aud-mute">${layer.muted ? 'Muted' : 'Active'}</button>
      </div>
      <div class="prop-row">
        <span class="prop-label">Volume</span>
        <input type="range" class="prop-slider" id="aud-vol" min="0" max="2" step="0.05" value="${a.volume ?? 1}" />
        <span class="prop-val">${Math.round((a.volume ?? 1) * 100)}%</span>
      </div>
      <div class="prop-row">
        <span class="prop-label">Fade In</span>
        <input type="range" class="prop-slider" id="aud-fi" min="0" max="3000" step="50" value="${a.fadeInMs ?? 0}" />
        <span class="prop-val">${((a.fadeInMs ?? 0) / 1000).toFixed(1)}s</span>
      </div>
      <div class="prop-row">
        <span class="prop-label">Fade Out</span>
        <input type="range" class="prop-slider" id="aud-fo" min="0" max="3000" step="50" value="${a.fadeOutMs ?? 0}" />
        <span class="prop-val">${((a.fadeOutMs ?? 0) / 1000).toFixed(1)}s</span>
      </div>
    `;
    body.querySelector('#aud-mute').onclick = () => {
      this.cb.onMutateLayer(layer.id, (l) => { l.muted = !l.muted; });
    };
    const updateAudio = (patch) => this.cb.onMutateLayer(layer.id, (l) => {
      l.audio = { ...(l.audio || { volume: 1, fadeInMs: 0, fadeOutMs: 0 }), ...patch };
    });
    body.querySelector('#aud-vol').onchange = (e) => updateAudio({ volume: Number(e.target.value) });
    body.querySelector('#aud-fi').onchange = (e) => updateAudio({ fadeInMs: Number(e.target.value) });
    body.querySelector('#aud-fo').onchange = (e) => updateAudio({ fadeOutMs: Number(e.target.value) });
  }

  openEasingModal(layer, channel, localTime) {
    const list = layer.keyframes?.[channel] || [];
    if (list.length < 2) return;
    let segIdx = 0;
    for (let i = 0; i < list.length - 1; i++) {
      if (localTime >= list[i].timeMs) segIdx = i;
    }
    let bezier = [...(list[segIdx].easing || EASING_PRESETS.easeInOut)];

    const modalRoot = document.getElementById('modal-root');
    modalRoot.classList.remove('hidden');
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Easing Curve (${escapeHtml(channel)})</div>
          <button class="btn btn-icon btn-sm" id="ez-close">${iconSvg('close', 16)}</button>
        </div>
        <canvas class="graph-canvas" id="ez-canvas" width="420" height="200"></canvas>
        <div style="display:flex; gap:6px; flex-wrap:wrap;">
          ${Object.entries(EASING_PRESETS).map(([k, v]) => `
            <button class="btn btn-sm" data-ez-preset="${k}">${k}</button>
          `).join('')}
        </div>
        <button class="btn btn-primary" id="ez-apply">Apply Easing</button>
      </div>
    `;

    const canvas = modalRoot.querySelector('#ez-canvas');
    const ctx = canvas.getContext('2d');
    const pad = 28;
    const gw = canvas.width - pad * 2;
    const gh = canvas.height - pad * 2;
    const toPx = (x, y) => [pad + x * gw, pad + (1 - y) * gh];
    const fromPx = (px, py) => [clamp((px - pad) / gw, 0, 1), clamp(1 - (py - pad) / gh, -0.35, 1.35)];

    const draw = () => {
      ctx.clearRect(0, 0, canvas.width, canvas.height);
      ctx.strokeStyle = 'rgba(255,255,255,0.12)';
      ctx.lineWidth = 1;
      ctx.strokeRect(pad, pad, gw, gh);

      // Curve
      ctx.beginPath();
      for (let i = 0; i <= 50; i++) {
        const t = i / 50;
        const y = solveCubicBezier(bezier[0], bezier[1], bezier[2], bezier[3], t);
        const [px, py] = toPx(t, y);
        if (i === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.strokeStyle = '#00E89B';
      ctx.lineWidth = 3;
      ctx.stroke();

      // Handles
      const p0 = toPx(0, 0);
      const p1 = toPx(bezier[0], bezier[1]);
      const p2 = toPx(bezier[2], bezier[3]);
      const p3 = toPx(1, 1);

      ctx.strokeStyle = 'rgba(255,255,255,0.45)';
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.moveTo(p0[0], p0[1]); ctx.lineTo(p1[0], p1[1]);
      ctx.moveTo(p3[0], p3[1]); ctx.lineTo(p2[0], p2[1]);
      ctx.stroke();

      for (const [hx, hy] of [p1, p2]) {
        ctx.beginPath();
        ctx.arc(hx, hy, 9, 0, Math.PI * 2);
        ctx.fillStyle = '#FFFFFF';
        ctx.fill();
        ctx.strokeStyle = '#00E89B';
        ctx.lineWidth = 2.5;
        ctx.stroke();
      }
    };
    draw();

    let dragging = null;
    canvas.addEventListener('pointerdown', (e) => {
      const rect = canvas.getBoundingClientRect();
      const x = ((e.clientX - rect.left) / rect.width) * canvas.width;
      const y = ((e.clientY - rect.top) / rect.height) * canvas.height;
      const p1 = toPx(bezier[0], bezier[1]);
      const p2 = toPx(bezier[2], bezier[3]);
      const d1 = Math.hypot(x - p1[0], y - p1[1]);
      const d2 = Math.hypot(x - p2[0], y - p2[1]);
      dragging = d1 <= d2 ? 1 : 2;
      canvas.setPointerCapture(e.pointerId);
    });
    canvas.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      const rect = canvas.getBoundingClientRect();
      const x = ((e.clientX - rect.left) / rect.width) * canvas.width;
      const y = ((e.clientY - rect.top) / rect.height) * canvas.height;
      const [nx, ny] = fromPx(x, y);
      if (dragging === 1) { bezier[0] = nx; bezier[1] = ny; }
      else { bezier[2] = nx; bezier[3] = ny; }
      draw();
    });
    canvas.addEventListener('pointerup', () => { dragging = null; });

    modalRoot.querySelectorAll('[data-ez-preset]').forEach((b) => {
      b.onclick = () => {
        bezier = [...EASING_PRESETS[b.dataset.ezPreset]];
        draw();
      };
    });
    modalRoot.querySelector('#ez-close').onclick = () => modalRoot.classList.add('hidden');
    modalRoot.querySelector('#ez-apply').onclick = () => {
      modalRoot.classList.add('hidden');
      this.cb.onMutateLayer(layer.id, (l) => {
        if (l.keyframes?.[channel]?.[segIdx]) {
          l.keyframes[channel][segIdx].easing = [...bezier];
        }
      });
    };
  }

  openSpeedCurveModal(layer, savedSpeedPresets) {
    let points = (layer.speedCurve || SPEED_PRESETS[4].points).map((p) => ({ ...p }));
    const savedMatch = savedSpeedPresets.find((p) => p.id === layer.speedCurveId) || null;

    const modalRoot = document.getElementById('modal-root');
    modalRoot.classList.remove('hidden');
    modalRoot.innerHTML = `
      <div class="modal-card">
        <div class="modal-header">
          <div class="modal-title">Custom Speed Curve</div>
          <button class="btn btn-icon btn-sm" id="sc-close">${iconSvg('close', 16)}</button>
        </div>
        <div style="font-size:12px; color:var(--ink-dim);">Drag nodes to shape speed (0.2x–4x). Tap empty space to add a node.</div>
        <canvas class="graph-canvas" id="sc-canvas" width="420" height="200"></canvas>
        <div style="display:flex; gap:8px; flex-wrap:wrap;">
          <input class="input-dark" id="sc-name" placeholder="Preset name" value="${savedMatch ? escapeHtml(savedMatch.name) : ''}" style="flex:1;" />
          <button class="btn btn-sm" id="sc-save-preset">Save Preset</button>
          ${savedMatch ? `<button class="btn btn-sm btn-danger" id="sc-del-preset">Delete</button>` : ''}
        </div>
        <div style="display:flex; gap:8px;">
          <button class="btn" id="sc-reset" style="flex:1;">Reset 1x</button>
          <button class="btn btn-primary" id="sc-apply" style="flex:2;">Apply Curve</button>
        </div>
      </div>
    `;

    const canvas = modalRoot.querySelector('#sc-canvas');
    const ctx = canvas.getContext('2d');
    const pad = 24;
    const gw = canvas.width - pad * 2;
    const gh = canvas.height - pad * 2;
    const minS = 0.15;
    const maxS = 4.0;
    const toPx = (t, spd) => [pad + t * gw, pad + (1 - (spd - minS) / (maxS - minS)) * gh];
    const fromPx = (px, py) => ({
      t: clamp((px - pad) / gw, 0, 1),
      speed: clamp(minS + (1 - (py - pad) / gh) * (maxS - minS), 0.15, 4.0),
    });

    const draw = () => {
      ctx.clearRect(0, 0, canvas.width, canvas.height);
      const y1x = toPx(0, 1)[1];
      ctx.strokeStyle = 'rgba(255,255,255,0.18)';
      ctx.setLineDash([4, 4]);
      ctx.beginPath(); ctx.moveTo(pad, y1x); ctx.lineTo(pad + gw, y1x); ctx.stroke();
      ctx.setLineDash([]);

      ctx.beginPath();
      for (let i = 0; i <= 64; i++) {
        const t = i / 64;
        const spd = sampleSpeedCurve(points, t);
        const [x, y] = toPx(t, spd);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = '#00E89B';
      ctx.lineWidth = 3;
      ctx.stroke();

      for (const pt of points) {
        const [x, y] = toPx(pt.t, pt.speed);
        ctx.beginPath();
        ctx.arc(x, y, 8, 0, Math.PI * 2);
        ctx.fillStyle = '#FFFFFF';
        ctx.fill();
        ctx.strokeStyle = '#00E89B';
        ctx.lineWidth = 2.5;
        ctx.stroke();
      }
    };
    draw();

    let dragIdx = -1;
    canvas.addEventListener('pointerdown', (e) => {
      const rect = canvas.getBoundingClientRect();
      const x = ((e.clientX - rect.left) / rect.width) * canvas.width;
      const y = ((e.clientY - rect.top) / rect.height) * canvas.height;
      dragIdx = points.findIndex((p) => {
        const [px, py] = toPx(p.t, p.speed);
        return Math.hypot(x - px, y - py) < 18;
      });
      if (dragIdx === -1 && points.length < 10) {
        const np = fromPx(x, y);
        points.push(np);
        points.sort((a, b) => a.t - b.t);
        dragIdx = points.indexOf(np);
      }
      canvas.setPointerCapture(e.pointerId);
      draw();
    });
    canvas.addEventListener('pointermove', (e) => {
      if (dragIdx < 0) return;
      const rect = canvas.getBoundingClientRect();
      const x = ((e.clientX - rect.left) / rect.width) * canvas.width;
      const y = ((e.clientY - rect.top) / rect.height) * canvas.height;
      const np = fromPx(x, y);
      if (dragIdx === 0) np.t = 0;
      else if (dragIdx === points.length - 1) np.t = 1;
      else np.t = clamp(np.t, points[dragIdx - 1].t + 0.03, points[dragIdx + 1].t - 0.03);
      points[dragIdx] = np;
      draw();
    });
    canvas.addEventListener('pointerup', () => { dragIdx = -1; });

    modalRoot.querySelector('#sc-close').onclick = () => modalRoot.classList.add('hidden');
    modalRoot.querySelector('#sc-reset').onclick = () => {
      points = [{ t: 0, speed: 1 }, { t: 1, speed: 1 }];
      draw();
    };
    modalRoot.querySelector('#sc-save-preset').onclick = async () => {
      const name = modalRoot.querySelector('#sc-name').value.trim() || 'My Speed Curve';
      const saved = await this.cb.onSaveSpeedPreset({ id: savedMatch?.id, name, points });
      modalRoot.classList.add('hidden');
      this.cb.onMutateLayer(layer.id, (l) => {
        l.speedCurveId = saved.id;
        l.speedCurve = points;
      });
    };
    const delPresetBtn = modalRoot.querySelector('#sc-del-preset');
    if (delPresetBtn) {
      delPresetBtn.onclick = async () => {
        if (savedMatch) await this.cb.onDeleteSpeedPreset(savedMatch.id);
        modalRoot.classList.add('hidden');
      };
    }
    modalRoot.querySelector('#sc-apply').onclick = () => {
      modalRoot.classList.add('hidden');
      this.cb.onMutateLayer(layer.id, (l) => {
        l.speedCurveId = 'custom';
        l.speedCurve = points;
      });
    };
  }
}
