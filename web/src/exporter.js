import { clamp, computeBracketingFrames, getSourceTimeMs } from './math.js';
import { Mp4Muxer } from './mp4muxer.js';
import { renderFrame } from './renderer.js';

function drawVideoFrameToCanvas(video, canvas = null) {
  const vw = video.videoWidth || 0;
  const vh = video.videoHeight || 0;
  if (vw <= 0 || vh <= 0) return null;
  const c = canvas || document.createElement('canvas');
  if (c.width !== vw || c.height !== vh) {
    c.width = vw;
    c.height = vh;
  }
  c.getContext('2d').drawImage(video, 0, 0, vw, vh);
  return c;
}

async function prepareExportFramePairs(layers, timeMs, mediaMap, projectFps, cacheMap) {
  const framePairs = new Map();
  for (const layer of layers) {
    if (layer.visible === false || layer.type !== 'video' || timeMs < layer.startMs || timeMs >= layer.endMs) continue;
    const entry = mediaMap?.get?.(layer.mediaId);
    const video = entry?.element;
    if (!video) continue;

    const bracket = computeBracketingFrames(layer, timeMs, layer.sourceFps || projectFps || 30);
    if (!bracket.needsDualFrame) {
      await seekVideoTo(video, bracket.sourceTimeMs / 1000);
      continue;
    }

    let cache = cacheMap.get(layer.id);
    if (!cache) {
      cache = { tPrevMs: -1, prevCanvas: null, tNextMs: -1, nextCanvas: null };
      cacheMap.set(layer.id, cache);
    }

    const { tPrevMs, tNextMs, alpha } = bracket;
    if (Math.abs(cache.tPrevMs - tPrevMs) > 0.5 || !cache.prevCanvas) {
      if (Math.abs(cache.tNextMs - tPrevMs) <= 0.5 && cache.nextCanvas) {
        // Swap cached nextCanvas into prevCanvas without redundant seek
        const tmp = cache.prevCanvas;
        cache.prevCanvas = cache.nextCanvas;
        cache.nextCanvas = tmp;
        cache.tPrevMs = tPrevMs;
        cache.tNextMs = -1;
      } else {
        await seekVideoTo(video, tPrevMs / 1000);
        cache.prevCanvas = drawVideoFrameToCanvas(video, cache.prevCanvas);
        cache.tPrevMs = tPrevMs;
      }
    }

    if (Math.abs(cache.tNextMs - tNextMs) > 0.5 || !cache.nextCanvas) {
      await seekVideoTo(video, tNextMs / 1000);
      cache.nextCanvas = drawVideoFrameToCanvas(video, cache.nextCanvas);
      cache.tNextMs = tNextMs;
    }

    if (cache.prevCanvas && cache.nextCanvas) {
      framePairs.set(layer.id, {
        prevElement: cache.prevCanvas,
        nextElement: cache.nextCanvas,
        alpha,
      });
    }
  }
  return framePairs;
}

function sleep(ms) {
  return new Promise((r) => setTimeout(r, ms));
}

export function computeExportDimensions(project, resolution = '1080p') {
  const shortTarget = resolution === '720p' ? 720 : 1080;
  const aspect = project.width / Math.max(1, project.height);
  let w;
  let h;
  if (project.width <= project.height) {
    w = shortTarget;
    h = Math.round(shortTarget / aspect);
  } else {
    h = shortTarget;
    w = Math.round(shortTarget * aspect);
  }
  // H.264 requires even width/height
  w = Math.max(2, Math.round(w / 2) * 2);
  h = Math.max(2, Math.round(h / 2) * 2);
  return { width: w, height: h };
}

export async function seekVideoTo(video, targetTimeSec, timeoutMs = 1500) {
  if (!video || video.readyState < 1) return;
  video.pause();
  video.muted = true;
  video.playsInline = true;
  const dur = Number.isFinite(video.duration) && video.duration > 0 ? video.duration : 60;
  const clamped = clamp(targetTimeSec, 0, Math.max(0, dur - 0.01));
  if (Math.abs(video.currentTime - clamped) <= 0.008) return;

  await new Promise((resolve) => {
    let done = false;
    const finish = () => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      video.removeEventListener('seeked', onSeeked);
      resolve();
    };
    const onSeeked = () => {
      if (typeof video.requestVideoFrameCallback === 'function') {
        let called = false;
        const rvfTimer = setTimeout(() => {
          if (!called) finish();
        }, 80);
        video.requestVideoFrameCallback(() => {
          called = true;
          clearTimeout(rvfTimer);
          finish();
        });
      } else {
        setTimeout(finish, 16);
      }
    };
    const timer = setTimeout(finish, timeoutMs);
    video.addEventListener('seeked', onSeeked, { once: true });
    try {
      video.currentTime = clamped;
    } catch {
      finish();
    }
  });
}

