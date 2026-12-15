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
    bool inUse = false;
};

struct CachedProgram {
    GLuint program = 0;
    GLint locAcPass = -1;
    GLint locAcResolution = -1;
    GLint locAcEscalaDePixel = -1;
    std::vector<GLint> texLocs;
    std::vector<GLint> paramLocs;
    bool failed = false;
};

struct GlRunnerState {
    std::mutex mutex;
    GLuint vao = 0;
    GLuint unpremulProg = 0;
    GLint unpremulTexLoc = -1;
    GLuint premulProg = 0;
    GLint premulTexLoc = -1;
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
    return true;
}

std::string BuildFragmentShader(const GlXmlEffectDef& def) {
    std::string hdr;
    hdr.reserve(1024 + def.shaderBody.size());
    hdr += "#version 300 es\n";
    hdr += "precision highp float;\n";
    hdr += "precision highp int;\n";
    hdr += "in vec2 acScreenNorm;\n";
    hdr += "out vec4 fragColor;\n";
    hdr += "uniform int acPass;\n";
    hdr += "uniform vec2 acResolution;\n";
    hdr += "uniform float acEscalaDePixel;\n";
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
        }
        hdr += p.id;
        hdr += ";\n";
    }
    hdr += def.shaderBody;
    return hdr;
}

CachedProgram* GetOrCompileProgram(GlRunnerState& st, const GlXmlEffectDef& def) {
    auto it = st.programs.find(def.id);
    if (it != st.programs.end()) {
        return it->second.failed ? nullptr : &it->second;
    }
    CachedProgram cp;
    std::string fragSrc = BuildFragmentShader(def);
    cp.program = LinkProgram(kFullscreenVert, fragSrc.c_str(), def.id.c_str());
    if (!cp.program) {
        cp.failed = true;
        st.programs[def.id] = cp;
        return nullptr;
    }
    cp.locAcPass = glGetUniformLocation(cp.program, "acPass");
    cp.locAcResolution = glGetUniformLocation(cp.program, "acResolution");
    cp.locAcEscalaDePixel = glGetUniformLocation(cp.program, "acEscalaDePixel");
    cp.texLocs.reserve(def.textures.size());
    for (const auto& t : def.textures) {
        cp.texLocs.push_back(glGetUniformLocation(cp.program, t.id.c_str()));
    }
    cp.paramLocs.reserve(def.params.size());
    for (const auto& p : def.params) {
        cp.paramLocs.push_back(glGetUniformLocation(cp.program, p.id.c_str()));
    }
    auto [inserted, _] = st.programs.emplace(def.id, std::move(cp));
    return &inserted->second;
}

