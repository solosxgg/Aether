#include "gl_xml_fx.h"
#include "interpolation.h"
#include "xml.h"

#include "include/core/SkAlphaType.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkColorType.h"
#include "include/core/SkImage.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <android/log.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "AMGlXmlFx", __VA_ARGS__)

namespace am {
namespace {

std::string TrimStr(const char* s, size_t len) {
    size_t start = 0;
    while (start < len && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    while (len > start && std::isspace(static_cast<unsigned char>(s[len - 1]))) --len;
    return std::string(s + start, len - start);
}

std::vector<std::string> SplitDelim(const char* s, char delim) {
    std::vector<std::string> out;
    if (!s || !*s) return out;
    const char* cur = s;
    while (*cur) {
        const char* next = std::strchr(cur, delim);
        size_t len = next ? static_cast<size_t>(next - cur) : std::strlen(cur);
        std::string item = TrimStr(cur, len);
        if (!item.empty()) out.push_back(std::move(item));
        if (!next) break;
        cur = next + 1;
    }
    return out;
}

bool ParseHexColor(const char* s, float out[4]) {
    if (!s || s[0] != '#') return false;
    size_t len = std::strlen(s + 1);
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    auto byteAt = [&](size_t idx) -> int {
        int hi = hexVal(s[1 + idx]);
        int lo = hexVal(s[2 + idx]);
        return (hi < 0 || lo < 0) ? -1 : (hi * 16 + lo);
    };
    if (len == 6) {
        int r = byteAt(0), g = byteAt(2), b = byteAt(4);
        if (r < 0 || g < 0 || b < 0) return false;
        out[0] = r / 255.0f;
        out[1] = g / 255.0f;
        out[2] = b / 255.0f;
        out[3] = 1.0f;
        return true;
    }
    if (len == 8) {
        int a = byteAt(0), r = byteAt(2), g = byteAt(4), b = byteAt(6);
        if (a < 0 || r < 0 || g < 0 || b < 0) return false;
        out[0] = r / 255.0f;
        out[1] = g / 255.0f;
        out[2] = b / 255.0f;
        out[3] = a / 255.0f;
        return true;
    }
    return false;
}

float ParseFloatAttr(const char* s, float fallback) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    float v = std::strtof(s, &end);
    return (end != s && std::isfinite(v)) ? v : fallback;
}

int ParseIntAttr(const char* s, int fallback) {
    if (!s || !*s) return fallback;
    char* end = nullptr;
    long v = std::strtol(s, &end, 10);
    return (end != s) ? static_cast<int>(v) : fallback;
}

bool ParseBoolAttr(const char* s, bool fallback) {
    if (!s || !*s) return fallback;
    if (std::strcmp(s, "true") == 0 || std::strcmp(s, "1") == 0) return true;
    if (std::strcmp(s, "false") == 0 || std::strcmp(s, "0") == 0) return false;
    return fallback;
}

void ParseFloatList(const char* s, float* out, int count) {
    if (!s || !*s) return;
    const char* cur = s;
    for (int i = 0; i < count && *cur; ++i) {
        char* end = nullptr;
        float v = std::strtof(cur, &end);
        if (end != cur && std::isfinite(v)) {
            out[i] = v;
        }
        cur = end;
        while (*cur == ',' || std::isspace(static_cast<unsigned char>(*cur))) ++cur;
    }
}

const XmlNode* FindChild(const XmlNode& parent, const char* name) {
    for (const auto& c : parent.children) {
        if (c->name == name) return c.get();
    }
    return nullptr;
}

// --- GLSL ES 3.00 Runner State ---

struct TexBuffer {
    GLuint tex = 0;
    GLuint fbo = 0;
    int w = 0;
    int h = 0;
    GLenum filter = GL_NEAREST;
    GLenum wrap = GL_CLAMP_TO_EDGE;
    GLenum internalFormat = GL_RGBA8;
    bool inUse = false;
};

struct CachedProgram {
    GLuint program = 0;
    GLint locAcPass = -1;
    GLint locAcResolution = -1;
    GLint locAcTexelSize = -1;
    GLint locAcEscalaDePixel = -1;
    GLint locAcTime = -1;
    GLint locAcAspect = -1;
    GLint locAcScreenSize = -1;
    GLint locAcTamanhoDaTela = -1;
    GLint locAcTamanhoDaCamada = -1;
    GLint locAcFrameDuration = -1;
    GLint locAcProgress = -1;
    GLint locAcDuracaoDaCamada = -1;
    GLint locAcRascunho = -1;
    GLint locAcCentroDaCamadaPx = -1;
    GLint locAcCentroDaCamadaNorm = -1;
    GLint locAcCentroDaCamada = -1;
    GLint locAcIteration = -1;
    GLint locAcIterationCount = -1;
    GLint locAcProporcaoDoNode = -1;
    GLint locAcEntradaDePe = -1;
    GLint locAcCamada = -1;
    GLint locAcCamadaOrigem = -1;
    GLint locAcCamadaParaTela = -1;
    GLint locAcParaTela = -1;
    GLint locAcCamadaPropria = -1;
    GLint locAcFolgaDaCamada = -1;
    GLint locAcAlemDaTela = -1;
    GLint locAcEntradaAlemDaTela = -1;
    GLint locAcVelocidadeDoAm = -1;
    GLint locAcGiroPorQuadroDoAm = -1;
    GLint locAcEscalaPorQuadroDoAm = -1;
    GLint locAcPivoDoAm = -1;
    GLint locAcStateFresh = -1;
    GLint locAcAmostras = -1;
    GLint locAcMapaDeOutraCamada = -1;
    GLint locAcCaixaDoTexto = -1;
    GLint locAcTamanhoDoTexto = -1;
    std::vector<GLint> texLocs;
    std::vector<GLint> paramLocs;
    bool failed = false;
};

struct GlRunnerState {
    std::mutex mutex;
    GLuint vao = 0;
    GLuint mrtFbo = 0;
    GLuint unpremulProg = 0;
    GLint unpremulTexLoc = -1;
    GLuint premulProg = 0;
    GLint premulTexLoc = -1;
    GLuint whiteFallbackTex = 0;
    GLuint transparentFallbackTex = 0;
    GLuint noiseFallbackTex = 0;
    std::unordered_map<std::string, CachedProgram> programs;
    std::deque<TexBuffer> pool;
};

GlRunnerState& GetState() {
    static std::mutex mapMutex;
    static std::unordered_map<EGLContext, std::unique_ptr<GlRunnerState>> states;
    EGLContext ctx = eglGetCurrentContext();
    std::lock_guard<std::mutex> lock(mapMutex);
    auto& ptr = states[ctx];
    if (!ptr) ptr = std::make_unique<GlRunnerState>();
    return *ptr;
}

std::mutex& ErrorMutex() {
    static std::mutex m;
    return m;
}

std::string& LastError() {
    static std::string e;
    return e;
}

std::unordered_set<std::string>& ReportedErrors() {
    static std::unordered_set<std::string> s;
    return s;
}

const char* kFullscreenVert = R"(#version 300 es
out vec2 acScreenNorm;
void main() {
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    acScreenNorm = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* kUnpremulFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    vec4 c = texture(uTex, acScreenNorm);
    if (c.a > 1e-5) {
        fragColor = vec4(c.rgb / c.a, c.a);
    } else {
        fragColor = vec4(0.0);
    }
}
)";

const char* kPremulFrag = R"(#version 300 es
precision highp float;
in vec2 acScreenNorm;
out vec4 fragColor;
uniform sampler2D uTex;
void main() {
    vec4 c = texture(uTex, acScreenNorm);
    fragColor = vec4(c.rgb * c.a, c.a);
}
)";

std::string TrimAndTruncateLog(const std::string& raw, size_t maxLen = 180) {
    size_t end = raw.size();
    while (end > 0 && (raw[end - 1] == '\0' || raw[end - 1] == '\n' || raw[end - 1] == '\r' || raw[end - 1] == ' ')) {
        --end;
    }
    std::string clean = raw.substr(0, end);
    if (clean.size() > maxLen) {
        clean.resize(maxLen);
    }
    return clean;
}

