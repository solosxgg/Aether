// Pure deterministic math engine for Aether Web Studio:
// - Cubic-bezier easing solver & keyframe track evaluator
// - C1-smooth, strictly monotonic speed curve integrator
// - 3D perspective projection, 4x4 matrices, and back-to-front depth sorting

export const EASING_PRESETS = {
  linear: [0, 0, 1, 1],
  easeIn: [0.42, 0, 1, 1],
  easeOut: [0, 0, 0.58, 1],
  easeInOut: [0.42, 0, 0.58, 1],
  snap: [0.16, 1, 0.3, 1],
};

export const SPEED_PRESETS = [
  {
    id: 'none',
    name: 'None',
    points: [
      { t: 0, speed: 1.0 },
      { t: 1, speed: 1.0 },
    ],
  },
  {
    id: 'montage',
    name: 'Montage',
    points: [
      { t: 0, speed: 2.2 },
      { t: 0.28, speed: 0.55 },
      { t: 0.72, speed: 0.55 },
      { t: 1, speed: 2.1 },
    ],
  },
  {
    id: 'hero',
    name: 'Hero',
    points: [
      { t: 0, speed: 1.35 },
      { t: 0.35, speed: 0.35 },
      { t: 0.65, speed: 0.35 },
      { t: 1, speed: 1.35 },
    ],
  },
  {
    id: 'bullet',
    name: 'Bullet',
    points: [
      { t: 0, speed: 2.6 },
      { t: 0.32, speed: 0.22 },
      { t: 0.68, speed: 0.22 },
      { t: 1, speed: 2.8 },
    ],
  },
  {
    id: 'custom',
    name: 'Custom',
    points: [
      { t: 0, speed: 1.0 },
      { t: 0.5, speed: 1.75 },
      { t: 1, speed: 1.0 },
    ],
  },
];

export function clamp(v, min, max) {
  return v < min ? min : v > max ? max : v;
}

export function lerp(a, b, t) {
  return a + (b - a) * t;
}

export function degToRad(deg) {
  return (deg * Math.PI) / 180;
}

export function radToDeg(rad) {
  return (rad * 180) / Math.PI;
}

function cubicComponent(u, p1, p2) {
  const inv = 1 - u;
  return 3 * inv * inv * u * p1 + 3 * inv * u * u * p2 + u * u * u;
}

function cubicDerivative(u, p1, p2) {
  const inv = 1 - u;
  return 3 * inv * inv * p1 + 6 * inv * u * (p2 - p1) + 3 * u * u * (1 - p2);
}

/**
 * Exact cubic-bezier easing solver for B(t) given control points [x1, y1, x2, y2].
 * x1, x2 are clamped to [0, 1] so X(u) is monotonic; y1, y2 may overshoot.
 */
export function solveCubicBezier(x1, y1, x2, y2, x) {
  if (x <= 0) return 0;
  if (x >= 1) return 1;
  const cx1 = clamp(x1, 0, 1);
  const cx2 = clamp(x2, 0, 1);
  if (cx1 === y1 && cx2 === y2) return x;

  let u = x;
  for (let i = 0; i < 8; i++) {
    const err = cubicComponent(u, cx1, cx2) - x;
    if (Math.abs(err) < 1e-6) return cubicComponent(u, y1, y2);
    const d = cubicDerivative(u, cx1, cx2);
    if (Math.abs(d) < 1e-6) break;
    u = clamp(u - err / d, 0, 1);
  }

  let lo = 0;
  let hi = 1;
  u = x;
  for (let i = 0; i < 20; i++) {
    const val = cubicComponent(u, cx1, cx2);
    if (Math.abs(val - x) < 1e-6) break;
    if (val < x) lo = u;
    else hi = u;
    u = 0.5 * (lo + hi);
  }
  return cubicComponent(u, y1, y2);
}

/**
 * Evaluates a sorted keyframe array [{ timeMs, value, easing }] at timeMs.
 */
export function evaluateChannel(keyframes, timeMs, defaultValue) {
  if (!keyframes || keyframes.length === 0) return defaultValue;
  if (keyframes.length === 1 || timeMs <= keyframes[0].timeMs) {
    return keyframes[0].value;
  }
  const last = keyframes.length - 1;
  if (timeMs >= keyframes[last].timeMs) {
    return keyframes[last].value;
  }

  let lo = 0;
  let hi = last;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (keyframes[mid].timeMs <= timeMs) lo = mid;
    else hi = mid;
  }

  const k0 = keyframes[lo];
  const k1 = keyframes[lo + 1];
  const span = k1.timeMs - k0.timeMs;
  if (span <= 1e-6) return k1.value;
  const rawT = clamp((timeMs - k0.timeMs) / span, 0, 1);
  const e = k0.easing || EASING_PRESETS.linear;
  const eased = solveCubicBezier(e[0], e[1], e[2], e[3], rawT);
  return lerp(k0.value, k1.value, eased);
}

