import { createLayer, uid } from './model.js';
import { openDB, reqPromise, saveMediaRecord, txPromise } from './storage.js';

export const CLIP_CATEGORIES = [
  { id: 'clip', label: 'Clip' },
  { id: 'twixtor', label: 'Twixtor' },
  { id: 'overlay', label: 'Overlay' },
  { id: 'element', label: 'Element' },
];

const VALID_CATEGORIES = new Set(CLIP_CATEGORIES.map((c) => c.id));

function createIndexedDbClipStore() {
  return {
    async listEntries() {
      const db = await openDB();
      const tx = db.transaction('clipLibrary', 'readonly');
      const items = await reqPromise(tx.objectStore('clipLibrary').getAll());
      db.close();
      return items || [];
    },
    async getEntry(id) {
      const db = await openDB();
      const tx = db.transaction('clipLibrary', 'readonly');
      const item = await reqPromise(tx.objectStore('clipLibrary').get(id));
      db.close();
      return item || null;
    },
    async putEntry(entry) {
      const db = await openDB();
      const tx = db.transaction('clipLibrary', 'readwrite');
      tx.objectStore('clipLibrary').put(entry);
      await txPromise(tx);
      db.close();
      return entry;
    },
    async deleteEntry(id) {
      const db = await openDB();
      const tx = db.transaction('clipLibrary', 'readwrite');
      tx.objectStore('clipLibrary').delete(id);
      await txPromise(tx);
      db.close();
    },
    async getMedia(mediaId) {
      if (!mediaId) return null;
      const db = await openDB();
      const tx = db.transaction('clipMedia', 'readonly');
      const item = await reqPromise(tx.objectStore('clipMedia').get(mediaId));
      db.close();
      return item || null;
    },
    async putMedia(mediaRec) {
      const db = await openDB();
      const tx = db.transaction('clipMedia', 'readwrite');
      tx.objectStore('clipMedia').put(mediaRec);
      await txPromise(tx);
      db.close();
      return mediaRec;
    },
    async deleteMedia(mediaId) {
      if (!mediaId) return;
      const db = await openDB();
      const tx = db.transaction('clipMedia', 'readwrite');
      tx.objectStore('clipMedia').delete(mediaId);
      await txPromise(tx);
      db.close();
    },
  };
}

let activeStore = createIndexedDbClipStore();

export function setClipLibraryStore(customStore) {
  activeStore = customStore || createIndexedDbClipStore();
}

export function createMemoryClipStore() {
  const entries = new Map();
  const media = new Map();
  return {
    entries,
    media,
    async listEntries() {
      return [...entries.values()].map((e) => JSON.parse(JSON.stringify(e)));
    },
    async getEntry(id) {
      const item = entries.get(id);
      return item ? JSON.parse(JSON.stringify(item)) : null;
    },
    async putEntry(entry) {
      entries.set(entry.id, JSON.parse(JSON.stringify(entry)));
      return entry;
    },
    async deleteEntry(id) {
      entries.delete(id);
    },
    async getMedia(mediaId) {
      return media.get(mediaId) || null;
    },
    async putMedia(mediaRec) {
      media.set(mediaRec.id, mediaRec);
      return mediaRec;
    },
    async deleteMedia(mediaId) {
      media.delete(mediaId);
    },
  };
}

export function detectHasTwixtor(layer) {
  if (!layer) return false;
  if (layer.timeInterp && layer.timeInterp !== 'off') return true;
  if (Math.abs((layer.speed ?? 1) - 1) > 1e-4) return true;
  if (layer.speedCurveId && layer.speedCurveId !== 'none') return true;
  if (Array.isArray(layer.speedCurve) && layer.speedCurve.length >= 2) {
    if (layer.speedCurve.some((pt) => Math.abs((pt.speed ?? 1) - 1) > 1e-4)) return true;
  }
  return false;
}

