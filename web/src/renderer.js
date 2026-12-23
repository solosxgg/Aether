import {
  buildLayerMVPMatrix,
  clamp,
  computeLayerQuad,
  evaluateLayerState,
  projectPoint3D,
  sortLayersForRender,
} from './math.js';

const VERT_SRC = `#version 300 es
precision highp float;
in vec2 aPos;
in vec2 aUv;
uniform mat4 uMVP;
out vec2 vUv;
void main() {
  vUv = aUv;
  gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}
`;

const FRAG_SRC = `#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
uniform vec2 uTexelSize;
uniform float uExposure;
uniform float uContrast;
uniform float uSaturation;
uniform float uHue;
uniform float uBlur;
uniform float uVignette;
uniform float uGlow;
uniform float uRgbSplit;
out vec4 outColor;

vec3 rgb2hsl(vec3 c) {
  float maxC = max(max(c.r, c.g), c.b);
  float minC = min(min(c.r, c.g), c.b);
  float l = (maxC + minC) * 0.5;
  if (maxC == minC) return vec3(0.0, 0.0, l);
  float d = maxC - minC;
  float s = l > 0.5 ? d / (2.0 - maxC - minC) : d / (maxC + minC);
  float h;
  if (maxC == c.r) h = (c.g - c.b) / d + (c.g < c.b ? 6.0 : 0.0);
  else if (maxC == c.g) h = (c.b - c.r) / d + 2.0;
  else h = (c.r - c.g) / d + 4.0;
  return vec3(h / 6.0, s, l);
}

float hue2rgb(float p, float q, float t) {
  if (t < 0.0) t += 1.0;
  if (t > 1.0) t -= 1.0;
  if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
  if (t < 0.5) return q;
  if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
  return p;
}

vec3 hsl2rgb(vec3 hsl) {
  if (hsl.y == 0.0) return vec3(hsl.z);
  float q = hsl.z < 0.5 ? hsl.z * (1.0 + hsl.y) : hsl.z + hsl.y - hsl.z * hsl.y;
  float p = 2.0 * hsl.z - q;
  return vec3(
    hue2rgb(p, q, hsl.x + 1.0 / 3.0),
    hue2rgb(p, q, hsl.x),
    hue2rgb(p, q, hsl.x - 1.0 / 3.0)
  );
}

vec4 sampleClamped(vec2 uv) {
  return texture(uTex, clamp(uv, vec2(0.001), vec2(0.999)));
}

void main() {
  vec4 base;
  if (uRgbSplit > 0.01) {
    vec2 shift = vec2(uRgbSplit * uTexelSize.x, 0.0);
    float r = sampleClamped(vUv + shift).r;
    vec4 gc = sampleClamped(vUv);
    float b = sampleClamped(vUv - shift).b;
    base = vec4(r, gc.g, b, gc.a);
  } else {
    base = sampleClamped(vUv);
  }

  if (uBlur > 0.05) {
    vec2 rad = uTexelSize * uBlur;
    vec4 acc = base * 0.20;
    acc += sampleClamped(vUv + vec2(rad.x, 0.0)) * 0.11;
    acc += sampleClamped(vUv - vec2(rad.x, 0.0)) * 0.11;
    acc += sampleClamped(vUv + vec2(0.0, rad.y)) * 0.11;
    acc += sampleClamped(vUv - vec2(0.0, rad.y)) * 0.11;
    acc += sampleClamped(vUv + vec2(rad.x, rad.y) * 0.72) * 0.09;
    acc += sampleClamped(vUv + vec2(-rad.x, rad.y) * 0.72) * 0.09;
    acc += sampleClamped(vUv + vec2(rad.x, -rad.y) * 0.72) * 0.09;
    acc += sampleClamped(vUv + vec2(-rad.x, -rad.y) * 0.72) * 0.09;
    base = acc;
  }

  if (uGlow > 0.01) {
    vec2 glowRad = uTexelSize * (4.0 + uGlow * 14.0);
    vec3 bloom = vec3(0.0);
    bloom += max(sampleClamped(vUv + vec2(glowRad.x, 0.0)).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv - vec2(glowRad.x, 0.0)).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv + vec2(0.0, glowRad.y)).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv - vec2(0.0, glowRad.y)).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv + glowRad * 0.7).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv - glowRad * 0.7).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv + vec2(-glowRad.x, glowRad.y) * 0.7).rgb - 0.55, 0.0);
    bloom += max(sampleClamped(vUv + vec2(glowRad.x, -glowRad.y) * 0.7).rgb - 0.55, 0.0);
    base.rgb += (bloom / 8.0) * (uGlow * 1.9) * base.a;
  }

  vec3 col = base.rgb;
  // Exposure
  col *= pow(2.0, uExposure);
  // Contrast
  col = (col - 0.5) * (1.0 + uContrast) + 0.5;
  // Saturation
  float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
  col = mix(vec3(luma), col, 1.0 + uSaturation);
  // Hue shift
  if (abs(uHue) > 0.5) {
    vec3 hsl = rgb2hsl(clamp(col, 0.0, 1.0));
    hsl.x = fract(hsl.x + uHue / 360.0);
    col = hsl2rgb(hsl);
  }
  // Vignette
  if (uVignette > 0.01) {
    vec2 d = vUv - 0.5;
    float dist = dot(d, d) * 2.2;
    float vig = 1.0 - smoothstep(0.25, 1.15, dist) * uVignette * 0.88;
    col *= vig;
  }

  outColor = vec4(clamp(col, 0.0, 1.0), base.a);
}
`;

