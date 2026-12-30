#include "gl_color_lut.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string_view>
#include <sys/stat.h>
#include <unordered_map>

#if defined(__ANDROID__) || defined(AM_GL_TEST)
#  if defined(AM_MOCK_GL33)
#    include <mock_gl33.h>
#  else
#    include <GLES3/gl3.h>
#  endif
#endif

namespace am {
namespace colorlut {
namespace {

constexpr size_t kMaxLutFileBytes = 32u * 1024u * 1024u;
constexpr size_t kMaxCachedLutTables = 32u;

std::string_view TrimSv(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return sv;
}

bool StartsWithWord(std::string_view line, std::string_view kw) {
    if (line.size() < kw.size() || line.substr(0, kw.size()) != kw) return false;
    return line.size() == kw.size() || line[kw.size()] == ' ' || line[kw.size()] == '\t';
}

bool ParseThreeFloatsExact(const char* p, float out[3]) {
    for (int c = 0; c < 3; ++c) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) return false;
        char* end = nullptr;
        float v = std::strtof(p, &end);
        if (end == p || !std::isfinite(v)) return false;
        out[c] = v;
        p = end;
    }
    while (*p == ' ' || *p == '\t') ++p;
    return *p == '\0';
}

bool ParseIntExact(const char* p, int minVal, int maxVal, int& outVal) {
    while (*p == ' ' || *p == '\t') ++p;
    if (!*p) return false;
    char* end = nullptr;
    long v = std::strtol(p, &end, 10);
    if (end == p) return false;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return false;
    if (v < minVal || v > maxVal) return false;
    outVal = static_cast<int>(v);
    return true;
}

uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

float ReadF32LE(const uint8_t* p) {
    float v = 0.0f;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

#if defined(__ANDROID__) || defined(AM_GL_TEST)
uint16_t FloatToHalfBits(float v) {
    uint32_t f = 0;
    std::memcpy(&f, &v, sizeof(f));
    const uint32_t sign = (f >> 16) & 0x8000u;
    const uint32_t exp = (f >> 23) & 0xFFu;
    uint32_t mant = f & 0x7FFFFFu;
    if (exp == 0xFFu) {
        return static_cast<uint16_t>(sign | 0x7C00u | (mant ? 0x0200u : 0u));
    }
    const int32_t newExp = static_cast<int32_t>(exp) - 127 + 15;
    if (newExp >= 31) {
        return static_cast<uint16_t>(sign | 0x7C00u);
    }
    if (newExp <= 0) {
        if (newExp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x800000u;
        const int shift = 14 - newExp;
        const uint32_t halfMant = mant >> shift;
        return static_cast<uint16_t>(sign | halfMant);
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(newExp) << 10) | (mant >> 13));
}
#endif

struct CachedTableEntry {
    int64_t mtimeSec = 0;
    int64_t mtimeNsec = 0;
    int64_t fileSize = 0;
    uint64_t seq = 0;
    std::shared_ptr<const ColorLutData> table;
};

std::mutex& CacheMutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<std::string, CachedTableEntry>& TableCache() {
    static std::unordered_map<std::string, CachedTableEntry> cache;
    return cache;
}

uint64_t& CacheSeq() {
    static uint64_t seq = 0;
    return seq;
}

std::string NormalizePath(const std::string& rawPath) {
    if (rawPath.rfind("file://", 0) == 0) {
        return rawPath.substr(7);
    }
    return rawPath;
}

inline void Corner3D(const ColorLutData& lut, int r, int g, int b, float out[3]) {
    const int n = lut.size;
    const size_t idx = ((static_cast<size_t>(b) * static_cast<size_t>(n) + static_cast<size_t>(g)) *
                        static_cast<size_t>(n) + static_cast<size_t>(r)) * 3u;
    out[0] = lut.rgb[idx + 0u];
    out[1] = lut.rgb[idx + 1u];
    out[2] = lut.rgb[idx + 2u];
}

int IntegerCubeRoot(size_t count) {
    if (count < 8) return 0;
    int r = static_cast<int>(std::llround(std::cbrt(static_cast<double>(count))));
    if (r < 2 || r > 256) return 0;
    const size_t n = static_cast<size_t>(r);
    return (n * n * n == count) ? r : 0;
}

} // namespace

bool ParseCubeBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut) {
    outLut = ColorLutData{};
    if (bytes.empty() || bytes.size() > kMaxLutFileBytes) return false;

    ColorLutKind kind = ColorLutKind::None;
    int lutSize = 0;
    float domMin[3] = {0.0f, 0.0f, 0.0f};
    float domMax[3] = {1.0f, 1.0f, 1.0f};
    std::vector<float> values;

    const char* data = reinterpret_cast<const char*>(bytes.data());
    const size_t len = bytes.size();
    size_t pos = 0;
    std::string lineBuf;

    // Skip optional UTF-8 BOM
    if (len >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        pos = 3;
    }

    while (pos < len) {
        size_t nl = pos;
        while (nl < len && data[nl] != '\n') ++nl;
        std::string_view sv = TrimSv(std::string_view(data + pos, nl - pos));
        pos = (nl < len) ? (nl + 1) : len;

        if (sv.empty() || sv[0] == '#') continue;

        // Strip inline comments after values/keywords
        const size_t hashPos = sv.find('#');
        if (hashPos != std::string_view::npos && (sv.rfind("TITLE", 0) != 0)) {
            sv = TrimSv(sv.substr(0, hashPos));
            if (sv.empty()) continue;
        }

        if (StartsWithWord(sv, "TITLE")) {
            continue;
        }
        if (StartsWithWord(sv, "LUT_1D_SIZE")) {
            if (kind == ColorLutKind::Lut3D || !values.empty()) return false;
            lineBuf.assign(sv.substr(11));
            int n = 0;
            if (!ParseIntExact(lineBuf.c_str(), 2, 65536, n)) return false;
            kind = ColorLutKind::Lut1D;
            lutSize = n;
            values.reserve(static_cast<size_t>(n) * 3u);
            continue;
        }
        if (StartsWithWord(sv, "LUT_3D_SIZE")) {
            if (kind == ColorLutKind::Lut1D || !values.empty()) return false;
            lineBuf.assign(sv.substr(11));
            int n = 0;
            if (!ParseIntExact(lineBuf.c_str(), 2, 256, n)) return false;
            kind = ColorLutKind::Lut3D;
            lutSize = n;
            values.reserve(static_cast<size_t>(n) * n * n * 3u);
            continue;
        }
        if (StartsWithWord(sv, "DOMAIN_MIN")) {
            lineBuf.assign(sv.substr(10));
            if (!ParseThreeFloatsExact(lineBuf.c_str(), domMin)) return false;
            continue;
        }
        if (StartsWithWord(sv, "DOMAIN_MAX")) {
            lineBuf.assign(sv.substr(10));
            if (!ParseThreeFloatsExact(lineBuf.c_str(), domMax)) return false;
            continue;
        }
        if (StartsWithWord(sv, "LUT_1D_INPUT_RANGE") || StartsWithWord(sv, "LUT_3D_INPUT_RANGE")) {
            continue;
        }

        // Data line must appear after LUT_*_SIZE
        if (kind == ColorLutKind::None) return false;

        lineBuf.assign(sv);
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        if (!ParseThreeFloatsExact(lineBuf.c_str(), rgb)) {
            return false;
        }
        const size_t maxEntries = (kind == ColorLutKind::Lut1D)
            ? static_cast<size_t>(lutSize)
            : static_cast<size_t>(lutSize) * static_cast<size_t>(lutSize) * static_cast<size_t>(lutSize);
        if (values.size() / 3u >= maxEntries) {
            return false;
        }
        values.push_back(rgb[0]);
        values.push_back(rgb[1]);
        values.push_back(rgb[2]);
    }

    if (kind == ColorLutKind::None || lutSize < 2) return false;
    for (int c = 0; c < 3; ++c) {
        if (!std::isfinite(domMin[c]) || !std::isfinite(domMax[c]) || domMax[c] <= domMin[c]) {
            return false;
        }
    }
    const size_t expectedEntries = (kind == ColorLutKind::Lut1D)
        ? static_cast<size_t>(lutSize)
        : static_cast<size_t>(lutSize) * static_cast<size_t>(lutSize) * static_cast<size_t>(lutSize);
    if (values.size() != expectedEntries * 3u) return false;

    outLut.kind = kind;
    outLut.size = lutSize;
    for (int c = 0; c < 3; ++c) {
        outLut.domainMin[c] = domMin[c];
        outLut.domainMax[c] = domMax[c];
    }
    outLut.rgb = std::move(values);
    return outLut.IsValid();
}