GLuint CompileShader(GLenum type, const char* src, const char* label) {
    GLuint shader = glCreateShader(type);
    if (!shader) {
        SetXmlFxError(std::string("glCreateShader failed (") + label + ")");
        return 0;
    }
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        if (len > 0) glGetShaderInfoLog(shader, len, nullptr, &log[0]);
        std::string shortLog = TrimAndTruncateLog(log, 180);
        LOGE("Shader compile failed (%s): %s", label, shortLog.c_str());
        SetXmlFxError(std::string("Shader compile failed (") + label + "): " + shortLog);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint LinkProgram(const char* vertSrc, const char* fragSrc, const char* label) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vertSrc, label);
    if (!vs) return 0;
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragSrc, label);
    if (!fs) {
        glDeleteShader(vs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    if (!prog) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        SetXmlFxError(std::string("glCreateProgram failed (") + label + ")");
        return 0;
    }
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint len = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
        std::string log(len > 0 ? len : 1, '\0');
        if (len > 0) glGetProgramInfoLog(prog, len, nullptr, &log[0]);
        std::string shortLog = TrimAndTruncateLog(log, 180);
        LOGE("Program link failed (%s): %s", label, shortLog.c_str());
        SetXmlFxError(std::string("Program link failed (") + label + "): " + shortLog);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool EnsureCommonResources(GlRunnerState& st) {
    if (!st.vao) {
        glGenVertexArrays(1, &st.vao);
        if (!st.vao) {
            SetXmlFxError("glGenVertexArrays failed");
            return false;
        }
    }
    if (!st.mrtFbo) {
        glGenFramebuffers(1, &st.mrtFbo);
    }
    if (!st.unpremulProg) {
        st.unpremulProg = LinkProgram(kFullscreenVert, kUnpremulFrag, "unpremul");
        if (!st.unpremulProg) return false;
        st.unpremulTexLoc = glGetUniformLocation(st.unpremulProg, "uTex");
    }
    if (!st.premulProg) {
        st.premulProg = LinkProgram(kFullscreenVert, kPremulFrag, "premul");
        if (!st.premulProg) return false;
        st.premulTexLoc = glGetUniformLocation(st.premulProg, "uTex");
    }
    if (!st.whiteFallbackTex) {
        const uint8_t whitePx[4] = {255, 255, 255, 255};
        glGenTextures(1, &st.whiteFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.whiteFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
    }
    if (!st.transparentFallbackTex) {
        const uint8_t zeroPx[4] = {0, 0, 0, 0};
        glGenTextures(1, &st.transparentFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.transparentFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zeroPx);
    }
    if (!st.noiseFallbackTex) {
        constexpr int kNoiseSize = 256;
        std::vector<uint8_t> noiseData(static_cast<size_t>(kNoiseSize) * kNoiseSize * 4);
        uint32_t rng = 0x9E3779B9u;
        for (size_t i = 0; i < noiseData.size(); ++i) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            noiseData[i] = static_cast<uint8_t>(rng >> 24);
        }
        glGenTextures(1, &st.noiseFallbackTex);
        glBindTexture(GL_TEXTURE_2D, st.noiseFallbackTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kNoiseSize, kNoiseSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, noiseData.data());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

std::string BuildFragmentShader(const GlXmlEffectDef& def, const std::string& bodySrc, int fixedPassIdx) {
    std::string hdr;
    hdr.reserve(2600 + bodySrc.size());
    hdr += "#version 300 es\n";
    hdr += "precision highp float;\n";
    hdr += "precision highp int;\n";
    hdr += "in vec2 acScreenNorm;\n";
    if (def.maxOutputs <= 1) {
        hdr += "out vec4 fragColor;\n";
    } else {
        hdr += "layout(location = 0) out vec4 fragColor;\n";
        for (int i = 1; i < def.maxOutputs && i < 4; ++i) {
            hdr += "layout(location = " + std::to_string(i) + ") out vec4 fragColor" + std::to_string(i) + ";\n";
        }
    }
    if (fixedPassIdx >= 0) {
        hdr += "const int acPass = " + std::to_string(fixedPassIdx) + ";\n";
    } else {
        hdr += "uniform int acPass;\n";
    }
    hdr +=
        "uniform vec2 acResolution;\n"
        "uniform vec2 acTexelSize;\n"
        "uniform float acEscalaDePixel;\n"
        "uniform float acTime;\n"
        "uniform float acAspect;\n"
        "uniform vec2 acScreenSize;\n"
        "uniform vec2 acTamanhoDaTela;\n"
        "uniform vec2 acTamanhoDaCamada;\n"
        "uniform float acFrameDuration;\n"
        "uniform float acProgress;\n"
        "uniform float acDuracaoDaCamada;\n"
        "uniform int acRascunho;\n"
        "uniform vec2 acCentroDaCamadaPx;\n"
        "uniform vec2 acCentroDaCamadaNorm;\n"
        "uniform vec2 acCentroDaCamada;\n"
        "uniform int acIteration;\n"
        "uniform int acIterationCount;\n"
        "uniform vec2 acProporcaoDoNode;\n"
        "uniform int acEntradaDePe;\n"
        "uniform vec2 acCamada;\n"
        "uniform vec2 acCamadaOrigem;\n"
        "uniform mat3 acCamadaParaTela;\n"
        "uniform mat3 acParaTela;\n"
        "uniform int acCamadaPropria;\n"
        "uniform vec2 acFolgaDaCamada;\n"
        "uniform vec2 acAlemDaTela;\n"
        "uniform vec2 acEntradaAlemDaTela;\n"
        "uniform vec2 acVelocidadeDoAm;\n"
        "uniform float acGiroPorQuadroDoAm;\n"
        "uniform float acEscalaPorQuadroDoAm;\n"
        "uniform vec2 acPivoDoAm;\n"
        "uniform int acStateFresh;\n"
        "uniform int acAmostras;\n"
        "uniform int acMapaDeOutraCamada;\n"
        "uniform vec4 acCaixaDoTexto;\n"
        "uniform float acTamanhoDoTexto;\n"
        "vec2 acTela(vec2 uv) {\n"
        "    vec3 c = acParaTela * vec3(uv, 1.0);\n"
        "    return c.xy / c.z;\n"
        "}\n"
        "vec2 acCamadaNaTela(vec2 uv) {\n"
        "    vec3 c = acCamadaParaTela * vec3(uv, 1.0);\n"
        "    return c.xy / c.z;\n"
        "}\n"
        "vec2 acPontoNoBuffer(vec2 p) {\n"
        "    float py = acEntradaDePe == 1 ? (1.0 - p.y) : p.y;\n"
        "    return acCamadaOrigem + vec2(p.x, py) * acCamada;\n"
        "}\n"
        "vec2 acBufferNoPonto(vec2 uv) {\n"
        "    vec2 q = (uv - acCamadaOrigem) / max(acCamada, vec2(1e-6));\n"
        "    return vec2(q.x, acEntradaDePe == 1 ? (1.0 - q.y) : q.y);\n"
        "}\n";
    for (const auto& t : def.textures) {
        hdr += "uniform sampler2D ";
        hdr += t.id;
        hdr += ";\n";
    }
    for (const auto& p : def.params) {
        hdr += "uniform ";
        switch (p.kind) {
            case GlXmlParam::Kind::Slider: hdr += "float "; break;
            case GlXmlParam::Kind::Switch: hdr += "bool "; break;
            case GlXmlParam::Kind::Selector: hdr += "int "; break;
            case GlXmlParam::Kind::Color: hdr += "vec4 "; break;
            case GlXmlParam::Kind::Point: hdr += "vec2 "; break;
            case GlXmlParam::Kind::Xyz: hdr += "vec3 "; break;
        }
        hdr += p.id;
        hdr += ";\n";
    }
    if (bodySrc.find("gl_FragColor") != std::string::npos) {
        hdr += "#define gl_FragColor fragColor\n";
    }
    if (bodySrc.find("texture2DProj") != std::string::npos) {
        hdr += "#define texture2DProj textureProj\n";
    }
    if (bodySrc.find("texture2DLod") != std::string::npos) {
        hdr += "#define texture2DLod textureLod\n";
    }
    if (bodySrc.find("texture2DCv") != std::string::npos) {
        hdr += "#define texture2DCv texture\n";
    }
    if (bodySrc.find("texture2D(") != std::string::npos || bodySrc.find("texture2D ") != std::string::npos) {
        hdr += "#define texture2D texture\n";
    }
    if (bodySrc.find("gmLum") != std::string::npos &&
        bodySrc.find("float gmLum") == std::string::npos) {
        hdr += "float gmLum(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n";
    }
    if (bodySrc.find("_Time") != std::string::npos &&
        bodySrc.find("#define _Time") == std::string::npos &&
        bodySrc.find("uniform vec4 _Time") == std::string::npos) {
        hdr += "#define _Time vec4(acTime * 0.05, acTime, acTime * 2.0, acTime * 3.0)\n";
    }
    if (bodySrc.find("_ProjectionParams") != std::string::npos &&
        bodySrc.find("#define _ProjectionParams") == std::string::npos &&
        bodySrc.find("uniform vec4 _ProjectionParams") == std::string::npos) {
        hdr += "#define _ProjectionParams vec4(1.0, 0.3, 1000.0, 0.001)\n";
    }
    if (bodySrc.find("_WorldSpaceCameraPos") != std::string::npos &&
        bodySrc.find("#define _WorldSpaceCameraPos") == std::string::npos &&
        bodySrc.find("uniform vec3 _WorldSpaceCameraPos") == std::string::npos) {
        hdr += "#define _WorldSpaceCameraPos vec3(0.0, 0.0, -1.0)\n";
    }
    if (bodySrc.find(".texture") != std::string::npos) {
        std::string body = bodySrc;
        for (const auto& t : def.textures) {
            const std::string needle = t.id + ".texture";
            size_t pos = 0;
            while ((pos = body.find(needle, pos)) != std::string::npos) {
                body.replace(pos, needle.size(), t.id);
                pos += t.id.size();
            }
        }
        hdr += body;
    } else {
        hdr += bodySrc;
    }
    return hdr;
}

CachedProgram* GetOrCompileProgram(
    GlRunnerState& st,
    const GlXmlEffectDef& def,
    const std::string& cacheKey,
    const std::string& bodySrc,
    int fixedPassIdx) {
    auto it = st.programs.find(cacheKey);
    if (it != st.programs.end()) {
        return it->second.failed ? nullptr : &it->second;
    }
    CachedProgram cp;
    std::string fragSrc = BuildFragmentShader(def, bodySrc, fixedPassIdx);
    cp.program = LinkProgram(kFullscreenVert, fragSrc.c_str(), cacheKey.c_str());
    if (!cp.program) {
        cp.failed = true;
        st.programs[cacheKey] = cp;
        return nullptr;
    }
    cp.locAcPass = glGetUniformLocation(cp.program, "acPass");
    cp.locAcResolution = glGetUniformLocation(cp.program, "acResolution");
    cp.locAcTexelSize = glGetUniformLocation(cp.program, "acTexelSize");
    cp.locAcEscalaDePixel = glGetUniformLocation(cp.program, "acEscalaDePixel");
    cp.locAcTime = glGetUniformLocation(cp.program, "acTime");
    cp.locAcAspect = glGetUniformLocation(cp.program, "acAspect");
    cp.locAcScreenSize = glGetUniformLocation(cp.program, "acScreenSize");
    cp.locAcTamanhoDaTela = glGetUniformLocation(cp.program, "acTamanhoDaTela");
    cp.locAcTamanhoDaCamada = glGetUniformLocation(cp.program, "acTamanhoDaCamada");
    cp.locAcFrameDuration = glGetUniformLocation(cp.program, "acFrameDuration");
    cp.locAcProgress = glGetUniformLocation(cp.program, "acProgress");
    cp.locAcDuracaoDaCamada = glGetUniformLocation(cp.program, "acDuracaoDaCamada");
    cp.locAcRascunho = glGetUniformLocation(cp.program, "acRascunho");
    cp.locAcCentroDaCamadaPx = glGetUniformLocation(cp.program, "acCentroDaCamadaPx");
    cp.locAcCentroDaCamadaNorm = glGetUniformLocation(cp.program, "acCentroDaCamadaNorm");
    cp.locAcCentroDaCamada = glGetUniformLocation(cp.program, "acCentroDaCamada");
    cp.locAcIteration = glGetUniformLocation(cp.program, "acIteration");
    cp.locAcIterationCount = glGetUniformLocation(cp.program, "acIterationCount");
    cp.locAcProporcaoDoNode = glGetUniformLocation(cp.program, "acProporcaoDoNode");
    cp.locAcEntradaDePe = glGetUniformLocation(cp.program, "acEntradaDePe");
    cp.locAcCamada = glGetUniformLocation(cp.program, "acCamada");
    cp.locAcCamadaOrigem = glGetUniformLocation(cp.program, "acCamadaOrigem");
    cp.locAcCamadaParaTela = glGetUniformLocation(cp.program, "acCamadaParaTela");
    cp.locAcParaTela = glGetUniformLocation(cp.program, "acParaTela");
    cp.locAcCamadaPropria = glGetUniformLocation(cp.program, "acCamadaPropria");
    cp.locAcFolgaDaCamada = glGetUniformLocation(cp.program, "acFolgaDaCamada");
    cp.locAcAlemDaTela = glGetUniformLocation(cp.program, "acAlemDaTela");
    cp.locAcEntradaAlemDaTela = glGetUniformLocation(cp.program, "acEntradaAlemDaTela");
    cp.locAcVelocidadeDoAm = glGetUniformLocation(cp.program, "acVelocidadeDoAm");
    cp.locAcGiroPorQuadroDoAm = glGetUniformLocation(cp.program, "acGiroPorQuadroDoAm");
    cp.locAcEscalaPorQuadroDoAm = glGetUniformLocation(cp.program, "acEscalaPorQuadroDoAm");
    cp.locAcPivoDoAm = glGetUniformLocation(cp.program, "acPivoDoAm");
    cp.locAcStateFresh = glGetUniformLocation(cp.program, "acStateFresh");
    cp.locAcAmostras = glGetUniformLocation(cp.program, "acAmostras");
    cp.locAcMapaDeOutraCamada = glGetUniformLocation(cp.program, "acMapaDeOutraCamada");
    cp.locAcCaixaDoTexto = glGetUniformLocation(cp.program, "acCaixaDoTexto");
    cp.locAcTamanhoDoTexto = glGetUniformLocation(cp.program, "acTamanhoDoTexto");
    cp.texLocs.reserve(def.textures.size());
    for (const auto& t : def.textures) {
        cp.texLocs.push_back(glGetUniformLocation(cp.program, t.id.c_str()));
    }
    cp.paramLocs.reserve(def.params.size());
    for (const auto& p : def.params) {
        cp.paramLocs.push_back(glGetUniformLocation(cp.program, p.id.c_str()));
    }
    auto [inserted, _] = st.programs.emplace(cacheKey, std::move(cp));
    return &inserted->second;
}

TexBuffer* AcquireBuffer(GlRunnerState& st, int w, int h, GLenum filter, GLenum wrap, GLenum internalFormat) {
    for (auto& b : st.pool) {
        if (!b.inUse && b.w == w && b.h == h && b.filter == filter && b.wrap == wrap && b.internalFormat == internalFormat) {
            b.inUse = true;
            return &b;
        }
    }
    TexBuffer nb;
    nb.w = w;
    nb.h = h;
    nb.filter = filter;
    nb.wrap = wrap;
    nb.internalFormat = internalFormat;
    nb.inUse = true;

    glGenTextures(1, &nb.tex);
    glBindTexture(GL_TEXTURE_2D, nb.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(filter));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, static_cast<GLint>(wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, static_cast<GLint>(wrap));
    while (glGetError() != GL_NO_ERROR) {}
    const GLenum pixType = (internalFormat == GL_RGBA16F) ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFormat), w, h, 0, GL_RGBA, pixType, nullptr);
    const bool texAllocErr = (glGetError() != GL_NO_ERROR);

    glGenFramebuffers(1, &nb.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, nb.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nb.tex, 0);
    GLenum status = texAllocErr ? GL_FRAMEBUFFER_UNSUPPORTED : glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE && internalFormat != GL_RGBA8) {
        nb.internalFormat = GL_RGBA8;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nb.tex, 0);
        status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        LOGE("AcquireBuffer FBO incomplete: 0x%x (%dx%d)", status, w, h);
        SetXmlFxError("FBO incomplete in AcquireBuffer");
        glDeleteFramebuffers(1, &nb.fbo);
        glDeleteTextures(1, &nb.tex);
        return nullptr;
    }

    st.pool.push_back(nb);
    return &st.pool.back();
}