class WebGL2LayerRenderer {
  constructor() {
    this.canvas = document.createElement('canvas');
    this.gl = this.canvas.getContext('webgl2', {
      alpha: true,
      premultipliedAlpha: false,
      antialias: true,
      preserveDrawingBuffer: true,
    });
    this.ready = false;
    if (!this.gl) return;
    this.init();
  }

  init() {
    const gl = this.gl;
    this.maxTexSize = Math.min(4096, gl.getParameter(gl.MAX_TEXTURE_SIZE) || 2048);

    const compile = (type, src) => {
      const s = gl.createShader(type);
      gl.shaderSource(s, src);
      gl.compileShader(s);
      if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) {
        gl.deleteShader(s);
        return null;
      }
      return s;
    };

    const vs = compile(gl.VERTEX_SHADER, VERT_SRC);
    const fs = compile(gl.FRAGMENT_SHADER, FRAG_SRC);
    if (!vs || !fs) return;

    const prog = gl.createProgram();
    gl.attachShader(prog, vs);
    gl.attachShader(prog, fs);
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) return;

    this.program = prog;
    this.vao = gl.createVertexArray();
    this.vbo = gl.createBuffer();
    this.tex = gl.createTexture();

    gl.bindVertexArray(this.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(16), gl.DYNAMIC_DRAW);

    const aPos = gl.getAttribLocation(prog, 'aPos');
    const aUv = gl.getAttribLocation(prog, 'aUv');
    gl.enableVertexAttribArray(aPos);
    gl.vertexAttribPointer(aPos, 2, gl.FLOAT, false, 16, 0);
    gl.enableVertexAttribArray(aUv);
    gl.vertexAttribPointer(aUv, 2, gl.FLOAT, false, 16, 8);

    gl.bindTexture(gl.TEXTURE_2D, this.tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);

    this.uniforms = {
      uMVP: gl.getUniformLocation(prog, 'uMVP'),
      uTex: gl.getUniformLocation(prog, 'uTex'),
      uTexelSize: gl.getUniformLocation(prog, 'uTexelSize'),
      uExposure: gl.getUniformLocation(prog, 'uExposure'),
      uContrast: gl.getUniformLocation(prog, 'uContrast'),
      uSaturation: gl.getUniformLocation(prog, 'uSaturation'),
      uHue: gl.getUniformLocation(prog, 'uHue'),
      uBlur: gl.getUniformLocation(prog, 'uBlur'),
      uVignette: gl.getUniformLocation(prog, 'uVignette'),
      uGlow: gl.getUniformLocation(prog, 'uGlow'),
      uRgbSplit: gl.getUniformLocation(prog, 'uRgbSplit'),
    };
    this.ready = true;
  }

  renderLayer(source, baseW, baseH, canvasW, canvasH, state, is3d) {
    if (!this.ready) return null;
    const gl = this.gl;
    if (this.canvas.width !== canvasW || this.canvas.height !== canvasH) {
      this.canvas.width = canvasW;
      this.canvas.height = canvasH;
    }

    const srcW = source.videoWidth || source.naturalWidth || source.width || baseW;
    const srcH = source.videoHeight || source.naturalHeight || source.height || baseH;
    if (srcW <= 0 || srcH <= 0) return null;

    gl.viewport(0, 0, canvasW, canvasH);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.useProgram(this.program);

    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, this.tex);
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 0);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);

    const hw = baseW * 0.5;
    const hh = baseH * 0.5;
    const verts = new Float32Array([
      -hw, -hh, 0, 0,
       hw, -hh, 1, 0,
      -hw,  hh, 0, 1,
       hw,  hh, 1, 1,
    ]);
    gl.bindVertexArray(this.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
    gl.bufferSubData(gl.ARRAY_BUFFER, 0, verts);

    const mvp = buildLayerMVPMatrix(state, canvasW, canvasH, is3d);
    const fx = state.effects;
    gl.uniformMatrix4fv(this.uniforms.uMVP, false, mvp);
    gl.uniform1i(this.uniforms.uTex, 0);
    gl.uniform2f(this.uniforms.uTexelSize, 1 / Math.max(1, srcW), 1 / Math.max(1, srcH));
    gl.uniform1f(this.uniforms.uExposure, fx.exposure);
    gl.uniform1f(this.uniforms.uContrast, fx.contrast);
    gl.uniform1f(this.uniforms.uSaturation, fx.saturation);
    gl.uniform1f(this.uniforms.uHue, fx.hue);
    gl.uniform1f(this.uniforms.uBlur, fx.blur);
    gl.uniform1f(this.uniforms.uVignette, fx.vignette);
    gl.uniform1f(this.uniforms.uGlow, fx.glow);
    gl.uniform1f(this.uniforms.uRgbSplit, fx.rgbSplit);

    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    return this.canvas;
  }
}