bool Parse3dlBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut) {
    outLut = ColorLutData{};
    if (bytes.empty() || bytes.size() > kMaxLutFileBytes) return false;

    const char* data = reinterpret_cast<const char*>(bytes.data());
    const size_t len = bytes.size();
    size_t pos = 0;
    std::vector<int> triples;
    int maxSeen = 0;
    bool sawShaper = false;
    std::string lineBuf;

    while (pos < len) {
        size_t nl = pos;
        while (nl < len && data[nl] != '\n') ++nl;
        std::string_view sv = TrimSv(std::string_view(data + pos, nl - pos));
        pos = (nl < len) ? (nl + 1) : len;

        if (sv.empty() || sv[0] == '#') continue;
        if (StartsWithWord(sv, "3DMESH") || StartsWithWord(sv, "Mesh")) continue;

        // Check integers on line
        lineBuf.assign(sv);
        const char* p = lineBuf.c_str();
        std::vector<int> row;
        while (*p) {
            while (*p == ' ' || *p == '\t') ++p;
            if (!*p) break;
            char* end = nullptr;
            long v = std::strtol(p, &end, 10);
            if (end == p || v < 0 || v > 65535) {
                row.clear();
                break;
            }
            row.push_back(static_cast<int>(v));
            p = end;
        }
        if (row.empty()) continue;
        if (row.size() != 3u) {
            if (!sawShaper && triples.empty() && row.size() >= 4u) {
                sawShaper = true;
                continue;
            }
            return false;
        }
        for (int v : row) {
            maxSeen = std::max(maxSeen, v);
            triples.push_back(v);
        }
    }

    const size_t entryCount = triples.size() / 3u;
    const int n = IntegerCubeRoot(entryCount);
    if (n < 2) return false;

    float scale = 4095.0f;
    if (maxSeen <= 255) scale = 255.0f;
    else if (maxSeen <= 1023) scale = 1023.0f;
    else if (maxSeen <= 4095) scale = 4095.0f;
    else scale = 65535.0f;

    outLut.kind = ColorLutKind::Lut3D;
    outLut.size = n;
    for (int c = 0; c < 3; ++c) {
        outLut.domainMin[c] = 0.0f;
        outLut.domainMax[c] = 1.0f;
    }
    // Convert .3dl order (R outer, G middle, B inner -> or standard .3dl B fastest) to .cube order (R fastest, B slowest).
    outLut.rgb.resize(entryCount * 3u);
    const size_t un = static_cast<size_t>(n);
    for (int r = 0; r < n; ++r) {
        for (int g = 0; g < n; ++g) {
            for (int b = 0; b < n; ++b) {
                const size_t srcIdx = (static_cast<size_t>(r) * un + static_cast<size_t>(g)) * un + static_cast<size_t>(b);
                const size_t dstIdx = (static_cast<size_t>(b) * un + static_cast<size_t>(g)) * un + static_cast<size_t>(r);
                outLut.rgb[dstIdx * 3u + 0u] = static_cast<float>(triples[srcIdx * 3u + 0u]) / scale;
                outLut.rgb[dstIdx * 3u + 1u] = static_cast<float>(triples[srcIdx * 3u + 1u]) / scale;
                outLut.rgb[dstIdx * 3u + 2u] = static_cast<float>(triples[srcIdx * 3u + 2u]) / scale;
            }
        }
    }
    return outLut.IsValid();
}