void ClearBuffer(const TexBuffer* buf) {
    if (!buf) return;
    glBindFramebuffer(GL_FRAMEBUFFER, buf->fbo);
    glViewport(0, 0, buf->w, buf->h);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void ReleaseAllBuffers(GlRunnerState& st) {
    for (auto& b : st.pool) {
        b.inUse = false;
    }
}

void DrawFullscreen(GLuint fbo, int w, int h, GLuint vao) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

} // namespace

std::shared_ptr<GlXmlEffectDef> ParseGlXmlEffect(const XmlNode& root, std::string* error) {
    const XmlNode* passesNode = FindChild(root, "passes");
    const char* id = root.attr("id");
    std::vector<const XmlNode*> shaderNodes;
    for (const auto& c : root.children) {
        if (c->name == "shader") shaderNodes.push_back(c.get());
    }
    const bool isKnownXmlPrefix = id && (
        std::strncmp(id, "nova.effect.", 12) == 0 ||
        std::strncmp(id, "nv.effect.", 10) == 0 ||
        std::strncmp(id, "gm.custom.", 10) == 0);
    if (shaderNodes.empty() && !passesNode && !isKnownXmlPrefix) {
        return nullptr;
    }
    if (!id || !*id) {
        if (error) *error = "xml effect missing id";
        return nullptr;
    }
    if (shaderNodes.empty()) {
        if (error) *error = "xml effect missing <shader>";
        return nullptr;
    }

    auto hasNonSpace = [](const std::string& s) {
        return s.find_first_not_of(" \t\r\n") != std::string::npos;
    };
    std::unordered_map<std::string, std::string> shadersByKey;
    std::vector<std::string> orderedShaders;
    for (const XmlNode* sn : shaderNodes) {
        if (!hasNonSpace(sn->text)) continue;
        orderedShaders.push_back(sn->text);
        if (const char* sid = sn->attr("id"); sid && *sid) {
            shadersByKey[sid] = sn->text;
        }
        if (const char* sname = sn->attr("name"); sname && *sname) {
            shadersByKey[sname] = sn->text;
        }
    }
    if (orderedShaders.empty()) {
        if (error) *error = "xml effect <shader> is empty";
        return nullptr;
    }

    auto def = std::make_shared<GlXmlEffectDef>();
    def->id = id;
    def->shaderBody = orderedShaders[0];
    def->hasPerPassShaders = (orderedShaders.size() > 1);
    if (const XmlNode* iterNode = FindChild(root, "iterations")) {
        if (const char* p = iterNode->attr("param"); p && *p) {
            def->iterationsParam = p;
        }
    }

    if (const XmlNode* paramsNode = FindChild(root, "params")) {
        for (const auto& c : paramsNode->children) {
            if (c->name == "section" || c->name == "tip" || c->name == "preset" || c->name == "preview") {
                continue;
            }
            const char* pid = c->attr("id");
            if (!pid || !*pid) continue;
            if (c->name == "texture") {
                GlXmlTexture tex;
                tex.id = pid;
                const char* src = c->attr("src");
                if (!src || !*src) src = c->attr("srcType");
                const char* emptyAttr = c->attr("empty");
                tex.emptyTransparent = (emptyAttr && std::strcmp(emptyAttr, "transparent") == 0);
                if (!src || !*src || std::strcmp(src, "buffer") == 0) {
                    tex.srcKind = GlXmlTexSrc::Buffer;
                } else if (std::strcmp(src, "content") == 0) {
                    tex.srcKind = GlXmlTexSrc::Content;
                    tex.isContent = true;
                } else if (std::strcmp(src, "backdrop") == 0) {
                    tex.srcKind = GlXmlTexSrc::Backdrop;
                    tex.isBackdrop = true;
                    def->needsBackdrop = true;
                } else if (std::strcmp(src, "original") == 0) {
                    tex.srcKind = GlXmlTexSrc::Original;
                    def->needsSrcRaw = true;
                } else if (std::strcmp(src, "layer") == 0 || std::strcmp(src, "camada") == 0) {
                    tex.srcKind = GlXmlTexSrc::Layer;
                    if (!tex.emptyTransparent) {
                        def->needsSrcRaw = true;
                        def->hasLayerSelfFallback = true;
                    }
                } else if (std::strcmp(src, "mask") == 0) {
                    tex.srcKind = GlXmlTexSrc::Mask;
                } else if (std::strcmp(src, "image") == 0) {
                    tex.srcKind = GlXmlTexSrc::Image;
                } else if (std::strcmp(src, "video") == 0) {
                    tex.srcKind = GlXmlTexSrc::Video;
                    def->needsSrcRaw = true;
                } else {
                    tex.srcKind = GlXmlTexSrc::Custom;
                    def->needsSrcRaw = true;
                }
                tex.scale = std::max(0.001f, ParseFloatAttr(c->attr("scale"), 1.0f));
                tex.width = std::max(0, ParseIntAttr(c->attr("width"), 0));
                tex.height = std::max(0, ParseIntAttr(c->attr("height"), 0));
                tex.margin = std::max(0, ParseIntAttr(c->attr("margin"), 0));
                const char* filter = c->attr("filter");
                tex.filter = (filter && std::strcmp(filter, "nearest") == 0) ? GL_NEAREST : GL_LINEAR;
                const char* wrap = c->attr("wrap");
                if (wrap && std::strcmp(wrap, "repeat") == 0) {
                    tex.wrap = GL_REPEAT;
                } else if (wrap && (std::strcmp(wrap, "mirror") == 0 || std::strcmp(wrap, "mirrored_repeat") == 0)) {
                    tex.wrap = GL_MIRRORED_REPEAT;
                } else {
                    tex.wrap = GL_CLAMP_TO_EDGE;
                }
                const char* fmt = c->attr("format");
                const char* prec = c->attr("precision");
                tex.isSrgb = (fmt && std::strcmp(fmt, "srgb") == 0);
                tex.isHalf = (prec && std::strcmp(prec, "half") == 0) ||
                             (fmt && std::strcmp(fmt, "rgba16f") == 0);
                def->textures.push_back(std::move(tex));
            } else if (c->name == "slider" || c->name == "spinner") {
                const char* opts = c->attr("options");
                if (opts && *opts) {
                    GlXmlParam p;
                    p.id = pid;
                    p.kind = GlXmlParam::Kind::Selector;
                    p.defaultInt = ParseIntAttr(c->attr("default"), 0);
                    p.defaultAnim.value = {static_cast<float>(p.defaultInt)};
                    def->defaults[p.id] = p.defaultAnim;
                    def->params.push_back(std::move(p));
                } else {
                    GlXmlParam p;
                    p.id = pid;
                    p.kind = GlXmlParam::Kind::Slider;
                    p.defaultFloat = ParseFloatAttr(c->attr("default"), 0.0f);
                    p.defaultAnim.value = {p.defaultFloat};
                    def->defaults[p.id] = p.defaultAnim;
                    def->params.push_back(std::move(p));
                }
            } else if (c->name == "switch") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Switch;
                p.defaultBool = ParseBoolAttr(c->attr("default"), false);
                p.defaultAnim.value = {p.defaultBool ? 1.0f : 0.0f};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "selector") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Selector;
                const char* valsAttr = c->attr("values");
                if (valsAttr && *valsAttr) {
                    for (const auto& tok : SplitDelim(valsAttr, '|')) {
                        p.selectorValues.push_back(ParseIntAttr(tok.c_str(), 0));
                    }
                } else {
                    for (const auto& sub : c->children) {
                        if (sub->name == "choice" || sub->name == "option") {
                            if (const char* v = sub->attr("value")) {
                                p.selectorValues.push_back(ParseIntAttr(v, static_cast<int>(p.selectorValues.size())));
                            }
                        }
                    }
                }
                int rawDef = ParseIntAttr(c->attr("default"), 0);
                int idx = rawDef;
                if (!p.selectorValues.empty()) {
                    auto found = std::find(p.selectorValues.begin(), p.selectorValues.end(), rawDef);
                    if (found != p.selectorValues.end()) {
                        idx = static_cast<int>(found - p.selectorValues.begin());
                    } else {
                        idx = std::clamp(rawDef, 0, static_cast<int>(p.selectorValues.size()) - 1);
                    }
                }
                p.defaultInt = idx;
                p.defaultAnim.value = {static_cast<float>(idx)};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "color") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Color;
                if (!ParseHexColor(c->attr("default"), p.defaultVec)) {
                    p.defaultVec[0] = 1.0f;
                    p.defaultVec[1] = 1.0f;
                    p.defaultVec[2] = 1.0f;
                    p.defaultVec[3] = 1.0f;
                }
                p.defaultAnim.value = {p.defaultVec[3], p.defaultVec[0], p.defaultVec[1], p.defaultVec[2]};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "point") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Point;
                float dx = 0.5f;
                float dy = 0.5f;
                if (const char* d = c->attr("default")) {
                    float xy[2] = {0.5f, 0.5f};
                    ParseFloatList(d, xy, 2);
                    dx = xy[0];
                    dy = xy[1];
                }
                const char* attrX = c->attr("defaultX");
                if (!attrX || !*attrX) attrX = c->attr("default-x");
                const char* attrY = c->attr("defaultY");
                if (!attrY || !*attrY) attrY = c->attr("default-y");
                dx = ParseFloatAttr(attrX, dx);
                dy = ParseFloatAttr(attrY, dy);
                p.defaultVec[0] = dx;
                p.defaultVec[1] = dy;
                p.defaultAnim.value = {dx, dy};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "xyz") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Xyz;
                float xyz[3] = {0.0f, 0.0f, 0.0f};
                if (const char* d = c->attr("default")) {
                    ParseFloatList(d, xyz, 3);
                }
                xyz[0] = ParseFloatAttr(c->attr("defaultX"), xyz[0]);
                xyz[1] = ParseFloatAttr(c->attr("defaultY"), xyz[1]);
                xyz[2] = ParseFloatAttr(c->attr("defaultZ"), xyz[2]);
                p.defaultVec[0] = xyz[0];
                p.defaultVec[1] = xyz[1];
                p.defaultVec[2] = xyz[2];
                p.defaultAnim.value = {xyz[0], xyz[1], xyz[2]};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            }
        }
    }

    if (passesNode) {
        for (const auto& c : passesNode->children) {
            if (c->name != "pass") continue;
            GlXmlPass pass;
            if (const char* tgt = c->attr("target")) {
                pass.targets = SplitDelim(tgt, ',');
                if (static_cast<int>(pass.targets.size()) > def->maxOutputs) {
                    def->maxOutputs = std::min<int>(4, static_cast<int>(pass.targets.size()));
                }
            }
            if (const char* sZero = c->attr("skipIfZero")) {
                pass.skipIfZero = SplitDelim(sZero, ',');
            }
            if (const char* sDiff = c->attr("skipIfDifferent")) {
                auto pair = SplitDelim(sDiff, ',');
                if (pair.size() >= 2) pass.skipIfDifferent = {pair[0], pair[1]};
            }
            if (const char* sEq = c->attr("skipIfEqual")) {
                auto pair = SplitDelim(sEq, ',');
                if (pair.size() >= 2) pass.skipIfEqual = {pair[0], pair[1]};
            }
            if (const char* blend = c->attr("blend")) {
                pass.additive = (std::strcmp(blend, "additive") == 0);
            }
            if (const char* sh = c->attr("shader"); sh && *sh) {
                pass.shaderId = sh;
                def->hasPerPassShaders = true;
                auto sit = shadersByKey.find(pass.shaderId);
                if (sit != shadersByKey.end()) {
                    pass.shaderBody = sit->second;
                } else {
                    char* end = nullptr;
                    long idx = std::strtol(sh, &end, 10);
                    if (end != sh && idx >= 0 && static_cast<size_t>(idx) < orderedShaders.size()) {
                        pass.shaderBody = orderedShaders[static_cast<size_t>(idx)];
                    }
                }
            } else if (orderedShaders.size() > 1) {
                const size_t pIdx = def->passes.size();
                if (pIdx < orderedShaders.size()) {
                    pass.shaderBody = orderedShaders[pIdx];
                }
            }
            def->passes.push_back(std::move(pass));
        }
    }

    auto scanMaxOutputs = [&](const std::string& s) {
        if (s.find("fragColor3") != std::string::npos) {
            def->maxOutputs = std::max(def->maxOutputs, 4);
        } else if (s.find("fragColor2") != std::string::npos) {
            def->maxOutputs = std::max(def->maxOutputs, 3);
        } else if (s.find("fragColor1") != std::string::npos) {
            def->maxOutputs = std::max(def->maxOutputs, 2);
        }
    };
    scanMaxOutputs(def->shaderBody);
    for (const auto& p : def->passes) {
        if (!p.shaderBody.empty()) scanMaxOutputs(p.shaderBody);
    }

    if (def->passes.empty()) {
        // Single-pass XML effects omit <passes>; synthesize a default pass targeting final output (acPass = 0).
        GlXmlPass defaultPass;
        def->passes.push_back(std::move(defaultPass));
    }

    return def;
}