let sharedGL = null;
let scratchCanvas = null;
let scratchCtx = null;

function getGLRenderer() {
  if (!sharedGL) sharedGL = new WebGL2LayerRenderer();
  return sharedGL.ready ? sharedGL : null;
}

function getScratchCanvas(w, h) {
  if (!scratchCanvas) {
    scratchCanvas = document.createElement('canvas');
    scratchCtx = scratchCanvas.getContext('2d');
  }
  const cw = Math.max(2, Math.ceil(w));
  const ch = Math.max(2, Math.ceil(h));
  if (scratchCanvas.width !== cw || scratchCanvas.height !== ch) {
    scratchCanvas.width = cw;
    scratchCanvas.height = ch;
  } else {
    scratchCtx.clearRect(0, 0, cw, ch);
  }
  return { canvas: scratchCanvas, ctx: scratchCtx };
}

export function hasActiveEffects(effects) {
  if (!effects) return false;
  return (
    Math.abs(effects.exposure) > 0.005 ||
    Math.abs(effects.contrast) > 0.005 ||
    Math.abs(effects.saturation) > 0.005 ||
    Math.abs(effects.hue) > 0.5 ||
    effects.blur > 0.05 ||
    effects.vignette > 0.005 ||
    effects.glow > 0.005 ||
    effects.rgbSplit > 0.05
  );
}