bool ParseNlutBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut) {
    outLut = ColorLutData{};
    if (bytes.size() < 44 || bytes.size() > kMaxLutFileBytes || std::memcmp(bytes.data(), "NLUT", 4) != 0) {
        return false;
    }
    const uint32_t dims = ReadU32LE(bytes.data() + 8);
    const uint32_t size = ReadU32LE(bytes.data() + 12);
    if (dims != 3 || size < 2 || size > 256) return false;
    const size_t totalEntries = static_cast<size_t>(size) * size * size;
    const size_t needed = 44u + totalEntries * 3u * sizeof(float);
    if (bytes.size() < needed) return false;

    float domMin[3] = {ReadF32LE(bytes.data() + 20), ReadF32LE(bytes.data() + 24), ReadF32LE(bytes.data() + 28)};
    float domMax[3] = {ReadF32LE(bytes.data() + 32), ReadF32LE(bytes.data() + 36), ReadF32LE(bytes.data() + 40)};
    for (int c = 0; c < 3; ++c) {
        if (!std::isfinite(domMin[c])) domMin[c] = 0.0f;
        if (!std::isfinite(domMax[c]) || domMax[c] <= domMin[c]) domMax[c] = domMin[c] + 1.0f;
    }

    outLut.kind = ColorLutKind::Lut3D;
    outLut.size = static_cast<int>(size);
    for (int c = 0; c < 3; ++c) {
        outLut.domainMin[c] = domMin[c];
        outLut.domainMax[c] = domMax[c];
    }
    outLut.rgb.resize(totalEntries * 3u);
    const uint8_t* ptr = bytes.data() + 44;
    for (size_t i = 0; i < totalEntries * 3u; ++i) {
        float v = ReadF32LE(ptr + i * 4u);
        if (!std::isfinite(v)) v = 0.0f;
        outLut.rgb[i] = v;
    }
    return outLut.IsValid();
}