export function evaluateLayerState(layer, timeMs) {
  const localTime = timeMs - layer.startMs;
  const tr = layer.transform || {};
  const kf = layer.keyframes || {};
  const fx = layer.effects || {};

  const get = (channel, fallback) =>
    kf[channel] && kf[channel].length > 0
      ? evaluateChannel(kf[channel], localTime, fallback)
      : fallback;

  return {
    posX: get('posX', tr.posX ?? 0),
    posY: get('posY', tr.posY ?? 0),
    posZ: get('posZ', tr.posZ ?? 0),
    scaleX: get('scaleX', tr.scaleX ?? 1),
    scaleY: get('scaleY', tr.scaleY ?? 1),
    rotation: get('rotation', tr.rotation ?? 0),
    rotX: get('rotX', tr.rotX ?? 0),
    rotY: get('rotY', tr.rotY ?? 0),
    opacity: clamp(get('opacity', tr.opacity ?? 1), 0, 1),
    effects: {
      exposure: get('fx_exposure', fx.exposure ?? 0),
      contrast: get('fx_contrast', fx.contrast ?? 0),
      saturation: get('fx_saturation', fx.saturation ?? 0),
      hue: get('fx_hue', fx.hue ?? 0),
      blur: Math.max(0, get('fx_blur', fx.blur ?? 0)),
      vignette: clamp(get('fx_vignette', fx.vignette ?? 0), 0, 1),
      glow: clamp(get('fx_glow', fx.glow ?? 0), 0, 1),
      rgbSplit: Math.max(0, get('fx_rgbSplit', fx.rgbSplit ?? 0)),
    },
  };
}

export function normalizeSpeedPoints(points) {
  if (!Array.isArray(points) || points.length === 0) {
    return [
      { t: 0, speed: 1 },
      { t: 1, speed: 1 },
    ];
  }
  const sorted = points
    .map((p) => ({
      t: clamp(Number(p.t) || 0, 0, 1),
      speed: clamp(Number(p.speed) || 1, 0.05, 8.0),
    }))
    .sort((a, b) => a.t - b.t);

  if (sorted[0].t > 0) sorted.unshift({ t: 0, speed: sorted[0].speed });
  if (sorted[sorted.length - 1].t < 1) {
    sorted.push({ t: 1, speed: sorted[sorted.length - 1].speed });
  }
  return sorted;
}

/**
 * Evaluates C1-smooth speed multiplier at normalized t in [0, 1].
 */
export function sampleSpeedCurve(points, normT) {
  const pts = normalizeSpeedPoints(points);
  const t = clamp(normT, 0, 1);
  for (let i = 0; i < pts.length - 1; i++) {
    const a = pts[i];
    const b = pts[i + 1];
    if (t <= b.t || i === pts.length - 2) {
      const dt = b.t - a.t;
      if (dt <= 1e-6) return b.speed;
      const u = clamp((t - a.t) / dt, 0, 1);
      const s = u * u * (3 - 2 * u);
      return lerp(a.speed, b.speed, s);
    }
  }
  return pts[pts.length - 1].speed;
}

/**
 * Integrates speed curve analytically from 0 to localTimeMs.
 * Uses C1 smoothstep segments so speed >= 0.05 guarantees strictly monotonic output.
 */
export function integrateSpeedCurve(points, baseSpeed, localTimeMs, layerDurationMs) {
  const speedMul = clamp(Number(baseSpeed) || 1, 0.05, 8.0);
  if (localTimeMs <= 0) return 0;
  const dur = Math.max(1, layerDurationMs);
  const pts = normalizeSpeedPoints(points);

  const normLimit = clamp(localTimeMs / dur, 0, 1);
  let integral = 0;

  for (let i = 0; i < pts.length - 1; i++) {
    const a = pts[i];
    const b = pts[i + 1];
    const dt = b.t - a.t;
    if (dt <= 1e-7) continue;

    if (normLimit <= a.t) break;
    const endT = Math.min(normLimit, b.t);
    const x = clamp((endT - a.t) / dt, 0, 1);
    const segArea = a.speed * x + (b.speed - a.speed) * (x * x * x - 0.5 * x * x * x * x);
    integral += dt * segArea;

    if (normLimit <= b.t) break;
  }

  let resultMs = integral * dur * speedMul;
  if (localTimeMs > dur) {
    const tailSpeed = pts[pts.length - 1].speed * speedMul;
    resultMs += (localTimeMs - dur) * tailSpeed;
  }
  return resultMs;
}

