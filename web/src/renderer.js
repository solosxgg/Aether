import {
  FLOW_BLUR_CONFIG,
  FLOW_MAX_BLUR_SPAN_PX,
  FLOW_MAX_DISP_PX,
  FLOW_QUALITY_DIVISORS,
  buildLayerMVPMatrix,
  clamp,
  computeBracketingFrames,
  computeLayerQuad,
  getSourceTimeMs,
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

const FULLSCREEN_VERT_SRC = `#version 300 es
precision highp float;
in vec2 aPos;
in vec2 aUv;
out vec2 vUv;
void main() {
  vUv = aUv;
  gl_Position = vec4(aPos, 0.0, 1.0);
}
`;

const FLOW_EST_FRAG_SRC = `#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTexPrev;
uniform sampler2D uTexNext;
uniform vec2 uWorkTexel;
uniform vec2 uFullTexel;
uniform float uMaxDisp;
uniform float uDivisor;
uniform int uQuality;
out vec4 outColor;

float lumaAt(sampler2D tex, vec2 uv) {
  vec3 c = texture(tex, clamp(uv, vec2(0.001), vec2(0.999))).rgb;
  return dot(c, vec3(0.299, 0.587, 0.114));
}

float patchSad(sampler2D texA, sampler2D texB, vec2 uv, vec2 shiftPx) {
  vec2 uvB = uv + shiftPx * uFullTexel;
  float s = 0.0;
  for (int dy = -1; dy <= 1; dy++) {
    for (int dx = -1; dx <= 1; dx++) {
      vec2 off = vec2(float(dx), float(dy)) * uWorkTexel;
      s += abs(lumaAt(texA, uv + off) - lumaAt(texB, uvB + off));
    }
  }
  return s;
}

vec2 refineSubpixel(sampler2D texA, sampler2D texB, vec2 uv, vec2 bestPx, float stepPx, float centerSad) {
  float sadL = patchSad(texA, texB, uv, bestPx - vec2(stepPx, 0.0));
  float sadR = patchSad(texA, texB, uv, bestPx + vec2(stepPx, 0.0));
  float denomX = sadL + sadR - 2.0 * centerSad;
  float subX = abs(denomX) > 1e-4 ? clamp(0.5 * (sadL - sadR) / denomX, -0.5, 0.5) : 0.0;

  float sadU = patchSad(texA, texB, uv, bestPx - vec2(0.0, stepPx));
  float sadD = patchSad(texA, texB, uv, bestPx + vec2(0.0, stepPx));
  float denomY = sadU + sadD - 2.0 * centerSad;
  float subY = abs(denomY) > 1e-4 ? clamp(0.5 * (sadU - sadD) / denomY, -0.5, 0.5) : 0.0;

  return bestPx + vec2(subX, subY) * stepPx;
}

void main() {
  // Coarse search over +/- 22.4 px
  float coarseStep = uMaxDisp * 0.35;
  vec2 bestFwd = vec2(0.0);
  float bestFwdSad = 1e9;
  for (int j = -2; j <= 2; j++) {
    for (int i = -2; i <= 2; i++) {
      vec2 cand = vec2(float(i), float(j)) * coarseStep;
      float sad = patchSad(uTexPrev, uTexNext, vUv, cand);
      if (sad < bestFwdSad) {
        bestFwdSad = sad;
        bestFwd = cand;
      }
    }
  }

  // Fine local refinement
  float fineStep = max(1.0, uDivisor * 0.5);
  int fineRad = uQuality >= 2 ? 2 : 1;
  vec2 centerCoarse = bestFwd;
  for (int j = -2; j <= 2; j++) {
    if (abs(j) > fineRad) continue;
    for (int i = -2; i <= 2; i++) {
      if (abs(i) > fineRad) continue;
      vec2 cand = centerCoarse + vec2(float(i), float(j)) * fineStep;
      float sad = patchSad(uTexPrev, uTexNext, vUv, cand);
      if (sad < bestFwdSad) {
        bestFwdSad = sad;
        bestFwd = cand;
      }
    }
  }
  bestFwd = refineSubpixel(uTexPrev, uTexNext, vUv, bestFwd, fineStep, bestFwdSad);

  // Backward flow seeded at -bestFwd
  vec2 bestBwd = -bestFwd;
  float bestBwdSad = patchSad(uTexNext, uTexPrev, vUv, bestBwd);
  vec2 bwdSeed = bestBwd;
  for (int j = -1; j <= 1; j++) {
    for (int i = -1; i <= 1; i++) {
      if (i == 0 && j == 0) continue;
      vec2 cand = bwdSeed + vec2(float(i), float(j)) * fineStep;
      float sad = patchSad(uTexNext, uTexPrev, vUv, cand);
      if (sad < bestBwdSad) {
        bestBwdSad = sad;
        bestBwd = cand;
      }
    }
  }
  bestBwd = refineSubpixel(uTexNext, uTexPrev, vUv, bestBwd, fineStep, bestBwdSad);

  float scale = 2.0 * uMaxDisp;
  vec2 encFwd = 0.5 + clamp(bestFwd / scale, -0.5, 0.5);
  vec2 encBwd = 0.5 + clamp(bestBwd / scale, -0.5, 0.5);
  outColor = vec4(encFwd, encBwd);
}
`;

const FLOW_SMOOTH_FRAG_SRC = `#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uFlowTex;
uniform sampler2D uTexPrev;
uniform vec2 uWorkTexel;
out vec4 outColor;

float lumaAt(vec2 uv) {
  vec3 c = texture(uTexPrev, clamp(uv, vec2(0.001), vec2(0.999))).rgb;
  return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
  float centerL = lumaAt(vUv);
  vec4 acc = vec4(0.0);
  float wSum = 0.0;
  for (int dy = -1; dy <= 1; dy++) {
    for (int dx = -1; dx <= 1; dx++) {
      vec2 uv = clamp(vUv + vec2(float(dx), float(dy)) * uWorkTexel, vec2(0.001), vec2(0.999));
      float d = abs(lumaAt(uv) - centerL);
      float spatial = (dx == 0 && dy == 0) ? 2.0 : (abs(dx) + abs(dy) == 1 ? 1.0 : 0.65);
      float w = spatial * exp(-d * 14.0);
      acc += texture(uFlowTex, uv) * w;
      wSum += w;
    }
  }
  outColor = acc / max(wSum, 1e-4);
}
`;

const FLOW_SYNTH_FRAG_SRC = `#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTexPrev;
uniform sampler2D uTexNext;
uniform sampler2D uFlowTex;
uniform vec2 uFullTexel;
uniform float uAlpha;
uniform float uMaxDisp;
uniform int uMode;
uniform float uShutter;
uniform int uTapCount;
uniform float uMaxBlurSpan;
out vec4 outColor;

vec4 sampleClamped(sampler2D tex, vec2 uv) {
  return texture(tex, clamp(uv, vec2(0.001), vec2(0.999)));
}

vec4 blendFlowPair(vec2 baseUv, vec2 fwd, vec2 bwd, float alpha, float occBias) {
  vec4 p = sampleClamped(uTexPrev, baseUv - alpha * fwd * uFullTexel);
  vec4 n = sampleClamped(uTexNext, baseUv - (1.0 - alpha) * bwd * uFullTexel);
  float wNext = mix(alpha, alpha < 0.5 ? alpha * 0.65 : 1.0 - (1.0 - alpha) * 0.65, occBias);
  float a = mix(p.a, n.a, wNext);
  float wp = (1.0 - wNext) * max(p.a, 1e-4);
  float wn = wNext * max(n.a, 1e-4);
  vec3 rgb = (p.rgb * wp + n.rgb * wn) / max(wp + wn, 1e-4);
  return vec4(rgb, a);
}

void main() {
  if (uMode == 1) {
    vec4 p = sampleClamped(uTexPrev, vUv);
    vec4 n = sampleClamped(uTexNext, vUv);
    float a = mix(p.a, n.a, uAlpha);
    float wp = (1.0 - uAlpha) * max(p.a, 1e-4);
    float wn = uAlpha * max(n.a, 1e-4);
    outColor = vec4((p.rgb * wp + n.rgb * wn) / max(wp + wn, 1e-4), a);
    return;
  }

  vec4 enc = texture(uFlowTex, clamp(vUv, vec2(0.001), vec2(0.999)));
  float scale = 2.0 * uMaxDisp;
  vec2 fwd = (enc.rg - 0.5) * scale;
  vec2 bwd = (enc.ba - 0.5) * scale;
  float occBias = clamp((length(fwd + bwd) - 4.0) / 12.0, 0.0, 1.0);
  vec2 v = 0.5 * (fwd - bwd);

  vec2 blurVec = v * uShutter;
  float spanLen = length(blurVec);
  if (uTapCount <= 1 || uShutter <= 0.001 || spanLen < 0.5) {
    outColor = blendFlowPair(vUv, fwd, bwd, uAlpha, occBias);
    return;
  }

  if (spanLen > uMaxBlurSpan) {
    blurVec *= (uMaxBlurSpan / spanLen);
  }

  vec3 rgbAcc = vec3(0.0);
  float rgbW = 0.0;
  float alphaAcc = 0.0;
  float alphaW = 0.0;
  float denom = max(1.0, float(uTapCount - 1));

  for (int i = 0; i < 15; i++) {
    if (i >= uTapCount) break;
    float t = (float(i) / denom) - 0.5;
    float w = exp(-0.5 * (t / 0.28) * (t / 0.28));
    vec4 s = blendFlowPair(vUv + t * blurVec * uFullTexel, fwd, bwd, uAlpha, occBias);
    alphaAcc += s.a * w;
    alphaW += w;
    float cw = w * max(s.a, 1e-4);
    rgbAcc += s.rgb * cw;
    rgbW += cw;
  }

  outColor = vec4(rgbAcc / max(rgbW, 1e-4), alphaAcc / max(alphaW, 1e-4));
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
    this.texPrev = gl.createTexture();
    this.texNext = gl.createTexture();

    gl.bindVertexArray(this.vao);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.vbo);
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(16), gl.DYNAMIC_DRAW);

    const aPos = gl.getAttribLocation(prog, 'aPos');
    const aUv = gl.getAttribLocation(prog, 'aUv');
    gl.enableVertexAttribArray(aPos);
    gl.vertexAttribPointer(aPos, 2, gl.FLOAT, false, 16, 0);
    gl.enableVertexAttribArray(aUv);
    gl.vertexAttribPointer(aUv, 2, gl.FLOAT, false, 16, 8);

    const setupTex = (t) => {
      gl.bindTexture(gl.TEXTURE_2D, t);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    };
    setupTex(this.tex);
    setupTex(this.texPrev);
    setupTex(this.texNext);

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

    this.initFlowPrograms(compile);
    this.ready = true;
  }

  initFlowPrograms(compile) {
    const gl = this.gl;
    const linkQuadProgram = (fragSrc) => {
      const vs = compile(gl.VERTEX_SHADER, FULLSCREEN_VERT_SRC);
      const fs = compile(gl.FRAGMENT_SHADER, fragSrc);
      if (!vs || !fs) return null;
      const p = gl.createProgram();
      gl.attachShader(p, vs);
      gl.attachShader(p, fs);
      gl.linkProgram(p);
      if (!gl.getProgramParameter(p, gl.LINK_STATUS)) return null;
      return p;
    };

    this.flowEstProgram = linkQuadProgram(FLOW_EST_FRAG_SRC);
    this.flowSmoothProgram = linkQuadProgram(FLOW_SMOOTH_FRAG_SRC);
    this.flowSynthProgram = linkQuadProgram(FLOW_SYNTH_FRAG_SRC);

    this.quadVao = gl.createVertexArray();
    this.quadVbo = gl.createBuffer();
    gl.bindVertexArray(this.quadVao);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.quadVbo);
    gl.bufferData(
      gl.ARRAY_BUFFER,
      new Float32Array([
        -1, -1, 0, 0,
         1, -1, 1, 0,
        -1,  1, 0, 1,
         1,  1, 1, 1,
      ]),
      gl.STATIC_DRAW
    );
    if (this.flowSynthProgram) {
      const aPos = gl.getAttribLocation(this.flowSynthProgram, 'aPos');
      const aUv = gl.getAttribLocation(this.flowSynthProgram, 'aUv');
      if (aPos >= 0) {
        gl.enableVertexAttribArray(aPos);
        gl.vertexAttribPointer(aPos, 2, gl.FLOAT, false, 16, 0);
      }
      if (aUv >= 0) {
        gl.enableVertexAttribArray(aUv);
        gl.vertexAttribPointer(aUv, 2, gl.FLOAT, false, 16, 8);
      }
    }

    // Standard RGBA8 FBOs (zero float-texture dependency for iOS Safari)
    this.flowFboA = { fbo: gl.createFramebuffer(), tex: gl.createTexture(), w: 0, h: 0 };
    this.flowFboB = { fbo: gl.createFramebuffer(), tex: gl.createTexture(), w: 0, h: 0 };
    this.synthFbo = { fbo: gl.createFramebuffer(), tex: gl.createTexture(), w: 0, h: 0 };
  }

  ensureFboSize(slot, w, h) {
    const gl = this.gl;
    const tw = Math.max(2, Math.min(this.maxTexSize, Math.round(w)));
    const th = Math.max(2, Math.min(this.maxTexSize, Math.round(h)));
    if (slot.w === tw && slot.h === th) return;
    slot.w = tw;
    slot.h = th;
    gl.bindTexture(gl.TEXTURE_2D, slot.tex);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA8, tw, th, 0, gl.RGBA, gl.UNSIGNED_BYTE, null);
    gl.bindFramebuffer(gl.FRAMEBUFFER, slot.fbo);
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, slot.tex, 0);
    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
  }

  synthesizeDualFrame(prevSource, nextSource, alpha, mode, flowQuality, flowMotionBlur) {
    if (!this.ready || !this.flowSynthProgram) return null;
    const gl = this.gl;
    const rawW = prevSource.videoWidth || prevSource.naturalWidth || prevSource.width || 0;
    const rawH = prevSource.videoHeight || prevSource.naturalHeight || prevSource.height || 0;
    if (rawW <= 0 || rawH <= 0) return null;
    const srcW = Math.min(this.maxTexSize, rawW);
    const srcH = Math.min(this.maxTexSize, rawH);

    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 0);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, this.texPrev);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, prevSource);

    gl.activeTexture(gl.TEXTURE1);
    gl.bindTexture(gl.TEXTURE_2D, this.texNext);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, nextSource);

    gl.bindVertexArray(this.quadVao);

    if (mode === 'opticalFlow' && this.flowEstProgram && this.flowSmoothProgram) {
      const divisor = FLOW_QUALITY_DIVISORS[flowQuality] || 4;
      const workW = Math.max(16, Math.round(srcW / divisor));
      const workH = Math.max(16, Math.round(srcH / divisor));
      const qualInt = flowQuality === 'low' ? 0 : flowQuality === 'high' ? 2 : 1;

      this.ensureFboSize(this.flowFboA, workW, workH);
      this.ensureFboSize(this.flowFboB, workW, workH);

      // Pass 1: Dense block/gradient optical flow into RGBA8 flowFboA
      gl.bindFramebuffer(gl.FRAMEBUFFER, this.flowFboA.fbo);
      gl.viewport(0, 0, workW, workH);
      gl.useProgram(this.flowEstProgram);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, this.texPrev);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, this.texNext);
      gl.uniform1i(gl.getUniformLocation(this.flowEstProgram, 'uTexPrev'), 0);
      gl.uniform1i(gl.getUniformLocation(this.flowEstProgram, 'uTexNext'), 1);
      gl.uniform2f(gl.getUniformLocation(this.flowEstProgram, 'uWorkTexel'), 1 / workW, 1 / workH);
      gl.uniform2f(gl.getUniformLocation(this.flowEstProgram, 'uFullTexel'), 1 / srcW, 1 / srcH);
      gl.uniform1f(gl.getUniformLocation(this.flowEstProgram, 'uMaxDisp'), FLOW_MAX_DISP_PX);
      gl.uniform1f(gl.getUniformLocation(this.flowEstProgram, 'uDivisor'), divisor);
      gl.uniform1i(gl.getUniformLocation(this.flowEstProgram, 'uQuality'), qualInt);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

      // Pass 1b: Edge-aware spatial smoothing into RGBA8 flowFboB
      gl.bindFramebuffer(gl.FRAMEBUFFER, this.flowFboB.fbo);
      gl.viewport(0, 0, workW, workH);
      gl.useProgram(this.flowSmoothProgram);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, this.flowFboA.tex);
      gl.activeTexture(gl.TEXTURE1);
      gl.bindTexture(gl.TEXTURE_2D, this.texPrev);
      gl.uniform1i(gl.getUniformLocation(this.flowSmoothProgram, 'uFlowTex'), 0);
      gl.uniform1i(gl.getUniformLocation(this.flowSmoothProgram, 'uTexPrev'), 1);
      gl.uniform2f(gl.getUniformLocation(this.flowSmoothProgram, 'uWorkTexel'), 1 / workW, 1 / workH);
      gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
    }

    // Pass 2: Motion-compensated synthesis + symmetric directional motion blur -> synthFbo
    this.ensureFboSize(this.synthFbo, srcW, srcH);
    gl.bindFramebuffer(gl.FRAMEBUFFER, this.synthFbo.fbo);
    gl.viewport(0, 0, srcW, srcH);
    gl.useProgram(this.flowSynthProgram);
    gl.activeTexture(gl.TEXTURE0);
    gl.bindTexture(gl.TEXTURE_2D, this.texPrev);
    gl.activeTexture(gl.TEXTURE1);
    gl.bindTexture(gl.TEXTURE_2D, this.texNext);
    gl.activeTexture(gl.TEXTURE2);
    gl.bindTexture(gl.TEXTURE_2D, this.flowFboB.tex);

    const blurCfg = FLOW_BLUR_CONFIG[flowMotionBlur] || FLOW_BLUR_CONFIG.off;
    gl.uniform1i(gl.getUniformLocation(this.flowSynthProgram, 'uTexPrev'), 0);
    gl.uniform1i(gl.getUniformLocation(this.flowSynthProgram, 'uTexNext'), 1);
    gl.uniform1i(gl.getUniformLocation(this.flowSynthProgram, 'uFlowTex'), 2);
    gl.uniform2f(gl.getUniformLocation(this.flowSynthProgram, 'uFullTexel'), 1 / srcW, 1 / srcH);
    gl.uniform1f(gl.getUniformLocation(this.flowSynthProgram, 'uAlpha'), clamp(alpha, 0, 1));
    gl.uniform1f(gl.getUniformLocation(this.flowSynthProgram, 'uMaxDisp'), FLOW_MAX_DISP_PX);
    gl.uniform1i(gl.getUniformLocation(this.flowSynthProgram, 'uMode'), mode === 'opticalFlow' ? 2 : 1);
    gl.uniform1f(gl.getUniformLocation(this.flowSynthProgram, 'uShutter'), mode === 'opticalFlow' ? blurCfg.shutter : 0);
    gl.uniform1i(gl.getUniformLocation(this.flowSynthProgram, 'uTapCount'), mode === 'opticalFlow' ? blurCfg.taps : 1);
    gl.uniform1f(gl.getUniformLocation(this.flowSynthProgram, 'uMaxBlurSpan'), FLOW_MAX_BLUR_SPAN_PX);
    gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);

    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    return { tex: this.synthFbo.tex, srcW, srcH };
  }

  renderLayer(source, baseW, baseH, canvasW, canvasH, state, is3d, preboundTex = null) {
    if (!this.ready) return null;
    const gl = this.gl;
    if (this.canvas.width !== canvasW || this.canvas.height !== canvasH) {
      this.canvas.width = canvasW;
      this.canvas.height = canvasH;
    }

    const srcW = preboundTex ? preboundTex.srcW : (source.videoWidth || source.naturalWidth || source.width || baseW);
    const srcH = preboundTex ? preboundTex.srcH : (source.videoHeight || source.naturalHeight || source.height || baseH);
    if (srcW <= 0 || srcH <= 0) return null;

    gl.bindFramebuffer(gl.FRAMEBUFFER, null);
    gl.viewport(0, 0, canvasW, canvasH);
    gl.clearColor(0, 0, 0, 0);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.useProgram(this.program);

    gl.activeTexture(gl.TEXTURE0);
    if (preboundTex) {
      gl.bindTexture(gl.TEXTURE_2D, preboundTex.tex);
    } else {
      gl.bindTexture(gl.TEXTURE_2D, this.tex);
      gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, 0);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, source);
    }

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
const liveFrameCache = new Map();

function captureVideoToCanvas(video, existingCanvas = null) {
  const vw = video.videoWidth || 0;
  const vh = video.videoHeight || 0;
  if (vw <= 0 || vh <= 0 || video.readyState < 2) return null;
  const c = existingCanvas || document.createElement('canvas');
  if (c.width !== vw || c.height !== vh) {
    c.width = vw;
    c.height = vh;
  }
  c.getContext('2d').drawImage(video, 0, 0, vw, vh);
  return c;
}

function resolveLiveDualFrame(layer, video, projectTimeMs, projectFps) {
  const mode = layer.timeInterp || 'off';
  if (mode === 'off' || !video || video.readyState < 2 || video.videoWidth === 0) return null;
  const bracket = computeBracketingFrames(layer, projectTimeMs, layer.sourceFps || projectFps || 30);
  if (!bracket.needsDualFrame) return null;

  const curVideoMs = (video.currentTime || 0) * 1000;
  let rec = liveFrameCache.get(layer.id);
  if (!rec) {
    const currCanvas = captureVideoToCanvas(video);
    if (!currCanvas) return null;
    rec = { prevCanvas: null, prevMs: curVideoMs, currCanvas, currMs: curVideoMs };
    liveFrameCache.set(layer.id, rec);
    return null; // Single-frame safe fallback until a second frame arrives
  }

  const deltaMs = curVideoMs - rec.currMs;
  if (deltaMs > 4 && deltaMs < 250) {
    rec.prevCanvas = rec.currCanvas;
    rec.prevMs = rec.currMs;
    rec.currCanvas = captureVideoToCanvas(video, rec.prevCanvas === rec.currCanvas ? null : undefined);
    rec.currMs = curVideoMs;
  } else if (Math.abs(deltaMs) >= 250) {
    rec.prevCanvas = null;
    rec.currCanvas = captureVideoToCanvas(video, rec.currCanvas);
    rec.currMs = curVideoMs;
    return null;
  }

  if (!rec.prevCanvas || !rec.currCanvas) return null;
  const span = Math.max(1, rec.currMs - rec.prevMs);
  const alpha = clamp((bracket.sourceTimeMs - rec.prevMs) / span, 0, 1);
  return {
    prevElement: rec.prevCanvas,
    nextElement: rec.currCanvas,
    alpha: Number.isFinite(alpha) ? alpha : bracket.alpha,
  };
}

function drawMissingMediaPlaceholder(ctx, layer, baseW, baseH) {
  ctx.save();
  ctx.fillStyle = 'rgba(37, 39, 45, 0.85)';
  ctx.strokeStyle = 'rgba(255, 107, 122, 0.75)';
  ctx.lineWidth = 4;
  ctx.setLineDash([12, 8]);
  ctx.fillRect(-baseW * 0.5, -baseH * 0.5, baseW, baseH);
  ctx.strokeRect(-baseW * 0.5, -baseH * 0.5, baseW, baseH);
  ctx.setLineDash([]);
  ctx.fillStyle = '#FF6B7A';
  ctx.font = '700 26px -apple-system, sans-serif';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillText('Missing Media', 0, -16);
  ctx.fillStyle = '#A6ACB8';
  ctx.font = '500 20px -apple-system, sans-serif';
  ctx.fillText(String(layer.missingMediaName || 'Relink file'), 0, 18);
  ctx.restore();
}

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
    if (!src) {
      if (layer.missingMediaName && (layer.type === 'video' || layer.type === 'image')) {
        const bw = layer.width || 540;
        const bh = layer.height || 540;
        ctx.save();
        ctx.globalAlpha = state.opacity;
        ctx.translate(width * 0.5 + state.posX, height * 0.5 + state.posY);
        ctx.rotate((state.rotation * Math.PI) / 180);
        ctx.scale(state.scaleX, state.scaleY);
        drawMissingMediaPlaceholder(ctx, layer, bw, bh);
        ctx.restore();
      }
      continue;
    }

    ctx.save();
    ctx.globalAlpha = state.opacity;
    ctx.globalCompositeOperation = layer.blendMode || 'source-over';

    let dualPair = null;
    if (layer.type === 'video' && layer.timeInterp && layer.timeInterp !== 'off') {
      const provided = opts.framePairs?.get?.(layer.id) || null;
      if (provided) {
        dualPair = provided;
      } else {
        dualPair = resolveLiveDualFrame(layer, src.element, timeMs, project.fps);
      }
    }

    const useInterp = Boolean(dualPair && dualPair.prevElement && dualPair.nextElement);
    const needsShader = Boolean(layer.is3d) || hasActiveEffects(state.effects) || (useInterp && glRenderer && layer.timeInterp === 'opticalFlow') || (useInterp && glRenderer && layer.timeInterp === 'frameMix');

    if (needsShader && glRenderer) {
      let preboundTex = null;
      if (useInterp) {
        preboundTex = glRenderer.synthesizeDualFrame(
          dualPair.prevElement,
          dualPair.nextElement,
          dualPair.alpha,
          layer.timeInterp,
          layer.flowQuality || 'medium',
          layer.flowMotionBlur || 'off'
        );
      }
      const glCanvas = glRenderer.renderLayer(
        src.element,
        src.baseW,
        src.baseH,
        width,
        height,
        state,
        Boolean(layer.is3d),
        preboundTex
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
      // Exact flat 2D fast path (with 2D Canvas fallback for frameMix; safe single-frame fallback for opticalFlow)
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
      if (useInterp && layer.timeInterp === 'frameMix') {
        const baseAlpha = ctx.globalAlpha;
        ctx.globalAlpha = baseAlpha * (1 - clamp(dualPair.alpha, 0, 1));
        ctx.drawImage(dualPair.prevElement, -src.baseW * 0.5, -src.baseH * 0.5, src.baseW, src.baseH);
        ctx.globalAlpha = baseAlpha * clamp(dualPair.alpha, 0, 1);
        ctx.drawImage(dualPair.nextElement, -src.baseW * 0.5, -src.baseH * 0.5, src.baseW, src.baseH);
      } else {
        ctx.drawImage(src.element, -src.baseW * 0.5, -src.baseH * 0.5, src.baseW, src.baseH);
      }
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
