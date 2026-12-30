#include "gl_modulation2.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(__ANDROID__) || defined(AM_GL_TEST)
#  if defined(AM_MOCK_GL33)
#    include <mock_gl33.h>
#  else
#    include <GLES3/gl3.h>
#    include <EGL/egl.h>
#  endif
#endif

namespace am {
namespace modulation2 {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kInvTwoPi = 0.15915494309189535;
constexpr double kPow2_54 = 18014398509481984.0;
constexpr double kPesoR = 0.2126;
constexpr double kPesoG = 0.7152;
constexpr double kPesoB = 0.0722;

inline double Lim01(double v) {
    if (v < 0.01) return 0.01;
    if (v > 0.99) return 0.99;
    return v;
}

inline double Clamp01_255(double v) {
    if (!(v >= 0.0)) return 0.0;
    if (v > 255.0) return 255.0;
    return v;
}

inline Parametros SanitizeParams(const Parametros& in) {
    Parametros p = in;
    p.omega = std::clamp(std::isfinite(p.omega) ? p.omega : 0.95, 0.0, 1.0);
    p.phase = std::clamp(std::isfinite(p.phase) ? p.phase : 0.15, 0.0, 1.0);
    p.distortion = std::clamp(std::isfinite(p.distortion) ? p.distortion : 50.0, 0.0, 1000.0);
    p.lowpass4 = std::clamp(std::isfinite(p.lowpass4) ? p.lowpass4 : 0.05, 0.0001, 0.05);
    p.direction = (p.direction == 2) ? 2 : 1;
    p.orientation = (p.orientation == 2) ? 2 : 1;
    p.opacity = std::clamp(std::isfinite(p.opacity) ? p.opacity : 255.0, -255.0, 255.0);
    p.colorScheme = std::clamp(p.colorScheme, 1, 6);
    return p;
}

inline int ChannelCountForScheme(int scheme) {
    if (scheme <= 2) return 1;
    if (scheme == 5) return 4;
    return 3;
}

inline void LerPassosCpu(
    const ContasDaModulacao& c,
    const uint8_t* src,
    int xPx,
    int yPx,
    int stride,
    uint64_t outPassos[4]) {
    const int scheme = c.p.colorScheme;
    const uint8_t* px = (xPx >= 0 && yPx >= 0) ? (src + (static_cast<size_t>(yPx) * stride + xPx) * 4u) : nullptr;
    const uint8_t r = px ? px[0] : 0x55u;
    const uint8_t g = px ? px[1] : 0x55u;
    const uint8_t b = px ? px[2] : 0x55u;

    if (scheme <= 2) {
        outPassos[0] = (static_cast<uint64_t>(r) * c.passosPorNivel[0] +
                        static_cast<uint64_t>(g) * c.passosPorNivel[1] +
                        static_cast<uint64_t>(b) * c.passosPorNivel[2] +
                        c.passoZero) & ContasDaModulacao::kMask54;
        return;
    }
    if (scheme == 3) {
        outPassos[0] = (static_cast<uint64_t>(r) * c.passosPorNivel[0] + c.passoZero) & ContasDaModulacao::kMask54;
        outPassos[1] = (static_cast<uint64_t>(g) * c.passosPorNivel[0] + c.passoZero) & ContasDaModulacao::kMask54;
        outPassos[2] = (static_cast<uint64_t>(b) * c.passosPorNivel[0] + c.passoZero) & ContasDaModulacao::kMask54;
        return;
    }
    if (scheme == 6) {
        uint8_t h = 0, s = 0, v = 0;
        RgbToHsv8(r, g, b, h, s, v);
        outPassos[0] = (static_cast<uint64_t>(h) * c.passosPorNivel[0] + c.passoZero) & ContasDaModulacao::kMask54;
        outPassos[1] = (static_cast<uint64_t>(s) * c.passosPorNivel[0] + c.passoZero) & ContasDaModulacao::kMask54;
        outPassos[2] = (static_cast<uint64_t>(v) * c.passosPorNivel[0] + c.passoZero) & ContasDaModulacao::kMask54;
        return;
    }
    if (scheme == 4) {
        outPassos[0] = c.passosCmy[r];
        outPassos[1] = c.passosCmy[g];
        outPassos[2] = c.passosCmy[b];
        return;
    }
    // scheme == 5 (CMYK)
    const int mx = std::max<int>(r, std::max<int>(g, b));
    const size_t baseIdx = static_cast<size_t>(mx) * 256u;
    outPassos[0] = c.passosCmyk[baseIdx + r];
    outPassos[1] = c.passosCmyk[baseIdx + g];
    outPassos[2] = c.passosCmyk[baseIdx + b];
    outPassos[3] = c.passosCmy[static_cast<size_t>(mx)];
}

inline double LerCanalValueCpu(const uint8_t* px, int ch, int scheme) {
    const uint8_t r = px ? px[0] : 0x55u;
    const uint8_t g = px ? px[1] : 0x55u;
    const uint8_t b = px ? px[2] : 0x55u;
    if (scheme <= 2) {
        return static_cast<double>(r) * kPesoR +
               static_cast<double>(g) * kPesoG +
               static_cast<double>(b) * kPesoB;
    }
    if (scheme == 3) {
        const uint8_t v = (ch == 0) ? r : ((ch == 1) ? g : b);
        return static_cast<double>(v);
    }
    if (scheme == 6) {
        uint8_t h = 0, s = 0, v = 0;
        RgbToHsv8(r, g, b, h, s, v);
        const uint8_t q = (ch == 0) ? h : ((ch == 1) ? s : v);
        return static_cast<double>(q);
    }
    if (scheme == 4) {
        const uint8_t v = (ch == 0) ? r : ((ch == 1) ? g : b);
        return Clamp01_255((1.0 - Lim01(static_cast<double>(v) / 255.0)) * 255.0);
    }
    // scheme == 5 (CMYK)
    const double rn = static_cast<double>(r) / 255.0;
    const double gn = static_cast<double>(g) / 255.0;
    const double bn = static_cast<double>(b) / 255.0;
    const double maxRgb = std::max(rn, std::max(gn, bn));
    const double k = Lim01(1.0 - maxRgb);
    if (ch == 3) {
        return Clamp01_255(k * 255.0);
    }
    const double cn = (ch == 0) ? rn : ((ch == 1) ? gn : bn);
    const double val = Lim01(cn);
    const double cmy = (1.0 - val - k) / Lim01(1.0 - k);
    return Clamp01_255(cmy * 255.0);
}

inline double SinalQuantCpu(const ContasDaModulacao& c, uint64_t fase54) {
    uint64_t mag = fase54 & ContasDaModulacao::kMask54;
    if ((mag & ContasDaModulacao::kMeiaVolta) != 0ULL) {
        mag = (1ULL << 54) - mag;
    }
    if (c.maxStep < 0) {
        const double rad = static_cast<double>(mag) * (2.0 * kPi / kPow2_54);
        return std::cos(rad);
    }
    const size_t fatiaIdx = static_cast<size_t>(mag >> 41);
    const int n = c.fatias[fatiaIdx <= ContasDaModulacao::kFatias ? fatiaIdx : ContasDaModulacao::kFatias];
    const uint64_t fim = c.fimDoDegrau[static_cast<size_t>(n)];
    const bool passou = (mag > fim);
    return static_cast<double>(passou ? (n - 1) : n);
}

inline void EscreverPixelCpu(
    const Parametros& p,
    const double vals[4],
    uint8_t srcAlpha,
    uint8_t outRgba[4]) {
    const int scheme = p.colorScheme;
    const bool invert = p.invert;
    int r = 0, g = 0, b = 0;

    if (scheme <= 2) {
        const double v = invert ? (255.0 - vals[0]) : vals[0];
        const int iv = static_cast<int>(Clamp01_255(v));
        r = iv;
        g = iv;
        b = iv;
        if (p.ignoreAlpha && srcAlpha == 0) {
            outRgba[0] = static_cast<uint8_t>(r);
            outRgba[1] = static_cast<uint8_t>(g);
            outRgba[2] = static_cast<uint8_t>(b);
            outRgba[3] = 0;
            return;
        }
        if (scheme == 2) {
            const int a = iv;
            const int rgb = (v > 0.0) ? 255 : 0;
            outRgba[0] = static_cast<uint8_t>(rgb);
            outRgba[1] = static_cast<uint8_t>(rgb);
            outRgba[2] = static_cast<uint8_t>(rgb);
            outRgba[3] = static_cast<uint8_t>(a);
            return;
        }
        const int a = static_cast<int>(Clamp01_255(v + p.opacity));
        outRgba[0] = static_cast<uint8_t>(r);
        outRgba[1] = static_cast<uint8_t>(g);
        outRgba[2] = static_cast<uint8_t>(b);
        outRgba[3] = static_cast<uint8_t>(a);
        return;
    }

    if (scheme == 3) {
        r = p.ch1 ? static_cast<int>(invert ? (255.0 - vals[0]) : vals[0]) : 0;
        g = p.ch2 ? static_cast<int>(invert ? (255.0 - vals[1]) : vals[1]) : 0;
        b = p.ch3 ? static_cast<int>(invert ? (255.0 - vals[2]) : vals[2]) : 0;
    } else if (scheme == 4) {
        const double v0 = p.ch1 ? vals[0] : 0.0;
        const double v1 = p.ch2 ? vals[1] : 0.0;
        const double v2 = p.ch3 ? vals[2] : 0.0;
        r = static_cast<int>(255.0 - v0);
        g = static_cast<int>(255.0 - v1);
        b = static_cast<int>(255.0 - v2);
        if (invert) {
            r = 255 - r;
            g = 255 - g;
            b = 255 - b;
        }
    } else if (scheme == 5) {
        const int b0 = p.ch1 ? static_cast<int>(vals[0]) : 0;
        const int b1 = p.ch2 ? static_cast<int>(vals[1]) : 0;
        const int b2 = p.ch3 ? static_cast<int>(vals[2]) : 0;
        const double k = p.ch4 ? vals[3] : 0.0;
        if (k == 0.0) {
            r = 255 - b0;
            g = 255 - b1;
            b = 255 - b2;
        } else {
            const double scale = 1.0 - k / 255.0;
            r = static_cast<int>(std::max((255.0 - static_cast<double>(b0)) * scale, 0.0));
            g = static_cast<int>(std::max((255.0 - static_cast<double>(b1)) * scale, 0.0));
            b = static_cast<int>(std::max((255.0 - static_cast<double>(b2)) * scale, 0.0));
        }
        if (invert) {
            r = 255 - r;
            g = 255 - g;
            b = 255 - b;
        }
    } else {
        // scheme == 6 (HSV)
        const uint8_t h = static_cast<uint8_t>(p.ch1 ? static_cast<int>(vals[0]) : 0);
        const uint8_t s = static_cast<uint8_t>(p.ch2 ? static_cast<int>(vals[1]) : 0);
        const uint8_t v = static_cast<uint8_t>(p.ch3 ? static_cast<int>(vals[2]) : 0);
        uint8_t rr = 0, gg = 0, bb = 0;
        HsvToRgb8(h, s, v, rr, gg, bb);
        r = invert ? (255 - rr) : rr;
        g = invert ? (255 - gg) : gg;
        b = invert ? (255 - bb) : bb;
    }

    r = std::clamp(r, 0, 255);
    g = std::clamp(g, 0, 255);
    b = std::clamp(b, 0, 255);
    if (p.ignoreAlpha && srcAlpha == 0) {
        outRgba[0] = static_cast<uint8_t>(r);
        outRgba[1] = static_cast<uint8_t>(g);
        outRgba[2] = static_cast<uint8_t>(b);
        outRgba[3] = 0;
        return;
    }
    const int m = (p.orientation == 2) ? std::max(r, std::max(g, b)) : std::min(r, std::min(g, b));
    const int a = static_cast<int>(Clamp01_255(static_cast<double>(m) + p.opacity));
    outRgba[0] = static_cast<uint8_t>(r);
    outRgba[1] = static_cast<uint8_t>(g);
    outRgba[2] = static_cast<uint8_t>(b);
    outRgba[3] = static_cast<uint8_t>(a);
}

#if defined(__ANDROID__) || defined(AM_GL_TEST)

#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_WRITE_ONLY
#define GL_WRITE_ONLY 0x88B9
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_MAJOR_VERSION
#define GL_MAJOR_VERSION 0x821B
#endif
#ifndef GL_MINOR_VERSION
#define GL_MINOR_VERSION 0x821C
#endif

using PfnGlDispatchCompute = void (*)(GLuint, GLuint, GLuint);
using PfnGlBindImageTexture = void (*)(GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum);
using PfnGlMemoryBarrier = void (*)(GLbitfield);
using PfnGlBindBufferBase = void (*)(GLenum, GLuint, GLuint);

void ProbeCompute(State& st) {
    if (st.computeProbed) return;
    st.computeProbed = true;
#if defined(__ANDROID__) && !defined(AM_MOCK_GL33)
    GLint maj = 0;
    GLint minv = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &maj);
    glGetIntegerv(GL_MINOR_VERSION, &minv);
    if (maj > 3 || (maj == 3 && minv >= 1)) {
        st.fnDispatchCompute = reinterpret_cast<void*>(eglGetProcAddress("glDispatchCompute"));
        st.fnBindImageTexture = reinterpret_cast<void*>(eglGetProcAddress("glBindImageTexture"));
        st.fnMemoryBarrier = reinterpret_cast<void*>(eglGetProcAddress("glMemoryBarrier"));
        st.fnBindBufferBase = reinterpret_cast<void*>(eglGetProcAddress("glBindBufferBase"));
        st.computeSupported = (st.fnDispatchCompute != nullptr &&
                               st.fnBindImageTexture != nullptr &&
                               st.fnMemoryBarrier != nullptr &&
                               st.fnBindBufferBase != nullptr);
    }
#else
    st.computeSupported = false;
#endif
}

GLuint GetComputeProgram(State& st, const Host& host, int scheme) {
    const int idx = std::clamp(scheme, 1, 6) - 1;
    if (st.computeProgs[idx] != 0) return st.computeProgs[idx];
    if (st.computeFailed[idx]) return 0;

    if (!st.compSourceAttempted) {
        st.compSourceAttempted = true;
        if (host.loadAsset) {
            host.loadAsset("modulation2/linha.comp", st.compSource, host.ctx);
        }
    }
    if (st.compSource.empty()) {
        st.computeFailed[idx] = true;
        return 0;
    }

    char header[96];
    std::snprintf(header, sizeof(header), "#version 310 es\n#define ESQUEMA %d\n", idx + 1);
    const std::string fullSrc = std::string(header) + st.compSource;

    GLuint sh = glCreateShader(GL_COMPUTE_SHADER);
    if (sh == 0) {
        st.computeFailed[idx] = true;
        return 0;
    }
    const char* srcPtr = fullSrc.c_str();
    glShaderSource(sh, 1, &srcPtr, nullptr);
    glCompileShader(sh);
    GLint compiled = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        glDeleteShader(sh);
        st.computeFailed[idx] = true;
        return 0;
    }
    GLuint prog = glCreateProgram();
    if (prog == 0) {
        glDeleteShader(sh);
        st.computeFailed[idx] = true;
        return 0;
    }
    glAttachShader(prog, sh);
    glLinkProgram(prog);
    glDeleteShader(sh);
    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        glDeleteProgram(prog);
        st.computeFailed[idx] = true;
        return 0;
    }
    st.computeProgs[idx] = prog;
    return prog;
}