function drawTextToContext(ctx, layer, w, h) {
  const t = layer.text || {};
  ctx.save();
  ctx.font = `${t.fontWeight || '700'} ${t.fontSize || 72}px ${t.fontFamily || 'sans-serif'}`;
  ctx.textBaseline = 'middle';
  ctx.textAlign = t.align || 'center';

  const lines = String(t.content || '').split('\n');
  const lineHeight = (t.fontSize || 72) * 1.22;
  const totalH = lines.length * lineHeight;
  const startY = h * 0.5 - totalH * 0.5 + lineHeight * 0.5;
  const x = t.align === 'left' ? 16 : t.align === 'right' ? w - 16 : w * 0.5;

  if (t.shadowBlur > 0) {
    ctx.shadowColor = t.shadowColor || 'rgba(0,0,0,0.55)';
    ctx.shadowBlur = t.shadowBlur;
    ctx.shadowOffsetY = Math.round(t.shadowBlur * 0.2);
  }

  for (let i = 0; i < lines.length; i++) {
    const y = startY + i * lineHeight;
    if (t.strokeWidth > 0) {
      ctx.lineWidth = t.strokeWidth * 2;
      ctx.strokeStyle = t.strokeColor || '#000000';
      ctx.lineJoin = 'round';
      ctx.strokeText(lines[i], x, y);
    }
    ctx.fillStyle = t.color || '#FFFFFF';
    ctx.fillText(lines[i], x, y);
  }
  ctx.restore();
}

function drawShapeToContext(ctx, layer, w, h) {
  const s = layer.shape || {};
  ctx.save();
  const sw = Math.max(0, s.strokeWidth || 0);
  const pad = sw * 0.5 + 2;
  const rw = Math.max(4, w - pad * 2);
  const rh = Math.max(4, h - pad * 2);
  ctx.beginPath();

  if (s.kind === 'circle') {
    ctx.ellipse(w * 0.5, h * 0.5, rw * 0.5, rh * 0.5, 0, 0, Math.PI * 2);
  } else if (s.kind === 'roundedRect') {
    const r = clamp(s.cornerRadius ?? 32, 0, Math.min(rw, rh) * 0.5);
    ctx.roundRect(pad, pad, rw, rh, r);
  } else {
    ctx.rect(pad, pad, rw, rh);
  }

  if (s.fill && s.fill !== 'transparent') {
    ctx.fillStyle = s.fill;
    ctx.fill();
  }
  if (sw > 0) {
    ctx.lineWidth = sw;
    ctx.strokeStyle = s.strokeColor || '#FFFFFF';
    ctx.stroke();
  }
  ctx.restore();
}

function resolveLayerSource(layer, mediaMap) {
  if (layer.type === 'video' || layer.type === 'image') {
    const entry = mediaMap?.get?.(layer.mediaId);
    const el = entry?.element;
    if (!el) return null;
    if (layer.type === 'video' && (el.readyState < 2 || el.videoWidth === 0)) return null;
    if (layer.type === 'image' && (!el.complete || el.naturalWidth === 0)) return null;
    const w = layer.width || el.videoWidth || el.naturalWidth || 540;
    const h = layer.height || el.videoHeight || el.naturalHeight || 540;
    return { element: el, baseW: w, baseH: h };
  }
  if (layer.type === 'text') {
    const w = layer.width || 800;
    const h = layer.height || 220;
    const { canvas, ctx } = getScratchCanvas(w, h);
    drawTextToContext(ctx, layer, w, h);
    return { element: canvas, baseW: w, baseH: h };
  }
  if (layer.type === 'shape') {
    const w = layer.width || 360;
    const h = layer.height || 360;
    const { canvas, ctx } = getScratchCanvas(w, h);
    drawShapeToContext(ctx, layer, w, h);
    return { element: canvas, baseW: w, baseH: h };
  }
  return null;
}

