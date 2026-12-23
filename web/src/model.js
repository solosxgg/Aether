import { EASING_PRESETS } from './math.js';

export const ASPECT_PRESETS = [
  { id: '9:16', label: '9:16', desc: 'Reels / Shorts', w720: 720, h720: 1280, w1080: 1080, h1080: 1920 },
  { id: '16:9', label: '16:9', desc: 'Widescreen', w720: 1280, h720: 720, w1080: 1920, h1080: 1080 },
  { id: '1:1', label: '1:1', desc: 'Square', w720: 720, h720: 720, w1080: 1080, h1080: 1080 },
  { id: '4:5', label: '4:5', desc: 'Portrait Feed', w720: 720, h720: 900, w1080: 1080, h1080: 1350 },
];

export const TIME_INTERP_MODES = [
  { id: 'off', label: 'Off' },
  { id: 'frameMix', label: 'Frame Mix' },
  { id: 'opticalFlow', label: 'Optical Flow' },
];

export const FLOW_QUALITY_LEVELS = [
  { id: 'low', label: 'Low' },
  { id: 'medium', label: 'Medium' },
  { id: 'high', label: 'High' },
];

export const FLOW_BLUR_LEVELS = [
  { id: 'off', label: 'Off' },
  { id: 'low', label: 'Low' },
  { id: 'medium', label: 'Medium' },
  { id: 'high', label: 'High' },
];

export const BLEND_MODES = [
  { id: 'source-over', label: 'Normal' },
  { id: 'screen', label: 'Screen' },
  { id: 'multiply', label: 'Multiply' },
  { id: 'overlay', label: 'Overlay' },
  { id: 'lighter', label: 'Add' },
];

export const EFFECT_DEFS = [
  { id: 'exposure', label: 'Exposure', min: -1, max: 1, step: 0.02, def: 0, fmt: (v) => (v >= 0 ? '+' : '') + v.toFixed(2) },
  { id: 'contrast', label: 'Contrast', min: -1, max: 1, step: 0.02, def: 0, fmt: (v) => Math.round(v * 100) + '%' },
  { id: 'saturation', label: 'Saturation', min: -1, max: 1, step: 0.02, def: 0, fmt: (v) => Math.round(v * 100) + '%' },
  { id: 'hue', label: 'Hue Shift', min: -180, max: 180, step: 1, def: 0, fmt: (v) => Math.round(v) + '°' },
  { id: 'blur', label: 'Gaussian Blur', min: 0, max: 30, step: 0.5, def: 0, fmt: (v) => v.toFixed(1) + 'px' },
  { id: 'glow', label: 'Glow / Bloom', min: 0, max: 1, step: 0.02, def: 0, fmt: (v) => Math.round(v * 100) + '%' },
  { id: 'rgbSplit', label: 'RGB Split', min: 0, max: 24, step: 0.5, def: 0, fmt: (v) => v.toFixed(1) + 'px' },
  { id: 'vignette', label: 'Vignette', min: 0, max: 1, step: 0.02, def: 0, fmt: (v) => Math.round(v * 100) + '%' },
];

export function uid(prefix = 'id') {
  return `${prefix}_${Date.now().toString(36)}_${Math.random().toString(36).slice(2, 7)}`;
}

export function createDefaultEffects() {
  return {
    exposure: 0,
    contrast: 0,
    saturation: 0,
    hue: 0,
    blur: 0,
    vignette: 0,
    glow: 0,
    rgbSplit: 0,
  };
}

export function createProject({
  name = 'Untitled Edit',
  aspect = '9:16',
  quality = '1080p',
  fps = 30,
  durationMs = 8000,
  bgColor = '#0E0F12',
} = {}) {
  const preset = ASPECT_PRESETS.find((a) => a.id === aspect) || ASPECT_PRESETS[0];
  const width = quality === '720p' ? preset.w720 : preset.w1080;
  const height = quality === '720p' ? preset.h720 : preset.h1080;
  return {
    version: 1,
    id: uid('proj'),
    name,
    width,
    height,
    fps,
    durationMs,
    bgColor,
    updatedAt: Date.now(),
    thumbnailDataUrl: null,
    layers: [],
  };
}