async function pickSupportedVideoConfig(width, height, fps, bitrate) {
  if (typeof VideoEncoder === 'undefined') return null;
  const codecs = ['avc1.64002a', 'avc1.4d002a', 'avc1.42001f', 'avc1.42E01E'];
  for (const codec of codecs) {
    const cfg = {
      codec,
      width,
      height,
      bitrate,
      framerate: fps,
      avc: { format: 'avc' },
      hardwareAcceleration: 'prefer-hardware',
    };
    try {
      const res = await VideoEncoder.isConfigSupported(cfg);
      if (res?.supported) return res.config || cfg;
    } catch {}
    try {
      const fallbackCfg = { codec, width, height, bitrate, framerate: fps, avc: { format: 'avc' } };
      const res = await VideoEncoder.isConfigSupported(fallbackCfg);
      if (res?.supported) return res.config || fallbackCfg;
    } catch {}
  }
  return null;
}

async function pickSupportedAudioConfig() {
  if (typeof AudioEncoder === 'undefined' || typeof AudioData === 'undefined') return null;
  const cfg = {
    codec: 'mp4a.40.2',
    sampleRate: 48000,
    numberOfChannels: 2,
    bitrate: 128000,
  };
  try {
    const res = await AudioEncoder.isConfigSupported(cfg);
    if (res?.supported) return res.config || cfg;
  } catch {}
  return null;
}

async function mixProjectAudio(project, mediaMap, signal) {
  const audioLayers = (project.layers || []).filter(
    (l) => !l.muted && (l.type === 'audio' || (l.type === 'video' && (l.audio?.volume ?? 1) > 0))
  );
  if (audioLayers.length === 0) return null;

  const sampleRate = 48000;
  const totalSamples = Math.max(1, Math.ceil((project.durationMs / 1000) * sampleRate));
  const OfflineCtx = window.OfflineAudioContext || window.webkitOfflineAudioContext;
  if (!OfflineCtx) return null;

  const offline = new OfflineCtx(2, totalSamples, sampleRate);
  let hasSources = false;

  for (const layer of audioLayers) {
    if (signal?.aborted) throw new DOMException('Export cancelled', 'AbortError');
    const entry = mediaMap?.get?.(layer.mediaId);
    if (!entry?.record?.blob) continue;

    try {
      let buffer = entry.audioBuffer;
      if (!buffer) {
        const arr = await entry.record.blob.arrayBuffer();
        buffer = await offline.decodeAudioData(arr.slice(0));
        entry.audioBuffer = buffer;
      }

      const src = offline.createBufferSource();
      src.buffer = buffer;
      const gainNode = offline.createGain();
      const baseVol = layer.type === 'audio' ? (layer.audio?.volume ?? 1) : 1;
      const startSec = Math.max(0, layer.startMs / 1000);
      const endSec = Math.max(startSec + 0.01, layer.endMs / 1000);
      const durSec = endSec - startSec;
      const offsetSec = clamp((layer.mediaOffsetMs || 0) / 1000, 0, Math.max(0, buffer.duration - 0.02));
      const speed = clamp(layer.speed ?? 1, 0.25, 4);
      src.playbackRate.value = speed;

      const fadeIn = Math.min(durSec * 0.5, (layer.audio?.fadeInMs ?? 0) / 1000);
      const fadeOut = Math.min(durSec * 0.5, (layer.audio?.fadeOutMs ?? 0) / 1000);

      if (fadeIn > 0.01) {
        gainNode.gain.setValueAtTime(0, startSec);
        gainNode.gain.linearRampToValueAtTime(baseVol, startSec + fadeIn);
      } else {
        gainNode.gain.setValueAtTime(baseVol, startSec);
      }

      if (fadeOut > 0.01) {
        gainNode.gain.setValueAtTime(baseVol, Math.max(startSec, endSec - fadeOut));
        gainNode.gain.linearRampToValueAtTime(0, endSec);
      }

      src.connect(gainNode);
      gainNode.connect(offline.destination);
      src.start(startSec, offsetSec, durSec * speed);
      hasSources = true;
    } catch {
      // Video with no audio track or unsupported codec — skip silently
    }
  }

  if (!hasSources) return null;
  return offline.startRendering();
}