export function defaultCategoryForLayer(layer) {
  if (detectHasTwixtor(layer)) return 'twixtor';
  if (layer?.type === 'text' || layer?.type === 'shape') return 'element';
  if (layer?.blendMode && layer.blendMode !== 'source-over') return 'overlay';
  return 'clip';
}

function normalizeCategory(category, fallback = 'clip') {
  return VALID_CATEGORIES.has(category) ? category : fallback;
}

function normalizeTags(tags) {
  if (!Array.isArray(tags)) return [];
  const out = [];
  const seen = new Set();
  for (const raw of tags) {
    const t = String(raw || '').trim();
    if (!t) continue;
    const key = t.toLowerCase();
    if (!seen.has(key)) {
      seen.add(key);
      out.push(t);
    }
  }
  return out;
}

function cloneLayerDataLossless(layer) {
  const cloned = JSON.parse(JSON.stringify(layer));
  const dur = Math.max(100, (cloned.endMs ?? 4000) - (cloned.startMs ?? 0));
  cloned.startMs = 0;
  cloned.endMs = dur;
  return cloned;
}

export async function saveLayerToLibrary(project, layer, mediaBlobOrRecord, opts = {}) {
  if (!layer) throw new Error('No layer selected');
  const hasTwixtor = detectHasTwixtor(layer);
  const category = normalizeCategory(opts.category, defaultCategoryForLayer(layer));
  const name = String(opts.name || layer.name || 'Saved Clip').trim() || 'Saved Clip';
  const tags = normalizeTags(opts.tags);

  const clonedLayer = cloneLayerDataLossless(layer);
  const durationMs = Math.max(100, clonedLayer.endMs - clonedLayer.startMs);

  let clipMediaId = null;
  let mediaMeta = null;
  const rawBlob = mediaBlobOrRecord?.blob || (mediaBlobOrRecord instanceof Blob || (mediaBlobOrRecord && typeof mediaBlobOrRecord.size === 'number') ? mediaBlobOrRecord : null);

  if (rawBlob) {
    clipMediaId = uid('cmed');
    const type = mediaBlobOrRecord?.type || layer.type || 'video';
    mediaMeta = {
      name: mediaBlobOrRecord?.name || name,
      type,
      mime: mediaBlobOrRecord?.mime || rawBlob.type || '',
      width: mediaBlobOrRecord?.width || layer.width || project?.width || 1080,
      height: mediaBlobOrRecord?.height || layer.height || project?.height || 1920,
      durationMs: mediaBlobOrRecord?.durationMs || layer.mediaDurationMs || durationMs,
    };
    await activeStore.putMedia({
      id: clipMediaId,
      ...mediaMeta,
      blob: rawBlob,
      createdAt: Date.now(),
    });
    clonedLayer.mediaId = clipMediaId;
  }

  const now = Date.now();
  const entry = {
    id: uid('clip'),
    name,
    category,
    favorite: Boolean(opts.favorite),
    tags,
    durationMs,
    width: mediaMeta?.width || layer.width || project?.width || 1080,
    height: mediaMeta?.height || layer.height || project?.height || 1920,
    fps: Number(layer.sourceFps || project?.fps || 30),
    hasTwixtor,
    mediaId: clipMediaId,
    mediaMeta,
    layerData: clonedLayer,
    thumbDataUrl: opts.thumbDataUrl || mediaBlobOrRecord?.thumbDataUrl || null,
    createdAt: now,
    lastUsedAt: now,
    useCount: 0,
  };

  await activeStore.putEntry(entry);
  return entry;
}

