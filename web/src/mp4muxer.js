// Pure-JS spec-compliant ISO-BMFF MP4 muxer (faststart: ftyp + moov + mdat)
// Supports H.264 AVC (avc1 + avcC) video and optional AAC (mp4a + esds) audio.

const ascii = (str) => {
  const out = new Uint8Array(str.length);
  for (let i = 0; i < str.length; i++) out[i] = str.charCodeAt(i) & 0xff;
  return out;
};

function concatBuffers(arrays) {
  let total = 0;
  for (const a of arrays) total += a.byteLength;
  const out = new Uint8Array(total);
  let offset = 0;
  for (const a of arrays) {
    out.set(a, offset);
    offset += a.byteLength;
  }
  return out;
}

function u16(n) {
  return new Uint8Array([(n >>> 8) & 0xff, n & 0xff]);
}

function u32(n) {
  return new Uint8Array([(n >>> 24) & 0xff, (n >>> 16) & 0xff, (n >>> 8) & 0xff, n & 0xff]);
}

function fixed16_16(n) {
  const v = Math.round(n * 65536);
  return u32(v);
}

function box(type, ...parts) {
  const payload = concatBuffers(parts);
  return concatBuffers([u32(payload.byteLength + 8), ascii(type), payload]);
}

function fullBox(type, version, flags, ...parts) {
  return box(
    type,
    new Uint8Array([version & 0xff, (flags >>> 16) & 0xff, (flags >>> 8) & 0xff, flags & 0xff]),
    ...parts
  );
}

function parseAnnexBNalus(bytes) {
  const nalus = [];
  let i = 0;
  const n = bytes.byteLength;
  const findStart = (pos) => {
    for (let k = pos; k <= n - 3; k++) {
      if (bytes[k] === 0 && bytes[k + 1] === 0) {
        if (bytes[k + 2] === 1) return { idx: k, len: 3 };
        if (k + 3 < n && bytes[k + 2] === 0 && bytes[k + 3] === 1) return { idx: k, len: 4 };
      }
    }
    return null;
  };
  let cur = findStart(0);
  while (cur) {
    const start = cur.idx + cur.len;
    const next = findStart(start);
    const end = next ? next.idx : n;
    if (end > start) nalus.push(bytes.subarray(start, end));
    cur = next;
  }
  return nalus;
}

function isAnnexB(bytes) {
  if (!bytes || bytes.byteLength < 4) return false;
  return (
    (bytes[0] === 0 && bytes[1] === 0 && bytes[2] === 1) ||
    (bytes[0] === 0 && bytes[1] === 0 && bytes[2] === 0 && bytes[3] === 1)
  );
}

function annexBToAvccSample(bytes) {
  if (!isAnnexB(bytes)) return bytes;
  const nalus = parseAnnexBNalus(bytes).filter((nal) => {
    const t = nal[0] & 0x1f;
    return t !== 7 && t !== 8; // exclude SPS/PPS from sample payload if present
  });
  if (nalus.length === 0) return bytes;
  return concatBuffers(nalus.map((nal) => concatBuffers([u32(nal.byteLength), nal])));
}

function buildAvcCFromAnnexB(bytes) {
  const nalus = parseAnnexBNalus(bytes);
  let sps = null;
  let pps = null;
  for (const nal of nalus) {
    const t = nal[0] & 0x1f;
    if (t === 7 && !sps) sps = nal;
    else if (t === 8 && !pps) pps = nal;
  }
  if (!sps || !pps) return null;
  return concatBuffers([
    new Uint8Array([
      1,
      sps[1] ?? 0x42,
      sps[2] ?? 0x00,
      sps[3] ?? 0x1f,
      0xff,
      0xe1,
    ]),
    u16(sps.byteLength),
    sps,
    new Uint8Array([1]),
    u16(pps.byteLength),
    pps,
  ]);
}

function runLengthStts(durations) {
  const entries = [];
  for (const d of durations) {
    const val = Math.max(1, Math.round(d));
    if (entries.length > 0 && entries[entries.length - 1].delta === val) {
      entries[entries.length - 1].count++;
    } else {
      entries.push({ count: 1, delta: val });
    }
  }
  const parts = [u32(entries.length)];
  for (const e of entries) {
    parts.push(u32(e.count), u32(e.delta));
  }
  return fullBox('stts', 0, 0, ...parts);
}

