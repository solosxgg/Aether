import { EASING_PRESETS, clamp } from './math.js';
import { createLayer, createProject, uid } from './model.js';

// ============================================================================
// Pure-JS XML Tokenizer & Parser (DOM-free for Browser + Node ESM)
// ============================================================================

const XML_ENTITY_MAP = {
  amp: '&',
  lt: '<',
  gt: '>',
  quot: '"',
  apos: "'",
};

export function unescapeXml(str) {
  return String(str || '').replace(/&(#x[0-9a-fA-F]+|#[0-9]+|amp|lt|gt|quot|apos);/g, (_, ent) => {
    if (ent.startsWith('#x') || ent.startsWith('#X')) {
      const code = parseInt(ent.slice(2), 16);
      return Number.isFinite(code) ? String.fromCodePoint(code) : _;
    }
    if (ent.startsWith('#')) {
      const code = parseInt(ent.slice(1), 10);
      return Number.isFinite(code) ? String.fromCodePoint(code) : _;
    }
    return XML_ENTITY_MAP[ent] ?? _;
  });
}

export function escapeXml(str) {
  return String(str ?? '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&apos;');
}

export function parseXmlTree(xmlText) {
  const src = String(xmlText || '').replace(/^\uFEFF/, '');
  let pos = 0;
  const len = src.length;
  const root = { name: '#document', attrs: {}, children: [], text: '' };
  const stack = [root];

  const skipWs = () => {
    while (pos < len && /\s/.test(src[pos])) pos++;
  };

  while (pos < len) {
    const lt = src.indexOf('<', pos);
    if (lt < 0) {
      const tail = unescapeXml(src.slice(pos)).trim();
      if (tail) stack[stack.length - 1].text += tail;
      break;
    }
    if (lt > pos) {
      const chunk = unescapeXml(src.slice(pos, lt));
      if (chunk.trim()) stack[stack.length - 1].text += chunk;
    }
    pos = lt;

    if (src.startsWith('<!--', pos)) {
      const end = src.indexOf('-->', pos + 4);
      pos = end < 0 ? len : end + 3;
      continue;
    }
    if (src.startsWith('<![CDATA[', pos)) {
      const end = src.indexOf(']]>', pos + 9);
      if (end < 0) {
        stack[stack.length - 1].text += src.slice(pos + 9);
        pos = len;
      } else {
        stack[stack.length - 1].text += src.slice(pos + 9, end);
        pos = end + 3;
      }
      continue;
    }
    if (src.startsWith('<?', pos)) {
      const end = src.indexOf('?>', pos + 2);
      pos = end < 0 ? len : end + 2;
      continue;
    }
    if (src.startsWith('<!', pos)) {
      const end = src.indexOf('>', pos + 2);
      pos = end < 0 ? len : end + 1;
      continue;
    }

    if (src[pos + 1] === '/') {
      const gt = src.indexOf('>', pos + 2);
      if (gt < 0) break;
      const closeName = src.slice(pos + 2, gt).trim();
      pos = gt + 1;
      for (let i = stack.length - 1; i > 0; i--) {
        if (stack[i].name === closeName) {
          stack.length = i;
          break;
        }
      }
      continue;
    }

    pos += 1; // skip '<'
    const nameStart = pos;
    while (pos < len && !/[\s/>]/.test(src[pos])) pos++;
    const tagName = src.slice(nameStart, pos);
    if (!tagName) continue;

    const attrs = {};
    let selfClosing = false;

    while (pos < len) {
      skipWs();
      if (src[pos] === '/' && src[pos + 1] === '>') {
        selfClosing = true;
        pos += 2;
        break;
      }
      if (src[pos] === '>') {
        pos += 1;
        break;
      }
      const attrStart = pos;
      while (pos < len && !/[\s=/>]/.test(src[pos])) pos++;
      const attrName = src.slice(attrStart, pos);
      if (!attrName) {
        pos++;
        continue;
      }
      skipWs();
      let attrVal = '';
      if (src[pos] === '=') {
        pos++;
        skipWs();
        const quote = src[pos];
        if (quote === '"' || quote === "'") {
          pos++;
          const valStart = pos;
          const endQ = src.indexOf(quote, pos);
          if (endQ < 0) {
            attrVal = unescapeXml(src.slice(valStart));
            pos = len;
          } else {
            attrVal = unescapeXml(src.slice(valStart, endQ));
            pos = endQ + 1;
          }
        } else {
          const valStart = pos;
          while (pos < len && !/[\s/>]/.test(src[pos])) pos++;
          attrVal = unescapeXml(src.slice(valStart, pos));
        }
      }
      attrs[attrName] = attrVal;
    }

    const node = { name: tagName, attrs, children: [], text: '' };
    stack[stack.length - 1].children.push(node);
    if (!selfClosing) {
      stack.push(node);
    }
  }

  return root.children[0] || null;
}