TexBuffer* AcquireBuffer(GlRunnerState& st, int w, int h) {
    for (auto& b : st.pool) {
        if (!b.inUse && b.w == w && b.h == h) {
            b.inUse = true;
            return &b;
        }
    }
    TexBuffer nb;
    nb.w = w;
    nb.h = h;
    nb.inUse = true;
    glGenTextures(1, &nb.tex);
    glBindTexture(GL_TEXTURE_2D, nb.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    glGenFramebuffers(1, &nb.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, nb.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nb.tex, 0);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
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
    const XmlNode* shaderNode = FindChild(root, "shader");
    const XmlNode* passesNode = FindChild(root, "passes");
    const char* id = root.attr("id");
    const bool isNovaXml = id && std::strncmp(id, "nova.effect.", 12) == 0;
    if (!shaderNode && !passesNode && !isNovaXml) {
        return nullptr;
    }
    if (!id || !*id) {
        if (error) *error = "xml effect missing id";
        return nullptr;
    }
    if (!shaderNode) {
        if (error) *error = "xml effect missing <shader>";
        return nullptr;
    }
    if (shaderNode->text.find_first_not_of(" \t\r\n") == std::string::npos) {
        if (error) *error = "xml effect <shader> is empty";
        return nullptr;
    }
    if (!passesNode) {
        if (error) *error = "xml effect missing <passes>";
        return nullptr;
    }

    auto def = std::make_shared<GlXmlEffectDef>();
    def->id = id;
    def->shaderBody = shaderNode->text;

    if (const XmlNode* paramsNode = FindChild(root, "params")) {
        for (const auto& c : paramsNode->children) {
            const char* pid = c->attr("id");
            if (!pid || !*pid) continue;
            if (c->name == "texture") {
                GlXmlTexture tex;
                tex.id = pid;
                const char* src = c->attr("src");
                tex.isContent = (src && std::strcmp(src, "content") == 0);
                tex.scale = std::max(0.001f, ParseFloatAttr(c->attr("scale"), 1.0f));
                def->textures.push_back(std::move(tex));
            } else if (c->name == "slider") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Slider;
                p.defaultFloat = ParseFloatAttr(c->attr("default"), 0.0f);
                p.defaultAnim.value = {p.defaultFloat};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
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
                p.defaultInt = ParseIntAttr(c->attr("default"), 0);
                p.defaultAnim.value = {static_cast<float>(p.defaultInt)};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            } else if (c->name == "color") {
                GlXmlParam p;
                p.id = pid;
                p.kind = GlXmlParam::Kind::Color;
                if (!ParseHexColor(c->attr("default"), p.defaultColor)) {
                    p.defaultColor[0] = 1.0f;
                    p.defaultColor[1] = 1.0f;
                    p.defaultColor[2] = 1.0f;
                    p.defaultColor[3] = 1.0f;
                }
                p.defaultAnim.value = {p.defaultColor[3], p.defaultColor[0], p.defaultColor[1], p.defaultColor[2]};
                def->defaults[p.id] = p.defaultAnim;
                def->params.push_back(std::move(p));
            }
        }
    }

    for (const auto& c : passesNode->children) {
        if (c->name != "pass") continue;
        GlXmlPass pass;
        if (const char* tgt = c->attr("target")) {
            pass.target = tgt;
        }
        def->passes.push_back(std::move(pass));
    }

    if (def->passes.empty()) {
        if (error) *error = "xml effect has no passes";
        return nullptr;
    }

    return def;
}