export function createLayer(type, opts = {}) {
  const base = {
    id: uid('layer'),
    type, // 'video' | 'image' | 'text' | 'shape' | 'audio'
    name: opts.name || type.charAt(0).toUpperCase() + type.slice(1),
    mediaId: opts.mediaId || null,
    startMs: opts.startMs ?? 0,
    endMs: opts.endMs ?? 4000,
    mediaOffsetMs: opts.mediaOffsetMs ?? 0,
    mediaDurationMs: opts.mediaDurationMs ?? (opts.endMs ?? 4000),
    width: opts.width ?? 540,
    height: opts.height ?? 540,
    muted: opts.muted ?? false,
    visible: opts.visible ?? true,
    locked: opts.locked ?? false,
    blendMode: opts.blendMode || 'source-over',
    is3d: Boolean(opts.is3d),
    scaleLinked: opts.scaleLinked ?? true,
    speed: opts.speed ?? 1,
    speedCurveId: opts.speedCurveId || 'none',
    speedCurve: opts.speedCurve || null,
    sourceFps: opts.sourceFps ?? 30,
    timeInterp: opts.timeInterp || 'off',
    flowQuality: opts.flowQuality || 'medium',
    flowMotionBlur: opts.flowMotionBlur || 'off',
    missingMediaName: opts.missingMediaName || null,
    enabledEffects: opts.enabledEffects || [],
    transform: {
      posX: 0,
      posY: 0,
      posZ: 0,
      scaleX: 1,
      scaleY: 1,
      rotation: 0,
      rotX: 0,
      rotY: 0,
      opacity: 1,
      ...(opts.transform || {}),
    },
    effects: {
      ...createDefaultEffects(),
      ...(opts.effects || {}),
    },
    keyframes: opts.keyframes || {},
  };

  if (type === 'text') {
    base.text = {
      content: 'Aether Studio',
      fontFamily: '-apple-system, BlinkMacSystemFont, "SF Pro Display", "Segoe UI", sans-serif',
      fontSize: 76,
      fontWeight: '700',
      color: '#FFFFFF',
      strokeColor: '#000000',
      strokeWidth: 0,
      shadowBlur: 12,
      shadowColor: 'rgba(0,0,0,0.55)',
      align: 'center',
      ...(opts.text || {}),
    };
    base.width = opts.width ?? 820;
    base.height = opts.height ?? 200;
  } else if (type === 'shape') {
    base.shape = {
      kind: 'roundedRect', // 'rect' | 'circle' | 'roundedRect'
      fill: '#00E89B',
      strokeColor: '#FFFFFF',
      strokeWidth: 0,
      cornerRadius: 36,
      ...(opts.shape || {}),
    };
    base.width = opts.width ?? 360;
    base.height = opts.height ?? 360;
  } else if (type === 'audio') {
    base.audio = {
      volume: 1,
      fadeInMs: 0,
      fadeOutMs: 0,
      ...(opts.audio || {}),
    };
  }

  return base;
}

export function cloneProject(project) {
  return JSON.parse(JSON.stringify(project));
}

export function recalculateProjectDuration(project) {
  if (!project.layers || project.layers.length === 0) {
    return project.durationMs || 5000;
  }
  let maxEnd = 1000;
  for (const l of project.layers) {
    if (l.endMs > maxEnd) maxEnd = l.endMs;
  }
  return Math.max(1000, Math.round(maxEnd));
}

export function upsertKeyframe(layer, channel, localTimeMs, value, easing = EASING_PRESETS.easeInOut) {
  const t = Math.max(0, Math.round(localTimeMs));
  if (!layer.keyframes) layer.keyframes = {};
  const list = layer.keyframes[channel] ? [...layer.keyframes[channel]] : [];
  const idx = list.findIndex((k) => Math.abs(k.timeMs - t) <= 25);
  if (idx >= 0) {
    list[idx] = { ...list[idx], value, easing: list[idx].easing || [...easing] };
  } else {
    list.push({ id: uid('kf'), timeMs: t, value, easing: [...easing] });
    list.sort((a, b) => a.timeMs - b.timeMs);
  }
  layer.keyframes[channel] = list;
}

export function removeKeyframeNear(layer, channel, localTimeMs) {
  if (!layer.keyframes || !layer.keyframes[channel]) return false;
  const t = Math.max(0, Math.round(localTimeMs));
  const before = layer.keyframes[channel].length;
  layer.keyframes[channel] = layer.keyframes[channel].filter((k) => Math.abs(k.timeMs - t) > 25);
  if (layer.keyframes[channel].length === 0) delete layer.keyframes[channel];
  return (layer.keyframes[channel]?.length ?? 0) !== before;
}

export function findKeyframeNear(layer, channel, localTimeMs) {
  const list = layer.keyframes?.[channel];
  if (!list) return null;
  return list.find((k) => Math.abs(k.timeMs - localTimeMs) <= 25) || null;
}

export class HistoryManager {
  constructor(maxStates = 60) {
    this.maxStates = maxStates;
    this.undoStack = [];
    this.redoStack = [];
  }

  reset() {
    this.undoStack = [];
    this.redoStack = [];
  }

  push(snapshot) {
    this.undoStack.push(cloneProject(snapshot));
    if (this.undoStack.length > this.maxStates) {
      this.undoStack.shift();
    }
    this.redoStack = [];
  }

  canUndo() {
    return this.undoStack.length > 0;
  }

  canRedo() {
    return this.redoStack.length > 0;
  }

  undo(current) {
    if (!this.canUndo()) return null;
    this.redoStack.push(cloneProject(current));
    return this.undoStack.pop();
  }

  redo(current) {
    if (!this.canRedo()) return null;
    this.undoStack.push(cloneProject(current));
    return this.redoStack.pop();
  }
}

export function exportProjectBackupJSON(project) {
  return JSON.stringify({
    format: 'aether-web-project',
    version: 1,
    exportedAt: new Date().toISOString(),
    project,
  }, null, 2);
}

export function parseProjectBackupJSON(text) {
  const parsed = JSON.parse(text);
  const proj = parsed?.format === 'aether-web-project' ? parsed.project : parsed;
  if (!proj || typeof proj !== 'object' || !Array.isArray(proj.layers)) {
    throw new Error('Invalid .aetherweb.json project file');
  }
  return {
    ...createProject({ name: proj.name || 'Imported Project' }),
    ...proj,
    id: uid('proj'),
    updatedAt: Date.now(),
  };
}