function drawProjectedQuadFallback(ctx, source, baseW, baseH, quad) {
  // 2x2 subdivided triangle fallback when WebGL2 is unavailable
  const [tl, tr, br, bl] = quad;
  const tris = [
    { p0: tl, p1: tr, p2: bl, u0: [0, 0], u1: [baseW, 0], u2: [0, baseH] },
    { p0: tr, p1: br, p2: bl, u0: [baseW, 0], u1: [baseW, baseH], u2: [0, baseH] },
  ];
  for (const t of tris) {
    ctx.save();
    ctx.beginPath();
    ctx.moveTo(t.p0.x, t.p0.y);
    ctx.lineTo(t.p1.x, t.p1.y);
    ctx.lineTo(t.p2.x, t.p2.y);
    ctx.closePath();
    ctx.clip();

    const denom =
      t.u0[0] * (t.u1[1] - t.u2[1]) -
      t.u0[1] * (t.u1[0] - t.u2[0]) +
      (t.u1[0] * t.u2[1] - t.u2[0] * t.u1[1]);
    if (Math.abs(denom) > 1e-4) {
      const a = (t.p0.x * (t.u1[1] - t.u2[1]) - t.u0[1] * (t.p1.x - t.p2.x) + (t.p1.x * t.u2[1] - t.p2.x * t.u1[1])) / denom;
      const b = (t.p0.y * (t.u1[1] - t.u2[1]) - t.u0[1] * (t.p1.y - t.p2.y) + (t.p1.y * t.u2[1] - t.p2.y * t.u1[1])) / denom;
      const c = (t.u0[0] * (t.p1.x - t.p2.x) - t.p0.x * (t.u1[0] - t.u2[0]) + (t.u1[0] * t.p2.x - t.u2[0] * t.p1.x)) / denom;
      const d = (t.u0[0] * (t.p1.y - t.p2.y) - t.p0.y * (t.u1[0] - t.u2[0]) + (t.u1[0] * t.p2.y - t.u2[0] * t.p1.y)) / denom;
      const e = (t.u0[0] * (t.u1[1] * t.p2.x - t.u2[1] * t.p1.x) - t.u0[1] * (t.u1[0] * t.p2.x - t.u2[0] * t.p1.x) + t.p0.x * (t.u1[0] * t.u2[1] - t.u2[0] * t.u1[1])) / denom;
      const f = (t.u0[0] * (t.u1[1] * t.p2.y - t.u2[1] * t.p1.y) - t.u0[1] * (t.u1[0] * t.p2.y - t.u2[0] * t.p1.y) + t.p0.y * (t.u1[0] * t.u2[1] - t.u2[0] * t.u1[1])) / denom;
      ctx.transform(a, b, c, d, e, f);
      ctx.drawImage(source, 0, 0, baseW, baseH);
    }
    ctx.restore();
  }
}

/**
 * Shared deterministic frame renderer used identically by live preview AND offline MP4 export.
 */
export function renderFrame(target, project, timeMs, mediaMap, opts = {}) {
  const ctx = target.getContext ? target.getContext('2d') : target;
  const width = project.width;
  const height = project.height;

  ctx.save();
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.globalAlpha = 1;
  ctx.globalCompositeOperation = 'source-over';
  ctx.fillStyle = project.bgColor || '#0E0F12';
  ctx.fillRect(0, 0, width, height);

  const activeLayers = (project.layers || []).filter(
    (l) => l.visible !== false && l.type !== 'audio' && timeMs >= l.startMs && timeMs < l.endMs
  );
  const sorted = sortLayersForRender(activeLayers, timeMs);
  const glRenderer = opts.force2DFallback ? null : getGLRenderer();

  for (const { layer, state } of sorted) {
    if (state.opacity <= 0.002) continue;
    const src = resolveLayerSource(layer, mediaMap);
    if (!src) continue;

    ctx.save();
    ctx.globalAlpha = state.opacity;
    ctx.globalCompositeOperation = layer.blendMode || 'source-over';

    const needsShader = Boolean(layer.is3d) || hasActiveEffects(state.effects);

    if (needsShader && glRenderer) {
      const glCanvas = glRenderer.renderLayer(
        src.element,
        src.baseW,
        src.baseH,
        width,
        height,
        state,
        Boolean(layer.is3d)
      );
      if (glCanvas) {
        ctx.drawImage(glCanvas, 0, 0, width, height);
        ctx.restore();
        continue;
      }
    }

    if (layer.is3d) {
      const quad = computeLayerQuad(src.baseW, src.baseH, state, width, height, true);
      drawProjectedQuadFallback(ctx, src.element, src.baseW, src.baseH, quad);
    } else {
      // Exact flat 2D fast path
      if (hasActiveEffects(state.effects) && typeof ctx.filter === 'string') {
        const fx = state.effects;
        const bright = Math.max(0, Math.pow(2, fx.exposure));
        const cont = Math.max(0, 1 + fx.contrast);
        const sat = Math.max(0, 1 + fx.saturation);
        ctx.filter = `brightness(${bright}) contrast(${cont}) saturate(${sat}) hue-rotate(${fx.hue}deg) blur(${fx.blur}px)`;
      }
      ctx.translate(width * 0.5 + state.posX, height * 0.5 + state.posY);
      ctx.rotate((state.rotation * Math.PI) / 180);
      ctx.scale(state.scaleX, state.scaleY);
      ctx.drawImage(src.element, -src.baseW * 0.5, -src.baseH * 0.5, src.baseW, src.baseH);
      ctx.filter = 'none';
    }

    ctx.restore();
  }

  ctx.restore();
}

