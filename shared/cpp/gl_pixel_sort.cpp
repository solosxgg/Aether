#include "gl_pixel_sort.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(AM_PIXEL_SORT_MOCK_GL_HEADER)
#include AM_PIXEL_SORT_MOCK_GL_HEADER
#define AM_PIXEL_SORT_USE_GL 1
#elif defined(__ANDROID__) && !defined(AM_DESKTOP)
#include <GLES3/gl3.h>
#define AM_PIXEL_SORT_USE_GL 1
#elif defined(AM_PIXEL_SORT_HAS_GL)
#include <GL/gl.h>
#define AM_PIXEL_SORT_USE_GL 1
#endif

namespace nova_fx {
namespace pixelsort {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 6.283185307179586;
constexpr double kDegToRad = kPi / 180.0;
constexpr int kMaxGridDim = 4096;
constexpr int kMaxGridArea = 8388608;

double ClampD(double x, double lo, double hi) {
    if (!std::isfinite(x)) return lo;
    return std::max(lo, std::min(hi, x));
}

int ClampI(int x, int lo, int hi) {
    return std::max(lo, std::min(hi, x));
}

double ArcoRad(float deg) {
    const double rad = static_cast<double>(deg) * kDegToRad;
    return ClampD(rad, 1e-4, kTwoPi);
}

double LongeDist(double cx, double cy, int w, int h) {
    const double dx = std::max(std::abs(cx), std::abs(static_cast<double>(w) - cx));
    const double dy = std::max(std::abs(cy), std::abs(static_cast<double>(h) - cy));
    return std::hypot(dx, dy);
}

Plano CalcRetas(const Valores& v, int w, int h, bool reverse) {
    Plano out{};
    out.efeito = 0;
    const double rad = static_cast<double>(std::isfinite(v.sortAngle) ? v.sortAngle : 0.0f) * kDegToRad;
    double c = std::cos(rad);
    if (std::abs(c) < 1e-9) c = 0.0;
    double s = std::sin(rad);
    if (std::abs(s) < 1e-9) s = 0.0;

    const bool espelha = (c * s < 0.0);
    const bool deitada = (std::abs(c) >= std::abs(s));
    const double ac = std::abs(c);
    const double as = std::abs(s);
    const double denom = std::max(ac, as);
    const double inclina = (denom > 0.0) ? (std::min(ac, as) / denom) : 0.0;

    const int largura = deitada ? w : h;
    int altura = deitada ? h : w;
    if (inclina > 1e-6) {
        altura += largura / 2;
    }

    bool avanca = false;
    if (deitada) {
        avanca = espelha ? (c >= 0.0) : (c <= 0.0);
    } else {
        avanca = (s <= 0.0);
    }

    out.largura = std::max(1, largura);
    out.altura = std::max(1, altura);
    out.deitada = deitada;
    out.espelha = espelha;
    out.avanca = avanca;
    out.aoContrario = (reverse != avanca);
    out.inclina = static_cast<float>(inclina);
    out.valid = (out.largura <= kMaxGridDim && out.altura <= kMaxGridDim);
    return out;
}

Plano CalcRaios(const Valores& v, int w, int h, float escala, bool reverse) {
    Plano out{};
    out.efeito = 1;
    const double cx = static_cast<double>(std::isfinite(v.centerX) ? v.centerX : 0.5f) * static_cast<double>(w);
    const double cy = static_cast<double>(std::isfinite(v.centerY) ? v.centerY : 0.5f) * static_cast<double>(h);
    const double d = 2.0 * static_cast<double>(escala);
    const double rIn = d * static_cast<double>(std::max(0.0f, std::isfinite(v.innerRadius) ? v.innerRadius : 96.0f));
    const double rLen = d * static_cast<double>(std::max(0.0f, std::isfinite(v.rayLength) ? v.rayLength : 768.0f));
    const double vary = ClampD(static_cast<double>(v.varyRadius), 0.0, 1.0);
    const double arco = ArcoRad(v.degreesSorted);
    const double longe = LongeDist(cx, cy, w, h);
    const double rMax = std::min(longe, (1.0 + vary) * rIn + rLen);
    const double rBase = rIn * (1.0 - vary);
    const int gradeW = ClampI(static_cast<int>(std::ceil(rMax - rBase)), 1, kMaxGridDim);
    const int maxH = std::max(1, std::min(kMaxGridDim, kMaxGridArea / gradeW));
    const int gradeH = ClampI(static_cast<int>(std::ceil(rMax * arco)), 1, maxH);

    out.largura = gradeW;
    out.altura = gradeH;
    out.aoContrario = reverse;
    out.centro[0] = static_cast<float>(cx);
    out.centro[1] = static_cast<float>(cy);
    out.polar[0] = static_cast<float>(rIn);
    out.polar[1] = static_cast<float>(rLen);
    out.polar[2] = static_cast<float>(vary);
    out.polar[3] = static_cast<float>((std::isfinite(v.startAngle) ? v.startAngle : 0.0f) * kDegToRad);
    out.arco[0] = static_cast<float>(arco);
    out.arco[1] = 0.0f;
    out.valid = (out.largura <= kMaxGridDim && out.altura <= kMaxGridDim);
    return out;
}

Plano CalcCirculos(const Valores& v, int w, int h, float escala, bool reverse) {
    Plano out{};
    out.efeito = 2;
    const double cx = static_cast<double>(std::isfinite(v.circleCenterX) ? v.circleCenterX : 0.5f) * static_cast<double>(w);
    const double cy = static_cast<double>(std::isfinite(v.circleCenterY) ? v.circleCenterY : 0.5f) * static_cast<double>(h);
    const double d = 2.0 * static_cast<double>(escala);
    const double rIn = d * static_cast<double>(std::max(0.0f, std::isfinite(v.circleInnerRadius) ? v.circleInnerRadius : 0.0f));
    const double thick = d * static_cast<double>(std::max(0.0f, std::isfinite(v.thickness) ? v.thickness : 1056.0f));
    const double vary = ClampD(static_cast<double>(v.varyStart), 0.0, 1.0);
    const double arco = ArcoRad(v.circleDegrees);
    const double longe = LongeDist(cx, cy, w, h);
    const double rMax = std::min(longe, rIn + thick);
    const int gradeH = ClampI(static_cast<int>(std::ceil(rMax - rIn)), 1, kMaxGridDim);
    const int maxW = std::max(1, std::min(kMaxGridDim, kMaxGridArea / gradeH));
    const int gradeW = ClampI(static_cast<int>(std::ceil(rMax * arco)), 1, maxW);

    out.largura = gradeW;
    out.altura = gradeH;
    out.aoContrario = reverse;
    out.centro[0] = static_cast<float>(cx);
    out.centro[1] = static_cast<float>(cy);
    out.polar[0] = static_cast<float>(rIn);
    out.polar[1] = static_cast<float>(thick);
    out.polar[2] = static_cast<float>(vary);
    out.polar[3] = static_cast<float>(-(std::isfinite(v.circleStart) ? v.circleStart : 0.0f) * kDegToRad);
    out.arco[0] = static_cast<float>(arco);
    out.arco[1] = static_cast<float>(kPi * vary);
    out.valid = (out.largura <= kMaxGridDim && out.altura <= kMaxGridDim);
    return out;
}

#ifdef AM_PIXEL_SORT_USE_GL

constexpr size_t kMaxPoolSize = 16;

std::string CleanGlslForTarget(const std::string& src) {
    std::string clean;
    clean.reserve(src.size());
    for (char ch : src) {
        if (ch != '\r') clean.push_back(ch);
    }
#if defined(__ANDROID__) && !defined(AM_DESKTOP)
    return clean;
#else
    std::string out;
    out.reserve(clean.size());
    size_t pos = 0;
    while (pos < clean.size()) {
        size_t eol = clean.find('\n', pos);
        if (eol == std::string::npos) eol = clean.size();
        const std::string line = clean.substr(pos, eol - pos);
        if (line.rfind("precision ", 0) != 0) {
            out += line;
            if (eol < clean.size()) out.push_back('\n');
        }
        pos = eol + 1;
    }
    return out;
#endif
}

const char* GlslVersionHeader() {
#if defined(__ANDROID__) && !defined(AM_DESKTOP)
    return "#version 300 es\n";
#else
    return "#version 330 core\n";
#endif
}

GLuint CompileShader(GLenum type, const std::string& src) {
    GLuint sh = glCreateShader(type);
    if (!sh) return 0;
    const char* ptr = src.c_str();
    glShaderSource(sh, 1, &ptr, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint LinkProgram(const std::string& fragSrc) {
    std::string vertSrc = GlslVersionHeader();
    vertSrc +=
        "void main() {\n"
        "    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
        "    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    const GLuint vs = CompileShader(GL_VERTEX_SHADER, vertSrc);
    if (!vs) return 0;
    const GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragSrc);
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
    const GLuint prog = glCreateProgram();
    if (!prog) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

void DeleteFbo(PixelSortFbo& b) {
    if (b.fbo != 0) {
        glDeleteFramebuffers(1, &b.fbo);
        b.fbo = 0;
    }
    if (b.tex != 0) {
        glDeleteTextures(1, &b.tex);
        b.tex = 0;
    }
    b.w = 0;
    b.h = 0;
    b.internalFmt = 0;
    b.inUse = false;
}

void PrunePool(PixelSortState& st) {
    while (st.pool.size() > kMaxPoolSize) {
        size_t victim = st.pool.size();
        for (size_t i = 0; i < st.pool.size(); ++i) {
            if (!st.pool[i].inUse) {
                if (victim == st.pool.size() || st.pool[i].lastUsedSeq < st.pool[victim].lastUsedSeq) {
                    victim = i;
                }
            }
        }
        if (victim == st.pool.size()) break;
        DeleteFbo(st.pool[victim]);
        st.pool.erase(st.pool.begin() + static_cast<std::ptrdiff_t>(victim));
    }
}

PixelSortFbo* AcquireIntFbo(PixelSortState& st, int w, int h, GLenum internalFmt) {
    for (PixelSortFbo& b : st.pool) {
        if (!b.inUse && b.w == w && b.h == h && b.internalFmt == internalFmt && b.fbo != 0 && b.tex != 0) {
            b.inUse = true;
            b.lastUsedSeq = st.frameSeq;
            return &b;
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return nullptr;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (internalFmt == GL_R32UI) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, w, h, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16UI, w, h, 0, GL_RG_INTEGER, GL_UNSIGNED_SHORT, nullptr);
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    if (!fbo) {
        glDeleteTextures(1, &tex);
        return nullptr;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        st.failedIntegerTarget = true;
        return nullptr;
    }

    PrunePool(st);
    PixelSortFbo created{};
    created.fbo = fbo;
    created.tex = tex;
    created.w = w;
    created.h = h;
    created.internalFmt = internalFmt;
    created.lastUsedSeq = st.frameSeq;
    created.inUse = true;
    st.pool.push_back(created);
    return &st.pool.back();
}

void ReleaseIntFbo(PixelSortFbo* f) {
    if (f) f->inUse = false;
}

bool EnsureProgramsReady(PixelSortState& st, const AssetReader& readAsset) {
    if (st.progsAttempted) return st.progsOk;
    st.progsAttempted = true;
    st.progsOk = false;

    std::string psComum, psGeom, psChave, warpComum, caixaFrag;
    if (!readAsset("spixelsort/comum.glsl", psComum) ||
        !readAsset("spixelsort/geometria.glsl", psGeom) ||
        !readAsset("spixelsort/chave.glsl", psChave) ||
        !readAsset("swarpbubble/comum.glsl", warpComum) ||
        !readAsset("sdistortrgb/caixa.frag", caixaFrag)) {
        return false;
    }
    const char* fragFiles[8] = {
        "spixelsort/limiar.frag",
        "",
        "spixelsort/elementos.frag",
        "spixelsort/ponteiros.frag",
        "spixelsort/salto.frag",
        "spixelsort/bloco.frag",
        "spixelsort/juntar.frag",
        "spixelsort/saida.frag",
    };

    for (int i = 0; i < 8; ++i) {
        std::string full = GlslVersionHeader();
        if (i == 1) {
            full += CleanGlslForTarget(warpComum);
            full += "\n";
            full += CleanGlslForTarget(caixaFrag);
        } else {
            std::string mainBody;
            if (!readAsset(fragFiles[i], mainBody)) {
                DestroyPixelSortState(st, true);
                return false;
            }
            full += CleanGlslForTarget(psComum);
            full += "\n";
            if (i == 2 || i == 7) {
                full += CleanGlslForTarget(psGeom);
                full += "\n";
            }
            if (i == 0 || i == 2) {
                full += CleanGlslForTarget(psChave);
                full += "\n";
            }
            full += CleanGlslForTarget(mainBody);
        }
        st.progs[i] = LinkProgram(full);
        if (st.progs[i] == 0) {
            DestroyPixelSortState(st, true);
            return false;
        }
    }

    if (st.vao == 0) {
        glGenVertexArrays(1, &st.vao);
        if (st.vao == 0) {
            DestroyPixelSortState(st, true);
            return false;
        }
    }
    st.progsOk = true;
    return true;
}

void BindTex2D(int unit, GLuint tex) {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, tex);
}

void SetCommonUniforms(
    GLuint prog,
    int cw,
    int ch,
    int x0,
    int y0,
    bool dePe,
    bool normal,
    const Plano& pl,
    int sortType,
    uint32_t seed) {
    if (GLint l = glGetUniformLocation(prog, "uTamanho"); l >= 0) glUniform2i(l, cw, ch);
    if (GLint l = glGetUniformLocation(prog, "uOrigem"); l >= 0) glUniform2i(l, x0, y0);
    if (GLint l = glGetUniformLocation(prog, "uDePe"); l >= 0) glUniform1i(l, dePe ? 1 : 0);
    if (GLint l = glGetUniformLocation(prog, "uNormal"); l >= 0) glUniform1i(l, normal ? 1 : 0);
    if (GLint l = glGetUniformLocation(prog, "uGrade"); l >= 0) glUniform2i(l, pl.largura, pl.altura);
    if (GLint l = glGetUniformLocation(prog, "uTipo"); l >= 0) glUniform1i(l, sortType);
    if (GLint l = glGetUniformLocation(prog, "uEfeito"); l >= 0) glUniform1i(l, pl.efeito);
    if (GLint l = glGetUniformLocation(prog, "uDeitada"); l >= 0) glUniform1i(l, pl.deitada ? 1 : 0);
    if (GLint l = glGetUniformLocation(prog, "uEspelha"); l >= 0) glUniform1i(l, pl.espelha ? 1 : 0);
    if (GLint l = glGetUniformLocation(prog, "uInclina"); l >= 0) glUniform1f(l, pl.inclina);
    if (GLint l = glGetUniformLocation(prog, "uAvanca"); l >= 0) glUniform1i(l, pl.avanca ? 1 : 0);
    if (GLint l = glGetUniformLocation(prog, "uCentro"); l >= 0) glUniform2f(l, pl.centro[0], pl.centro[1]);
    if (GLint l = glGetUniformLocation(prog, "uPolar"); l >= 0) glUniform4f(l, pl.polar[0], pl.polar[1], pl.polar[2], pl.polar[3]);
    if (GLint l = glGetUniformLocation(prog, "uArco"); l >= 0) glUniform2f(l, pl.arco[0], pl.arco[1]);
    if (GLint l = glGetUniformLocation(prog, "uSemente"); l >= 0) glUniform1i(l, static_cast<int>(seed));
}

void DrawFullscreenQuad(GLuint vao, GLuint fbo, int vpW, int vpH) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, vpW, vpH);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

#endif  // AM_PIXEL_SORT_USE_GL

}  // namespace

float CalcCelula(float restart, float baseDim) {
    if (!std::isfinite(restart) || restart <= 0.0f) return 0.0f;
    const float safeDim = std::isfinite(baseDim) ? std::max(1.0f, baseDim) : 1.0f;
    return std::max(safeDim / restart, 7.6f);
}

uint32_t CalcSeed(float sortSeed) {
    const float safe = std::isfinite(sortSeed) ? sortSeed : 0.273f;
    const int s = static_cast<int>(safe * 65536.0f);
    return static_cast<uint32_t>(s & 0x7fffffff);
}

Plano CalcPlano(const Valores& v, int w, int h, float escala) {
    const int sw = std::max(1, w);
    const int sh = std::max(1, h);
    const float safeEscala = (std::isfinite(escala) && escala > 0.0f) ? escala : 1.0f;
    if (v.mode == 1) {
        return CalcRaios(v, sw, sh, safeEscala, v.reverse);
    }
    if (v.mode == 2) {
        return CalcCirculos(v, sw, sh, safeEscala, v.reverse);
    }
    return CalcRetas(v, sw, sh, v.reverse);
}

bool RunPixelSortPassChain(
    PixelSortState& st,
    unsigned int srcTex,
    unsigned int outFbo,
    int baseW,
    int baseH,
    int x0,
    int y0,
    int cw,
    int ch,
    bool dePe,
    float escala,
    const Valores& vals,
    const AssetReader& readAsset) {
#ifdef AM_PIXEL_SORT_USE_GL
    if (st.failedIntegerTarget || !srcTex || !outFbo || baseW <= 0 || baseH <= 0 || cw <= 0 || ch <= 0) {
        return false;
    }
    if (!EnsureProgramsReady(st, readAsset)) {
        return false;
    }
    const float safeEscala = (std::isfinite(escala) && escala > 0.0f && escala <= 1.0f) ? escala : 1.0f;
    const Plano pl = CalcPlano(vals, cw, ch, safeEscala);
    if (!pl.valid) {
        return false;
    }

    ++st.frameSeq;
    const bool normalOp = (vals.opacity == 1);
    const bool opaco = (vals.opacity == 0);
    const uint32_t seed = CalcSeed(vals.sortSeed);
    const int sortType = ClampI(vals.sortType, 0, 9);

    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);

