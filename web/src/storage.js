import { uid } from './model.js';

const DB_NAME = 'aether_web_v1';
const DB_VERSION = 2;

export function openDB() {
  return new Promise((resolve, reject) => {
    const req = indexedDB.open(DB_NAME, DB_VERSION);
    req.onupgradeneeded = () => {
      const db = req.result;
      if (!db.objectStoreNames.contains('projects')) {
        db.createObjectStore('projects', { keyPath: 'id' });
      }
      if (!db.objectStoreNames.contains('media')) {
        const mediaStore = db.createObjectStore('media', { keyPath: 'id' });
        mediaStore.createIndex('projectId', 'projectId', { unique: false });
      }
      if (!db.objectStoreNames.contains('speedPresets')) {
        db.createObjectStore('speedPresets', { keyPath: 'id' });
      }
      if (!db.objectStoreNames.contains('clipLibrary')) {
        const clipStore = db.createObjectStore('clipLibrary', { keyPath: 'id' });
        clipStore.createIndex('category', 'category', { unique: false });
        clipStore.createIndex('mediaId', 'mediaId', { unique: false });
      }
      if (!db.objectStoreNames.contains('clipMedia')) {
        db.createObjectStore('clipMedia', { keyPath: 'id' });
      }
    };
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

export function txPromise(tx) {
  return new Promise((resolve, reject) => {
    tx.oncomplete = () => resolve();
    tx.onerror = () => reject(tx.error);
    tx.onabort = () => reject(tx.error || new Error('IndexedDB transaction aborted'));
  });
}

export function reqPromise(req) {
  return new Promise((resolve, reject) => {
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

export async function listProjects() {
  const db = await openDB();
  const tx = db.transaction('projects', 'readonly');
  const items = await reqPromise(tx.objectStore('projects').getAll());
  db.close();
  return (items || []).sort((a, b) => (b.updatedAt || 0) - (a.updatedAt || 0));
}

export async function getProject(id) {
  const db = await openDB();
  const tx = db.transaction('projects', 'readonly');
  const item = await reqPromise(tx.objectStore('projects').get(id));
  db.close();
  return item || null;
}

export async function saveProject(project) {
  const db = await openDB();
  const copy = { ...project, updatedAt: Date.now() };
  const tx = db.transaction('projects', 'readwrite');
  tx.objectStore('projects').put(copy);
  await txPromise(tx);
  db.close();
  return copy;
}

export async function deleteProjectAndMedia(projectId) {
  const db = await openDB();
  const tx = db.transaction(['projects', 'media'], 'readwrite');
  tx.objectStore('projects').delete(projectId);
  const mediaStore = tx.objectStore('media');
  const idx = mediaStore.index('projectId');
  const keys = await reqPromise(idx.getAllKeys(projectId));
  for (const key of keys || []) {
    mediaStore.delete(key);
  }
  await txPromise(tx);
  db.close();
}

export async function saveMediaRecord(record) {
  const db = await openDB();
  const item = {
    id: record.id || uid('med'),
    projectId: record.projectId,
    name: record.name || 'Media',
    type: record.type, // 'video' | 'image' | 'audio'
    mime: record.mime || '',
    blob: record.blob,
    width: record.width || 0,
    height: record.height || 0,
    durationMs: record.durationMs || 4000,
    thumbDataUrl: record.thumbDataUrl || null,
    createdAt: record.createdAt || Date.now(),
  };
  const tx = db.transaction('media', 'readwrite');
  tx.objectStore('media').put(item);
  await txPromise(tx);
  db.close();
  return item;
}

export async function getMediaRecord(id) {
  if (!id) return null;
  const db = await openDB();
  const tx = db.transaction('media', 'readonly');
  const item = await reqPromise(tx.objectStore('media').get(id));
  db.close();
  return item || null;
}

export async function listMediaForProject(projectId) {
  const db = await openDB();
  const tx = db.transaction('media', 'readonly');
  const idx = tx.objectStore('media').index('projectId');
  const items = await reqPromise(idx.getAll(projectId));
  db.close();
  return items || [];
}

export async function cloneMediaForProject(oldProjectId, newProjectId) {
  const items = await listMediaForProject(oldProjectId);
  const idMap = new Map();
  for (const item of items) {
    const newId = uid('med');
    idMap.set(item.id, newId);
    await saveMediaRecord({ ...item, id: newId, projectId: newProjectId });
  }
  return idMap;
}

export async function listSpeedPresets() {
  const db = await openDB();
  const tx = db.transaction('speedPresets', 'readonly');
  const items = await reqPromise(tx.objectStore('speedPresets').getAll());
  db.close();
  return (items || []).sort((a, b) => (a.createdAt || 0) - (b.createdAt || 0));
}

export async function saveSpeedPreset(preset) {
  const db = await openDB();
  const item = {
    id: preset.id || uid('spd'),
    name: preset.name || 'Custom Curve',
    points: preset.points,
    createdAt: preset.createdAt || Date.now(),
  };
  const tx = db.transaction('speedPresets', 'readwrite');
  tx.objectStore('speedPresets').put(item);
  await txPromise(tx);
  db.close();
  return item;
}

export async function deleteSpeedPreset(id) {
  const db = await openDB();
  const tx = db.transaction('speedPresets', 'readwrite');
  tx.objectStore('speedPresets').delete(id);
  await txPromise(tx);
  db.close();
}

/**
 * Manages live DOM media elements and Object URLs for the open project,
 * ensuring unused URLs are revoked cleanly on project close to avoid iOS Safari memory leaks.
 */
export class MediaCache {
  constructor() {
    this.entries = new Map(); // mediaId -> { record, url, element, audioBuffer, ready }
  }

  clear() {
    for (const entry of this.entries.values()) {
      if (entry.element && entry.element.tagName === 'VIDEO') {
        entry.element.pause();
        entry.element.removeAttribute('src');
        entry.element.load();
      }
      if (entry.url) {
        URL.revokeObjectURL(entry.url);
      }
    }
    this.entries.clear();
  }

  get(mediaId) {
    return this.entries.get(mediaId) || null;
  }

  async loadProjectMedia(projectId) {
    this.clear();
    const records = await listMediaForProject(projectId);
    await Promise.all(records.map((rec) => this.hydrateRecord(rec)));
    return this.entries;
  }

  async hydrateRecord(record) {
    if (this.entries.has(record.id)) return this.entries.get(record.id);
    const url = URL.createObjectURL(record.blob);
    const entry = { record, url, element: null, audioBuffer: null, ready: false };
    this.entries.set(record.id, entry);

    if (record.type === 'image') {
      await new Promise((resolve) => {
        const img = new Image();
        img.decoding = 'async';
        img.onload = () => {
          entry.element = img;
          entry.ready = true;
          resolve();
        };
        img.onerror = () => resolve();
        img.src = url;
      });
    } else if (record.type === 'video') {
      const video = document.createElement('video');
      video.setAttribute('playsinline', '');
      video.setAttribute('webkit-playsinline', '');
      video.playsInline = true;
      video.muted = true;
      video.preload = 'auto';
      video.crossOrigin = 'anonymous';
      video.src = url;
      await new Promise((resolve) => {
        const timer = setTimeout(() => {
          entry.element = video;
          resolve();
        }, 2500);
        const done = () => {
          clearTimeout(timer);
          entry.element = video;
          entry.ready = true;
          resolve();
        };
        video.addEventListener('loadeddata', done, { once: true });
        video.addEventListener('error', done, { once: true });
        video.load();
      });
    } else if (record.type === 'audio') {
      const audio = document.createElement('audio');
      audio.preload = 'auto';
      audio.src = url;
      entry.element = audio;
      entry.ready = true;
    }

    return entry;
  }
}

export async function probeMediaFile(file) {
  const mime = file.type || '';
  const isVideo = mime.startsWith('video/') || /\.(mp4|mov|m4v|webm)$/i.test(file.name);
  const isAudio = mime.startsWith('audio/') || /\.(mp3|m4a|wav|aac|ogg)$/i.test(file.name);
  const type = isVideo ? 'video' : isAudio ? 'audio' : 'image';
  const url = URL.createObjectURL(file);

  try {
    if (type === 'image') {
      const meta = await new Promise((resolve, reject) => {
        const img = new Image();
        img.onload = () => {
          const thumbCanvas = document.createElement('canvas');
          thumbCanvas.width = 160;
          thumbCanvas.height = 90;
          const tctx = thumbCanvas.getContext('2d');
          tctx.drawImage(img, 0, 0, 160, 90);
          resolve({
            width: img.naturalWidth || 1080,
            height: img.naturalHeight || 1080,
            durationMs: 4000,
            thumbDataUrl: thumbCanvas.toDataURL('image/jpeg', 0.72),
          });
        };
        img.onerror = () => reject(new Error('Could not decode image'));
        img.src = url;
      });
      return { type, mime, name: file.name, blob: file, ...meta };
    }

    if (type === 'video') {
      const meta = await new Promise((resolve, reject) => {
        const v = document.createElement('video');
        v.setAttribute('playsinline', '');
        v.setAttribute('webkit-playsinline', '');
        v.playsInline = true;
        v.muted = true;
        v.preload = 'auto';
        v.src = url;
        const failTimer = setTimeout(() => {
          resolve({
            width: 1080,
            height: 1920,
            durationMs: 5000,
            thumbDataUrl: null,
          });
        }, 4000);
        v.addEventListener('loadedmetadata', () => {
          const targetT = Math.min(0.2, (v.duration || 1) * 0.1);
          v.currentTime = targetT;
        }, { once: true });
        v.addEventListener('seeked', () => {
          clearTimeout(failTimer);
          let thumb = null;
          try {
            const c = document.createElement('canvas');
            c.width = 160;
            c.height = 90;
            c.getContext('2d').drawImage(v, 0, 0, 160, 90);
            thumb = c.toDataURL('image/jpeg', 0.7);
          } catch {}
          resolve({
            width: v.videoWidth || 1080,
            height: v.videoHeight || 1920,
            durationMs: Math.max(500, Math.round((v.duration || 5) * 1000)),
            thumbDataUrl: thumb,
          });
        }, { once: true });
        v.addEventListener('error', () => {
          clearTimeout(failTimer);
          reject(new Error('Unsupported video format'));
        }, { once: true });
        v.load();
      });
      return { type, mime, name: file.name, blob: file, ...meta };
    }

    const meta = await new Promise((resolve) => {
      const a = document.createElement('audio');
      a.preload = 'metadata';
      a.src = url;
      const t = setTimeout(() => resolve({ width: 0, height: 0, durationMs: 5000, thumbDataUrl: null }), 3000);
      a.addEventListener('loadedmetadata', () => {
        clearTimeout(t);
        resolve({
          width: 0,
          height: 0,
          durationMs: Math.max(500, Math.round((a.duration || 5) * 1000)),
          thumbDataUrl: null,
        });
      }, { once: true });
      a.addEventListener('error', () => {
        clearTimeout(t);
        resolve({ width: 0, height: 0, durationMs: 5000, thumbDataUrl: null });
      }, { once: true });
    });
    return { type, mime, name: file.name, blob: file, ...meta };
  } finally {
    URL.revokeObjectURL(url);
  }
}