export function getLayerHitGeometry(project, timeMs, layer) {
  const state = evaluateLayerState(layer, timeMs);
  const baseW = layer.width || 540;
  const baseH = layer.height || 540;
  const quad = computeLayerQuad(baseW, baseH, state, project.width, project.height, Boolean(layer.is3d));
  const center = projectPoint3D(0, 0, 0, state, project.width, project.height, Boolean(layer.is3d));

  // Top edge midpoint & rotation handle
  const topMid = {
    x: (quad[0].x + quad[1].x) * 0.5,
    y: (quad[0].y + quad[1].y) * 0.5,
  };
  const dx = topMid.x - center.x;
  const dy = topMid.y - center.y;
  const len = Math.hypot(dx, dy) || 1;
  const rotHandle = {
    x: topMid.x + (dx / len) * Math.max(36, project.height * 0.045),
    y: topMid.y + (dy / len) * Math.max(36, project.height * 0.045),
  };

  let axes3d = null;
  if (layer.is3d) {
    const axisLen = Math.max(120, Math.min(project.width, project.height) * 0.16);
    axes3d = {
      origin: center,
      xTip: projectPoint3D(axisLen, 0, 0, state, project.width, project.height, true),
      yTip: projectPoint3D(0, -axisLen, 0, state, project.width, project.height, true),
      zTip: projectPoint3D(0, 0, axisLen, state, project.width, project.height, true),
    };
  }

  return { state, quad, center, topMid, rotHandle, axes3d };
}