bool ParseColorLutBytes(const std::vector<uint8_t>& bytes, ColorLutData& outLut) {
    if (bytes.size() >= 44 && std::memcmp(bytes.data(), "NLUT", 4) == 0) {
        return ParseNlutBytes(bytes, outLut);
    }
    if (ParseCubeBytes(bytes, outLut)) return true;
    return Parse3dlBytes(bytes, outLut);
}

std::shared_ptr<const ColorLutData> LoadColorLutFileCached(const std::string& rawPath) {
    const std::string path = NormalizePath(rawPath);
    if (path.empty()) return nullptr;

    struct stat sb{};
    if (stat(path.c_str(), &sb) != 0 || !S_ISREG(sb.st_mode) || sb.st_size < 16 ||
        static_cast<size_t>(sb.st_size) > kMaxLutFileBytes) {
        return nullptr;
    }

#if defined(__APPLE__)
    const int64_t mtimeSec = static_cast<int64_t>(sb.st_mtimespec.tv_sec);
    const int64_t mtimeNsec = static_cast<int64_t>(sb.st_mtimespec.tv_nsec);
#else
    const int64_t mtimeSec = static_cast<int64_t>(sb.st_mtim.tv_sec);
    const int64_t mtimeNsec = static_cast<int64_t>(sb.st_mtim.tv_nsec);
#endif
    const int64_t fileSize = static_cast<int64_t>(sb.st_size);

    {
        std::lock_guard<std::mutex> lock(CacheMutex());
        auto& cache = TableCache();
        auto it = cache.find(path);
        if (it != cache.end() &&
            it->second.mtimeSec == mtimeSec &&
            it->second.mtimeNsec == mtimeNsec &&
            it->second.fileSize == fileSize) {
            it->second.seq = ++CacheSeq();
            return it->second.table;
        }
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return nullptr;
    std::vector<uint8_t> bytes(static_cast<size_t>(fileSize));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), fileSize)) return nullptr;

    auto parsed = std::make_shared<ColorLutData>();
    if (!ParseColorLutBytes(bytes, *parsed)) {
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(CacheMutex());
        auto& cache = TableCache();
        while (cache.size() >= kMaxCachedLutTables) {
            auto victim = cache.end();
            uint64_t oldest = UINT64_MAX;
            for (auto it = cache.begin(); it != cache.end(); ++it) {
                if (it->second.seq < oldest) {
                    oldest = it->second.seq;
                    victim = it;
                }
            }
            if (victim == cache.end()) break;
            cache.erase(victim);
        }
        CachedTableEntry entry;
        entry.mtimeSec = mtimeSec;
        entry.mtimeNsec = mtimeNsec;
        entry.fileSize = fileSize;
        entry.seq = ++CacheSeq();
        entry.table = parsed;
        cache[path] = std::move(entry);
    }

    return parsed;
}

void ClearColorLutFileCache() {
    std::lock_guard<std::mutex> lock(CacheMutex());
    TableCache().clear();
}