    // 1. Threshold mask (R32UI)
    PixelSortFbo* maskA = AcquireIntFbo(st, cw, ch, GL_R32UI);
    if (!maskA) return false;
    {
        const GLuint p = st.progs[0];
        glUseProgram(p);
        SetCommonUniforms(p, cw, ch, x0, y0, dePe, normalOp, pl, sortType, seed);
        BindTex2D(0, srcTex);
        if (GLint l = glGetUniformLocation(p, "uEntrada"); l >= 0) glUniform1i(l, 0);
        if (GLint l = glGetUniformLocation(p, "uLimiar"); l >= 0) glUniform1f(l, std::clamp(vals.threshold, 0.0f, 1.0f));
        if (GLint l = glGetUniformLocation(p, "uAbaixo"); l >= 0) glUniform1i(l, vals.sortDirection == 0 ? 1 : 0);
        DrawFullscreenQuad(st.vao, maskA->fbo, cw, ch);
    }

    // 2. Soften mask (6 separable box passes on R32UI)
    PixelSortFbo* maskCur = maskA;
    const float blurPx = std::max(0.0f, std::isfinite(vals.softenMask) ? vals.softenMask : 0.0f) * safeEscala;
    if (blurPx > 0.0f) {
        PixelSortFbo* maskB = AcquireIntFbo(st, cw, ch, GL_R32UI);
        if (!maskB) {
            ReleaseIntFbo(maskA);
            return false;
        }
        const GLuint p = st.progs[1];
        glUseProgram(p);
        if (GLint l = glGetUniformLocation(p, "uTamanho"); l >= 0) glUniform2i(l, cw, ch);
        if (GLint l = glGetUniformLocation(p, "uLargura"); l >= 0) glUniform1f(l, blurPx);
        PixelSortFbo* alt = maskB;
        for (int pass = 0; pass < 6; ++pass) {
            BindTex2D(0, maskCur->tex);
            if (GLint l = glGetUniformLocation(p, "uEntradaF"); l >= 0) glUniform1i(l, 0);
            if (GLint l = glGetUniformLocation(p, "uVertical"); l >= 0) glUniform1i(l, pass >= 3 ? 1 : 0);
            if (GLint l = glGetUniformLocation(p, "uQual"); l >= 0) glUniform1i(l, pass % 3);
            DrawFullscreenQuad(st.vao, alt->fbo, cw, ch);
            std::swap(maskCur, alt);
        }
        ReleaseIntFbo(alt);
    }