sk_sp<SkImage> RunGlXmlEffect(
    GrDirectContext* grContext,
    const GlXmlEffectDef& def,
    const sk_sp<SkImage>& sourceImage,
    const LayerEffect& layerEffect,
    float localTimeMs,
    int baseW,
    int baseH) {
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

    GlRunnerState& st = GetState();
    std::lock_guard<std::mutex> lock(st.mutex);

    if (!EnsureCommonResources(st)) {
        grContext->resetContext();
        return nullptr;
    }

    CachedProgram* prog = GetOrCompileProgram(st, def);
    if (!prog) {
        grContext->resetContext();
        return nullptr;
    }

    GLint maxTexUnits = 16;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxTexUnits);
    if (def.textures.size() > static_cast<size_t>(std::max<GLint>(0, maxTexUnits))) {
        SetXmlFxError("XML effect texture count exceeds GL_MAX_TEXTURE_IMAGE_UNITS");
        grContext->resetContext();
        return nullptr;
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

    // Allocate offscreen buffers for all declared textures
    std::unordered_map<std::string, TexBuffer*> texMap;
    for (const auto& t : def.textures) {
        int tw = t.isContent ? baseW : std::max(1, static_cast<int>(std::floor(baseW * t.scale)));
        int th = t.isContent ? baseH : std::max(1, static_cast<int>(std::floor(baseH * t.scale)));
        TexBuffer* buf = AcquireBuffer(st, tw, th);
        if (!buf) {
            grContext->resetContext();
            return nullptr;
        }
        texMap[t.id] = buf;
    }
    TexBuffer* finalRawBuf = AcquireBuffer(st, baseW, baseH);
    if (!finalRawBuf) {
        grContext->resetContext();
        return nullptr;
    }

    // 1) Unpremultiply Skia source texture into content texture(s)
    for (const auto& t : def.textures) {
        if (!t.isContent) continue;
        auto dstIt = texMap.find(t.id);
        if (dstIt == texMap.end() || !dstIt->second) continue;
        TexBuffer* dst = dstIt->second;
        glUseProgram(st.unpremulProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcGlInfo.fID);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glUniform1i(st.unpremulTexLoc, 0);
        DrawFullscreen(dst->fbo, dst->w, dst->h, st.vao);
    }

    // 2) Run effect passes
    glUseProgram(prog->program);
    const float pixelScale = std::max(0.01f, static_cast<float>(baseW) / 1080.0f);
    if (prog->locAcEscalaDePixel >= 0) {
        glUniform1f(prog->locAcEscalaDePixel, pixelScale);
    }

    // Bind animated parameters
    auto evalParam = [&](const std::string& name, int idx, float fallback) -> float {
        if (auto d = def.defaults.find(name); d != def.defaults.end()) {
            fallback = d->second.get(idx, localTimeMs, fallback);
        }
        for (const Property& prop : layerEffect.props) {
            if (prop.name != name) continue;
            const float v = prop.anim.get(idx, localTimeMs, fallback);
            return std::isfinite(v) ? v : fallback;
        }
        return fallback;
    };

    for (size_t i = 0; i < def.params.size(); ++i) {
        GLint loc = prog->paramLocs[i];
        if (loc < 0) continue;
        const GlXmlParam& p = def.params[i];
        switch (p.kind) {
            case GlXmlParam::Kind::Slider: {
                float v = evalParam(p.id, 0, p.defaultFloat);
                glUniform1f(loc, v);
                break;
            }
            case GlXmlParam::Kind::Switch: {
                float v = evalParam(p.id, 0, p.defaultBool ? 1.0f : 0.0f);
                glUniform1i(loc, v > 0.5f ? 1 : 0);
                break;
            }
            case GlXmlParam::Kind::Selector: {
                float v = evalParam(p.id, 0, static_cast<float>(p.defaultInt));
                glUniform1i(loc, static_cast<int>(std::lround(v)));
                break;
            }
            case GlXmlParam::Kind::Color: {
                float a = evalParam(p.id, 0, p.defaultColor[3]);
                float r = evalParam(p.id, 1, p.defaultColor[0]);
                float g = evalParam(p.id, 2, p.defaultColor[1]);
                float b = evalParam(p.id, 3, p.defaultColor[2]);
                glUniform4f(loc, r, g, b, a);
                break;
            }
        }
    }

    const size_t maxUnits = std::min<size_t>(def.textures.size(), static_cast<size_t>(std::max<GLint>(0, maxTexUnits)));
    for (size_t passIdx = 0; passIdx < def.passes.size(); ++passIdx) {
        const GlXmlPass& pass = def.passes[passIdx];
        TexBuffer* targetBuf = finalRawBuf;
        if (!pass.target.empty()) {
            auto it = texMap.find(pass.target);
            if (it != texMap.end() && it->second) {
                targetBuf = it->second;
            }
        }

        if (prog->locAcPass >= 0) {
            glUniform1i(prog->locAcPass, static_cast<int>(passIdx));
        }
        if (prog->locAcResolution >= 0) {
            glUniform2f(prog->locAcResolution, static_cast<float>(targetBuf->w), static_cast<float>(targetBuf->h));
        }

        // Bind declared textures, unbinding the current target to prevent GL feedback loops
        for (size_t ti = 0; ti < maxUnits; ++ti) {
            glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(ti));
            const auto& t = def.textures[ti];
            if (!pass.target.empty() && t.id == pass.target) {
                glBindTexture(GL_TEXTURE_2D, 0);
            } else {
                auto it = texMap.find(t.id);
                glBindTexture(GL_TEXTURE_2D, (it != texMap.end() && it->second) ? it->second->tex : 0);
            }
            if (prog->texLocs[ti] >= 0) {
                glUniform1i(prog->texLocs[ti], static_cast<int>(ti));
            }
        }

        DrawFullscreen(targetBuf->fbo, targetBuf->w, targetBuf->h, st.vao);
    }

    // Unbind texture units
    for (size_t ti = 0; ti < maxUnits; ++ti) {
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