export async function importMediaToLibrary(fileMeta, opts = {}) {
  const type = fileMeta.type || 'video';
  const durationMs = Math.max(500, Math.round(fileMeta.durationMs || 4000));
  const width = fileMeta.width || 1080;
  const height = fileMeta.height || 1920;
  const rawName = (opts.name || fileMeta.name || 'Imported Clip').replace(/\.[^.]+$/, '').trim() || 'Imported Clip';

  const layer = createLayer(type, {
    name: rawName,
    startMs: 0,
    endMs: Math.min(30000, durationMs),
    mediaDurationMs: durationMs,
    width,
    height,
    sourceFps: opts.fps || 30,
  });

  return saveLayerToLibrary(null, layer, fileMeta, {
    name: rawName,
    category: normalizeCategory(opts.category, type === 'audio' ? 'clip' : 'clip'),
    tags: opts.tags,
    thumbDataUrl: opts.thumbDataUrl || fileMeta.thumbDataUrl || null,
  });
}

export async function listLibraryClips({
  category = 'all',
  query = '',
  favoritesOnly = false,
  sort = 'recent',
} = {}) {
  const all = await activeStore.listEntries();
  const q = String(query || '').trim().toLowerCase();
  const cat = category && category !== 'all' ? category : null;

  const filtered = all.filter((item) => {
    if (cat && item.category !== cat) return false;
    if (favoritesOnly && !item.favorite) return false;
    if (q) {
      const nameHit = (item.name || '').toLowerCase().includes(q);
      const tagHit = Array.isArray(item.tags) && item.tags.some((t) => String(t).toLowerCase().includes(q));
      if (!nameHit && !tagHit) return false;
    }
    return true;
  });

  filtered.sort((a, b) => {
    if (sort === 'name') {
      return (a.name || '').localeCompare(b.name || '') || (b.createdAt || 0) - (a.createdAt || 0);
    }
    if (sort === 'duration') {
      return (b.durationMs || 0) - (a.durationMs || 0) || (a.name || '').localeCompare(b.name || '');
    }
    if (sort === 'mostUsed') {
      return (b.useCount || 0) - (a.useCount || 0) || (b.lastUsedAt || 0) - (a.lastUsedAt || 0);
    }
    const ta = Math.max(a.lastUsedAt || 0, a.createdAt || 0);
    const tb = Math.max(b.lastUsedAt || 0, b.createdAt || 0);
    return tb - ta || (a.name || '').localeCompare(b.name || '');
  });

  return filtered;
}

export async function getLibraryClip(id) {
  return activeStore.getEntry(id);
}

export async function renameClip(id, name) {
  const entry = await activeStore.getEntry(id);
  if (!entry) return null;
  const clean = String(name || '').trim();
  if (!clean) return entry;
  entry.name = clean;
  await activeStore.putEntry(entry);
  return entry;
}

export async function setClipCategory(id, category) {
  const entry = await activeStore.getEntry(id);
  if (!entry) return null;
  entry.category = normalizeCategory(category, entry.category);
  await activeStore.putEntry(entry);
  return entry;
}

export async function toggleClipFavorite(id) {
  const entry = await activeStore.getEntry(id);
  if (!entry) return null;
  entry.favorite = !entry.favorite;
  await activeStore.putEntry(entry);
  return entry;
}

export async function duplicateClip(id) {
  const entry = await activeStore.getEntry(id);
  if (!entry) return null;
  const now = Date.now();
  const copy = {
    ...JSON.parse(JSON.stringify(entry)),
    id: uid('clip'),
    name: `${entry.name} Copy`,
    favorite: false,
    createdAt: now,
    lastUsedAt: now,
    useCount: 0,
  };
  await activeStore.putEntry(copy);
  return copy;
}

/**
 * Orphan-safe delete: removes clipLibrary entry and only deletes clipMedia blob
 * when no other clipLibrary entry still references the same mediaId.
 */
export async function deleteClip(id) {
  const entry = await activeStore.getEntry(id);
  if (!entry) return false;
  await activeStore.deleteEntry(id);

  if (entry.mediaId) {
    const remaining = await activeStore.listEntries();
    const stillReferenced = remaining.some((other) => other.id !== id && other.mediaId === entry.mediaId);
    if (!stillReferenced) {
      await activeStore.deleteMedia(entry.mediaId);
    }
  }
  return true;
}