export function getSourceTimeMs(layer, projectTimeMs) {
  const localMs = Math.max(0, projectTimeMs - layer.startMs);
  const durationMs = Math.max(1, layer.endMs - layer.startMs);
  const offsetMs = layer.mediaOffsetMs || 0;
  const speed = layer.speed ?? 1;
  const points = layer.speedCurve && layer.speedCurve.length >= 2 ? layer.speedCurve : null;
  if (!points) {
    return offsetMs + localMs * clamp(speed, 0.05, 8.0);
  }
  return offsetMs + integrateSpeedCurve(points, speed, localMs, durationMs);
}

// ============================================================================
// Time Interpolation & Optical Flow Motion Blur Math
// ============================================================================

export const FLOW_MAX_DISP_PX = 32;
export const FLOW_MAX_BLUR_SPAN_PX = 48;

export const FLOW_QUALITY_DIVISORS = {
  low: 8,
  medium: 4,
  high: 2,
};

export const FLOW_BLUR_CONFIG = {
  off: { shutter: 0, taps: 1 },
  low: { shutter: 0.25, taps: 7 },
  medium: { shutter: 0.50, taps: 11 },
  high: { shutter: 0.90, taps: 15 },
};

/**
 * Computes bracketing source frame timestamps (tPrevMs, tNextMs), blend alpha in [0, 1],
 * and whether dual-frame interpolation/flow is needed vs the zero-overhead single-frame fast path.
 */
export function computeBracketingFrames(layer, projectTimeMs, defaultSourceFps = 30) {
  const sourceTimeMs = getSourceTimeMs(layer, projectTimeMs);
  const sourceFps = clamp(Number(layer.sourceFps) || Number(defaultSourceFps) || 30, 1, 240);
  const frameStepMs = 1000 / sourceFps;
  const frameIdx = Math.max(0, Math.floor(sourceTimeMs / frameStepMs));
  const tPrevMs = frameIdx * frameStepMs;
  const tNextMs = (frameIdx + 1) * frameStepMs;
  const alpha = clamp((sourceTimeMs - tPrevMs) / frameStepMs, 0, 1);

  const baseSpeed = clamp(Number(layer.speed) || 1, 0.05, 8.0);
  let effectiveSpeed = baseSpeed;
  if (layer.speedCurve && layer.speedCurve.length >= 2) {
    const dur = Math.max(1, layer.endMs - layer.startMs);
    const normT = clamp((projectTimeMs - layer.startMs) / dur, 0, 1);
    effectiveSpeed = baseSpeed * sampleSpeedCurve(layer.speedCurve, normT);
  }

  const mode = layer.timeInterp || 'off';
  const blur = layer.flowMotionBlur || 'off';
  const isUnitSingle =
    Math.abs(effectiveSpeed - 1) < 1e-3 &&
    Math.min(alpha, 1 - alpha) < 0.02 &&
    !(mode === 'opticalFlow' && blur !== 'off');

  return {
    sourceTimeMs,
    sourceFps,
    frameStepMs,
    tPrevMs,
    tNextMs,
    alpha,
    effectiveSpeed,
    needsDualFrame: mode !== 'off' && !isUnitSingle,
  };
}

/**
 * Encodes 2D motion vector (vx, vy) in pixels into RGBA8 [0..255] bytes.
 * Matches GLSL: 0.5 + clamp(v / (2.0 * maxDisp), -0.5, 0.5)
 */
export function encodeFlowRGBA8(vx, vy, maxDisp = FLOW_MAX_DISP_PX) {
  const denom = 2 * Math.max(1e-4, maxDisp);
  const rx = 0.5 + clamp(vx / denom, -0.5, 0.5);
  const ry = 0.5 + clamp(vy / denom, -0.5, 0.5);
  return [
    Math.round(clamp(rx, 0, 1) * 255),
    Math.round(clamp(ry, 0, 1) * 255),
  ];
}

/**
 * Decodes RGBA8 [0..255] flow bytes back into pixel displacement (vx, vy).
 */
export function decodeFlowRGBA8(rByte, gByte, maxDisp = FLOW_MAX_DISP_PX) {
  const scale = 2 * Math.max(1e-4, maxDisp);
  return {
    vx: (clamp(rByte, 0, 255) / 255 - 0.5) * scale,
    vy: (clamp(gByte, 0, 255) / 255 - 0.5) * scale,
  };
}