export function drawSelectionOverlay(ctx, project, timeMs, selectedLayer, canvasScale = 1, activeReadout = null) {
  if (!selectedLayer || selectedLayer.type === 'audio' || selectedLayer.visible === false) return;
  if (timeMs < selectedLayer.startMs || timeMs >= selectedLayer.endMs) return;

  const { state, quad, center, topMid, rotHandle, axes3d } = getLayerHitGeometry(project, timeMs, selectedLayer);
  const strokeUnit = 1 / Math.max(0.25, canvasScale);

  ctx.save();
  // Quad outline
  ctx.beginPath();
  ctx.moveTo(quad[0].x, quad[0].y);
  ctx.lineTo(quad[1].x, quad[1].y);
  ctx.lineTo(quad[2].x, quad[2].y);
  ctx.lineTo(quad[3].x, quad[3].y);
  ctx.closePath();
  ctx.lineWidth = 2.2 * strokeUnit;
  ctx.strokeStyle = selectedLayer.is3d ? '#00E89B' : '#FFFFFF';
  ctx.stroke();

  if (!selectedLayer.is3d) {
    // Rotation stem & handle
    ctx.beginPath();
    ctx.moveTo(topMid.x, topMid.y);
    ctx.lineTo(rotHandle.x, rotHandle.y);
    ctx.strokeStyle = '#00E89B';
    ctx.lineWidth = 2 * strokeUnit;
    ctx.stroke();

    ctx.beginPath();
    ctx.arc(rotHandle.x, rotHandle.y, 9 * strokeUnit, 0, Math.PI * 2);
    ctx.fillStyle = '#00E89B';
    ctx.fill();
    ctx.lineWidth = 2 * strokeUnit;
    ctx.strokeStyle = '#0E0F12';
    ctx.stroke();

    // 4 Corner scale handles
    for (const pt of quad) {
      ctx.beginPath();
      ctx.arc(pt.x, pt.y, 8 * strokeUnit, 0, Math.PI * 2);
      ctx.fillStyle = '#FFFFFF';
      ctx.fill();
      ctx.lineWidth = 2 * strokeUnit;
      ctx.strokeStyle = '#00E89B';
      ctx.stroke();
    }
  } else if (axes3d) {
    // Crisp RGB 3D Axis Gizmos (X Red, Y Green, Z Blue)
    const drawAxis = (tip, color, label) => {
      const dx = tip.x - axes3d.origin.x;
      const dy = tip.y - axes3d.origin.y;
      const len = Math.hypot(dx, dy);
      if (len < 6) return;
      const ang = Math.atan2(dy, dx);
      const head = 13 * strokeUnit;

      ctx.beginPath();
      ctx.moveTo(axes3d.origin.x, axes3d.origin.y);
      ctx.lineTo(tip.x, tip.y);
      ctx.lineWidth = 3.5 * strokeUnit;
      ctx.strokeStyle = color;
      ctx.stroke();

      ctx.beginPath();
      ctx.moveTo(tip.x, tip.y);
      ctx.lineTo(tip.x - head * Math.cos(ang - 0.45), tip.y - head * Math.sin(ang - 0.45));
      ctx.lineTo(tip.x - head * Math.cos(ang + 0.45), tip.y - head * Math.sin(ang + 0.45));
      ctx.closePath();
      ctx.fillStyle = color;
      ctx.fill();

      ctx.font = `700 ${Math.round(14 * strokeUnit)}px -apple-system, sans-serif`;
      ctx.fillStyle = color;
      ctx.fillText(label, tip.x + 8 * strokeUnit, tip.y + 4 * strokeUnit);
    };

    drawAxis(axes3d.xTip, '#FF4D5E', 'X');
    drawAxis(axes3d.yTip, '#22E58A', 'Y');
    drawAxis(axes3d.zTip, '#4DA3FF', 'Z');

    // Origin handle
    ctx.beginPath();
    ctx.arc(center.x, center.y, 7 * strokeUnit, 0, Math.PI * 2);
    ctx.fillStyle = '#FFFFFF';
    ctx.fill();

    // Live numeric pill readout
    const pillText = activeReadout || `Pos Z: ${Math.round(state.posZ)}  Rot Y: ${Math.round(state.rotY)}°`;
    ctx.font = `600 ${Math.round(13 * strokeUnit)}px -apple-system, sans-serif`;
    const metrics = ctx.measureText(pillText);
    const pw = metrics.width + 22 * strokeUnit;
    const ph = 26 * strokeUnit;
    const px = clamp(center.x - pw * 0.5, 12, project.width - pw - 12);
    const py = clamp(quad[0].y - ph - 16 * strokeUnit, 12, project.height - ph - 12);

    ctx.beginPath();
    ctx.roundRect(px, py, pw, ph, 13 * strokeUnit);
    ctx.fillStyle = 'rgba(14, 15, 18, 0.88)';
    ctx.fill();
    ctx.lineWidth = 1.2 * strokeUnit;
    ctx.strokeStyle = 'rgba(0, 232, 155, 0.55)';
    ctx.stroke();

    ctx.fillStyle = '#F2F3F5';
    ctx.textBaseline = 'middle';
    ctx.fillText(pillText, px + 11 * strokeUnit, py + ph * 0.5 + 0.5 * strokeUnit);
  }

  ctx.restore();
}