void UploadUniform2iFixed(GLuint prog, const char* name, uint64_t fixoVal) {
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc < 0) return;
    glUniform2i(
        loc,
        static_cast<GLint>(ContasDaModulacao::Alto(fixoVal)),
        static_cast<GLint>(ContasDaModulacao::Baixo(fixoVal)));
}

bool TryRenderCompute(
    State& st,
    const Host& host,
    uint32_t srcTex,
    uint32_t dstFbo,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const Parametros& params) {
    ProbeCompute(st);
    if (!st.computeSupported) return false;

    const Parametros p = SanitizeParams(params);
    GLuint prog = GetComputeProgram(st, host, p.colorScheme);
    if (prog == 0) return false;

    const int n = (p.orientation == 2) ? cw : ch;
    const bool needRebuild = !st.hasCachedContas || st.cachedN != n || !(st.cachedParams == p);
    if (needRebuild) {
        st.cachedContas.Init(p, n);
        st.cachedParams = p;
        st.cachedN = n;
        st.hasCachedContas = true;

        const std::vector<uint32_t> tabela = st.cachedContas.BuildGpuTable();
        if (st.ssbo == 0) {
            glGenBuffers(1, &st.ssbo);
            if (st.ssbo == 0) return false;
        }
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, st.ssbo);
        glBufferData(
            GL_SHADER_STORAGE_BUFFER,
            static_cast<GLsizeiptr>(tabela.size() * sizeof(uint32_t)),
            tabela.data(),
            GL_DYNAMIC_DRAW);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    }
    if (st.ssbo == 0) return false;

    if (st.computeOutTex == 0 || st.computeOutW != cw || st.computeOutH != ch) {
        if (st.computeOutTex != 0) {
            glDeleteTextures(1, &st.computeOutTex);
            st.computeOutTex = 0;
        }
        glGenTextures(1, &st.computeOutTex);
        if (st.computeOutTex == 0) return false;
        glBindTexture(GL_TEXTURE_2D, st.computeOutTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, cw, ch);
        glBindTexture(GL_TEXTURE_2D, 0);
        st.computeOutW = cw;
        st.computeOutH = ch;
    }

    auto dispatchCompute = reinterpret_cast<PfnGlDispatchCompute>(st.fnDispatchCompute);
    auto bindImageTexture = reinterpret_cast<PfnGlBindImageTexture>(st.fnBindImageTexture);
    auto memoryBarrier = reinterpret_cast<PfnGlMemoryBarrier>(st.fnMemoryBarrier);
    auto bindBufferBase = reinterpret_cast<PfnGlBindBufferBase>(st.fnBindBufferBase);

    glUseProgram(prog);
    const ContasDaModulacao& c = st.cachedContas;

    for (int i = 0; i < 3; ++i) {
        char uName[16];
        std::snprintf(uName, sizeof(uName), "uKi[%d]", i);
        UploadUniform2iFixed(prog, uName, c.PassoPorNivel(i));
    }
    UploadUniform2iFixed(prog, "uCi", c.passoZero);
    UploadUniform2iFixed(prog, "uBasei", c.base);

    const auto set1i = [&](const char* name, int v) {
        GLint loc = glGetUniformLocation(prog, name);
        if (loc >= 0) glUniform1i(loc, v);
    };
    const auto set2i = [&](const char* name, int x, int y) {
        GLint loc = glGetUniformLocation(prog, name);
        if (loc >= 0) glUniform2i(loc, x, y);
    };
    const auto set1f = [&](const char* name, float v) {
        GLint loc = glGetUniformLocation(prog, name);
        if (loc >= 0) glUniform1f(loc, v);
    };

    const bool vertical = (p.orientation == 2);
    const bool frente = (p.direction != 2);

    set2i("uTam", cw, ch);
    set2i("uOrigem", x0, y0);
    set1i("uDePe", 1);
    set1i("uVertical", vertical ? 1 : 0);
    set1i("uFrente", frente ? 1 : 0);
    set1i("uEsconde", p.hideWhiteLine ? 1 : 0);
    set1f("uDist", static_cast<float>(p.distortion));

    if (GLint loc = glGetUniformLocation(prog, "uFiltro"); loc >= 0) {
        glUniform4f(
            loc,
            static_cast<float>(c.filtros[0]),
            static_cast<float>(c.filtros[1]),
            static_cast<float>(c.filtros[2]),
            static_cast<float>(c.filtros[3]));
    }
    if (GLint loc = glGetUniformLocation(prog, "uLiga"); loc >= 0) {
        glUniform4i(
            loc,
            p.lowpass1 ? 1 : 0,
            p.lowpass2 ? 1 : 0,
            p.lowpass3 ? 1 : 0,
            (p.lowpass4 < 0.05) ? 1 : 0);
    }
    if (GLint loc = glGetUniformLocation(prog, "uVolta"); loc >= 0) {
        const float vx = static_cast<float>(510.0 / c.d);
        const float vy = static_cast<float>((c.mwc - 2.0 * c.wc) * 255.0 / c.d);
        glUniform2f(loc, vx, vy);
    }
    set1f("uMwc", static_cast<float>(c.mwc));
    set1i("uInverte", p.invert ? 1 : 0);
    set1f("uOpacidade", static_cast<float>(p.opacity));
    set1i("uIgnoraAlfa", p.ignoreAlpha ? 1 : 0);
    if (GLint loc = glGetUniformLocation(prog, "uCanal"); loc >= 0) {
        glUniform4i(loc, p.ch1 ? 1 : 0, p.ch2 ? 1 : 0, p.ch3 ? 1 : 0, p.ch4 ? 1 : 0);
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
    set1i("uEntrada", 0);

    bindImageTexture(0, st.computeOutTex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
    bindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, st.ssbo);

    const int lines = vertical ? ch : cw;
    const int groups = (lines + 31) / 32;
    set1i("uLinha0", 0);
    if (groups > 0) {
        dispatchCompute(static_cast<GLuint>(groups), 1u, 1u);
    }
    memoryBarrier(0x00000428u);

    bindImageTexture(0, 0, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
    bindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);

    if (st.helperFbo == 0) {
        glGenFramebuffers(1, &st.helperFbo);
    }
    if (st.helperFbo == 0) return false;

    if (cw != baseW || ch != baseH) {
        // Copy untouched border from srcTex -> dstFbo before blitting processed region
        glBindFramebuffer(GL_FRAMEBUFFER, st.helperFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, st.helperFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
        glBlitFramebuffer(0, 0, baseW, baseH, 0, 0, baseW, baseH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, st.helperFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, st.computeOutTex, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, st.helperFbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
    glBlitFramebuffer(0, 0, cw, ch, x0, y0, x0 + cw, y0 + ch, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, st.helperFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

#endif // defined(__ANDROID__) || defined(AM_GL_TEST)

} // namespace

double ContasDaModulacao::Coef(double freqParam) {
    const double a = 2.0 * freqParam * kPi;
    const double b = 1.0 / a + 0.0001;
    return 0.0001 / b;
}

uint64_t ContasDaModulacao::Fixo(double radians) {
    const double turns = radians * kInvTwoPi;
    const double frac = turns - std::floor(turns);
    const uint64_t q = static_cast<uint64_t>(frac * kPow2_54 + 0.5);
    return q & kMask54;
}

void ContasDaModulacao::Init(const Parametros& params, int lineLength) {
    p = SanitizeParams(params);
    n = std::max(1, lineLength);

    c0 = 6.28 / (static_cast<double>(n) * 0.05);
    wc = (6.28 / (static_cast<double>(n) * 300.0) - c0) * std::sqrt(p.omega) + c0;
    m = p.phase * p.phase * 49.95 + 0.05;
    mwc = m * wc;
    neg = -mwc;
    d = mwc - neg;

    avesso = (p.direction == 2) && !p.hideWhiteLine;

    const double arcArg = std::min(1.0, 0.5 * std::sqrt(wc * wc * std::pow(m - 2.0, 2.0)));
    arco = std::acos(arcArg);

    filtros[0] = Coef(2500.0);
    filtros[1] = Coef(1000.0);
    filtros[2] = Coef(500.0);
    filtros[3] = Coef(p.lowpass4 * 10000.0);

    double baseRad = -wc;
    if (p.hideWhiteLine) {
        baseRad = arco;
    } else if (avesso) {
        baseRad = static_cast<double>(n) * wc;
    }
    base = Fixo(baseRad);
    sinalDaCor = avesso ? -1.0 : 1.0;

    if (p.distortion <= 0.0) {
        maxStep = -1;
    } else {
        maxStep = std::min(static_cast<int>(p.distortion), 1001);
    }

    const int degCount = maxStep + 1;
    fimDoDegrau.resize(static_cast<size_t>(degCount));
    for (int k = 0; k < degCount; ++k) {
        if (k == 0) {
            fimDoDegrau[0] = kMeiaVolta;
        } else {
            const double val = std::min(1.0, static_cast<double>(k) * 2.0 / p.distortion - 1.0);
            const double ang = std::acos(val);
            const uint64_t f = static_cast<uint64_t>(ang * kInvTwoPi * kPow2_54);
            fimDoDegrau[static_cast<size_t>(k)] = std::min(f, kMeiaVolta);
        }
    }
    if (maxStep >= 0 && static_cast<double>(maxStep) == p.distortion) {
        fimDoDegrau[static_cast<size_t>(maxStep)] =
            std::max<uint64_t>(fimDoDegrau[static_cast<size_t>(maxStep)], 30215000ULL);
    }

    int curStep = maxStep;
    for (int s = 0; s <= kFatias; ++s) {
        const uint64_t sliceStart = static_cast<uint64_t>(s) << 41;
        while (curStep > 0 && fimDoDegrau[static_cast<size_t>(curStep)] < sliceStart) {
            --curStep;
        }
        fatias[static_cast<size_t>(s)] = curStep;
    }

    passoZero = Fixo(Passo(0.0));
    for (int ch = 0; ch < 3; ++ch) {
        passosPorNivel[ch] = PassoPorNivel(ch);
    }

    passosCmy.clear();
    passosCmyk.clear();
    if (p.colorScheme == 4) {
        passosCmy.resize(256u);
        for (int i = 0; i < 256; ++i) {
            const double v = (1.0 - Lim01(static_cast<double>(i) / 255.0)) * 255.0;
            passosCmy[static_cast<size_t>(i)] = Fixo(Passo(v));
        }
    } else if (p.colorScheme == 5) {
        passosCmy.resize(256u);
        passosCmyk.resize(256u * 256u);
        for (int mx = 0; mx < 256; ++mx) {
            const double k = Lim01(1.0 - static_cast<double>(mx) / 255.0);
            passosCmy[static_cast<size_t>(mx)] = Fixo(Passo(k * 255.0));
            const double denom = 1.0 - k;
            for (int c = 0; c <= mx; ++c) {
                const double cmy = (1.0 - Lim01(static_cast<double>(c) / 255.0) - k) / denom;
                const double clamped = std::clamp(cmy * 255.0, 0.0, 255.0);
                passosCmyk[static_cast<size_t>(mx) * 256u + static_cast<size_t>(c)] = Fixo(Passo(clamped));
            }
        }
    }
}

double ContasDaModulacao::Passo(double val0to255) const {
    const double v = avesso ? (255.0 - val0to255) : val0to255;
    double step = (v * d) / 255.0 + neg;
    step += avesso ? (-wc) : wc;
    return step;
}

uint64_t ContasDaModulacao::PassoPorNivel(int canal) const {
    static constexpr double kPesos[3] = {kPesoR, kPesoG, kPesoB};
    const double weight = (p.colorScheme <= 2) ? kPesos[std::clamp(canal, 0, 2)] : 1.0;
    return Fixo((sinalDaCor * weight * d) / 255.0);
}

std::vector<uint32_t> ContasDaModulacao::BuildGpuTable() const {
    size_t extra = 0;
    if (p.colorScheme == 4) {
        extra = 2u * 256u;
    } else if (p.colorScheme == 5) {
        extra = 2u * (256u + 65536u) + 256u;
    }
    std::vector<uint32_t> out(static_cast<size_t>(kPassosOffset) + extra, 0u);

    for (size_t i = 0; i <= static_cast<size_t>(kFatias); ++i) {
        out[i] = static_cast<uint32_t>(fatias[i]);
    }
    for (size_t i = 0; i < fimDoDegrau.size() && i < static_cast<size_t>(kFims); ++i) {
        out[static_cast<size_t>(kFimDasFatias) + i * 2u] = Alto(fimDoDegrau[i]);
        out[static_cast<size_t>(kFimDasFatias) + i * 2u + 1u] = Baixo(fimDoDegrau[i]);
    }

    if (p.colorScheme == 4) {
        for (size_t i = 0; i < 256u && i < passosCmy.size(); ++i) {
            out[static_cast<size_t>(kPassosOffset) + i * 2u] = Alto(passosCmy[i]);
            out[static_cast<size_t>(kPassosOffset) + i * 2u + 1u] = Baixo(passosCmy[i]);
        }
    } else if (p.colorScheme == 5) {
        for (size_t i = 0; i < 256u && i < passosCmy.size(); ++i) {
            out[static_cast<size_t>(kPassosOffset) + i * 2u] = Alto(passosCmy[i]);
            out[static_cast<size_t>(kPassosOffset) + i * 2u + 1u] = Baixo(passosCmy[i]);
        }
        const size_t cmykBase = static_cast<size_t>(kPassosOffset) + 2u * 256u;
        for (size_t i = 0; i < 65536u && i < passosCmyk.size(); ++i) {
            out[cmykBase + i * 2u] = Alto(passosCmyk[i]);
            out[cmykBase + i * 2u + 1u] = Baixo(passosCmyk[i]);
        }
        const size_t lutBase = static_cast<size_t>(kPassosOffset) + 2u * (256u + 65536u);
        for (int b = 0; b < 256; ++b) {
            out[lutBase + static_cast<size_t>(b)] =
                static_cast<uint32_t>(static_cast<int>((1.0 - static_cast<double>(b) / 255.0) * 255.0));
        }
    }
    return out;
}

void RgbToHsv8(uint8_t r, uint8_t g, uint8_t b, uint8_t& outH, uint8_t& outS, uint8_t& outV) {
    const int mx = std::max<int>(r, std::max<int>(g, b));
    const int mn = std::min<int>(r, std::min<int>(g, b));
    if (mx == 0) {
        outH = 0;
        outS = 0;
        outV = 0;
        return;
    }
    const int dd = mx - mn;
    const int s = (dd * 255) / mx;
    if (s == 0) {
        outH = 0;
        outS = 0;
        outV = static_cast<uint8_t>(mx);
        return;
    }
    int h = 0;
    if (mx == r) {
        h = ((g - b) * 43) / dd;
    } else if (mx == g) {
        h = 85 + ((b - r) * 43) / dd;
    } else {
        h = -85 + ((r - g) * 43) / dd;
    }
    outH = static_cast<uint8_t>(h & 0xFF);
    outS = static_cast<uint8_t>(s);
    outV = static_cast<uint8_t>(mx);
}

void HsvToRgb8(uint8_t h, uint8_t s, uint8_t v, uint8_t& outR, uint8_t& outG, uint8_t& outB) {
    if (s == 0) {
        outR = v;
        outG = v;
        outB = v;
        return;
    }
    const uint32_t hu = h;
    const uint32_t su = s;
    const uint32_t vu = v;
    const uint32_t reg = hu / 43u;
    const uint32_t rem = ((hu * 3u - reg) * 2u) & 255u;
    const uint32_t p = ((255u - su) * vu >> 8) & 255u;
    const uint32_t t = ((255u - ((255u - rem) * su >> 8)) * vu >> 8) & 255u;
    const uint32_t q = ((255u - (rem * su >> 8)) * vu >> 8) & 255u;
    switch (reg) {
        case 0u: outR = v; outG = static_cast<uint8_t>(t); outB = static_cast<uint8_t>(p); break;
        case 1u: outR = static_cast<uint8_t>(q); outG = v; outB = static_cast<uint8_t>(p); break;
        case 2u: outR = static_cast<uint8_t>(p); outG = v; outB = static_cast<uint8_t>(t); break;
        case 3u: outR = static_cast<uint8_t>(p); outG = static_cast<uint8_t>(q); outB = v; break;
        case 4u: outR = static_cast<uint8_t>(t); outG = static_cast<uint8_t>(p); outB = v; break;
        default: outR = v; outG = static_cast<uint8_t>(p); outB = static_cast<uint8_t>(q); break;
    }
}

bool RenderCpu(
    const uint8_t* srcRgba,
    int srcW,
    int srcH,
    int x0,
    int y0,
    int cw,
    int ch,
    const Parametros& rawParams,
    bool bottomUpRows,
    std::vector<uint8_t>& dstRgba) {
    if (!srcRgba || srcW <= 0 || srcH <= 0 || cw <= 0 || ch <= 0) return false;
    if (x0 < 0 || y0 < 0 || x0 + cw > srcW || y0 + ch > srcH) return false;

    const Parametros p = SanitizeParams(rawParams);
    const size_t totalBytes = static_cast<size_t>(srcW) * static_cast<size_t>(srcH) * 4u;
    dstRgba.resize(totalBytes);
    std::memcpy(dstRgba.data(), srcRgba, totalBytes);

    const bool vertical = (p.orientation == 2);
    const bool frente = (p.direction != 2);
    const int n = vertical ? cw : ch;
    const int numLines = vertical ? ch : cw;
    const int nc = ChannelCountForScheme(p.colorScheme);
    const bool lp4 = (p.lowpass4 < 0.05);

    ContasDaModulacao c;
    c.Init(p, n);

    const int i0 = frente ? 0 : (ch - 1);
    const int aeStridePx = ((cw * 4 + 63) / 64) * 16;

    auto coordFor = [&](int line, int step) -> std::pair<int, int> {
        return vertical ? std::make_pair(step, line) : std::make_pair(line, step);
    };
    auto bufRowFor = [&](int localY) -> int {
        const int glY = bottomUpRows ? (ch - 1 - localY) : localY;
        return y0 + glY;
    };
    auto pixelPtrAt = [&](int localX, int localY) -> const uint8_t* {
        const int px = x0 + localX;
        const int py = bufRowFor(localY);
        return srcRgba + (static_cast<size_t>(py) * static_cast<size_t>(srcW) + static_cast<size_t>(px)) * 4u;
    };

    std::vector<double> vals(static_cast<size_t>(n) * 4u, 0.0);

    for (int l = 0; l < numLines; ++l) {
        const uint8_t* startPx = nullptr;
        int startLx = 0, startLy = 0;
        if (i0 < n) {
            auto [lx, ly] = coordFor(l, i0);
            startLx = lx;
            startLy = ly;
            startPx = pixelPtrAt(lx, ly);
        } else {
            const int ax = i0 % aeStridePx;
            const int ay = l + i0 / aeStridePx;
            if (ax < cw && ay < ch) {
                startLx = ax;
                startLy = ay;
                startPx = pixelPtrAt(ax, ay);
            }
        }

        uint64_t passoInicio[4] = {0, 0, 0, 0};
        if (p.hideWhiteLine) {
            if (startPx) {
                LerPassosCpu(c, srcRgba, x0 + startLx, bufRowFor(startLy), srcW, passoInicio);
            } else {
                LerPassosCpu(c, srcRgba, -1, -1, srcW, passoInicio);
            }
        }

        for (int chIdx = 0; chIdx < nc; ++chIdx) {
            double l0 = LerCanalValueCpu(startPx, chIdx, p.colorScheme);
            if (c.avesso) l0 = 255.0 - l0;
            const double initFilt = (l0 * (2.0 / 255.0) - 1.0) * c.mwc;
            double s1 = initFilt;
            double s2 = initFilt;
            double s3 = initFilt;
            double s4 = initFilt;
            double antes = 0.0;
            uint64_t fase = p.hideWhiteLine ? ((c.base - passoInicio[chIdx]) & ContasDaModulacao::kMask54) : c.base;

            for (int k = 0; k < n; ++k) {
                const int x = frente ? k : (n - 1 - k);
                auto [lx, ly] = coordFor(l, x);
                uint64_t passoPx[4] = {0, 0, 0, 0};
                LerPassosCpu(c, srcRgba, x0 + lx, bufRowFor(ly), srcW, passoPx);
                fase = (fase + passoPx[chIdx]) & ContasDaModulacao::kMask54;

                const double sig = SinalQuantCpu(c, fase);
                double f = 0.0;
                if (p.distortion > 0.0) {
                    f = (k == 0)
                        ? std::abs(sig * (2.0 / p.distortion) - 1.0)
                        : std::abs(sig - antes) * (2.0 / p.distortion);
                } else {
                    f = (k == 0) ? std::abs(sig) : std::abs(sig - antes);
                }
                antes = sig;

                if (p.lowpass1) { s1 += c.filtros[0] * (f - s1); f = s1; }
                if (p.lowpass2) { s2 += c.filtros[1] * (f - s2); f = s2; }
                if (p.lowpass3) { s3 += c.filtros[2] * (f - s3); f = s3; }
                if (lp4)        { s4 += c.filtros[3] * (f - s4); f = s4; }

                const double dem = Clamp01_255(((f - c.wc) * 2.0 - c.neg) * 255.0 / c.d);
                vals[static_cast<size_t>(k) * 4u + static_cast<size_t>(chIdx)] = dem;
            }
        }

        for (int k = 0; k < n; ++k) {
            const int x = frente ? k : (n - 1 - k);
            auto [lx, ly] = coordFor(l, x);
            const int px = x0 + lx;
            const int py = bufRowFor(ly);
            const size_t offset = (static_cast<size_t>(py) * static_cast<size_t>(srcW) + static_cast<size_t>(px)) * 4u;
            EscreverPixelCpu(p, &vals[static_cast<size_t>(k) * 4u], srcRgba[offset + 3u], &dstRgba[offset]);
        }
    }

    return true;
}

#if defined(__ANDROID__) || defined(AM_GL_TEST)

bool RenderGl(
    State& st,
    const Host& host,
    uint32_t srcTex,
    uint32_t srcFbo,
    uint32_t dstTex,
    uint32_t dstFbo,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    const Parametros& params) {
    if (srcTex == 0 || dstTex == 0 || dstFbo == 0 || baseW <= 0 || baseH <= 0 || cw <= 0 || ch <= 0) {
        return false;
    }

    GLint prevProg = 0;
    GLint prevFbo = 0;
    GLint prevActiveTex = GL_TEXTURE0;
    GLint prevTex2d = 0;
    GLint prevVp[4] = {0, 0, 0, 0};
    GLboolean prevBlend = glIsEnabled(GL_BLEND);
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActiveTex);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex2d);
    glGetIntegerv(GL_VIEWPORT, prevVp);

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    bool ok = TryRenderCompute(st, host, srcTex, dstFbo, baseW, baseH, x0, y0, cw, ch, params);

    if (!ok) {
        GLuint readFbo = srcFbo;
        if (readFbo == 0) {
            if (st.helperFbo == 0) glGenFramebuffers(1, &st.helperFbo);
            if (st.helperFbo != 0) {
                glBindFramebuffer(GL_FRAMEBUFFER, st.helperFbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
                readFbo = st.helperFbo;
            }
        }
        if (readFbo != 0) {
            GLint prevPack = 4;
            GLint prevUnpack = 4;
            glGetIntegerv(GL_PACK_ALIGNMENT, &prevPack);
            glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
            const size_t totalBytes = static_cast<size_t>(baseW) * static_cast<size_t>(baseH) * 4u;
            st.cpuInBuf.resize(totalBytes);
            glBindFramebuffer(GL_FRAMEBUFFER, readFbo);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, baseW, baseH, GL_RGBA, GL_UNSIGNED_BYTE, st.cpuInBuf.data());
            glPixelStorei(GL_PACK_ALIGNMENT, prevPack);
            if (readFbo == st.helperFbo) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
            }
            if (RenderCpu(st.cpuInBuf.data(), baseW, baseH, x0, y0, cw, ch, params, true, st.cpuOutBuf)) {
                glBindTexture(GL_TEXTURE_2D, dstTex);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, baseW, baseH, GL_RGBA, GL_UNSIGNED_BYTE, st.cpuOutBuf.data());
                glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);
                ok = true;
            }
        }
    }

    glActiveTexture(static_cast<GLenum>(prevActiveTex));
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex2d));
    glUseProgram(static_cast<GLuint>(prevProg));
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(prevVp[0], prevVp[1], prevVp[2], prevVp[3]);
    if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    return ok;
}