/**
 * Computes symmetric Gaussian-weighted directional motion blur taps for a flow vector.
 */
export function computeFlowBlurTaps(vx, vy, blurLevel = 'off', maxSpanPx = FLOW_MAX_BLUR_SPAN_PX) {
  const cfg = FLOW_BLUR_CONFIG[blurLevel] || FLOW_BLUR_CONFIG.off;
  if (!cfg || cfg.shutter <= 0 || cfg.taps <= 1) {
    return {
      active: false,
      shutter: 0,
      tapCount: 1,
      spanPx: 0,
      taps: [{ offsetX: 0, offsetY: 0, weight: 1 }],
    };
  }
  const rawX = (Number.isFinite(vx) ? vx : 0) * cfg.shutter;
  const rawY = (Number.isFinite(vy) ? vy : 0) * cfg.shutter;
  const rawLen = Math.hypot(rawX, rawY);
  if (rawLen < 0.5) {
    return {
      active: false,
      shutter: cfg.shutter,
      tapCount: cfg.taps,
      spanPx: rawLen,
      taps: [{ offsetX: 0, offsetY: 0, weight: 1 }],
    };
  }
  const clampScale = rawLen > maxSpanPx ? maxSpanPx / rawLen : 1;
  const spanX = rawX * clampScale;
  const spanY = rawY * clampScale;
  const spanPx = Math.hypot(spanX, spanY);

  const sigma = 0.28;
  const taps = [];
  let weightSum = 0;
  for (let i = 0; i < cfg.taps; i++) {
    const t = i / (cfg.taps - 1) - 0.5;
    const w = Math.exp(-0.5 * (t / sigma) * (t / sigma));
    weightSum += w;
    taps.push({ offsetX: t * spanX, offsetY: t * spanY, weight: w });
  }
  for (const tap of taps) tap.weight /= weightSum;

  return {
    active: true,
    shutter: cfg.shutter,
    tapCount: cfg.taps,
    spanPx,
    taps,
  };
}

// ============================================================================
// 3D Perspective Projection & Depth Sorting
// ============================================================================

export const DEFAULT_FOV_DEG = 55;

export function getFocalLength(width, height, fovDeg = DEFAULT_FOV_DEG) {
  const ref = Math.max(1, height);
  return (ref * 0.5) / Math.tan(degToRad(fovDeg * 0.5));
}

/**
 * Projects a local point (lx, ly, lz) relative to layer center into canvas pixels.
 * At is3d=false or (posZ=0, rotX=0, rotY=0), output matches 2D affine transforms 1:1.
 */
export function projectPoint3D(lx, ly, lz, state, width, height, is3d = true, fovDeg = DEFAULT_FOV_DEG) {
  const cx = width * 0.5;
  const cy = height * 0.5;

  let x = lx * state.scaleX;
  let y = ly * state.scaleY;
  let z = lz;

  const rz = degToRad(state.rotation);
  const cosZ = Math.cos(rz);
  const sinZ = Math.sin(rz);

  if (!is3d) {
    const rx2 = x * cosZ - y * sinZ;
    const ry2 = x * sinZ + y * cosZ;
    return {
      x: cx + state.posX + rx2,
      y: cy + state.posY + ry2,
      z: 0,
      w: 1,
    };
  }

  // Rotate around Z, then Y, then X (intrinsic studio rotation order)
  let x1 = x * cosZ - y * sinZ;
  let y1 = x * sinZ + y * cosZ;
  let z1 = z;

  const ry = degToRad(state.rotY);
  const cosY = Math.cos(ry);
  const sinY = Math.sin(ry);
  const x2 = x1 * cosY + z1 * sinY;
  const y2 = y1;
  const z2 = -x1 * sinY + z1 * cosY;

  const rx = degToRad(state.rotX);
  const cosX = Math.cos(rx);
  const sinX = Math.sin(rx);
  const x3 = x2;
  const y3 = y2 * cosX - z2 * sinX;
  const z3 = y2 * sinX + z2 * cosX;

  const wx = state.posX + x3;
  const wy = state.posY + y3;
  const wz = state.posZ + z3;

  const f = getFocalLength(width, height, fovDeg);
  const maxNear = f * 0.88;
  const clampedZ = Math.min(wz, maxNear);
  const w = 1 - clampedZ / f;
  const invW = 1 / Math.max(0.12, w);

  return {
    x: cx + wx * invW,
    y: cy + wy * invW,
    z: wz,
    w,
  };
}