void EvaluateColorLut1D(const ColorLutData& lut, const float normalizedRgb[3], float outRgb[3]) {
    const int n = lut.size;
    if (lut.kind != ColorLutKind::Lut1D || n < 2 || lut.rgb.size() < static_cast<size_t>(n) * 3u) {
        outRgb[0] = normalizedRgb[0];
        outRgb[1] = normalizedRgb[1];
        outRgb[2] = normalizedRgb[2];
        return;
    }
    for (int c = 0; c < 3; ++c) {
        const float xc = std::clamp(normalizedRgb[c], 0.0f, 1.0f);
        const float p = xc * static_cast<float>(n - 1);
        const int i0 = std::min(static_cast<int>(p), n - 2);
        const int i1 = i0 + 1;
        const float f = p - static_cast<float>(i0);
        const float a = lut.rgb[static_cast<size_t>(i0) * 3u + static_cast<size_t>(c)];
        const float b = lut.rgb[static_cast<size_t>(i1) * 3u + static_cast<size_t>(c)];
        outRgb[c] = a + (b - a) * f;
    }
}

void EvaluateColorLut3DTrilinear(const ColorLutData& lut, const float normalizedRgb[3], float outRgb[3]) {
    const int n = lut.size;
    if (lut.kind != ColorLutKind::Lut3D || n < 2 ||
        lut.rgb.size() < static_cast<size_t>(n) * n * n * 3u) {
        outRgb[0] = normalizedRgb[0];
        outRgb[1] = normalizedRgb[1];
        outRgb[2] = normalizedRgb[2];
        return;
    }
    float p[3], f[3];
    int idx[3];
    for (int c = 0; c < 3; ++c) {
        p[c] = std::clamp(normalizedRgb[c], 0.0f, 1.0f) * static_cast<float>(n - 1);
        idx[c] = std::min(static_cast<int>(p[c]), n - 2);
        f[c] = p[c] - static_cast<float>(idx[c]);
    }
    float c000[3], c100[3], c010[3], c110[3], c001[3], c101[3], c011[3], c111[3];
    Corner3D(lut, idx[0], idx[1], idx[2], c000);
    Corner3D(lut, idx[0] + 1, idx[1], idx[2], c100);
    Corner3D(lut, idx[0], idx[1] + 1, idx[2], c010);
    Corner3D(lut, idx[0] + 1, idx[1] + 1, idx[2], c110);
    Corner3D(lut, idx[0], idx[1], idx[2] + 1, c001);
    Corner3D(lut, idx[0] + 1, idx[1], idx[2] + 1, c101);
    Corner3D(lut, idx[0], idx[1] + 1, idx[2] + 1, c011);
    Corner3D(lut, idx[0] + 1, idx[1] + 1, idx[2] + 1, c111);

    for (int c = 0; c < 3; ++c) {
        const float c00 = c000[c] + (c100[c] - c000[c]) * f[0];
        const float c10 = c010[c] + (c110[c] - c010[c]) * f[0];
        const float c01 = c001[c] + (c101[c] - c001[c]) * f[0];
        const float c11 = c011[c] + (c111[c] - c011[c]) * f[0];
        const float c0 = c00 + (c10 - c00) * f[1];
        const float c1 = c01 + (c11 - c01) * f[1];
        outRgb[c] = c0 + (c1 - c0) * f[2];
    }
}