sk_sp<SkImage> RunGlXmlEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const sk_sp<SkImage>& sourceImage,
    const sk_sp<SkImage>& backdropImage,
    const LayerEffect& layerEffect,
    const GlXmlFrameInfo& frame) {
    const int baseW = frame.baseW;
    const int baseH = frame.baseH;
    if (!grContext || !sourceImage || baseW <= 0 || baseH <= 0) {
        SetXmlFxError("Invalid arguments to RunGlXmlEffect");
        return nullptr;
    }

    // Flush Skia Ganesh GL before raw GL calls.
    grContext->flushAndSubmit();

    GrBackendTexture srcBackendTex;
    if (!SkImages::GetBackendTextureFromImage(sourceImage, &srcBackendTex, false)) {
        SetXmlFxError("GetBackendTextureFromImage failed");
        return nullptr;
    }
    GrGLTextureInfo srcGlInfo;
    if (!GrBackendTextures::GetGLTextureInfo(srcBackendTex, &srcGlInfo) || srcGlInfo.fID == 0) {
        SetXmlFxError("Invalid Skia GL texture (fID == 0)");
        return nullptr;
    }

    GrGLTextureInfo backdropGlInfo{};
    bool hasBackdropTex = false;
    if (def.needsBackdrop && backdropImage) {
        GrBackendTexture backdropBackendTex;
        if (SkImages::GetBackendTextureFromImage(backdropImage, &backdropBackendTex, false) &&
            GrBackendTextures::GetGLTextureInfo(backdropBackendTex, &backdropGlInfo) &&
            backdropGlInfo.fID != 0) {
            hasBackdropTex = true;
        }
    }

    GlRunnerState& st = GetState();
    std::lock_guard<std::mutex> lock(st.mutex);

    if (!EnsureCommonResources(st)) {
        grContext->resetContext();
        return nullptr;
    }

    GLint maxTexUnits = 16;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxTexUnits);
    const size_t maxUnitCount = static_cast<size_t>(std::max<GLint>(1, maxTexUnits));
    const bool perPassPrograms = def.hasPerPassShaders || def.textures.size() > maxUnitCount;

    CachedProgram* sharedProg = nullptr;
    if (!perPassPrograms) {
        sharedProg = GetOrCompileProgram(st, def, def.id, def.shaderBody, -1);
        if (!sharedProg) {
            grContext->resetContext();
            return nullptr;
        }
    }

    struct BufferGuard {
        GlRunnerState& state;
        ~BufferGuard() { ReleaseAllBuffers(state); }
    } bufferGuard{st};

    // Reset raw GL state that Skia Ganesh GL leaves dirty
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_FALSE);

    // Allocate offscreen buffers for render-target / content / backdrop textures, and map fallbacks for external sources
    std::unordered_map<std::string, TexBuffer*> texMap;
    std::unordered_map<std::string, GLuint> fallbackTexIds;
    TexBuffer* srcRawBuf = nullptr;
    if (def.needsSrcRaw) {
        srcRawBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
        if (!srcRawBuf) {
            grContext->resetContext();
            return nullptr;
        }
    }

    for (const auto& t : def.textures) {
        if (t.srcKind == GlXmlTexSrc::Mask) {
            fallbackTexIds[t.id] = st.whiteFallbackTex;
            continue;
        }
        if (t.srcKind == GlXmlTexSrc::Image) {
            fallbackTexIds[t.id] = st.noiseFallbackTex;
            continue;
        }
        if (t.srcKind == GlXmlTexSrc::Layer && t.emptyTransparent) {
            fallbackTexIds[t.id] = st.transparentFallbackTex;
            continue;
        }
        if (t.srcKind == GlXmlTexSrc::Original || t.srcKind == GlXmlTexSrc::Layer ||
            t.srcKind == GlXmlTexSrc::Video || t.srcKind == GlXmlTexSrc::Custom) {
            fallbackTexIds[t.id] = srcRawBuf ? srcRawBuf->tex : st.transparentFallbackTex;
            continue;
        }

        int tw = baseW;
        int th = baseH;
        if (!t.isContent && !t.isBackdrop) {
            if (t.width > 0 && t.height > 0) {
                tw = t.width;
                th = t.height;
            } else if (t.width > 0) {
                tw = t.width;
                th = std::max(1, static_cast<int>(std::floor(baseH * t.scale)));
            } else if (t.height > 0) {
                tw = std::max(1, static_cast<int>(std::floor(baseW * t.scale)));
                th = t.height;
            } else {
                tw = std::max(1, static_cast<int>(std::floor(baseW * t.scale))) + 2 * t.margin;
                th = std::max(1, static_cast<int>(std::floor(baseH * t.scale))) + 2 * t.margin;
            }
        }
        GLenum fmt = GL_RGBA8;
        if (t.isSrgb) {
            fmt = GL_SRGB8_ALPHA8;
        } else if (t.isHalf || (!t.isContent && !t.isBackdrop && def.passes.size() > 1)) {
            fmt = GL_RGBA16F;
        }
        TexBuffer* buf = AcquireBuffer(st, tw, th, t.filter, t.wrap, fmt);
        if (!buf) {
            grContext->resetContext();
            return nullptr;
        }
        if (!t.isContent && (!t.isBackdrop || !hasBackdropTex)) {
            ClearBuffer(buf);
        }
        texMap[t.id] = buf;
    }
    TexBuffer* finalRawBuf = AcquireBuffer(st, baseW, baseH, GL_LINEAR, GL_CLAMP_TO_EDGE, GL_RGBA8);
    if (!finalRawBuf) {
        grContext->resetContext();
        return nullptr;
    }
    ClearBuffer(finalRawBuf);

    // 1) Unpremultiply Skia source (and backdrop) textures into declared textures
    auto unpremulInto = [&](GLuint srcId, const TexBuffer* dst) {
        glUseProgram(st.unpremulProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcId);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glUniform1i(st.unpremulTexLoc, 0);
        DrawFullscreen(dst->fbo, dst->w, dst->h, st.vao);
    };

    if (srcRawBuf) {
        unpremulInto(srcGlInfo.fID, srcRawBuf);
    }
    for (const auto& t : def.textures) {
        auto dstIt = texMap.find(t.id);
        if (dstIt == texMap.end() || !dstIt->second) continue;
        if (t.isContent) {
            unpremulInto(srcGlInfo.fID, dstIt->second);
        } else if (t.isBackdrop && hasBackdropTex) {
            unpremulInto(backdropGlInfo.fID, dstIt->second);
        }
    }

    // 2) Evaluate animated parameters once per frame
    const float screenW = frame.sceneW > 0 ? static_cast<float>(frame.sceneW) : static_cast<float>(baseW);
    const float screenH = frame.sceneH > 0 ? static_cast<float>(frame.sceneH) : static_cast<float>(baseH);
    const float layerW = frame.areaW > 0.0f ? frame.areaW : static_cast<float>(baseW);
    const float layerH = frame.areaH > 0.0f ? frame.areaH : static_cast<float>(baseH);
    const float workW = frame.workW > 0.0f ? frame.workW : static_cast<float>(baseW);
    const float workH = frame.workH > 0.0f ? frame.workH : static_cast<float>(baseH);
    const float layerCx = frame.areaLeft + layerW * 0.5f;
    const float layerCy = frame.areaTop + layerH * 0.5f;
    const float maxScreenDim = std::max(1.0f, std::max(screenW, screenH));
    const float durMs = std::max(1.0f, frame.layerEndMs - frame.layerStartMs);
    const float progress = std::clamp((frame.timeMs - frame.layerStartMs) / durMs, 0.0f, 1.0f);
    const float camX = std::clamp(layerW / workW, 0.001f, 1.0f);
    const float camY = std::clamp(layerH / workH, 0.001f, 1.0f);
    const float origX = (frame.areaLeft - frame.workLeft) / workW;
    const float origY = ((frame.workTop + workH) - (frame.areaTop + frame.areaH)) / workH;
    static const float kIdentMat3[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};

    auto evalParam = [&](const std::string& name, int idx, float fallback) -> float {
        if (auto d = def.defaults.find(name); d != def.defaults.end()) {
            fallback = d->second.get(idx, frame.localTimeMs, fallback);
        }
        for (const Property& prop : layerEffect.props) {
            if (prop.name != name) continue;
            const float v = prop.anim.get(idx, frame.localTimeMs, fallback);
            return std::isfinite(v) ? v : fallback;
        }
        return fallback;
    };

    struct EvalParamVal {
        float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        bool boolVal = false;
        int intVal = 0;
    };
    std::vector<EvalParamVal> evalParams(def.params.size());
    std::unordered_map<std::string, float> scalarValues;
    scalarValues["acSemRascunho"] = 1.0f;
    scalarValues["acRascunho"] = 0.0f;
    scalarValues["acVelocidadeDoAm"] = 0.0f;
    scalarValues["acGiroPorQuadroDoAm"] = 0.0f;
    scalarValues["acEscalaPorQuadroDoAm"] = 0.0f;

    for (size_t i = 0; i < def.params.size(); ++i) {
        const GlXmlParam& p = def.params[i];
        EvalParamVal& ev = evalParams[i];
        switch (p.kind) {
            case GlXmlParam::Kind::Slider: {
                ev.v[0] = evalParam(p.id, 0, p.defaultFloat);
                scalarValues[p.id] = ev.v[0];
                break;
            }
            case GlXmlParam::Kind::Switch: {
                float v = evalParam(p.id, 0, p.defaultBool ? 1.0f : 0.0f);
                ev.boolVal = v > 0.5f;
                scalarValues[p.id] = ev.boolVal ? 1.0f : 0.0f;
                break;
            }
            case GlXmlParam::Kind::Selector: {
                float v = evalParam(p.id, 0, static_cast<float>(p.defaultInt));
                int idx = static_cast<int>(std::lround(v));
                int outVal = idx;
                if (!p.selectorValues.empty()) {
                    int clamped = std::clamp(idx, 0, static_cast<int>(p.selectorValues.size()) - 1);
                    outVal = p.selectorValues[clamped];
                }
                ev.intVal = outVal;
                scalarValues[p.id] = static_cast<float>(outVal);
                break;
            }
            case GlXmlParam::Kind::Color: {
                ev.v[3] = evalParam(p.id, 0, p.defaultVec[3]); // a
                ev.v[0] = evalParam(p.id, 1, p.defaultVec[0]); // r
                ev.v[1] = evalParam(p.id, 2, p.defaultVec[1]); // g
                ev.v[2] = evalParam(p.id, 3, p.defaultVec[2]); // b
                scalarValues[p.id] = std::max({std::fabs(ev.v[0]), std::fabs(ev.v[1]), std::fabs(ev.v[2]), std::fabs(ev.v[3])});
                break;
            }
            case GlXmlParam::Kind::Point: {
                ev.v[0] = evalParam(p.id, 0, p.defaultVec[0]);
                ev.v[1] = evalParam(p.id, 1, p.defaultVec[1]);
                scalarValues[p.id] = std::max(std::fabs(ev.v[0]), std::fabs(ev.v[1]));
                break;
            }
            case GlXmlParam::Kind::Xyz: {
                ev.v[0] = evalParam(p.id, 0, p.defaultVec[0]);
                ev.v[1] = evalParam(p.id, 1, p.defaultVec[1]);
                ev.v[2] = evalParam(p.id, 2, p.defaultVec[2]);
                scalarValues[p.id] = std::max({std::fabs(ev.v[0]), std::fabs(ev.v[1]), std::fabs(ev.v[2])});
                break;
            }
        }
    }

    auto bindProgramUniforms = [&](const CachedProgram* prog, int iterIdx, int iterCount) {
        if (prog->locAcEscalaDePixel >= 0) glUniform1f(prog->locAcEscalaDePixel, 1.0f);
        if (prog->locAcTime >= 0) glUniform1f(prog->locAcTime, frame.localTimeMs / 1000.0f);
        if (prog->locAcAspect >= 0) glUniform1f(prog->locAcAspect, static_cast<float>(baseW) / static_cast<float>(baseH));
        if (prog->locAcScreenSize >= 0) glUniform2f(prog->locAcScreenSize, screenW, screenH);
        if (prog->locAcTamanhoDaTela >= 0) glUniform2f(prog->locAcTamanhoDaTela, screenW, screenH);
        if (prog->locAcTamanhoDaCamada >= 0) glUniform2f(prog->locAcTamanhoDaCamada, layerW, layerH);
        if (prog->locAcFrameDuration >= 0) glUniform1f(prog->locAcFrameDuration, frame.fps > 0.0f ? 1.0f / frame.fps : 1.0f / 30.0f);
        if (prog->locAcProgress >= 0) glUniform1f(prog->locAcProgress, progress);
        if (prog->locAcDuracaoDaCamada >= 0) glUniform1f(prog->locAcDuracaoDaCamada, durMs / 1000.0f);
        if (prog->locAcRascunho >= 0) glUniform1i(prog->locAcRascunho, 0);
        if (prog->locAcCentroDaCamadaPx >= 0) glUniform2f(prog->locAcCentroDaCamadaPx, layerCx, layerCy);
        if (prog->locAcCentroDaCamadaNorm >= 0) glUniform2f(prog->locAcCentroDaCamadaNorm, layerCx / screenW, (screenH - layerCy) / screenH);
        if (prog->locAcCentroDaCamada >= 0) glUniform2f(prog->locAcCentroDaCamada, layerCx / screenW, layerCy / screenH);
        if (prog->locAcIteration >= 0) glUniform1i(prog->locAcIteration, iterIdx);
        if (prog->locAcIterationCount >= 0) glUniform1i(prog->locAcIterationCount, iterCount);
        if (prog->locAcProporcaoDoNode >= 0) glUniform2f(prog->locAcProporcaoDoNode, screenW / maxScreenDim, screenH / maxScreenDim);
        if (prog->locAcEntradaDePe >= 0) glUniform1i(prog->locAcEntradaDePe, 1);
        if (prog->locAcCamada >= 0) glUniform2f(prog->locAcCamada, camX, camY);
        if (prog->locAcCamadaOrigem >= 0) glUniform2f(prog->locAcCamadaOrigem, origX, origY);
        if (prog->locAcCamadaParaTela >= 0) glUniformMatrix3fv(prog->locAcCamadaParaTela, 1, GL_FALSE, kIdentMat3);
        if (prog->locAcParaTela >= 0) glUniformMatrix3fv(prog->locAcParaTela, 1, GL_FALSE, kIdentMat3);
        if (prog->locAcCamadaPropria >= 0) glUniform1i(prog->locAcCamadaPropria, def.hasLayerSelfFallback ? 1 : 0);
        if (prog->locAcFolgaDaCamada >= 0) glUniform2f(prog->locAcFolgaDaCamada, 1.0f, 1.0f);
        if (prog->locAcAlemDaTela >= 0) glUniform2f(prog->locAcAlemDaTela, 1.0f, 1.0f);
        if (prog->locAcEntradaAlemDaTela >= 0) glUniform2f(prog->locAcEntradaAlemDaTela, 1.0f, 1.0f);
        if (prog->locAcVelocidadeDoAm >= 0) glUniform2f(prog->locAcVelocidadeDoAm, 0.0f, 0.0f);
        if (prog->locAcGiroPorQuadroDoAm >= 0) glUniform1f(prog->locAcGiroPorQuadroDoAm, 0.0f);
        if (prog->locAcEscalaPorQuadroDoAm >= 0) glUniform1f(prog->locAcEscalaPorQuadroDoAm, 0.0f);
        if (prog->locAcPivoDoAm >= 0) glUniform2f(prog->locAcPivoDoAm, 0.0f, 0.0f);
        if (prog->locAcStateFresh >= 0) glUniform1i(prog->locAcStateFresh, 1);
        if (prog->locAcAmostras >= 0) glUniform1i(prog->locAcAmostras, 1);
        if (prog->locAcMapaDeOutraCamada >= 0) glUniform1i(prog->locAcMapaDeOutraCamada, 0);
        if (prog->locAcCaixaDoTexto >= 0) glUniform4f(prog->locAcCaixaDoTexto, 0.0f, 0.0f, 0.0f, 0.0f);
        if (prog->locAcTamanhoDoTexto >= 0) glUniform1f(prog->locAcTamanhoDoTexto, 0.0f);

        for (size_t i = 0; i < def.params.size(); ++i) {
            GLint loc = prog->paramLocs[i];
            if (loc < 0) continue;
            const EvalParamVal& ev = evalParams[i];
            switch (def.params[i].kind) {
                case GlXmlParam::Kind::Slider: glUniform1f(loc, ev.v[0]); break;
                case GlXmlParam::Kind::Switch: glUniform1i(loc, ev.boolVal ? 1 : 0); break;
                case GlXmlParam::Kind::Selector: glUniform1i(loc, ev.intVal); break;
                case GlXmlParam::Kind::Color: glUniform4f(loc, ev.v[0], ev.v[1], ev.v[2], ev.v[3]); break;
                case GlXmlParam::Kind::Point: glUniform2f(loc, ev.v[0], ev.v[1]); break;
                case GlXmlParam::Kind::Xyz: glUniform3f(loc, ev.v[0], ev.v[1], ev.v[2]); break;
            }
        }
    };

    auto tokenVal = [&](const std::string& name) -> float {
        auto it = scalarValues.find(name);
        if (it != scalarValues.end()) return it->second;
        char* end = nullptr;
        float literal = std::strtof(name.c_str(), &end);
        if (end != name.c_str() && *end == '\0' && std::isfinite(literal)) return literal;
        return 0.0f;
    };

    int iterCount = 1;
    if (!def.iterationsParam.empty()) {
        iterCount = std::clamp(static_cast<int>(std::lround(tokenVal(def.iterationsParam))), 1, 16);
    }

    size_t maxBoundUnit = 0;
    const CachedProgram* activeProg = nullptr;
    if (sharedProg) {
        glUseProgram(sharedProg->program);
        activeProg = sharedProg;
        bindProgramUniforms(sharedProg, 0, iterCount);
    }

    for (int iterIdx = 0; iterIdx < iterCount; ++iterIdx) {
        if (sharedProg && iterIdx > 0 && sharedProg->locAcIteration >= 0) {
            glUniform1i(sharedProg->locAcIteration, iterIdx);
        }

        for (size_t passIdx = 0; passIdx < def.passes.size(); ++passIdx) {
            const GlXmlPass& pass = def.passes[passIdx];

            if (!pass.skipIfZero.empty()) {
                bool allZero = true;
                for (const auto& name : pass.skipIfZero) {
                    if (std::fabs(tokenVal(name)) > 1e-6f) {
                        allZero = false;
                        break;
                    }
                }
                if (allZero) continue;
            }
            if (!pass.skipIfDifferent.first.empty() && !pass.skipIfDifferent.second.empty()) {
                if (std::fabs(tokenVal(pass.skipIfDifferent.first) - tokenVal(pass.skipIfDifferent.second)) > 1e-6f) {
                    continue;
                }
            }
            if (!pass.skipIfEqual.first.empty() && !pass.skipIfEqual.second.empty()) {
                if (std::fabs(tokenVal(pass.skipIfEqual.first) - tokenVal(pass.skipIfEqual.second)) <= 1e-6f) {
                    continue;
                }
            }

            CachedProgram* prog = sharedProg;
            if (!prog) {
                const std::string& bodySrc = pass.shaderBody.empty() ? def.shaderBody : pass.shaderBody;
                const std::string key = def.id + "#p" + std::to_string(passIdx);
                prog = GetOrCompileProgram(st, def, key, bodySrc, static_cast<int>(passIdx));
                if (!prog) {
                    grContext->resetContext();
                    return nullptr;
                }
            }
            if (prog != activeProg) {
                glUseProgram(prog->program);
                activeProg = prog;
                bindProgramUniforms(prog, iterIdx, iterCount);
            } else if (!sharedProg && prog->locAcIteration >= 0) {
                glUniform1i(prog->locAcIteration, iterIdx);
            }

            std::vector<TexBuffer*> targets;
            if (pass.targets.empty()) {
                targets.push_back(finalRawBuf);
            } else {
                for (const auto& tName : pass.targets) {
                    auto it = texMap.find(tName);
                    targets.push_back((it != texMap.end() && it->second) ? it->second : finalRawBuf);
                }
            }

            TexBuffer* primaryTarget = targets[0];
            if (prog->locAcPass >= 0) {
                glUniform1i(prog->locAcPass, static_cast<int>(passIdx));
            }
            if (prog->locAcResolution >= 0) {
                glUniform2f(prog->locAcResolution, static_cast<float>(primaryTarget->w), static_cast<float>(primaryTarget->h));
            }
            if (prog->locAcTexelSize >= 0) {
                glUniform2f(prog->locAcTexelSize, 1.0f / static_cast<float>(primaryTarget->w), 1.0f / static_cast<float>(primaryTarget->h));
            }

            // Bind active declared textures to sequential units, unbinding current target(s) to prevent GL feedback loops
            size_t nextUnit = 0;
            for (size_t ti = 0; ti < def.textures.size(); ++ti) {
                if (prog->texLocs[ti] < 0) continue;
                if (nextUnit >= maxUnitCount) {
                    SetXmlFxError("XML effect active texture count exceeds GL_MAX_TEXTURE_IMAGE_UNITS (" + def.id + ")");
                    grContext->resetContext();
                    return nullptr;
                }
                glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(nextUnit));
                const auto& t = def.textures[ti];
                bool isTarget = std::find(pass.targets.begin(), pass.targets.end(), t.id) != pass.targets.end();
                if (isTarget) {
                    glBindTexture(GL_TEXTURE_2D, 0);
                } else {
                    auto it = texMap.find(t.id);
                    if (it != texMap.end() && it->second) {
                        glBindTexture(GL_TEXTURE_2D, it->second->tex);
                    } else {
                        auto fbIt = fallbackTexIds.find(t.id);
                        glBindTexture(GL_TEXTURE_2D, fbIt != fallbackTexIds.end() ? fbIt->second : st.transparentFallbackTex);
                    }
                }
                glUniform1i(prog->texLocs[ti], static_cast<int>(nextUnit));
                ++nextUnit;
                maxBoundUnit = std::max(maxBoundUnit, nextUnit);
            }

            if (pass.additive) {
                glEnable(GL_BLEND);
                glBlendFunc(GL_ONE, GL_ONE);
            } else {
                glDisable(GL_BLEND);
            }

            if (targets.size() <= 1) {
                DrawFullscreen(primaryTarget->fbo, primaryTarget->w, primaryTarget->h, st.vao);
            } else {
                const int count = std::min<int>(4, static_cast<int>(targets.size()));
                GLenum bufs[4] = {
                    GL_COLOR_ATTACHMENT0,
                    GL_COLOR_ATTACHMENT1,
                    GL_COLOR_ATTACHMENT2,
                    GL_COLOR_ATTACHMENT3
                };
                glBindFramebuffer(GL_FRAMEBUFFER, st.mrtFbo);
                for (int i = 0; i < count; ++i) {
                    glFramebufferTexture2D(GL_FRAMEBUFFER, bufs[i], GL_TEXTURE_2D, targets[i]->tex, 0);
                }
                for (int i = count; i < 4; ++i) {
                    glFramebufferTexture2D(GL_FRAMEBUFFER, bufs[i], GL_TEXTURE_2D, 0, 0);
                }
                glDrawBuffers(count, bufs);
                glViewport(0, 0, primaryTarget->w, primaryTarget->h);
                glBindVertexArray(st.vao);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                const GLenum singleBuf = GL_COLOR_ATTACHMENT0;
                glDrawBuffers(1, &singleBuf);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
            }

            if (pass.additive) {
                glDisable(GL_BLEND);
            }
        }

        if (iterIdx + 1 < iterCount) {
            for (const auto& t : def.textures) {
                if (!t.isContent) continue;
                auto dstIt = texMap.find(t.id);
                if (dstIt == texMap.end() || !dstIt->second) continue;
                TexBuffer* dst = dstIt->second;
                glBindFramebuffer(GL_READ_FRAMEBUFFER, finalRawBuf->fbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst->fbo);
                glBlitFramebuffer(0, 0, finalRawBuf->w, finalRawBuf->h, 0, 0, dst->w, dst->h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            }
            ClearBuffer(finalRawBuf);
            if (activeProg) {
                glUseProgram(activeProg->program);
            }
        }
    }

    // Unbind texture units
    for (size_t ti = 0; ti < maxBoundUnit; ++ti) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(ti));
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    // 3) Premultiply final output into a fresh GL texture owned by Skia
    GLuint outTex = 0;
    glGenTextures(1, &outTex);
    glBindTexture(GL_TEXTURE_2D, outTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, baseW, baseH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    GLuint outFbo = 0;
    glGenFramebuffers(1, &outFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, outFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, outTex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        SetXmlFxError("Output FBO incomplete");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteFramebuffers(1, &outFbo);
        glDeleteTextures(1, &outTex);
        grContext->resetContext();
        return nullptr;
    }

    glUseProgram(st.premulProg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, finalRawBuf->tex);
    glUniform1i(st.premulTexLoc, 0);
    DrawFullscreen(outFbo, baseW, baseH, st.vao);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glDeleteFramebuffers(1, &outFbo);

    // Reset Skia's GL state cache after raw GL calls
    grContext->resetContext();

    GrGLTextureInfo outGlInfo;
    outGlInfo.fTarget = GL_TEXTURE_2D;
    outGlInfo.fID = outTex;
    outGlInfo.fFormat = GL_RGBA8;
    outGlInfo.fProtected = skgpu::Protected::kNo;
    GrBackendTexture outBackendTex = GrBackendTextures::MakeGL(baseW, baseH, skgpu::Mipmapped::kNo, outGlInfo);

    struct OutTexCtx {
        GLuint tex;
    };
    auto releaseProc = [](SkImages::ReleaseContext ctx) {
        auto* c = static_cast<OutTexCtx*>(ctx);
        if (c->tex) glDeleteTextures(1, &c->tex);
        delete c;
    };

    return SkImages::BorrowTextureFrom(
        grContext,
        outBackendTex,
        kBottomLeft_GrSurfaceOrigin,
        kRGBA_8888_SkColorType,
        kPremul_SkAlphaType,
        SkColorSpace::MakeSRGB(),
        releaseProc,
        new OutTexCtx{outTex});
}

void SetXmlFxError(const std::string& msg) {
    if (msg.empty()) return;
    std::lock_guard<std::mutex> lock(ErrorMutex());
    if (ReportedErrors().insert(msg).second) {
        if (LastError().empty()) {
            LastError() = msg;
        } else if (LastError().size() < 360) {
            LastError() += " | " + msg;
        }
    }
}

std::string PopXmlFxError() {
    std::lock_guard<std::mutex> lock(ErrorMutex());
    std::string out = std::move(LastError());
    LastError().clear();
    return out;
}

} // namespace am