/**
 * Computes the 4 projected corners (TL, TR, BR, BL) of a layer in canvas space.
 */
export function computeLayerQuad(baseW, baseH, state, canvasW, canvasH, is3d = false) {
  const hw = baseW * 0.5;
  const hh = baseH * 0.5;
  return [
    projectPoint3D(-hw, -hh, 0, state, canvasW, canvasH, is3d),
    projectPoint3D(hw, -hh, 0, state, canvasW, canvasH, is3d),
    projectPoint3D(hw, hh, 0, state, canvasW, canvasH, is3d),
    projectPoint3D(-hw, hh, 0, state, canvasW, canvasH, is3d),
  ];
}

/**
 * Builds a column-major 4x4 MVP matrix for WebGL2 mapping local layer coords
 * (centered at 0,0) directly to OpenGL clip space [-1, 1] with Y-up.
 */
export function buildLayerMVPMatrix(state, canvasW, canvasH, is3d, fovDeg = DEFAULT_FOV_DEG) {
  const f = getFocalLength(canvasW, canvasH, fovDeg);
  const sx = state.scaleX;
  const sy = state.scaleY;

  const rz = degToRad(state.rotation);
  const cz = Math.cos(rz);
  const sz = Math.sin(rz);

  let m00 = cz * sx;
  let m10 = sz * sx;
  let m20 = 0;

  let m01 = -sz * sy;
  let m11 = cz * sy;
  let m21 = 0;

  let m02 = 0;
  let m12 = 0;
  let m22 = 1;

  if (is3d) {
    const ry = degToRad(state.rotY);
    const cy = Math.cos(ry);
    const syR = Math.sin(ry);

    const rx = degToRad(state.rotX);
    const cx = Math.cos(rx);
    const sxR = Math.sin(rx);

    // Column 0 after Y then X
    const x0 = m00 * cy + m20 * syR;
    const z0a = -m00 * syR + m20 * cy;
    const y0 = m10 * cx - z0a * sxR;
    const z0 = m10 * sxR + z0a * cx;
    m00 = x0;
    m10 = y0;
    m20 = z0;

    // Column 1 after Y then X
    const x1 = m01 * cy + m21 * syR;
    const z1a = -m01 * syR + m21 * cy;
    const y1 = m11 * cx - z1a * sxR;
    const z1 = m11 * sxR + z1a * cx;
    m01 = x1;
    m11 = y1;
    m21 = z1;
  }

  const tx = state.posX;
  const ty = state.posY;
  const tz = is3d ? Math.min(state.posZ, f * 0.88) : 0;

  const halfW = canvasW * 0.5;
  const halfH = canvasH * 0.5;

  // Clip space: x_clip = x_world / halfW, y_clip = -y_world / halfH, w_clip = 1 - z_world / f
  const invHalfW = 1 / halfW;
  const invHalfH = -1 / halfH;
  const invNegF = is3d ? -1 / f : 0;

  // Column-major 4x4 float array
  return new Float32Array([
    m00 * invHalfW, m10 * invHalfH, 0, m20 * invNegF,
    m01 * invHalfW, m11 * invHalfH, 0, m21 * invNegF,
    0,              0,              1, 0,
    tx * invHalfW,  ty * invHalfH,  0, 1 + tz * invNegF,
  ]);
}

/**
 * Depth-sorts contiguous runs of is3d layers back-to-front (smaller posZ first).
 * Non-3D layers act as planar boundaries preserving layer stack order.
 */
export function sortLayersForRender(layers, timeMs) {
  const out = [];
  let i = 0;
  while (i < layers.length) {
    if (!layers[i].is3d) {
      out.push({ layer: layers[i], state: evaluateLayerState(layers[i], timeMs) });
      i++;
      continue;
    }
    const run = [];
    while (i < layers.length && layers[i].is3d) {
      const state = evaluateLayerState(layers[i], timeMs);
      run.push({ layer: layers[i], state, order: i });
      i++;
    }
    run.sort((a, b) => a.state.posZ - b.state.posZ || a.order - b.order);
    for (const item of run) {
      out.push({ layer: item.layer, state: item.state });
    }
  }
  return out;
}

export function pointInQuad(px, py, quad) {
  let pos = 0;
  let neg = 0;
  for (let i = 0; i < 4; i++) {
    const a = quad[i];
    const b = quad[(i + 1) % 4];
    const cross = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
    if (cross > 0) pos++;
    else if (cross < 0) neg++;
    if (pos > 0 && neg > 0) return false;
  }
  return true;
}