void EvaluateColorLut3DTetrahedral(const ColorLutData& lut, const float normalizedRgb[3], float outRgb[3]) {
    const int n = lut.size;
    if (lut.kind != ColorLutKind::Lut3D || n < 2 ||
        lut.rgb.size() < static_cast<size_t>(n) * n * n * 3u) {
        outRgb[0] = normalizedRgb[0];
        outRgb[1] = normalizedRgb[1];
        outRgb[2] = normalizedRgb[2];
        return;
    }
    float p[3], f[3];
    int idx[3];
    for (int c = 0; c < 3; ++c) {
        p[c] = std::clamp(normalizedRgb[c], 0.0f, 1.0f) * static_cast<float>(n - 1);
        idx[c] = std::min(static_cast<int>(p[c]), n - 2);
        f[c] = p[c] - static_cast<float>(idx[c]);
    }
    const float fx = f[0], fy = f[1], fz = f[2];
    float c000[3], c111[3], va[3], vb[3];
    Corner3D(lut, idx[0], idx[1], idx[2], c000);
    Corner3D(lut, idx[0] + 1, idx[1] + 1, idx[2] + 1, c111);

    if (fx >= fy) {
        if (fy >= fz) {
            Corner3D(lut, idx[0] + 1, idx[1], idx[2], va);
            Corner3D(lut, idx[0] + 1, idx[1] + 1, idx[2], vb);
            for (int c = 0; c < 3; ++c) {
                outRgb[c] = (1.0f - fx) * c000[c] + (fx - fy) * va[c] + (fy - fz) * vb[c] + fz * c111[c];
            }
            return;
        }
        if (fx >= fz) {
            Corner3D(lut, idx[0] + 1, idx[1], idx[2], va);
            Corner3D(lut, idx[0] + 1, idx[1], idx[2] + 1, vb);
            for (int c = 0; c < 3; ++c) {
                outRgb[c] = (1.0f - fx) * c000[c] + (fx - fz) * va[c] + (fz - fy) * vb[c] + fy * c111[c];
            }
            return;
        }
        Corner3D(lut, idx[0], idx[1], idx[2] + 1, va);
        Corner3D(lut, idx[0] + 1, idx[1], idx[2] + 1, vb);
        for (int c = 0; c < 3; ++c) {
            outRgb[c] = (1.0f - fz) * c000[c] + (fz - fx) * va[c] + (fx - fy) * vb[c] + fy * c111[c];
        }
        return;
    }

    if (fz >= fy) {
        Corner3D(lut, idx[0], idx[1], idx[2] + 1, va);
        Corner3D(lut, idx[0], idx[1] + 1, idx[2] + 1, vb);
        for (int c = 0; c < 3; ++c) {
            outRgb[c] = (1.0f - fz) * c000[c] + (fz - fy) * va[c] + (fy - fx) * vb[c] + fx * c111[c];
        }
        return;
    }
    if (fz >= fx) {
        Corner3D(lut, idx[0], idx[1] + 1, idx[2], va);
        Corner3D(lut, idx[0], idx[1] + 1, idx[2] + 1, vb);
        for (int c = 0; c < 3; ++c) {
            outRgb[c] = (1.0f - fy) * c000[c] + (fy - fz) * va[c] + (fz - fx) * vb[c] + fx * c111[c];
        }
        return;
    }
    Corner3D(lut, idx[0], idx[1] + 1, idx[2], va);
    Corner3D(lut, idx[0] + 1, idx[1] + 1, idx[2], vb);
    for (int c = 0; c < 3; ++c) {
        outRgb[c] = (1.0f - fy) * c000[c] + (fy - fx) * va[c] + (fx - fz) * vb[c] + fz * c111[c];
    }
}

void ApplyColorLut(const ColorLutData& lut, const float rgb[3], bool tetrahedral, float outRgb[3]) {
    if (!lut.IsValid() || lut.kind == ColorLutKind::None) {
        outRgb[0] = rgb[0];
        outRgb[1] = rgb[1];
        outRgb[2] = rgb[2];
        return;
    }
    float norm[3];
    for (int c = 0; c < 3; ++c) {
        const float span = std::max(lut.domainMax[c] - lut.domainMin[c], 1e-6f);
        norm[c] = (rgb[c] - lut.domainMin[c]) / span;
    }
    if (lut.kind == ColorLutKind::Lut1D) {
        EvaluateColorLut1D(lut, norm, outRgb);
    } else if (tetrahedral) {
        EvaluateColorLut3DTetrahedral(lut, norm, outRgb);
    } else {
        EvaluateColorLut3DTrilinear(lut, norm, outRgb);
    }
}

void ApplyLumetriColorLut(
    const ColorLutData* inputLut,
    const ColorLutData* lookLut,
    float intensityPct,
    bool tetrahedral,
    const float rgb[3],
    float outRgb[3]) {
    float c[3] = {rgb[0], rgb[1], rgb[2]};
    if (inputLut && inputLut->IsValid()) {
        ApplyColorLut(*inputLut, c, tetrahedral, c);
    }
    if (lookLut && lookLut->IsValid()) {
        float looked[3] = {c[0], c[1], c[2]};
        ApplyColorLut(*lookLut, c, tetrahedral, looked);
        const float factor = std::clamp(intensityPct, 0.0f, 200.0f) * 0.01f;
        for (int ch = 0; ch < 3; ++ch) {
            c[ch] = c[ch] + (looked[ch] - c[ch]) * factor;
        }
    }
    for (int ch = 0; ch < 3; ++ch) {
        outRgb[ch] = std::clamp(std::isfinite(c[ch]) ? c[ch] : 0.0f, 0.0f, 1.0f);
    }
}