void DestroyState(State& st, bool purgePrograms) {
    if (st.ssbo != 0) {
        glDeleteBuffers(1, &st.ssbo);
        st.ssbo = 0;
    }
    if (st.computeOutTex != 0) {
        glDeleteTextures(1, &st.computeOutTex);
        st.computeOutTex = 0;
        st.computeOutW = 0;
        st.computeOutH = 0;
    }
    if (st.cpuTex != 0) {
        glDeleteTextures(1, &st.cpuTex);
        st.cpuTex = 0;
        st.cpuTexW = 0;
        st.cpuTexH = 0;
    }
    if (st.helperFbo != 0) {
        glDeleteFramebuffers(1, &st.helperFbo);
        st.helperFbo = 0;
    }
    st.hasCachedContas = false;
    std::vector<uint8_t>().swap(st.cpuInBuf);
    std::vector<uint8_t>().swap(st.cpuOutBuf);
    if (purgePrograms) {
        for (int i = 0; i < 6; ++i) {
            if (st.computeProgs[i] != 0) {
                glDeleteProgram(st.computeProgs[i]);
                st.computeProgs[i] = 0;
            }
            st.computeFailed[i] = false;
        }
        st.compSourceAttempted = false;
        st.compSource.clear();
    }
}

#endif // defined(__ANDROID__) || defined(AM_GL_TEST)

} // namespace modulation2
} // namespace am