function buildEsdsBox(ascBytes) {
  const asc = ascBytes && ascBytes.byteLength > 0 ? ascBytes : new Uint8Array([0x11, 0x90]); // AAC-LC 48kHz stereo fallback
  const decSpecificInfo = concatBuffers([new Uint8Array([0x05, asc.byteLength]), asc]);
  const decConfigPayload = concatBuffers([
    new Uint8Array([
      0x40, // MPEG-4 audio
      0x15, // audio stream
      0x00, 0x00, 0x00, // bufferSizeDB
    ]),
    u32(128000), // maxBitrate
    u32(128000), // avgBitrate
    decSpecificInfo,
  ]);
  const decConfigDesc = concatBuffers([new Uint8Array([0x04, decConfigPayload.byteLength]), decConfigPayload]);
  const slConfigDesc = new Uint8Array([0x06, 0x01, 0x02]);
  const esPayload = concatBuffers([
    u16(2), // ES_ID
    new Uint8Array([0x00]),
    decConfigDesc,
    slConfigDesc,
  ]);
  return fullBox('esds', 0, 0, new Uint8Array([0x03, esPayload.byteLength]), esPayload);
}

export class Mp4Muxer {
  constructor({ width, height, fps = 30, audioSampleRate = 48000, audioChannels = 2 } = {}) {
    this.width = width;
    this.height = height;
    this.fps = fps;
    this.videoTimescale = 90000;
    this.movieTimescale = 1000;
    this.audioSampleRate = audioSampleRate;
    this.audioChannels = audioChannels;

    this.avcC = null;
    this.aacAsc = null;
    this.videoSamples = []; // { data, durationTicks, isKeyframe, ptsUs }
    this.audioSamples = []; // { data, durationSamples, ptsUs }
  }

  addVideoSample(rawData, { isKeyframe = false, durationUs = null, ptsUs = 0, description = null } = {}) {
    const bytes = rawData instanceof Uint8Array ? rawData : new Uint8Array(rawData);
    if (description && !this.avcC) {
      const desc = description instanceof Uint8Array ? description : new Uint8Array(description);
      if (desc.byteLength >= 7 && desc[0] === 1) {
        this.avcC = desc;
      } else if (isAnnexB(desc)) {
        this.avcC = buildAvcCFromAnnexB(desc);
      }
    }
    if (!this.avcC && isKeyframe && isAnnexB(bytes)) {
      this.avcC = buildAvcCFromAnnexB(bytes);
    }

    const payload = annexBToAvccSample(bytes);
    const defaultDurUs = 1_000_000 / Math.max(1, this.fps);
    const durTicks = Math.max(1, Math.round(((durationUs ?? defaultDurUs) * this.videoTimescale) / 1_000_000));
    this.videoSamples.push({
      data: payload,
      durationTicks: durTicks,
      isKeyframe: Boolean(isKeyframe),
      ptsUs,
    });
  }

  addAudioSample(rawData, { durationSamples = 1024, ptsUs = 0, description = null } = {}) {
    const bytes = rawData instanceof Uint8Array ? rawData : new Uint8Array(rawData);
    if (description && !this.aacAsc) {
      this.aacAsc = description instanceof Uint8Array ? description : new Uint8Array(description);
    }
    this.audioSamples.push({
      data: bytes,
      durationSamples: Math.max(1, Math.round(durationSamples)),
      ptsUs,
    });
  }