#if defined(__ANDROID__) || defined(AM_GL_TEST)

const char* const kColorLutGlslPreamble = R"(
vec3 acLutCanto(highp sampler3D lut, ivec3 i) { return texelFetch(lut, i, 0).rgb; }

vec3 acLut1D(highp sampler3D lut, int n, vec3 x) {
    int l = textureSize(lut, 0).x;
    vec3 r = x;
    for (int c = 0; c < 3; c++) {
        float p = clamp(x[c], 0.0, 1.0) * float(n - 1);
        int i0 = min(int(p), n - 2);
        int i1 = i0 + 1;
        float a = texelFetch(lut, ivec3(i0 % l, i0 / l, 0), 0)[c];
        float b = texelFetch(lut, ivec3(i1 % l, i1 / l, 0), 0)[c];
        r[c] = a + (b - a) * (p - float(i0));
    }
    return r;
}

vec3 acLut3DTrilinear(highp sampler3D lut, vec3 x) {
    int n = textureSize(lut, 0).x;
    vec3 p = clamp(x, 0.0, 1.0) * float(n - 1);
    ivec3 i = min(ivec3(p), ivec3(n - 2));
    vec3 f = p - vec3(i);
    vec3 c00 = mix(acLutCanto(lut, i), acLutCanto(lut, i + ivec3(1, 0, 0)), f.x);
    vec3 c10 = mix(acLutCanto(lut, i + ivec3(0, 1, 0)), acLutCanto(lut, i + ivec3(1, 1, 0)), f.x);
    vec3 c01 = mix(acLutCanto(lut, i + ivec3(0, 0, 1)), acLutCanto(lut, i + ivec3(1, 0, 1)), f.x);
    vec3 c11 = mix(acLutCanto(lut, i + ivec3(0, 1, 1)), acLutCanto(lut, i + ivec3(1, 1, 1)), f.x);
    return mix(mix(c00, c10, f.y), mix(c01, c11, f.y), f.z);
}

vec3 acLut3DTetraedrica(highp sampler3D lut, vec3 x) {
    int n = textureSize(lut, 0).x;
    vec3 p = clamp(x, 0.0, 1.0) * float(n - 1);
    ivec3 i = min(ivec3(p), ivec3(n - 2));
    vec3 f = p - vec3(i);
    vec3 c000 = acLutCanto(lut, i);
    vec3 c111 = acLutCanto(lut, i + ivec3(1, 1, 1));
    if (f.x >= f.y) {
        if (f.y >= f.z) return (1.0 - f.x) * c000 + (f.x - f.y) * acLutCanto(lut, i + ivec3(1, 0, 0)) + (f.y - f.z) * acLutCanto(lut, i + ivec3(1, 1, 0)) + f.z * c111;
        if (f.x >= f.z) return (1.0 - f.x) * c000 + (f.x - f.z) * acLutCanto(lut, i + ivec3(1, 0, 0)) + (f.z - f.y) * acLutCanto(lut, i + ivec3(1, 0, 1)) + f.y * c111;
        return (1.0 - f.z) * c000 + (f.z - f.x) * acLutCanto(lut, i + ivec3(0, 0, 1)) + (f.x - f.y) * acLutCanto(lut, i + ivec3(1, 0, 1)) + f.y * c111;
    }
    if (f.z >= f.y) return (1.0 - f.z) * c000 + (f.z - f.y) * acLutCanto(lut, i + ivec3(0, 0, 1)) + (f.y - f.x) * acLutCanto(lut, i + ivec3(0, 1, 1)) + f.x * c111;
    if (f.z >= f.x) return (1.0 - f.y) * c000 + (f.y - f.z) * acLutCanto(lut, i + ivec3(0, 1, 0)) + (f.z - f.x) * acLutCanto(lut, i + ivec3(0, 1, 1)) + f.x * c111;
    return (1.0 - f.y) * c000 + (f.y - f.x) * acLutCanto(lut, i + ivec3(0, 1, 0)) + (f.x - f.z) * acLutCanto(lut, i + ivec3(1, 1, 0)) + f.z * c111;
}