async function encodeAudioIntoMuxer(muxer, audioBuffer, audioConfig, signal) {
  let audioDesc = null;
  let encodeError = null;

  const encoder = new AudioEncoder({
    output: (chunk, meta) => {
      if (meta?.decoderConfig?.description && !audioDesc) {
        audioDesc = new Uint8Array(meta.decoderConfig.description);
      }
      const data = new Uint8Array(chunk.byteLength);
      chunk.copyTo(data);
      muxer.addAudioSample(data, {
        durationSamples: 1024,
        ptsUs: chunk.timestamp,
        description: audioDesc,
      });
    },
    error: (err) => {
      encodeError = err;
    },
  });

  encoder.configure(audioConfig);

  const sampleRate = audioBuffer.sampleRate;
  const totalFrames = audioBuffer.length;
  const ch0 = audioBuffer.getChannelData(0);
  const ch1 = audioBuffer.numberOfChannels > 1 ? audioBuffer.getChannelData(1) : ch0;
  const chunkSize = 1024;

  for (let offset = 0; offset < totalFrames; offset += chunkSize) {
    if (signal?.aborted) {
      encoder.close();
      throw new DOMException('Export cancelled', 'AbortError');
    }
    if (encodeError) throw encodeError;
    const count = Math.min(chunkSize, totalFrames - offset);
    const planar = new Float32Array(count * 2);
    planar.set(ch0.subarray(offset, offset + count), 0);
    planar.set(ch1.subarray(offset, offset + count), count);

    const data = new AudioData({
      format: 'f32-planar',
      sampleRate,
      numberOfFrames: count,
      numberOfChannels: 2,
      timestamp: Math.round((offset / sampleRate) * 1_000_000),
      data: planar,
    });
    encoder.encode(data);
    data.close();
    while (encoder.encodeQueueSize > 8) await sleep(4);
  }

  await encoder.flush();
  encoder.close();
  if (encodeError) throw encodeError;
}

async function exportViaMediaRecorder(project, exportCanvas, mediaMap, opts, onProgress, signal) {
  const { fps, bitrate, durationMs } = opts;
  const totalFrames = Math.max(1, Math.ceil((durationMs / 1000) * fps));
  const mime = MediaRecorder.isTypeSupported('video/mp4')
    ? 'video/mp4'
    : MediaRecorder.isTypeSupported('video/webm;codecs=vp9')
    ? 'video/webm;codecs=vp9'
    : 'video/webm';

  const stream = exportCanvas.captureStream(fps);
  const recorder = new MediaRecorder(stream, {
    mimeType: mime,
    videoBitsPerSecond: bitrate,
  });
  const chunks = [];
  recorder.ondataavailable = (e) => {
    if (e.data && e.data.size > 0) chunks.push(e.data);
  };

  const donePromise = new Promise((resolve, reject) => {
    recorder.onstop = () => resolve(new Blob(chunks, { type: mime }));
    recorder.onerror = (e) => reject(e.error || new Error('MediaRecorder failed'));
  });

  const exportProject = { ...project, width: exportCanvas.width, height: exportCanvas.height };
  const scaleFactor = exportCanvas.width / Math.max(1, project.width);
  const ctx = exportCanvas.getContext('2d');
  const startWall = performance.now();
  const exportFrameCache = new Map();

  recorder.start(250);
  for (let frame = 0; frame < totalFrames; frame++) {
    if (signal?.aborted) {
      recorder.stop();
      throw new DOMException('Export cancelled', 'AbortError');
    }
    const timeMs = (frame / fps) * 1000;
    const framePairs = await prepareExportFramePairs(exportProject.layers, timeMs, mediaMap, fps, exportFrameCache);
    ctx.save();
    ctx.setTransform(scaleFactor, 0, 0, scaleFactor, 0, 0);
    renderFrame(ctx, project, timeMs, mediaMap, { framePairs });
    ctx.restore();

    const elapsed = performance.now() - startWall;
    const etaMs = frame > 0 ? (elapsed / (frame + 1)) * (totalFrames - frame - 1) : 0;
    onProgress?.({ frame: frame + 1, totalFrames, etaMs, phase: 'Recording (Fallback)' });
    await sleep(Math.max(16, 1000 / fps));
  }

  recorder.stop();
  const blob = await donePromise;
  const ext = mime.includes('mp4') ? 'mp4' : 'webm';
  return { blob, mime, ext };
}