    // 3. Elements grid (RG16UI)
    PixelSortFbo* elemFbo = AcquireIntFbo(st, pl.largura, pl.altura, GL_RG16UI);
    if (!elemFbo) {
        ReleaseIntFbo(maskCur);
        return false;
    }
    {
        const GLuint p = st.progs[2];
        glUseProgram(p);
        SetCommonUniforms(p, cw, ch, x0, y0, dePe, normalOp, pl, sortType, seed);
        BindTex2D(0, srcTex);
        if (GLint l = glGetUniformLocation(p, "uEntrada"); l >= 0) glUniform1i(l, 0);
        BindTex2D(1, maskCur->tex);
        if (GLint l = glGetUniformLocation(p, "uMascara"); l >= 0) glUniform1i(l, 1);
        const float celula = CalcCelula(vals.restart, static_cast<float>(cw) / safeEscala);
        if (GLint l = glGetUniformLocation(p, "uCelula"); l >= 0) glUniform1f(l, celula);
        if (GLint l = glGetUniformLocation(p, "uEscala"); l >= 0) glUniform1f(l, safeEscala);
        DrawFullscreenQuad(st.vao, elemFbo->fbo, pl.largura, pl.altura);
    }
    ReleaseIntFbo(maskCur);

    // 4. Initial pointers (RG16UI)
    PixelSortFbo* ptrA = AcquireIntFbo(st, pl.largura, pl.altura, GL_RG16UI);
    if (!ptrA) {
        ReleaseIntFbo(elemFbo);
        return false;
    }
    {
        const GLuint p = st.progs[3];
        glUseProgram(p);
        SetCommonUniforms(p, cw, ch, x0, y0, dePe, normalOp, pl, sortType, seed);
        BindTex2D(0, elemFbo->tex);
        if (GLint l = glGetUniformLocation(p, "uElementos"); l >= 0) glUniform1i(l, 0);
        DrawFullscreenQuad(st.vao, ptrA->fbo, pl.largura, pl.altura);
    }