vec3 acAplicarLut(highp sampler3D lut, int tipo, int n, vec3 mn, vec3 mx, vec3 c, bool tetraedrica) {
    if (tipo == 0) return c;
    vec3 x = (c - mn) / max(mx - mn, vec3(1e-6));
    if (tipo == 1) return acLut1D(lut, n, x);
    return tetraedrica ? acLut3DTetraedrica(lut, x) : acLut3DTrilinear(lut, x);
}
)";

bool UploadColorLutTexture3D(const ColorLutData& lut, GlLutTexture& out) {
    out = GlLutTexture{};
    if (!lut.IsValid()) return false;

    int texW = 0;
    int texH = 0;
    int texD = 0;
    size_t entryCount = 0;
    if (lut.kind == ColorLutKind::Lut1D) {
        texW = std::min(lut.size, 256);
        texH = (lut.size + texW - 1) / texW;
        texD = 1;
        entryCount = static_cast<size_t>(lut.size);
    } else {
        texW = lut.size;
        texH = lut.size;
        texD = lut.size;
        entryCount = static_cast<size_t>(lut.size) * lut.size * lut.size;
    }

    const size_t totalTexels = static_cast<size_t>(texW) * texH * texD;
    std::vector<uint16_t> rgbaHalf(totalTexels * 4u, 0);
    for (size_t i = 0; i < totalTexels; ++i) {
        float r = 0.0f, g = 0.0f, b = 0.0f;
        if (i < entryCount) {
            r = lut.rgb[i * 3u + 0u];
            g = lut.rgb[i * 3u + 1u];
            b = lut.rgb[i * 3u + 2u];
        }
        rgbaHalf[i * 4u + 0u] = FloatToHalfBits(r);
        rgbaHalf[i * 4u + 1u] = FloatToHalfBits(g);
        rgbaHalf[i * 4u + 2u] = FloatToHalfBits(b);
        rgbaHalf[i * 4u + 3u] = FloatToHalfBits(1.0f);
    }

    GLint prevTex3D = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_3D, &prevTex3D);
    GLint prevUnpack = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
    while (glGetError() != GL_NO_ERROR) {}

    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return false;

    glBindTexture(GL_TEXTURE_3D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

    glTexImage3D(
        GL_TEXTURE_3D, 0, GL_RGBA16F,
        texW, texH, texD, 0,
        GL_RGBA, GL_HALF_FLOAT, rgbaHalf.data());
    size_t uploadedBytes = rgbaHalf.size() * sizeof(uint16_t);

    if (glGetError() != GL_NO_ERROR) {
        std::vector<uint8_t> rgba8(totalTexels * 4u, 0);
        for (size_t i = 0; i < totalTexels; ++i) {
            if (i < entryCount) {
                for (int c = 0; c < 3; ++c) {
                    const float norm = std::clamp(lut.rgb[i * 3u + static_cast<size_t>(c)], 0.0f, 1.0f);
                    rgba8[i * 4u + static_cast<size_t>(c)] = static_cast<uint8_t>(std::lround(norm * 255.0f));
                }
            }
            rgba8[i * 4u + 3u] = 255;
        }
        glTexImage3D(
            GL_TEXTURE_3D, 0, GL_RGBA8,
            texW, texH, texD, 0,
            GL_RGBA, GL_UNSIGNED_BYTE, rgba8.data());
        uploadedBytes = rgba8.size();
        if (glGetError() != GL_NO_ERROR) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);
            glBindTexture(GL_TEXTURE_3D, static_cast<GLuint>(prevTex3D));
            glDeleteTextures(1, &tex);
            return false;
        }
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);
    glBindTexture(GL_TEXTURE_3D, static_cast<GLuint>(prevTex3D));

    out.tex = tex;
    out.kind = lut.kind;
    out.size = lut.size;
    for (int c = 0; c < 3; ++c) {
        out.domainMin[c] = lut.domainMin[c];
        out.domainMax[c] = lut.domainMax[c];
    }
    out.texW = texW;
    out.texH = texH;
    out.texD = texD;
    out.byteSize = uploadedBytes;
    return true;
}

void DestroyGlLutTexture(GlLutTexture& tex) {
    if (tex.tex != 0) {
        GLuint id = tex.tex;
        glDeleteTextures(1, &id);
    }
    tex = GlLutTexture{};
}

#endif // defined(__ANDROID__) || defined(AM_GL_TEST)

} // namespace colorlut
} // namespace am