  finalize() {
    if (this.videoSamples.length === 0) {
      throw new Error('Cannot finalize MP4 without video samples');
    }
    if (!this.avcC) {
      throw new Error('Missing H.264 avcC decoder configuration record');
    }

    const ftyp = box(
      'ftyp',
      ascii('isom'),
      u32(0x00000200),
      ascii('isom'),
      ascii('iso2'),
      ascii('avc1'),
      ascii('mp41')
    );

    const hasAudio = this.audioSamples.length > 0;
    const videoDurationTicks = this.videoSamples.reduce((acc, s) => acc + s.durationTicks, 0);
    const videoDurationMs = Math.max(1, Math.round((videoDurationTicks * this.movieTimescale) / this.videoTimescale));
    const audioDurationTicks = this.audioSamples.reduce((acc, s) => acc + s.durationSamples, 0);
    const audioDurationMs = hasAudio
      ? Math.max(1, Math.round((audioDurationTicks * this.movieTimescale) / this.audioSampleRate))
      : 0;
    const movieDurationMs = Math.max(videoDurationMs, audioDurationMs);

    // Build mdat layout first (relative offsets starting at 0 after mdat 8-byte header)
    const mdatChunks = [];
    let relOffset = 0;

    const videoOffsets = new Array(this.videoSamples.length);
    const videoSizes = new Array(this.videoSamples.length);
    const videoDurations = new Array(this.videoSamples.length);
    const syncIndices = [];

    for (let i = 0; i < this.videoSamples.length; i++) {
      const s = this.videoSamples[i];
      videoOffsets[i] = relOffset;
      videoSizes[i] = s.data.byteLength;
      videoDurations[i] = s.durationTicks;
      if (s.isKeyframe) syncIndices.push(i + 1); // 1-based
      mdatChunks.push(s.data);
      relOffset += s.data.byteLength;
    }

    const audioOffsets = new Array(this.audioSamples.length);
    const audioSizes = new Array(this.audioSamples.length);
    const audioDurations = new Array(this.audioSamples.length);
    for (let i = 0; i < this.audioSamples.length; i++) {
      const s = this.audioSamples[i];
      audioOffsets[i] = relOffset;
      audioSizes[i] = s.data.byteLength;
      audioDurations[i] = s.durationSamples;
      mdatChunks.push(s.data);
      relOffset += s.data.byteLength;
    }

    const identityMatrix = concatBuffers([
      u32(0x00010000), u32(0), u32(0),
      u32(0), u32(0x00010000), u32(0),
      u32(0), u32(0), u32(0x40000000),
    ]);

    const buildMoov = (mdatDataStartOffset) => {
      const mvhd = fullBox(
        'mvhd', 0, 0,
        u32(0), u32(0), // creation, modification
        u32(this.movieTimescale),
        u32(movieDurationMs),
        u32(0x00010000), // rate 1.0
        u16(0x0100), // volume 1.0
        u16(0),
        u32(0), u32(0),
        identityMatrix,
        new Uint8Array(24),
        u32(hasAudio ? 3 : 2)
      );

      // Video track
      const vTkhd = fullBox(
        'tkhd', 0, 0x000003,
        u32(0), u32(0),
        u32(1), // track ID
        u32(0),
        u32(videoDurationMs),
        u32(0), u32(0),
        u16(0), u16(0),
        u16(0), u16(0),
        identityMatrix,
        fixed16_16(this.width),
        fixed16_16(this.height)
      );

      const vMdhd = fullBox(
        'mdhd', 0, 0,
        u32(0), u32(0),
        u32(this.videoTimescale),
        u32(videoDurationTicks),
        u16(0x55c4), // 'und'
        u16(0)
      );

      const vHdlr = fullBox(
        'hdlr', 0, 0,
        u32(0),
        ascii('vide'),
        u32(0), u32(0), u32(0),
        ascii('VideoHandler\0')
      );

      const vmhd = fullBox('vmhd', 0, 1, u16(0), u16(0), u16(0), u16(0));
      const dinf = box('dinf', fullBox('dref', 0, 0, u32(1), fullBox('url ', 0, 1)));

      const compName = new Uint8Array(32);
      const label = ascii('Aether Studio');
      compName[0] = label.byteLength;
      compName.set(label, 1);

      const avc1 = box(
        'avc1',
        new Uint8Array(6),
        u16(1), // data reference index
        u16(0), u16(0),
        u32(0), u32(0), u32(0),
        u16(this.width),
        u16(this.height),
        u32(0x00480000), // 72 dpi
        u32(0x00480000),
        u32(0),
        u16(1),
        compName,
        u16(0x0018),
        u16(0xffff),
        box('avcC', this.avcC)
      );

      const vStsd = fullBox('stsd', 0, 0, u32(1), avc1);
      const vStts = runLengthStts(videoDurations);
      const vStss = syncIndices.length > 0
        ? fullBox('stss', 0, 0, u32(syncIndices.length), ...syncIndices.map((idx) => u32(idx)))
        : null;
      const vStsc = fullBox('stsc', 0, 0, u32(1), u32(1), u32(1), u32(1));
      const vStsz = fullBox('stsz', 0, 0, u32(0), u32(videoSizes.length), ...videoSizes.map((sz) => u32(sz)));
      const vStco = fullBox(
        'stco', 0, 0,
        u32(videoOffsets.length),
        ...videoOffsets.map((off) => u32(mdatDataStartOffset + off))
      );

      const stblChildren = [vStsd, vStts];
      if (vStss) stblChildren.push(vStss);
      stblChildren.push(vStsc, vStsz, vStco);
      const vStbl = box('stbl', ...stblChildren);
      const vMinf = box('minf', vmhd, dinf, vStbl);
      const vMdia = box('mdia', vMdhd, vHdlr, vMinf);
      const vTrak = box('trak', vTkhd, vMdia);

      const tracks = [vTrak];

      if (hasAudio) {
        const aTkhd = fullBox(
          'tkhd', 0, 0x000003,
          u32(0), u32(0),
          u32(2),
          u32(0),
          u32(audioDurationMs),
          u32(0), u32(0),
          u16(0), u16(0),
          u16(0x0100), u16(0),
          identityMatrix,
          u32(0), u32(0)
        );
        const aMdhd = fullBox(
          'mdhd', 0, 0,
          u32(0), u32(0),
          u32(this.audioSampleRate),
          u32(audioDurationTicks),
          u16(0x55c4),
          u16(0)
        );
        const aHdlr = fullBox(
          'hdlr', 0, 0,
          u32(0),
          ascii('soun'),
          u32(0), u32(0), u32(0),
          ascii('SoundHandler\0')
        );
        const smhd = fullBox('smhd', 0, 0, u16(0), u16(0));
        const aDinf = box('dinf', fullBox('dref', 0, 0, u32(1), fullBox('url ', 0, 1)));
        const mp4a = box(
          'mp4a',
          new Uint8Array(6),
          u16(1),
          u32(0), u32(0),
          u16(this.audioChannels),
          u16(16),
          u16(0), u16(0),
          fixed16_16(this.audioSampleRate),
          buildEsdsBox(this.aacAsc)
        );
        const aStsd = fullBox('stsd', 0, 0, u32(1), mp4a);
        const aStts = runLengthStts(audioDurations);
        const aStsc = fullBox('stsc', 0, 0, u32(1), u32(1), u32(1), u32(1));
        const aStsz = fullBox('stsz', 0, 0, u32(0), u32(audioSizes.length), ...audioSizes.map((sz) => u32(sz)));
        const aStco = fullBox(
          'stco', 0, 0,
          u32(audioOffsets.length),
          ...audioOffsets.map((off) => u32(mdatDataStartOffset + off))
        );
        const aStbl = box('stbl', aStsd, aStts, aStsc, aStsz, aStco);
        const aMinf = box('minf', smhd, aDinf, aStbl);
        const aMdia = box('mdia', aMdhd, aHdlr, aMinf);
        tracks.push(box('trak', aTkhd, aMdia));
      }

      return box('moov', mvhd, ...tracks);
    };

    // Pass 1: measure moov byte length to compute exact mdat start offset
    const dryMoov = buildMoov(0);
    const mdatHeaderSize = 8;
    const mdatDataStartOffset = ftyp.byteLength + dryMoov.byteLength + mdatHeaderSize;
    const moov = buildMoov(mdatDataStartOffset);

    const mdatPayload = concatBuffers(mdatChunks);
    const mdat = concatBuffers([u32(mdatPayload.byteLength + 8), ascii('mdat'), mdatPayload]);
    return concatBuffers([ftyp, moov, mdat]);
  }
}