export async function exportProjectToMP4(project, mediaMap, options = {}) {
  const {
    resolution = '1080p',
    fps = project.fps || 30,
    quality = 'high',
    onProgress,
    signal,
  } = options;

  const { width, height } = computeExportDimensions(project, resolution);
  const bitrate = quality === 'high'
    ? (resolution === '1080p' ? 12_000_000 : 7_000_000)
    : (resolution === '1080p' ? 6_500_000 : 3_800_000);

  const exportCanvas = document.createElement('canvas');
  exportCanvas.width = width;
  exportCanvas.height = height;

  // Scaled project copy so layout/coordinates scale proportionally to 720p/1080p export size
  const sx = width / Math.max(1, project.width);
  const sy = height / Math.max(1, project.height);
  const scaledProject = {
    ...project,
    width,
    height,
    layers: (project.layers || []).map((l) => ({
      ...l,
      width: (l.width || 540) * sx,
      height: (l.height || 540) * sy,
      transform: {
        ...l.transform,
        posX: (l.transform?.posX ?? 0) * sx,
        posY: (l.transform?.posY ?? 0) * sy,
        posZ: (l.transform?.posZ ?? 0) * sy,
      },
      text: l.text ? { ...l.text, fontSize: (l.text.fontSize || 72) * sy, strokeWidth: (l.text.strokeWidth || 0) * sy } : l.text,
      shape: l.shape ? { ...l.shape, cornerRadius: (l.shape.cornerRadius || 0) * sy, strokeWidth: (l.shape.strokeWidth || 0) * sy } : l.shape,
      keyframes: Object.fromEntries(
        Object.entries(l.keyframes || {}).map(([k, list]) => [
          k,
          list.map((kf) => ({
            ...kf,
            value: k === 'posX' ? kf.value * sx : k === 'posY' || k === 'posZ' ? kf.value * sy : kf.value,
          })),
        ])
      ),
    })),
  };

  const videoConfig = await pickSupportedVideoConfig(width, height, fps, bitrate);
  if (!videoConfig) {
    return exportViaMediaRecorder(
      project,
      exportCanvas,
      mediaMap,
      { fps, bitrate, durationMs: project.durationMs },
      onProgress,
      signal
    );
  }

  const totalFrames = Math.max(1, Math.ceil((project.durationMs / 1000) * fps));
  const frameDurUs = Math.round(1_000_000 / fps);
  const muxer = new Mp4Muxer({ width, height, fps, audioSampleRate: 48000, audioChannels: 2 });

  let videoDesc = null;
  let encodeError = null;
  const encoder = new VideoEncoder({
    output: (chunk, meta) => {
      if (meta?.decoderConfig?.description && !videoDesc) {
        videoDesc = new Uint8Array(meta.decoderConfig.description);
      }
      const data = new Uint8Array(chunk.byteLength);
      chunk.copyTo(data);
      muxer.addVideoSample(data, {
        isKeyframe: chunk.type === 'key',
        durationUs: chunk.duration ?? frameDurUs,
        ptsUs: chunk.timestamp,
        description: videoDesc,
      });
    },
    error: (err) => {
      encodeError = err;
    },
  });

  encoder.configure(videoConfig);

  const ctx = exportCanvas.getContext('2d');
  const startWall = performance.now();
  const exportFrameCache = new Map();

  try {
    for (let frame = 0; frame < totalFrames; frame++) {
      if (signal?.aborted) {
        throw new DOMException('Export cancelled', 'AbortError');
      }
      if (encodeError) throw encodeError;

      const timeMs = (frame / fps) * 1000;
      const framePairs = await prepareExportFramePairs(scaledProject.layers, timeMs, mediaMap, fps, exportFrameCache);

      renderFrame(ctx, scaledProject, timeMs, mediaMap, { framePairs });

      const videoFrame = new VideoFrame(exportCanvas, {
        timestamp: Math.round(frame * frameDurUs),
        duration: frameDurUs,
      });
      const keyFrame = frame % Math.max(1, fps * 2) === 0;
      encoder.encode(videoFrame, { keyFrame });
      videoFrame.close();

      while (encoder.encodeQueueSize > 4) {
        await sleep(8);
      }

      const elapsed = performance.now() - startWall;
      const etaMs = frame > 0 ? (elapsed / (frame + 1)) * (totalFrames - frame - 1) : 0;
      onProgress?.({ frame: frame + 1, totalFrames, etaMs, phase: 'Encoding H.264' });
    }

    await encoder.flush();
    encoder.close();
    if (encodeError) throw encodeError;

    // Optional AAC Audio mix
    onProgress?.({ frame: totalFrames, totalFrames, etaMs: 0, phase: 'Mixing Audio' });
    const audioConfig = await pickSupportedAudioConfig();
    if (audioConfig) {
      const mixed = await mixProjectAudio(project, mediaMap, signal).catch(() => null);
      if (mixed) {
        await encodeAudioIntoMuxer(muxer, mixed, audioConfig, signal).catch(() => {});
      }
    }

    onProgress?.({ frame: totalFrames, totalFrames, etaMs: 0, phase: 'Finalizing MP4' });
    const mp4Bytes = muxer.finalize();
    const blob = new Blob([mp4Bytes], { type: 'video/mp4' });
    return { blob, mime: 'video/mp4', ext: 'mp4' };
  } catch (err) {
    try {
      if (encoder.state !== 'closed') encoder.close();
    } catch {}
    throw err;
  }
}