    // 5. Pointer jumping (4x per step)
    PixelSortFbo* trechos = ptrA;
    if (pl.largura > 1) {
        PixelSortFbo* ptrB = nullptr;
        const GLuint p = st.progs[4];
        for (int step = 1; step < pl.largura; step *= 4) {
            if (!ptrB) {
                ptrB = AcquireIntFbo(st, pl.largura, pl.altura, GL_RG16UI);
                if (!ptrB) {
                    ReleaseIntFbo(trechos);
                    ReleaseIntFbo(elemFbo);
                    return false;
                }
            }
            glUseProgram(p);
            BindTex2D(0, trechos->tex);
            if (GLint l = glGetUniformLocation(p, "uPonteiros"); l >= 0) glUniform1i(l, 0);
            DrawFullscreenQuad(st.vao, ptrB->fbo, pl.largura, pl.altura);
            std::swap(trechos, ptrB);
        }
        ReleaseIntFbo(ptrB);
    }

    // 6. Local block sort of size 8 (RG16UI)
    PixelSortFbo* ordem = AcquireIntFbo(st, pl.largura, pl.altura, GL_RG16UI);
    if (!ordem) {
        ReleaseIntFbo(trechos);
        ReleaseIntFbo(elemFbo);
        return false;
    }
    {
        const GLuint p = st.progs[5];
        glUseProgram(p);
        BindTex2D(0, elemFbo->tex);
        if (GLint l = glGetUniformLocation(p, "uElementos"); l >= 0) glUniform1i(l, 0);
        BindTex2D(1, trechos->tex);
        if (GLint l = glGetUniformLocation(p, "uTrechos"); l >= 0) glUniform1i(l, 1);
        DrawFullscreenQuad(st.vao, ordem->fbo, pl.largura, pl.altura);
    }
    ReleaseIntFbo(elemFbo);