function childByName(node, name) {
  return node?.children?.find((c) => c.name === name) || null;
}

function childrenByName(node, name) {
  return (node?.children || []).filter((c) => c.name === name);
}

// ============================================================================
// Attribute, Color, Blend, Easing & Effect Mapping Helpers
// ============================================================================

function xmlColorToCss(raw, fallback = '#0E0F12') {
  if (!raw) return fallback;
  const s = String(raw).trim();
  if (!s.startsWith('#')) return fallback;
  const hex = s.slice(1);
  if (/^[0-9a-fA-F]{6}$/.test(hex)) return `#${hex.toUpperCase()}`;
  if (/^[0-9a-fA-F]{8}$/.test(hex)) return `#${hex.slice(2).toUpperCase()}`;
  if (/^[0-9a-fA-F]{3}$/.test(hex)) {
    return `#${hex[0]}${hex[0]}${hex[1]}${hex[1]}${hex[2]}${hex[2]}`.toUpperCase();
  }
  return fallback;
}

function cssColorToXml(hex, alpha = 'ff') {
  const clean = String(hex || '#0E0F12').trim().replace(/^#/, '');
  if (/^[0-9a-fA-F]{6}$/.test(clean)) return `#${alpha}${clean.toLowerCase()}`;
  if (/^[0-9a-fA-F]{8}$/.test(clean)) return `#${clean.toLowerCase()}`;
  return `#${alpha}0e0f12`;
}

const XML_TO_WEB_BLEND = {
  normal: 'source-over',
  screen: 'screen',
  multiply: 'multiply',
  overlay: 'overlay',
  'linear-dodge': 'lighter',
  add: 'lighter',
  lighter: 'lighter',
};

const WEB_TO_XML_BLEND = {
  'source-over': 'normal',
  screen: 'screen',
  multiply: 'multiply',
  overlay: 'overlay',
  lighter: 'linear-dodge',
};

function parseXmlEasing(raw) {
  if (!raw) return [...EASING_PRESETS.linear];
  const parts = String(raw).trim().split(/\s+/);
  const type = parts[0];
  if (type === 'cubicBezier' && parts.length >= 5) {
    const nums = parts.slice(1, 5).map(Number);
    if (nums.every(Number.isFinite)) return nums;
  }
  if (type === 'easeIn') return [...EASING_PRESETS.easeIn];
  if (type === 'easeOut') return [...EASING_PRESETS.easeOut];
  if (type === 'easeInOut') return [...EASING_PRESETS.easeInOut];
  return [...EASING_PRESETS.linear];
}

function formatXmlEasing(easing) {
  if (!Array.isArray(easing) || easing.length < 4) return null;
  const [x1, y1, x2, y2] = easing;
  if (Math.abs(x1) < 1e-4 && Math.abs(y1) < 1e-4 && Math.abs(x2 - 1) < 1e-4 && Math.abs(y2 - 1) < 1e-4) {
    return null;
  }
  const fmt = (n) => Number(n.toFixed(4));
  return `cubicBezier ${fmt(x1)} ${fmt(y1)} ${fmt(x2)} ${fmt(y2)}`;
}

function parseNums(raw, defaults) {
  if (!raw) return [...defaults];
  const parts = String(raw).split(',').map((p) => Number(p.trim()));
  return defaults.map((d, i) => (Number.isFinite(parts[i]) ? parts[i] : d));
}

function parseTimeInterp(raw) {
  const s = String(raw || '').trim().toLowerCase().replace(/-/g, '_');
  if (s === 'frame_mix' || s === 'framemix' || s === 'blend' || s === 'mix') return 'frameMix';
  if (s === 'optical_flow' || s === 'opticalflow' || s === 'pixel_motion' || s === 'pixelmotion' || s === 'flow') {
    return 'opticalFlow';
  }
  return 'off';
}

function formatTimeInterpXml(mode) {
  if (mode === 'frameMix') return 'frame_mix';
  if (mode === 'opticalFlow') return 'optical_flow';
  return null;
}

function parseFlowQuality(raw) {
  const s = String(raw || '').trim().toLowerCase();
  if (s === 'low' || s === 'high') return s;
  return 'medium';
}

function parseFlowMotionBlur(raw) {
  const s = String(raw || '').trim().toLowerCase();
  if (s === 'low' || s === 'medium' || s === 'high') return s;
  if (s === 'med') return 'medium';
  return 'off';
}

function leafFilename(uri) {
  if (!uri) return '';
  const cleaned = String(uri).split('?')[0].split('#')[0];
  const idx = Math.max(cleaned.lastIndexOf('/'), cleaned.lastIndexOf('\\'));
  return idx >= 0 ? cleaned.slice(idx + 1) : cleaned;
}

function hasSpatialTracks(transformNode) {
  if (!transformNode) return false;
  const check = (name, fromIdx) => {
    const el = childByName(transformNode, name);
    if (!el) return false;
    const isNonZero = (raw) => {
      if (!raw) return false;
      const parts = String(raw).split(',');
      for (let i = fromIdx; i < parts.length; i++) {
        if (Math.abs(Number(parts[i]?.trim()) || 0) > 1e-4) return true;
      }
      return false;
    };
    if (isNonZero(el.attrs.value)) return true;
    return childrenByName(el, 'kf').some((kf) => isNonZero(kf.attrs.v));
  };
  return check('tilt', 0) || check('location', 2);
}

const EFFECT_XML_MAP = [
  { webId: 'exposure', xmlIds: ['absent.exposure', 'com.alightcreative.effects.exposure'], prop: 'exposure', altProps: ['gamma', 'amount'] },
  { webId: 'contrast', xmlIds: ['absent.contrast', 'com.alightcreative.effects.contrast'], prop: 'contrast', altProps: ['amount'] },
  { webId: 'saturation', xmlIds: ['absent.saturation', 'com.alightcreative.effects.saturation'], prop: 'saturation', altProps: ['amount'] },
  { webId: 'hue', xmlIds: ['absent.hueshift', 'com.alightcreative.effects.hueshift'], prop: 'hue', altProps: ['angle'] },
  { webId: 'blur', xmlIds: ['absent.gaussianblur', 'com.alightcreative.effects.gaussianblurplus', 'com.alightcreative.effects.gaussianblur'], prop: 'strength', altProps: ['radius', 'blur'] },
  { webId: 'glow', xmlIds: ['absent.glow', 'com.alightcreative.effects.glow'], prop: 'intensity', altProps: ['glow', 'amount'] },
  { webId: 'rgbSplit', xmlIds: ['absent.rgbsplit', 'com.alightcreative.effects.rgbshift2'], prop: 'distance', altProps: ['amount', 'strength'] },
  { webId: 'vignette', xmlIds: ['absent.vignette', 'com.alightcreative.effects.vignette'], prop: 'intensity', altProps: ['amount', 'size'] },
];

// ============================================================================
// Importer: Aether / Alight Motion .xml -> Web Studio Project
// ============================================================================

function importTrackKeyframes(el, durationMs, extractor) {
  if (!el) return null;
  const kfs = childrenByName(el, 'kf')
    .map((n) => ({
      t: clamp(Number(n.attrs.t) || 0, 0, 1),
      v: n.attrs.v ?? '',
      e: n.attrs.e || null,
    }))
    .sort((a, b) => a.t - b.t);
  if (kfs.length === 0) return null;

  return kfs.map((k, idx) => ({
    id: uid('kf'),
    timeMs: Math.round(k.t * durationMs),
    value: extractor(k.v),
    easing: idx < kfs.length - 1 ? parseXmlEasing(kfs[idx + 1].e) : [...EASING_PRESETS.linear],
  }));
}

export function parseAetherXml(xmlText, opts = {}) {
  const sceneNode = parseXmlTree(xmlText);
  if (!sceneNode || sceneNode.name !== 'scene') {
    throw new Error('Invalid Aether XML: missing <scene> root element');
  }

  const warnings = [];
  const width = clamp(parseInt(sceneNode.attrs.width, 10) || 1080, 16, 4096);
  const height = clamp(parseInt(sceneNode.attrs.height, 10) || 1080, 16, 4096);
  const fps = clamp(parseInt(sceneNode.attrs.fps, 10) || 30, 1, 120);
  const rawTotalTime = parseInt(sceneNode.attrs.totalTime || sceneNode.attrs.duration, 10);
  const bgColor = xmlColorToCss(sceneNode.attrs.bgcolor, '#0E0F12');
  const title = (sceneNode.attrs.title || 'Imported XML').trim() || 'Imported XML';

  const mediaDeclMap = new Map();
  for (const m of childrenByName(sceneNode, 'media')) {
    if (m.attrs.uri) mediaDeclMap.set(m.attrs.uri, m.attrs);
  }

  const layerTags = new Set(['shape', 'text', 'image', 'video', 'audio', 'drawing', 'embedScene', 'camera', 'nullobj', 'model', 'light']);
  const layers = [];
  let maxEndMs = 0;

  for (const node of sceneNode.children) {
    if (!layerTags.has(node.name)) continue;

    if (node.name === 'camera' || node.name === 'light' || node.name === 'model' || node.name === 'drawing' || node.name === 'embedScene' || node.name === 'nullobj') {
      warnings.push(`Skipped Android-only layer <${node.name}> "${node.attrs.label || node.attrs.id || ''}"`);
      continue;
    }

    const startMs = Math.max(0, parseInt(node.attrs.startTime, 10) || 0);
    const endMs = Math.max(startMs + 100, parseInt(node.attrs.endTime, 10) || startMs + 4000);
    const durationMs = Math.max(100, endMs - startMs);
    if (endMs > maxEndMs) maxEndMs = endMs;

    const fillType = node.attrs.fillType || 'none';
    const mediaUri = node.attrs.fillVideo || node.attrs.fillImage || node.attrs.src || '';
    const mediaDecl = mediaUri ? mediaDeclMap.get(mediaUri) : null;

    let layerType = 'shape';
    if (node.name === 'audio') layerType = 'audio';
    else if (node.name === 'text') layerType = 'text';
    else if (node.name === 'video' || node.attrs.fillVideo) layerType = 'video';
    else if (node.name === 'image' || node.attrs.fillImage) layerType = 'image';
    else if (fillType === 'media' && mediaUri) {
      layerType = /\.(mp4|m4v|mov|webm|mkv)$/i.test(mediaUri) ? 'video' : 'image';
    }

    const blendRaw = (node.attrs.blending || 'normal').toLowerCase();
    const blendMode = XML_TO_WEB_BLEND[blendRaw] || 'source-over';
    if (node.attrs.blending && !XML_TO_WEB_BLEND[blendRaw]) {
      warnings.push(`Unsupported blend mode "${node.attrs.blending}" on "${node.attrs.label || layerType}", defaulted to Normal`);
    }

    const transformNode = childByName(node, 'transform');
    const explicit3d = node.attrs.threeD;
    const is3d = explicit3d === 'true' ? true : explicit3d === 'false' ? false : hasSpatialTracks(transformNode);

    const layer = createLayer(layerType, {
      name: node.attrs.label || mediaDecl?.filename || leafFilename(mediaUri) || layerType.toUpperCase(),
      startMs,
      endMs,
      mediaOffsetMs: Math.max(0, parseInt(node.attrs.inTime, 10) || 0),
      mediaDurationMs: Math.max(durationMs, parseInt(node.attrs.outTime || mediaDecl?.duration, 10) || durationMs),
      width: parseInt(node.attrs.width || mediaDecl?.width, 10) || (layerType === 'text' ? 820 : layerType === 'shape' ? 360 : width),
      height: parseInt(node.attrs.height || mediaDecl?.height, 10) || (layerType === 'text' ? 200 : layerType === 'shape' ? 360 : height),
      visible: node.attrs.hidden !== 'true',
      locked: node.attrs.lock === 'all',
      blendMode,
      is3d,
      sourceFps: Number(mediaDecl?.fps || fps) || 30,
      speed: clamp(Number(node.attrs.speed) || 1, 0.05, 8),
      timeInterp: parseTimeInterp(node.attrs.timeInterp),
      flowQuality: parseFlowQuality(node.attrs.flowQuality),
      flowMotionBlur: parseFlowMotionBlur(node.attrs.flowMotionBlur),
    });

    if (layerType === 'video' || layerType === 'image' || layerType === 'audio') {
      const fileName = mediaDecl?.filename || leafFilename(mediaUri) || `${layer.name}.${layerType === 'audio' ? 'm4a' : layerType === 'image' ? 'png' : 'mp4'}`;
      const matched = opts.existingMediaByName?.get?.(fileName.toLowerCase());
      if (matched) {
        layer.mediaId = matched.id;
        layer.missingMediaName = null;
      } else {
        layer.mediaId = null;
        layer.missingMediaName = fileName;
        warnings.push(`Missing media "${fileName}" on "${layer.name}"`);
      }
    }

    // Speed Map / Speed Curve
    const speedMapNode = childByName(node, 'speedMap');
    if (speedMapNode) {
      const speedKfs = childrenByName(speedMapNode, 'kf')
        .map((k) => ({ t: Number(k.attrs.t), speed: Number(k.attrs.v) }))
        .filter((k) => Number.isFinite(k.t) && Number.isFinite(k.speed))
        .sort((a, b) => a.t - b.t);
      if (speedKfs.length >= 2) {
        const minT = speedKfs[0].t;
        const maxT = speedKfs[speedKfs.length - 1].t;
        const normalizeNeeded = maxT > 1.05 || minT < 0;
        const span = Math.max(1e-6, maxT - minT);
        layer.speedCurve = speedKfs.map((k) => ({
          t: clamp(normalizeNeeded ? (k.t - minT) / span : k.t, 0, 1),
          speed: clamp(k.speed, 0.05, 8),
        }));
        layer.speedCurveId = node.attrs.speedCurveId || 'custom';
      } else if (speedMapNode.attrs.value != null) {
        const sv = Number(speedMapNode.attrs.value);
        if (Number.isFinite(sv) && sv > 0) layer.speed = clamp(sv, 0.05, 8);
      }
    }

    // Transform tracks
    if (transformNode) {
      const locEl = childByName(transformNode, 'location');
      if (locEl) {
        const locStatic = parseNums(locEl.attrs.value, [width * 0.5, height * 0.5, 0]);
        const locKfs = childrenByName(locEl, 'kf');
        if (locKfs.length > 0) {
          layer.keyframes.posX = importTrackKeyframes(locEl, durationMs, (v) => parseNums(v, locStatic)[0] - width * 0.5);
          layer.keyframes.posY = importTrackKeyframes(locEl, durationMs, (v) => parseNums(v, locStatic)[1] - height * 0.5);
          const zKeys = importTrackKeyframes(locEl, durationMs, (v) => parseNums(v, locStatic)[2]);
          if (zKeys.some((k) => Math.abs(k.value) > 1e-4) || is3d) {
            layer.keyframes.posZ = zKeys;
          }
          layer.transform.posX = layer.keyframes.posX[0].value;
          layer.transform.posY = layer.keyframes.posY[0].value;
          layer.transform.posZ = zKeys[0].value;
        } else {
          layer.transform.posX = locStatic[0] - width * 0.5;
          layer.transform.posY = locStatic[1] - height * 0.5;
          layer.transform.posZ = locStatic[2];
        }
      }

      const scaleEl = childByName(transformNode, 'scale');
      if (scaleEl) {
        const scStatic = parseNums(scaleEl.attrs.value, [1, 1]);
        if (childrenByName(scaleEl, 'kf').length > 0) {
          layer.keyframes.scaleX = importTrackKeyframes(scaleEl, durationMs, (v) => parseNums(v, scStatic)[0]);
          layer.keyframes.scaleY = importTrackKeyframes(scaleEl, durationMs, (v) => parseNums(v, scStatic)[1]);
          layer.transform.scaleX = layer.keyframes.scaleX[0].value;
          layer.transform.scaleY = layer.keyframes.scaleY[0].value;
        } else {
          layer.transform.scaleX = scStatic[0];
          layer.transform.scaleY = scStatic[1];
        }
      }

      const rotEl = childByName(transformNode, 'rotation');
      if (rotEl) {
        const rStatic = parseNums(rotEl.attrs.value, [0])[0];
        if (childrenByName(rotEl, 'kf').length > 0) {
          layer.keyframes.rotation = importTrackKeyframes(rotEl, durationMs, (v) => -parseNums(v, [rStatic])[0]);
          layer.transform.rotation = layer.keyframes.rotation[0].value;
        } else {
          layer.transform.rotation = -rStatic;
        }
      }

      const tiltEl = childByName(transformNode, 'tilt');
      if (tiltEl) {
        const tiltStatic = parseNums(tiltEl.attrs.value, [0, 0]);
        if (childrenByName(tiltEl, 'kf').length > 0) {
          layer.keyframes.rotX = importTrackKeyframes(tiltEl, durationMs, (v) => parseNums(v, tiltStatic)[0]);
          layer.keyframes.rotY = importTrackKeyframes(tiltEl, durationMs, (v) => parseNums(v, tiltStatic)[1]);
          layer.transform.rotX = layer.keyframes.rotX[0].value;
          layer.transform.rotY = layer.keyframes.rotY[0].value;
        } else {
          layer.transform.rotX = tiltStatic[0];
          layer.transform.rotY = tiltStatic[1];
        }
      }

      const opEl = childByName(transformNode, 'opacity');
      if (opEl) {
        const opStatic = clamp(parseNums(opEl.attrs.value, [1])[0], 0, 1);
        if (childrenByName(opEl, 'kf').length > 0) {
          layer.keyframes.opacity = importTrackKeyframes(opEl, durationMs, (v) => clamp(parseNums(v, [opStatic])[0], 0, 1));
          layer.transform.opacity = layer.keyframes.opacity[0].value;
        } else {
          layer.transform.opacity = opStatic;
        }
      }
    }

    // Text / Shape / Audio specifics
    if (layerType === 'text') {
      const contentEl = childByName(node, 'content');
      const txtVal = contentEl?.text || node.attrs.text || node.text || layer.name;
      layer.text.content = txtVal;
      if (node.attrs.fontSize) layer.text.fontSize = clamp(Number(node.attrs.fontSize) || 76, 12, 320);
      if (node.attrs.fontWeight) layer.text.fontWeight = node.attrs.fontWeight;
      if (node.attrs.align) layer.text.align = node.attrs.align;
      const fillColEl = childByName(node, 'fillColor');
      const rawCol = fillColEl?.attrs.value || node.attrs.color;
      if (rawCol) layer.text.color = xmlColorToCss(rawCol, '#FFFFFF');
    } else if (layerType === 'shape') {
      const sAttr = (node.attrs.s || '').toLowerCase();
      layer.shape.kind = sAttr.includes('circle') || sAttr.includes('ellipse')
        ? 'circle'
        : sAttr.includes('round')
          ? 'roundedRect'
          : 'rect';
      const fillColEl = childByName(node, 'fillColor');
      const rawCol = fillColEl?.attrs.value || node.attrs.fillColor;
      if (rawCol) layer.shape.fill = xmlColorToCss(rawCol, '#00E89B');
      const radProp = childrenByName(node, 'property').find((p) => p.attrs.name === 'cornerRadius');
      if (radProp?.attrs.value != null) layer.shape.cornerRadius = Math.max(0, Number(radProp.attrs.value) || 0);
      if (node.attrs.cornerRadius != null) layer.shape.cornerRadius = Math.max(0, Number(node.attrs.cornerRadius) || 0);
    } else if (layerType === 'audio') {
      if (node.attrs.volume != null) layer.audio.volume = clamp(Number(node.attrs.volume) || 1, 0, 2);
      if (node.attrs.fadeIn != null) layer.audio.fadeInMs = Math.max(0, Number(node.attrs.fadeIn) || 0);
      if (node.attrs.fadeOut != null) layer.audio.fadeOutMs = Math.max(0, Number(node.attrs.fadeOut) || 0);
    }

    // Effects
    const enabledSet = new Set();
    for (const fxNode of childrenByName(node, 'effect')) {
      const fxId = (fxNode.attrs.id || '').toLowerCase();
      const mapping = EFFECT_XML_MAP.find((m) => m.xmlIds.includes(fxId));
      if (!mapping) {
        warnings.push(`Ignored Android-only effect "${fxNode.attrs.id || 'unknown'}"`);
        continue;
      }
      const props = childrenByName(fxNode, 'property');
      const propEl = props.find((p) => p.attrs.name === mapping.prop)
        || props.find((p) => mapping.altProps.includes(p.attrs.name))
        || props[0];
      if (!propEl) continue;

      enabledSet.add(mapping.webId);
      if (childrenByName(propEl, 'kf').length > 0) {
        const kfs = importTrackKeyframes(propEl, durationMs, (v) => Number(v) || 0);
        layer.keyframes[`fx_${mapping.webId}`] = kfs;
        layer.effects[mapping.webId] = kfs[0].value;
      } else if (propEl.attrs.value != null) {
        layer.effects[mapping.webId] = Number(propEl.attrs.value) || 0;
      }
    }
    layer.enabledEffects = [...enabledSet];

    layers.push(layer);
  }

  const project = {
    ...createProject({
      name: title,
      fps,
      durationMs: Math.max(1000, Number.isFinite(rawTotalTime) && rawTotalTime > 0 ? rawTotalTime : maxEndMs || 8000),
      bgColor,
    }),
    width,
    height,
    layers,
  };

  return { project, warnings };
}

// ============================================================================
// Serializer: Web Studio Project -> Aether-Compatible .xml
// ============================================================================

function serializeTrackXml(tagName, keyframes, staticValue, durationMs, formatter, indent = '      ') {
  if (!Array.isArray(keyframes) || keyframes.length === 0) {
    return `${indent}<${tagName} value="${escapeXml(formatter(staticValue))}" />`;
  }
  const dur = Math.max(1, durationMs);
  const lines = [`${indent}<${tagName}>`];
  for (let i = 0; i < keyframes.length; i++) {
    const kf = keyframes[i];
    const t = clamp((kf.timeMs || 0) / dur, 0, 1).toFixed(6);
    const v = formatter(kf.value);
    const easeAttr = i > 0 ? formatXmlEasing(keyframes[i - 1].easing) : null;
    lines.push(
      `${indent}  <kf t="${t}" v="${escapeXml(v)}"${easeAttr ? ` e="${escapeXml(easeAttr)}"` : ''} />`
    );
  }
  lines.push(`${indent}</${tagName}>`);
  return lines.join('\n');
}

function mergeVectorKeyframes(channels, defaults, durationMs) {
  const times = new Set();
  for (const list of channels) {
    if (Array.isArray(list)) {
      for (const kf of list) times.add(kf.timeMs || 0);
    }
  }
  if (times.size === 0) return null;

  const sortedTimes = [...times].sort((a, b) => a - b);
  return sortedTimes.map((timeMs) => {
    const vals = channels.map((list, idx) => {
      if (!Array.isArray(list) || list.length === 0) return defaults[idx];
      const exact = list.find((k) => Math.abs((k.timeMs || 0) - timeMs) <= 1);
      if (exact) return exact.value;
      // Linear fallback between surrounding keys when merging disparate channels
      if (timeMs <= list[0].timeMs) return list[0].value;
      if (timeMs >= list[list.length - 1].timeMs) return list[list.length - 1].value;
      const next = list.findIndex((k) => k.timeMs > timeMs);
      const a = list[next - 1];
      const b = list[next];
      const u = (timeMs - a.timeMs) / Math.max(1, b.timeMs - a.timeMs);
      return a.value + (b.value - a.value) * u;
    });
    const easingSource = channels
      .map((list) => list?.find((k) => Math.abs((k.timeMs || 0) - timeMs) <= 1))
      .find((k) => k?.easing);
    return {
      timeMs,
      value: vals,
      easing: easingSource?.easing || EASING_PRESETS.linear,
    };
  });
}

function fmtNum(n) {
  return Number((Number.isFinite(n) ? n : 0).toFixed(4)).toString();
}

export function serializeAetherXml(project, mediaRecords = []) {
  const p = project || createProject();
  const width = Math.round(p.width || 1080);
  const height = Math.round(p.height || 1920);
  const fps = Math.round(p.fps || 30);
  const totalTime = Math.round(p.durationMs || 8000);
  const bg = cssColorToXml(p.bgColor || '#0E0F12');

  const mediaById = new Map();
  if (mediaRecords instanceof Map) {
    for (const [k, v] of mediaRecords.entries()) {
      mediaById.set(k, v?.record || v);
    }
  } else if (Array.isArray(mediaRecords)) {
    for (const m of mediaRecords) {
      if (m?.id) mediaById.set(m.id, m);
    }
  }

  const lines = [
    '<?xml version="1.0" encoding="UTF-8"?>',
    `<scene title="${escapeXml(p.name || 'Aether Project')}" width="${width}" height="${height}" exportWidth="${width}" exportHeight="${height}" fps="${fps}" totalTime="${totalTime}" bgcolor="${escapeXml(bg)}" amver="1002592" am="app.absentmotion" amplatform="web">`,
  ];

  // Media declarations
  const declaredUris = new Set();
  const layerMediaUri = new Map();
  for (const layer of p.layers || []) {
    if (layer.type !== 'video' && layer.type !== 'image' && layer.type !== 'audio') continue;
    const rec = layer.mediaId ? mediaById.get(layer.mediaId) : null;
    const rawName = rec?.name || layer.missingMediaName || `${layer.name || layer.type}.${layer.type === 'audio' ? 'm4a' : layer.type === 'image' ? 'png' : 'mp4'}`;
    const uri = `media://${rawName}`;
    layerMediaUri.set(layer.id, { uri, rec, rawName });
    if (!declaredUris.has(uri)) {
      declaredUris.add(uri);
      lines.push(
        `  <media uri="${escapeXml(uri)}" filename="${escapeXml(rawName)}" width="${Math.round(rec?.width || layer.width || width)}" height="${Math.round(rec?.height || layer.height || height)}" duration="${Math.round(rec?.durationMs || layer.mediaDurationMs || 4000)}" fps="${Math.round(layer.sourceFps || fps)}" />`
      );
    }
  }

  // Layers
  (p.layers || []).forEach((layer, index) => {
    const startMs = Math.round(layer.startMs || 0);
    const endMs = Math.max(startMs + 100, Math.round(layer.endMs || startMs + 4000));
    const durMs = endMs - startMs;
    const tag = layer.type === 'text' ? 'text' : layer.type === 'audio' ? 'audio' : 'shape';

    const attrs = {
      id: `${index + 1}`,
      label: layer.name || layer.type,
      startTime: `${startMs}`,
      endTime: `${endMs}`,
      width: `${Math.round(layer.width || width)}`,
      height: `${Math.round(layer.height || height)}`,
    };
    if (layer.visible === false) attrs.hidden = 'true';
    if (layer.locked) attrs.lock = 'all';
    if (layer.blendMode && layer.blendMode !== 'source-over') {
      attrs.blending = WEB_TO_XML_BLEND[layer.blendMode] || 'normal';
    }

    if (layer.type === 'video' || layer.type === 'image') {
      const mInfo = layerMediaUri.get(layer.id);
      attrs.s = '.rect';
      attrs.fillType = 'media';
      attrs.mediaFillMode = 'fill';
      if (layer.type === 'video') {
        attrs.fillVideo = mInfo.uri;
        attrs.inTime = `${Math.round(layer.mediaOffsetMs || 0)}`;
        attrs.outTime = `${Math.round(layer.mediaDurationMs || durMs)}`;
        if (Math.abs((layer.speed ?? 1) - 1) > 1e-4) attrs.speed = fmtNum(layer.speed);
        const ti = formatTimeInterpXml(layer.timeInterp);
        if (ti) attrs.timeInterp = ti;
        if (layer.flowQuality && layer.flowQuality !== 'medium') attrs.flowQuality = layer.flowQuality;
        if (layer.flowMotionBlur && layer.flowMotionBlur !== 'off') attrs.flowMotionBlur = layer.flowMotionBlur;
        if (layer.speedCurveId && layer.speedCurveId !== 'none') attrs.speedCurveId = layer.speedCurveId;
      } else {
        attrs.fillImage = mInfo.uri;
      }
    } else if (layer.type === 'shape') {
      const sk = layer.shape?.kind || 'roundedRect';
      attrs.s = sk === 'circle' ? '.circle' : sk === 'rect' ? '.rect' : '.roundrect';
      attrs.fillType = 'color';
      if (layer.shape?.cornerRadius != null) attrs.cornerRadius = fmtNum(layer.shape.cornerRadius);
    } else if (layer.type === 'text') {
      attrs.fontSize = `${Math.round(layer.text?.fontSize || 76)}`;
      attrs.fontWeight = `${layer.text?.fontWeight || '700'}`;
      attrs.align = layer.text?.align || 'center';
    } else if (layer.type === 'audio') {
      const mInfo = layerMediaUri.get(layer.id);
      if (mInfo) attrs.src = mInfo.uri;
      attrs.inTime = `${Math.round(layer.mediaOffsetMs || 0)}`;
      attrs.volume = fmtNum(layer.audio?.volume ?? 1);
      attrs.fadeIn = `${Math.round(layer.audio?.fadeInMs ?? 0)}`;
      attrs.fadeOut = `${Math.round(layer.audio?.fadeOutMs ?? 0)}`;
    }

    if (layer.type !== 'audio') {
      attrs.threeD = layer.is3d ? 'true' : 'false';
    }

    const attrStr = Object.entries(attrs)
      .map(([k, v]) => `${k}="${escapeXml(v)}"`)
      .join(' ');
    lines.push(`  <${tag} ${attrStr}>`);

    if (layer.type === 'text') {
      lines.push(`    <content>${escapeXml(layer.text?.content || '')}</content>`);
      lines.push(`    <fillColor value="${escapeXml(cssColorToXml(layer.text?.color || '#FFFFFF'))}" />`);
    } else if (layer.type === 'shape') {
      lines.push(`    <fillColor value="${escapeXml(cssColorToXml(layer.shape?.fill || '#00E89B'))}" />`);
    }

    if (layer.type === 'video' && Array.isArray(layer.speedCurve) && layer.speedCurve.length >= 2) {
      lines.push('    <speedMap>');
      for (const pt of layer.speedCurve) {
        lines.push(`      <kf t="${clamp(pt.t, 0, 1).toFixed(6)}" v="${fmtNum(pt.speed)}" />`);
      }
      lines.push('    </speedMap>');
    }

    if (layer.type !== 'audio') {
      const tr = layer.transform || {};
      const kf = layer.keyframes || {};
      lines.push('    <transform>');

      const locKfs = mergeVectorKeyframes(
        [kf.posX, kf.posY, kf.posZ],
        [tr.posX ?? 0, tr.posY ?? 0, tr.posZ ?? 0],
        durMs
      );
      lines.push(
        serializeTrackXml(
          'location',
          locKfs,
          [tr.posX ?? 0, tr.posY ?? 0, tr.posZ ?? 0],
          durMs,
          (v) => `${fmtNum(v[0] + width * 0.5)},${fmtNum(v[1] + height * 0.5)},${fmtNum(v[2])}`
        )
      );

      const scaleKfs = mergeVectorKeyframes(
        [kf.scaleX, kf.scaleY],
        [tr.scaleX ?? 1, tr.scaleY ?? 1],
        durMs
      );
      lines.push(
        serializeTrackXml(
          'scale',
          scaleKfs,
          [tr.scaleX ?? 1, tr.scaleY ?? 1],
          durMs,
          (v) => `${fmtNum(v[0])},${fmtNum(v[1])}`
        )
      );

      lines.push(
        serializeTrackXml(
          'rotation',
          kf.rotation,
          tr.rotation ?? 0,
          durMs,
          (v) => fmtNum(-v)
        )
      );

      const tiltKfs = mergeVectorKeyframes(
        [kf.rotX, kf.rotY],
        [tr.rotX ?? 0, tr.rotY ?? 0],
        durMs
      );
      if (layer.is3d || tiltKfs || Math.abs(tr.rotX ?? 0) > 1e-4 || Math.abs(tr.rotY ?? 0) > 1e-4) {
        lines.push(
          serializeTrackXml(
            'tilt',
            tiltKfs,
            [tr.rotX ?? 0, tr.rotY ?? 0],
            durMs,
            (v) => `${fmtNum(v[0])},${fmtNum(v[1])}`
          )
        );
      }

      lines.push(
        serializeTrackXml(
          'opacity',
          kf.opacity,
          tr.opacity ?? 1,
          durMs,
          (v) => fmtNum(v)
        )
      );

      lines.push('    </transform>');

      // Active effects
      const enabled = new Set(layer.enabledEffects || []);
      for (const mapping of EFFECT_XML_MAP) {
        const fxKeys = kf[`fx_${mapping.webId}`];
        const staticVal = layer.effects?.[mapping.webId] ?? 0;
        if (!enabled.has(mapping.webId) && !fxKeys && Math.abs(staticVal) <= 1e-4) continue;
        lines.push(`    <effect id="${mapping.xmlIds[0]}">`);
        lines.push(
          serializeTrackXml(
            'property',
            fxKeys,
            staticVal,
            durMs,
            (v) => fmtNum(v),
            '      '
          ).replace('<property', `<property name="${mapping.prop}" type="float"`)
        );
        lines.push('    </effect>');
      }
    }

    lines.push(`  </${tag}>`);
  });

  lines.push('</scene>');
  return lines.join('\n');
}