/**
 * Builds a ready-to-insert project layer from a library entry:
 * - Assigns a fresh unique layer ID (safe for inserting the same clip multiple times)
 * - Shifts startMs/endMs to insertAtMs
 * - Copies managed clipMedia blob into the target project's media store if needed
 */
export async function buildInsertableLayer(entry, insertAtMs = 0, existingLayerIds = [], opts = {}) {
  if (!entry || !entry.layerData) throw new Error('Invalid library clip');
  const taken = new Set(existingLayerIds || []);
  let newLayerId = uid('layer');
  while (taken.has(newLayerId)) {
    newLayerId = uid('layer');
  }

  const layer = JSON.parse(JSON.stringify(entry.layerData));
  const origDur = Math.max(100, (layer.endMs ?? entry.durationMs ?? 4000) - (layer.startMs ?? 0));
  const startMs = Math.max(0, Math.round(insertAtMs || 0));
  layer.id = newLayerId;
  layer.startMs = startMs;
  layer.endMs = startMs + origDur;
  layer.missingMediaName = null;

  // Regenerate keyframe IDs so repeated inserts never share keyframe IDs
  if (layer.keyframes && typeof layer.keyframes === 'object') {
    for (const ch of Object.keys(layer.keyframes)) {
      if (Array.isArray(layer.keyframes[ch])) {
        layer.keyframes[ch] = layer.keyframes[ch].map((kf) => ({ ...kf, id: uid('kf') }));
      }
    }
  }

  let copiedMediaRecord = null;
  if (entry.mediaId) {
    const managed = await activeStore.getMedia(entry.mediaId);
    if (managed && managed.blob) {
      const targetProjectId = opts.projectId || null;
      const persistMedia = opts.saveProjectMedia || (targetProjectId ? saveMediaRecord : null);
      if (persistMedia) {
        copiedMediaRecord = await persistMedia({
          projectId: targetProjectId,
          name: managed.name || entry.name,
          type: managed.type || layer.type || 'video',
          mime: managed.mime || '',
          blob: managed.blob,
          width: managed.width || entry.width || layer.width,
          height: managed.height || entry.height || layer.height,
          durationMs: managed.durationMs || entry.durationMs,
          thumbDataUrl: entry.thumbDataUrl || null,
        });
        layer.mediaId = copiedMediaRecord.id;
      } else {
        const newMediaId = uid('med');
        copiedMediaRecord = {
          id: newMediaId,
          projectId: targetProjectId,
          name: managed.name || entry.name,
          type: managed.type || layer.type || 'video',
          mime: managed.mime || '',
          blob: managed.blob,
          width: managed.width || entry.width || layer.width,
          height: managed.height || entry.height || layer.height,
          durationMs: managed.durationMs || entry.durationMs,
          thumbDataUrl: entry.thumbDataUrl || null,
        };
        layer.mediaId = newMediaId;
      }
    } else {
      layer.mediaId = null;
      layer.missingMediaName = entry.mediaMeta?.name || entry.name || 'clip';
    }
  }

  // Fit visual layer cleanly to target canvas if dimensions were unspecified
  if (opts.projectWidth && opts.projectHeight && layer.type !== 'audio' && (!layer.width || !layer.height)) {
    const w = entry.width || opts.projectWidth;
    const h = entry.height || opts.projectHeight;
    const fit = Math.min(opts.projectWidth / Math.max(1, w), opts.projectHeight / Math.max(1, h));
    layer.width = Math.round(w * fit);
    layer.height = Math.round(h * fit);
  }

  // Mark usage metadata if entry is stored
  const stored = await activeStore.getEntry(entry.id).catch(() => null);
  if (stored) {
    stored.lastUsedAt = Date.now();
    stored.useCount = (stored.useCount || 0) + 1;
    await activeStore.putEntry(stored);
  }

  return { layer, mediaRecord: copiedMediaRecord };
}