    // 7. Parallel binary-search merge passes
    if (pl.largura > 8) {
        PixelSortFbo* ordemAlt = AcquireIntFbo(st, pl.largura, pl.altura, GL_RG16UI);
        if (!ordemAlt) {
            ReleaseIntFbo(ordem);
            ReleaseIntFbo(trechos);
            return false;
        }
        const GLuint p = st.progs[6];
        glUseProgram(p);
        for (int metade = 8; metade < pl.largura; metade *= 2) {
            BindTex2D(0, ordem->tex);
            if (GLint l = glGetUniformLocation(p, "uOrdem"); l >= 0) glUniform1i(l, 0);
            BindTex2D(1, trechos->tex);
            if (GLint l = glGetUniformLocation(p, "uTrechos"); l >= 0) glUniform1i(l, 1);
            if (GLint l = glGetUniformLocation(p, "uMetade"); l >= 0) glUniform1i(l, metade);
            DrawFullscreenQuad(st.vao, ordemAlt->fbo, pl.largura, pl.altura);
            std::swap(ordem, ordemAlt);
        }
        ReleaseIntFbo(ordemAlt);
    }

    // 8. Final output scatter -> caller RGBA8 FBO
    {
        const GLuint p = st.progs[7];
        glUseProgram(p);
        SetCommonUniforms(p, cw, ch, x0, y0, dePe, normalOp, pl, sortType, seed);
        BindTex2D(0, srcTex);
        if (GLint l = glGetUniformLocation(p, "uEntrada"); l >= 0) glUniform1i(l, 0);
        BindTex2D(1, ordem->tex);
        if (GLint l = glGetUniformLocation(p, "uOrdem"); l >= 0) glUniform1i(l, 1);
        BindTex2D(2, trechos->tex);
        if (GLint l = glGetUniformLocation(p, "uTrechos"); l >= 0) glUniform1i(l, 2);
        if (GLint l = glGetUniformLocation(p, "uAoContrario"); l >= 0) glUniform1i(l, pl.aoContrario ? 1 : 0);
        if (GLint l = glGetUniformLocation(p, "uMistura"); l >= 0) glUniform1f(l, std::clamp(vals.mixWithSource, 0.0f, 1.0f));
        if (GLint l = glGetUniformLocation(p, "uOpaco"); l >= 0) glUniform1i(l, opaco ? 1 : 0);
        DrawFullscreenQuad(st.vao, outFbo, baseW, baseH);
    }

    ReleaseIntFbo(ordem);
    ReleaseIntFbo(trechos);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glUseProgram(0);
    return true;
#else
    (void)st;
    (void)srcTex;
    (void)outFbo;
    (void)baseW;
    (void)baseH;
    (void)x0;
    (void)y0;
    (void)cw;
    (void)ch;
    (void)dePe;
    (void)escala;
    (void)vals;
    (void)readAsset;
    return false;
#endif
}

void DestroyPixelSortState(PixelSortState& st, bool purgePrograms) {
#ifdef AM_PIXEL_SORT_USE_GL
    for (PixelSortFbo& b : st.pool) {
        DeleteFbo(b);
    }
    st.pool.clear();
    if (st.vao != 0) {
        glDeleteVertexArrays(1, &st.vao);
        st.vao = 0;
    }
    if (purgePrograms) {
        for (unsigned int& p : st.progs) {
            if (p != 0) {
                glDeleteProgram(p);
                p = 0;
            }
        }
        st.progsAttempted = false;
        st.progsOk = false;
        st.failedIntegerTarget = false;
    }
#else
    (void)st;
    (void)purgePrograms;
#endif
}

}  // namespace pixelsort
}  // namespace nova_fx
