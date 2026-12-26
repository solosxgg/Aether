#include "text.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unordered_map>
#ifdef __ANDROID__
#include <android/asset_manager.h>
#endif
#include "drawing.h"
#include "nova_batch3d_math.h"
#include "textanim.h"
#include "warp.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkContourMeasure.h"
#include "include/core/SkPathMeasure.h"
#include "include/core/SkData.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkImage.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPathUtils.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkTypeface.h"
#include "include/core/SkPathBuilder.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/pathops/SkPathOps.h"
#ifdef __APPLE__
#include "include/ports/SkFontMgr_mac_ct.h"
#elif defined(_WIN32)
#include "include/ports/SkTypeface_win.h"
#elif defined(__ANDROID__)
#include "include/ports/SkFontMgr_android.h"
#else
#include "include/ports/SkFontMgr_fontconfig.h"
#endif
#include "include/ports/SkFontScanner_FreeType.h"
#ifdef AM_FREETYPE_FILES
#include "include/ports/SkFontMgr_empty.h"
#endif
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/TypefaceFontProvider.h"
#include "modules/skunicode/include/SkUnicode_icu.h"
#include "unicode/uchar.h"

namespace am {
using namespace skia::textlayout;
struct TextLine {
    std::string content;
    float baseline = 0, wordSpacing = 0;
    bool rtl = false, split = false;
    long start = -1;
    std::unique_ptr<Paragraph> paragraph;
};
struct TextLayout {
    std::string content, family, path, align, emoji, flags, locale, variation;
    float size = 54, width = 512, height = 0, letterSpacing = 0, lineSpacing = 1;
    int weight = 400, index = 0;
    bool italic = false, imported = false, axes = false, wrap = true, pixel = false, androidLayout = false;
    sk_sp<FontCollection> fonts;
    std::vector<TextLine> lines;
    bool inked = false;
    SkRect ink = SkRect::MakeEmpty();
    std::map<std::string, std::unique_ptr<Paragraph>> shown;
};
namespace {
std::string attr(const XmlNode& n, const char* key, const char* fallback = "") {
    auto s = n.attr(key); return s ? s : fallback;
}
float number(const XmlNode& n, const char* key, float fallback) {
    auto s = n.attr(key); return s ? strtof(s, nullptr) : fallback;
}
sk_sp<SkFontMgr> systemFonts() {
#ifdef __APPLE__
    static auto manager = SkFontMgr_New_CoreText(nullptr);
#elif defined(_WIN32)
    static auto manager = SkFontMgr_New_DirectWrite();
#elif defined(__ANDROID__)
    static auto manager = SkFontMgr_New_Android(nullptr, SkFontScanner_Make_FreeType());
#else
    static auto manager = SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
#endif
    return manager;
}
sk_sp<SkFontMgr> FileFonts(const sk_sp<SkFontMgr>& fallback) {
#ifdef AM_FREETYPE_FILES
    static auto manager = SkFontMgr_New_Custom_Empty();
    return manager ? manager : fallback;
#else
    return fallback;
#endif
}
const char kEmojiFamily[] = "absent-emoji";
const char kFlagFamily[] = "absent-emoji-flags";
const char kEmojiLocale[] = "und-Zsye";
sk_sp<SkTypeface> EmojiFace(const std::string& path) {
    static std::mutex lock;
    static std::map<std::string, sk_sp<SkTypeface>> faces;
    std::lock_guard<std::mutex> hold(lock);
    if (auto found = faces.find(path); found != faces.end()) return found->second;
    const char* locale[] = {kEmojiLocale};
    sk_sp<SkTypeface> face = path.empty() ? systemFonts()->matchFamilyStyleCharacter(nullptr, SkFontStyle(), locale, 1, 0x1F600)
                                          : FileFonts(systemFonts())->makeFromFile(path.c_str());
    if (face) faces[path] = face;
    return face;
}
sk_sp<SkTypeface> TextFace(const TextLayout& text, const sk_sp<SkFontMgr>& manager) {
#ifdef _WIN32
    struct _stat64 info {};
    const bool found = _wstat64(std::filesystem::path(std::u8string(text.path.begin(), text.path.end())).c_str(), &info) == 0;
#else
    struct stat info {};
    const bool found = stat(text.path.c_str(), &info) == 0;
#endif
#ifdef __APPLE__
    const long nanos = (long)info.st_mtimespec.tv_nsec;
#elif defined(_WIN32)
    const long nanos = 0;
#else
    const long nanos = (long)info.st_mtim.tv_nsec;
#endif
    const std::string stamp = found ? std::to_string(info.st_size) + ":" + std::to_string(info.st_ino) + ":" + std::to_string(info.st_mtime) + "." + std::to_string(nanos) : "";
    struct Cached {
        sk_sp<SkTypeface> face;
        std::vector<SkFontParameters::Variation::Axis> axes;
        bool weighted = false;
        uint64_t used = 0;
    };
    static std::mutex lock;
    static std::map<std::string, Cached> faces;
    static uint64_t clock = 0;
    const auto find = [&](const std::string& key, Cached* out) {
        std::lock_guard<std::mutex> hold(lock);
        auto found = faces.find(key);
        if (found == faces.end()) return false;
        found->second.used = ++clock;
        *out = found->second;
        return true;
    };
    const auto keep = [&](const std::string& key, Cached entry) {
        std::lock_guard<std::mutex> hold(lock);
        if (faces.size() >= 64 && !faces.count(key)) {
            faces.erase(std::min_element(faces.begin(), faces.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; }));
        }
        entry.used = ++clock;
        faces[key] = std::move(entry);
    };
    const std::string file = text.path + "\n" + std::to_string(text.index) + "\n" + stamp;
    Cached base;
    if (!find(file, &base)) {
        base.face = FileFonts(manager)->makeFromFile(text.path.c_str(), text.index);
        if (!base.face) return nullptr;
        const int count = base.face->getVariationDesignParameters({});
        if (count > 0 && count <= 64) {
            base.axes.resize(count);
            base.face->getVariationDesignParameters(base.axes);
            base.weighted = std::any_of(base.axes.begin(), base.axes.end(), [](const auto& a) { return a.tag == SkSetFourByteTag('w', 'g', 'h', 't'); });
        }
        keep(file, base);
    }
    const bool weighs = !(text.imported && !text.axes);
    if (base.axes.empty() || (!weighs && text.variation.empty())) return base.face;
    const std::string key = file + "\n" + (base.weighted && weighs ? std::to_string(text.weight) : "-") + "\n" + text.variation;
    Cached made;
    if (find(key, &made)) return made.face;
    std::map<SkFourByteTag, float> chosen;
    for (size_t at = 0; at < text.variation.size();) {
        const size_t end = std::min(text.variation.find(',', at), text.variation.size());
        if (end >= at + 6 && text.variation[at + 4] == '=') {
            const char* tag = text.variation.c_str() + at;
            chosen[SkSetFourByteTag(tag[0], tag[1], tag[2], tag[3])] = strtof(tag + 5, nullptr);
        }
        at = end + 1;
    }
    std::vector<SkFontArguments::VariationPosition::Coordinate> coordinates;
    for (const auto& axis : base.axes) {
        float value = axis.tag == SkSetFourByteTag('w', 'g', 'h', 't') && weighs ? text.weight : axis.def;
        if (auto found = chosen.find(axis.tag); found != chosen.end() && std::isfinite(found->second)) value = found->second;
        coordinates.push_back({axis.tag, std::clamp(value, axis.min, axis.max)});
    }
    SkFontArguments arguments;
    arguments.setVariationDesignPosition({coordinates.data(), (int)coordinates.size()});
    made.face = base.face->makeClone(arguments);
    if (!made.face) made.face = base.face;
    keep(key, made);
    return made.face;
}
class EmojiFonts : public TypefaceFontProvider {
public:
    explicit EmojiFonts(std::vector<sk_sp<SkTypeface>> faces) : fFaces(std::move(faces)) {}
    sk_sp<SkTypeface> onMatchFamilyStyleCharacter(const char[], const SkFontStyle&, const char* bcp47[], int count,
                                                  SkUnichar character) const override {
        if (!std::any_of(bcp47, bcp47 + count, [](const char* tag) { return tag && std::string_view(tag) == kEmojiLocale; })) return nullptr;
        for (const auto& face : fFaces) {
            if (face && face->unicharToGlyph(character)) return face;
        }
        return nullptr;
    }
private:
    std::vector<sk_sp<SkTypeface>> fFaces;
};
std::vector<std::pair<size_t, size_t>> EmojiRuns(SkUnicode* unicode, const std::string& content) {
    std::vector<std::pair<size_t, size_t>> runs;
    if (!unicode) return runs;
    std::vector<int> starts;
    const std::vector<uint32_t> points = textanim::CodePoints(content, &starts);
    auto at = [&](size_t i) { return i < points.size() ? (SkUnichar)points[i] : -1; };
    auto keycap = [](SkUnichar c) { return c == '#' || c == '*' || (c >= '0' && c <= '9'); };
    for (size_t i = 0; i < points.size(); i++) {
        const SkUnichar c = at(i), next = at(i + 1);
        const bool flag = unicode->isRegionalIndicator(c) && unicode->isRegionalIndicator(next);
        const bool emoji = flag || (keycap(c) ? next == 0x20E3 || (next == 0xFE0F && at(i + 2) == 0x20E3)
                                              : unicode->isEmoji(c) && !unicode->isEmojiComponent(c) &&
                                                (c >= 0x1F000 || next == 0xFE0F || (next != 0xFE0E && u_hasBinaryProperty(c, UCHAR_EMOJI_PRESENTATION))));
        if (!emoji) continue;
        size_t end = i + (flag ? 2 : 1);
        while (end < points.size()) {
            const SkUnichar d = at(end);
            if (d == 0xFE0F || d == 0x20E3 || unicode->isEmojiModifier(d) || (d >= 0xE0020 && d <= 0xE007F)) end++;
            else if (d == 0x200D && end + 1 < points.size()) end += 2;
            else break;
        }
        const size_t from = starts[i], to = end < points.size() ? starts[end] : content.size();
        if (!runs.empty() && runs.back().second == from) runs.back().second = to;
        else runs.push_back({from, to});
        i = end - 1;
    }
    return runs;
}
std::unique_ptr<Paragraph> paragraph(TextLayout& text, const std::string& content,
                                     bool rtl, float wordSpacing, bool prepared, bool tabular = false,
                                     const float* letterSpacingOverride = nullptr) {
    const float ls = letterSpacingOverride ? *letterSpacingOverride : text.letterSpacing;
    TextStyle style;
    style.setColor(SK_ColorWHITE);
    style.setFontSize(text.size);
    style.setFontStyle(SkFontStyle(text.weight, SkFontStyle::kNormal_Width,
        text.italic ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant));
    style.setFontFamilies({SkString(text.family)});
    style.setLetterSpacing(text.pixel ? std::round(ls * text.size) : ls * text.size);
    style.setWordSpacing(wordSpacing);
    if (!text.locale.empty()) style.setLocale(SkString(text.locale));
    if (tabular) style.addFontFeature(SkString("tnum"), 1);
    if (text.pixel) {
        style.setSubpixel(false);
        style.setFontHinting(SkFontHinting::kNone);
    }
    ParagraphStyle settings;
    settings.setTextStyle(style);
    settings.setTextDirection(rtl ? TextDirection::kRtl : TextDirection::kLtr);
    settings.setTextAlign(prepared ? TextAlign::kLeft : text.align == "center" ? TextAlign::kCenter : text.align == "right" ? TextAlign::kEnd :
        text.align == "justify" && !prepared ? TextAlign::kJustify : TextAlign::kStart);
    const sk_sp<SkUnicode> unicode = SkUnicodes::ICU::Make();
    auto builder = ParagraphBuilder::make(settings, text.fonts, unicode);
    TextStyle emoji = style;
    emoji.setFontFamilies({SkString(kEmojiFamily), SkString(kFlagFamily)});
    size_t done = 0;
    for (const auto& [from, to] : EmojiRuns(unicode.get(), content)) {
        builder->addText(content.data() + done, from - done);
        builder->pushStyle(emoji);
        builder->addText(content.data() + from, to - from);
        builder->pop();
        done = to;
    }
    builder->addText(content.data() + done, content.size() - done);
    auto result = builder->Build();
    result->layout(prepared ? std::max(text.width, (text.size * 2 + std::fabs(ls * text.size)) * content.size())
                            : text.width + ls * text.size);
    return result;
}
float Natural(TextLayout& text, const std::string& content, bool rtl) {
    return content.empty() ? 0 : paragraph(text, content, rtl, 0, true)->getMaxIntrinsicWidth();
}
struct Span {
    size_t from, to;
};
bool SpaceBefore(const std::string& s, size_t from, size_t end, size_t* at) {
    if (end > from && s[end - 1] == ' ') *at = end - 1;
    else if (end >= from + 3 && s.compare(end - 3, 3, "\xE3\x80\x80") == 0) *at = end - 3;
    else return false;
    return true;
}
bool Broken(const std::string& s, Span span) { return span.to > span.from && s[span.to - 1] == '\n'; }
size_t Unbroken(const std::string& s, size_t from, size_t end) {
    if (end > from && s[end - 1] == '\n') end--;
    if (end > from && s[end - 1] == '\r') end--;
    return end;
}
bool Overflows(TextLayout& text, const std::string& content, bool rtl) {
    size_t at;
    return SpaceBefore(content, 0, Unbroken(content, 0, content.size()), &at) && Natural(text, content.substr(0, at), rtl) > text.width + 0.5f;
}
float Spread(TextLayout& text, const std::string& content, bool rtl) {
    const auto spaces = std::count(content.begin(), content.end(), ' ');
    return spaces ? (text.width - Natural(text, content, rtl)) / spaces : 0;
}
std::string Visible(std::string raw) {
    size_t at;
    if (SpaceBefore(raw, 0, raw.size(), &at)) raw.resize(at);
    else if (!raw.empty() && std::isspace((unsigned char)raw.back())) raw.pop_back();
    if (!raw.empty() && raw.back() == '\r') raw.pop_back();
    return raw;
}
bool RightToLeft(const std::string& s, size_t from, size_t to) {
    for (uint32_t c : textanim::CodePoints(s.substr(from, to - from))) {
        const UCharDirection d = u_charDirection((UChar32)c);
        if (d == U_LEFT_TO_RIGHT) return false;
        if (d == U_RIGHT_TO_LEFT || d == U_RIGHT_TO_LEFT_ARABIC) return true;
    }
    return false;
}
bool Rewrapped(TextLayout& text, const std::string& src, size_t from, size_t to, bool rtl, std::vector<TextLine>* made, std::vector<Span>* spans) {
    const size_t close = Unbroken(src, from, to);
    if (close <= from) return false;
    auto p = paragraph(text, src.substr(from, close - from), rtl, 0, false);
    const size_t count = p->lineNumber();
    if (count == 0) return false;
    size_t next = from + p->getActualTextRange(0, true).start;
    for (size_t j = 0; j < count; j++) {
        const size_t start = next;
        next = j + 1 < count ? from + p->getActualTextRange((int)j + 1, true).start : to;
        if (start > next || next > to) return false;
        TextLine line;
        line.content = Visible(src.substr(start, next - start));
        line.rtl = rtl;
        line.split = true;
        line.wordSpacing = text.align == "justify" && j + 1 < count ? Spread(text, line.content, rtl) : 0;
        made->push_back(std::move(line));
        spans->push_back({start, next});
    }
    return true;
}
void Respace(TextLayout& text, const std::string& src, std::vector<TextLine>& lines, std::vector<Span>& spans) {
    const auto hard = [&](size_t i) { return i + 1 == lines.size() || Broken(src, spans[i]); };
    for (size_t i = 0; i < lines.size();) {
        const Span s = spans[i];
        const bool rtl = lines[i].rtl;
        const size_t end = Unbroken(src, s.from, s.to);
        size_t run = end;
        for (size_t at; SpaceBefore(src, s.from, run, &at);) run = at;
        if (run == end || !Overflows(text, lines[i].content, rtl)) {
            i++;
            continue;
        }
        int count = 0;
        for (size_t at = run; at < end; at += src[at] == ' ' ? 1 : 3) count++;
        const float before = Natural(text, src.substr(s.from, run - s.from), rtl);
        const std::vector<int> rows = textanim::SpaceRows(before, (Natural(text, src.substr(s.from, end - s.from), rtl) - before) / count, count, text.width);
        if (rows.size() < 2) {
            i++;
            continue;
        }
        std::vector<size_t> cut{s.from};
        size_t at = run;
        for (int n : rows) {
            for (int k = 0; k < n; k++) at += src[at] == ' ' ? 1 : 3;
            cut.push_back(at);
        }
        size_t last = i;
        while (!hard(last)) last++;
        const bool soft = last > i;
        const size_t keep = soft ? rows.size() - 1 : rows.size();
        std::vector<TextLine> made;
        std::vector<Span> placed;
        for (size_t r = 0; r < keep; r++) {
            TextLine part;
            part.content = src.substr(cut[r], cut[r + 1] - cut[r]);
            part.rtl = rtl;
            part.split = true;
            part.wordSpacing = text.align == "justify" && (soft || r + 1 < keep) ? Spread(text, part.content, rtl) : 0;
            made.push_back(std::move(part));
            placed.push_back({cut[r], r + 1 < keep || soft ? cut[r + 1] : s.to});
        }
        const bool merged = soft && Rewrapped(text, src, cut[keep], spans[last].to, rtl, &made, &placed);
        if (soft && !merged) {
            made.resize(keep);
            placed.resize(keep);
            last = i;
            TextLine rest;
            rest.content = src.substr(cut[keep], end - cut[keep]);
            rest.rtl = rtl;
            rest.split = true;
            made.push_back(std::move(rest));
            placed.push_back({cut[keep], s.to});
        }
        const size_t added = made.size();
        lines.erase(lines.begin() + i, lines.begin() + last + 1);
        spans.erase(spans.begin() + i, spans.begin() + last + 1);
        lines.insert(lines.begin() + i, std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
        spans.insert(spans.begin() + i, placed.begin(), placed.end());
        i += merged ? keep : added;
    }
}
bool Located(TextLayout& text, std::vector<Span>* spans) {
    const std::string& src = text.content;
    size_t byte = 0;
    long unit = 0;
    for (const TextLine& line : text.lines) {
        if (line.start < unit) return false;
        while (unit < line.start && byte < src.size()) {
            const unsigned char c = src[byte];
            const size_t length = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            unit += length == 4 ? 2 : 1;
            byte += length;
        }
        if (unit != line.start || byte > src.size() || src.compare(byte, line.content.size(), line.content) != 0) return false;
        if (!spans->empty()) spans->back().to = byte;
        spans->push_back({byte, src.size()});
    }
    return true;
}
void Unhang(TextLayout& text) {
    std::vector<Span> spans;
    if (Located(text, &spans)) {
        Respace(text, text.content, text.lines, spans);
        return;
    }
    std::string joined;
    spans.clear();
    for (const TextLine& line : text.lines) {
        spans.push_back({joined.size(), joined.size() + line.content.size() + 1});
        joined += line.content + "\n";
    }
    Respace(text, joined, text.lines, spans);
}
void SplitParagraph(TextLayout& text, Paragraph& p) {
    const int count = (int)p.lineNumber();
    const std::string& src = text.content;
    std::vector<TextLine> lines(count);
    std::vector<Span> spans(count);
    bool rtl = false;
    for (int i = 0; i < count; i++) {
        const size_t from = p.getActualTextRange(i, true).start;
        const size_t to = i + 1 < count ? p.getActualTextRange(i + 1, true).start : src.size();
        if (from > to || to > src.size()) return;
        if (i == 0 || Broken(src, spans[i - 1])) rtl = RightToLeft(src, from, std::min(src.find('\n', from), src.size()));
        lines[i].content = Visible(src.substr(from, to - from));
        lines[i].rtl = rtl;
        spans[i] = {from, to};
    }
    for (int i = 0; i + 1 < count && text.align == "justify"; i++) {
        if (!Broken(src, spans[i])) lines[i].wordSpacing = Spread(text, lines[i].content, lines[i].rtl);
    }
    if (text.wrap) Respace(text, src, lines, spans);
    text.lines = std::move(lines);
}
float Rounded(double v) { return v >= 0 ? (float)std::floor(v + 0.5) : -(float)std::floor(-v + 0.5); }
void Stack(TextLayout& text, SkFontMetrics m, const SkTypeface* face) {
    if (text.lines.empty()) text.lines.emplace_back();
    for (auto& line : text.lines) line.paragraph = paragraph(text, line.content, line.rtl, line.wordSpacing, true);
    SkString family;
    if (face) face->getFamilyName(&family);
    if (family.equals("Roboto") || family.equals("Roboto Mono")) {
        m.fTop = std::min(m.fTop, -text.size * (family.equals("Roboto") ? 2163 : 2146) / 2048);
        m.fBottom = std::max(m.fBottom, text.size * 555 / 2048);
    }
    float top = std::floor(text.pixel ? m.fTop : std::min(m.fTop, m.fAscent));
    float bottom = std::ceil(text.pixel ? m.fBottom : std::max(m.fBottom, m.fDescent));
    if (!std::isfinite(top) || !std::isfinite(bottom) || !(bottom > top)) {
        top = -text.size;
        bottom = std::max(1.0f, text.size * 0.25f);
    }
    float v = 0;
    for (size_t i = 0; i < text.lines.size(); i++) {
        LineMetrics line;
        const bool measured = text.lines[i].paragraph->getLineMetricsAt(0, &line);
        const float above = i == 0 ? top : std::floor(std::min(m.fAscent, measured ? (float)-line.fAscent : 0.f) + 0.5f);
        const float below = i + 1 == text.lines.size() ? bottom : std::floor(std::max(m.fDescent, measured ? (float)line.fDescent : 0.f) + 0.5f);
        text.lines[i].baseline = v - above;
        v += below - above + (i + 1 < text.lines.size() ? Rounded((below - above) * (text.lineSpacing - 1.0)) : 0.f);
    }
    text.height = (std::isfinite(v) && v > 0.0f) ? v : std::max(1.0f, text.size);
}
void layout(TextLayout& text) {
    if (text.fonts) return;
    auto manager = systemFonts();
    text.fonts = sk_make_sp<FontCollection>();
    const char* const defaultFamily =
#ifdef __APPLE__
        "Helvetica"
#elif defined(_WIN32)
        "Arial"
#else
        "sans-serif"
#endif
    ;
    text.fonts->setDefaultFontManager(manager, defaultFamily);
    sk_sp<SkTypeface> face = text.path.empty() ? nullptr : TextFace(text, manager);
    const sk_sp<SkTypeface> emoji = EmojiFace(text.emoji), flags = text.flags.empty() ? nullptr : EmojiFace(text.flags);
    auto provider = sk_make_sp<EmojiFonts>(std::vector<sk_sp<SkTypeface>>{emoji, flags});
    if (face) {
        text.family = "light-motion-text";
        provider->registerTypeface(face, SkString(text.family));
    }
    if (emoji) provider->registerTypeface(emoji, SkString(kEmojiFamily));
    if (flags) provider->registerTypeface(flags, SkString(kFlagFamily));
    text.fonts->setAssetFontManager(provider);
    if (!face) {
        auto styleOf = [&](int w, bool it) {
            return SkFontStyle(w, SkFontStyle::kNormal_Width, it ? SkFontStyle::kItalic_Slant : SkFontStyle::kUpright_Slant);
        };
        face = manager->matchFamilyStyle(text.family.c_str(), styleOf(text.weight, text.italic));
        if (!face) {
            // Infer style hints from imported font filenames (e.g. "Helvetica-Bold.ttf") when falling back.
            if (text.weight == 400 && !text.italic) {
                std::string lower = text.family;
                std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (lower.find("black") != std::string::npos || lower.find("heavy") != std::string::npos) text.weight = 900;
                else if (lower.find("extrabold") != std::string::npos || lower.find("ultrabold") != std::string::npos) text.weight = 800;
                else if (lower.find("semibold") != std::string::npos || lower.find("demibold") != std::string::npos) text.weight = 600;
                else if (lower.find("bold") != std::string::npos) text.weight = 700;
                else if (lower.find("medium") != std::string::npos) text.weight = 500;
                else if (lower.find("extralight") != std::string::npos || lower.find("ultralight") != std::string::npos) text.weight = 200;
                else if (lower.find("light") != std::string::npos) text.weight = 300;
                else if (lower.find("thin") != std::string::npos) text.weight = 100;
                if (lower.find("italic") != std::string::npos || lower.find("oblique") != std::string::npos) text.italic = true;
            }
            const SkFontStyle fallbackStyle = styleOf(text.weight, text.italic);
            face = manager->matchFamilyStyle(defaultFamily, fallbackStyle);
            if (!face) face = manager->matchFamilyStyle(nullptr, fallbackStyle);
            if (!face) face = manager->legacyMakeTypeface(nullptr, fallbackStyle);
            text.family = defaultFamily;
        }
    }
    SkFont font(face, text.size);
    SkFontMetrics metrics;
    font.getMetrics(&metrics);
    if (!text.lines.empty()) {
        if (text.wrap) Unhang(text);
    } else {
        SplitParagraph(text, *paragraph(text, text.content, false, 0, !text.wrap));
    }
    Stack(text, metrics, face.get());
}
}
void AlightText(TextLayout& text, bool transformed) { text.androidLayout = !transformed; }
std::shared_ptr<TextLayout> ParseText(const XmlNode& n) {
    auto text = std::make_shared<TextLayout>();
    if (auto content = n.child("content")) text->content = content->text;
    text->size = std::max(.03f, number(n, "size", 18) * 3);
    text->width = std::max(1.f, number(n, "wrapWidth", 512));
    text->align = attr(n, "align", "left");
    text->path = attr(n, "_fontPath");
    text->family = attr(n, "_fontFamily", "sans-serif");
    text->weight = number(n, "_fontWeight", 400);
    text->index = number(n, "_fontIndex", 0);
    text->italic = attr(n, "_fontItalic") == "true";
    text->emoji = attr(n, "_emoji");
    text->flags = attr(n, "_emojiFlags");
    text->locale = attr(n, "_locale");
    text->imported = attr(n, "font").starts_with("imported?");
    text->axes = attr(n, "_fontAxes") == "true";
    text->variation = attr(n, "_fontVariation");
    text->pixel = attr(n, "textMetrics") == "pixel";
    for (const auto& child : n.children) {
        if (child->name == "effect" && attr(*child, "id") == "absent.textpath" && attr(*child, "hidden") != "true") text->wrap = false;
    }
    for (const auto& child : n.children) {
        const std::string id = attr(*child, "id");
        if (child->name != "effect" || (id != "absent.textspacing" && id != "com.alightcreative.effects.textspacing") || attr(*child, "hidden") == "true") continue;
        for (const auto& p : child->children) {
            if (attr(*p, "name") == "letterspacing") text->letterSpacing = number(*p, "value", 0);
            if (attr(*p, "name") == "linespacing") text->lineSpacing = number(*p, "value", 1);
        }
        break;
    }
    text->letterSpacing = number(n, "_letterSpacing", text->letterSpacing);
    text->lineSpacing = number(n, "_lineSpacing", text->lineSpacing);
    if (auto prepared = n.child("_layout")) {
        for (const auto& line : prepared->children) {
            TextLine l;
            l.content = line->text;
            l.rtl = attr(*line, "rtl") == "true";
            l.wordSpacing = number(*line, "wordSpacing", 0);
            l.start = line->attr("from") ? std::strtol(line->attr("from"), nullptr, 10) : -1;
            text->lines.push_back(std::move(l));
        }
    }
    return text;
}
namespace {
bool OnPathBounds(const Layer& layer, float t, SkRect* bounds);
const LayerEffect* RansomEffect(const Layer& l);
float ExplosionPad(const Layer& layer, float t) {
    const LayerEffect* exp = layer.effect("absent.textexplosion");
    if (!exp || exp->hidden) return 0.0f;
    const float progress = std::clamp(exp->value("progress", t, 0.0f), 0.0f, 1.0f);
    if (!(progress > 1e-5f)) return 0.0f;
    const float drag = std::clamp(exp->value("drag", t, 0.75f), 0.0f, 1.0f);
    const float tPos = 1.0f - std::pow(1.0f - progress, 1.0f + 3.5f * drag);
    const float spread = std::max(0.0f, exp->value("spread", t, 340.0f));
    return spread * 1.5f * tPos;
}
SkVector TextEvoPad(const Layer& layer, float t) {
    const LayerEffect* evo = nullptr;
    for (const LayerEffect& e : layer.effects) {
        if (!e.hidden && e.id == "nova.effect.aetextevo") evo = &e;
    }
    if (!evo || !layer.text) return {0.0f, 0.0f};
    const float textSize = std::max(1.0f, layer.text->size);
    const bool sep = evo->value("separateXYZ", t, 0.0f) >= 0.5f;
    const float uniScale = evo->value("scale", t, 100.0f) * 0.01f;
    const float sx = sep ? evo->value("scaleX", t, 100.0f) * 0.01f : uniScale;
    const float sy = sep ? evo->value("scaleY", t, 100.0f) * 0.01f : uniScale;
    const float sz = sep ? evo->value("scaleZ", t, 100.0f) * 0.01f : uniScale;
    const float posX = std::fabs(evo->value("positionX", t, 0.0f)) + std::fabs(evo->value("anchorX", t, 0.0f));
    const float posY = std::fabs(evo->value("positionY", t, 0.0f)) + std::fabs(evo->value("anchorY", t, 0.0f));
    const float posZ = std::fabs(evo->value("positionZ", t, 0.0f)) + std::fabs(evo->value("anchorZ", t, 0.0f));
    const Property* blurProp = evo->prop("blur");
    const float blurX = blurProp ? std::max(0.0f, blurProp->anim.get(0, t, 0.0f)) * 1.35f : 0.0f;
    const float blurY = blurProp ? std::max(0.0f, blurProp->anim.get(1, t, 0.0f)) * 1.35f : 0.0f;
    const Property* lineSpProp = evo->prop("lineSpacing");
    const float linePad = lineSpProp ? (std::fabs(lineSpProp->anim.get(0, t, 0.0f)) + std::fabs(lineSpProp->anim.get(1, t, 0.0f))) * 2.0f : 0.0f;
    const float trackPad = std::fabs(evo->value("tracking", t, 0.0f)) * 4.0f;
    const float strokePad = std::max(0.0f, evo->value("strokeWidth", t, 0.0f));
    const bool is3D = posZ > 1e-4f ||
                      std::fabs(evo->value("rotationX", t, 0.0f)) > 1e-4f ||
                      std::fabs(evo->value("rotationY", t, 0.0f)) > 1e-4f ||
                      (sep && std::fabs(sz - 1.0f) > 1e-4f);
    const float perspPad = is3D ? textSize * 0.75f + posZ * 0.5f : 0.0f;
    const float padX = std::min(1600.0f, posX + textSize * std::max(0.0f, std::fabs(sx) - 1.0f) * 0.75f + blurX + trackPad + strokePad + perspPad);
    const float padY = std::min(1600.0f, posY + textSize * std::max(0.0f, std::fabs(sy) - 1.0f) * 0.90f + blurY + linePad + strokePad + perspPad);
    return {padX, padY};
}
}
SkPath TextPath(const Layer& layer, float t) {
    auto& text = *layer.text;
    layout(text);
    SkRect placed;
    if (OnPathBounds(layer, t, &placed)) return SkPath::Rect(placed);
    const float w = std::isfinite(text.width) && text.width > 0.0f ? text.width : 1.0f;
    const float h = std::isfinite(text.height) && text.height > 0.0f ? text.height : std::max(1.0f, text.size);
    SkRect box = SkRect::MakeXYWH(-w / 2, -h / 2, w, h);
    const float pad = ExplosionPad(layer, t);
    if (pad > 1e-3f) box.outset(pad, pad);
    const SkVector animPad = TextAnimatorPad(layer, t);
    if (animPad.fX > 1e-3f || animPad.fY > 1e-3f) box.outset(animPad.fX, animPad.fY);
    const SkVector presetsPad = TextPresetsPad(layer, t);
    if (presetsPad.fX > 1e-3f || presetsPad.fY > 1e-3f) box.outset(presetsPad.fX, presetsPad.fY);
    const SkVector proPad = Text3DProPad(layer, t);
    if (proPad.fX > 1e-3f || proPad.fY > 1e-3f) box.outset(proPad.fX, proPad.fY);
    const SkVector evoPad = TextEvoPad(layer, t);
    if (evoPad.fX > 1e-3f || evoPad.fY > 1e-3f) box.outset(evoPad.fX, evoPad.fY);
    if (RansomEffect(layer)) box.join(TextInkBounds(layer));
    return SkPath::Rect(box);
}
namespace {
float Run(const TextLayout& text, const TextLine& line, Paragraph& p, float ls) {
    if (line.rtl || !(ls < 0)) return p.getMaxIntrinsicWidth();
    float run = 0;
    bool drawn = false;
    p.visit([&](int, const Paragraph::VisitorInfo* info) {
        if (!info) return;
        run += info->advanceX;
        drawn = drawn || info->count > 0;
    });
    return drawn ? run - ls * text.size / 2 : 0;
}
float LineX(const TextLayout& text, const TextLine& line, Paragraph& p, const float* letterSpacingOverride = nullptr) {
    const float ls = letterSpacingOverride ? *letterSpacingOverride : text.letterSpacing;
    float x = -text.width / 2;
    const float run = Run(text, line, p, ls);
    if (text.align == "center") x += (text.width - (text.androidLayout ? (float)((int)run & ~1) : run)) / 2;
    else if (text.align == "right") x += text.width - run;
    return line.split && line.rtl ? x + run - p.getLongestLine() : x;
}
float Baseline(const TextLayout& text, Paragraph& p) {
    return text.pixel ? std::floor(p.getAlphabeticBaseline() + 0.5f) : p.getAlphabeticBaseline();
}
template <typename F> void EachParagraph(TextLayout& text, F&& at) {
    for (auto& line : text.lines) at(*line.paragraph, LineX(text, line, *line.paragraph), line.baseline - text.height / 2 - Baseline(text, *line.paragraph));
}
template <typename F> void EachGlyph(TextLayout& text, F&& at) {
    EachParagraph(text, [&](Paragraph& paragraph, float x, float y) {
        paragraph.visit([&](int, const Paragraph::VisitorInfo* info) {
            if (!info) return;
            for (int i = 0; i < info->count; i++) {
                at(info->font, info->glyphs[i], x + info->origin.fX + info->positions[i].fX, y + info->origin.fY + info->positions[i].fY);
            }
        });
    });
}
struct ColorGlyphs {
    bool all = false;
    std::vector<bool> some;
};
ColorGlyphs FindColorGlyphs(SkTypeface* face) {
    ColorGlyphs found;
    found.all = face->getTableSize(SkSetFourByteTag('C', 'B', 'D', 'T')) > 0 || face->getTableSize(SkSetFourByteTag('s', 'b', 'i', 'x')) > 0;
    const sk_sp<SkData> colr = found.all ? nullptr : face->copyTableData(SkSetFourByteTag('C', 'O', 'L', 'R'));
    if (!colr) return found;
    const uint8_t* p = colr->bytes();
    const size_t n = colr->size();
    const auto u16 = [&](uint64_t at) -> uint64_t { return at + 2 <= n ? (uint64_t)p[at] << 8 | p[at + 1] : 0; };
    const auto u32 = [&](uint64_t at) -> uint64_t { return at + 4 <= n ? u16(at) << 16 | u16(at + 2) : 0; };
    found.some.resize(std::max(0, face->countGlyphs()));
    const auto mark = [&](uint64_t glyph) { if (glyph < found.some.size()) found.some[(size_t)glyph] = true; };
    for (uint64_t i = 0, base = u32(4); i < u16(2) && base + i * 6 + 2 <= n; i++) mark(u16(base + i * 6));
    if (u16(0) >= 1) {
        for (uint64_t i = 0, list = u32(14); list && i < u32(list) && list + 4 + i * 6 + 2 <= n; i++) mark(u16(list + 4 + i * 6));
    }
    return found;
}
bool Colored(const SkFont& font, SkGlyphID glyph) {
    SkTypeface* face = font.getTypeface();
    if (!face) return false;
    thread_local std::map<SkTypefaceID, ColorGlyphs> known;
    if (known.size() > 512) known.clear();
    auto [entry, fresh] = known.try_emplace(face->uniqueID());
    if (fresh) entry->second = FindColorGlyphs(face);
    return entry->second.all || (glyph < entry->second.some.size() && entry->second.some[glyph]);
}
void DrawRuns(SkCanvas* canvas, TextLayout& text, bool colored, const SkPaint& paint) {
    EachParagraph(text, [&](Paragraph& paragraph, float x, float y) {
        paragraph.visit([&](int, const Paragraph::VisitorInfo* info) {
            if (!info) return;
            std::vector<SkGlyphID> glyphs;
            std::vector<SkPoint> positions;
            for (int i = 0; i < info->count; i++) {
                if (Colored(info->font, info->glyphs[i]) != colored) continue;
                glyphs.push_back(info->glyphs[i]);
                positions.push_back(info->positions[i]);
            }
            if (glyphs.empty()) return;
            SkFont font = info->font;
            font.setBaselineSnap(false);
            canvas->drawGlyphs({glyphs.data(), glyphs.size()}, {positions.data(), positions.size()}, {x + info->origin.fX, y + info->origin.fY}, font, paint);
        });
    });
}
const SkRect& InkBounds(TextLayout& text) {
    if (text.inked) return text.ink;
    text.inked = true;
    const float w = std::isfinite(text.width) && text.width > 0.0f ? text.width : 1.0f;
    const float h = std::isfinite(text.height) && text.height > 0.0f ? text.height : std::max(1.0f, text.size);
    text.ink = SkRect::MakeXYWH(-w / 2, -h / 2, w, h);
    EachGlyph(text, [&](const SkFont& font, SkGlyphID glyph, float x, float y) {
        SkRect bounds;
        font.getBounds({&glyph, 1}, {&bounds, 1}, nullptr);
        const SkRect at = bounds.makeOffset(x, y);
        if (at.isFinite() && !at.isEmpty()) text.ink.join(at);
    });
    return text.ink;
}
}
namespace {
const char* const kTextIds[] = {"absent.textprogress", "absent.textpresets", "absent.text3dpro", "absent.texttransform", "absent.textrandomizer", "absent.countupdown",
                                "absent.timecode", "absent.textpath", "absent.textshake", "absent.textblips", "absent.fontweight", "absent.textspacing",
                                "absent.ransomnote", "absent.textexplosion", "nova.effect.aetextevo"};

const LayerEffect* TextEvoEffect(const Layer& l) {
    const LayerEffect* found = nullptr;
    for (const LayerEffect& e : l.effects) {
        if (!e.hidden && e.id == "nova.effect.aetextevo") found = &e;
    }
    return found;
}

float EvalTextEvoUnitWeight(const Layer& l, const LayerEffect& e, float t, int fps,
                            int unitIdx0Based, int unitTotal, int directionSens,
                            float delayFrames, int fromIndex1Based, int64_t randomSeed) {
    const double durationSec = static_cast<double>(std::max(0, l.endTime - l.startTime)) * 0.001;
    const double effFps = fps > 0 ? static_cast<double>(fps) : 30.0;
    const float offFrames = nova_fx::textevo::OffsetFrames(
        unitIdx0Based + 1, unitTotal, directionSens, delayFrames, fromIndex1Based, randomSeed);
    const float tChar = nova_fx::textevo::OffsetTimeNorm(t, durationSec, effFps, offFrames);
    return nova_fx::textevo::StrengthWeight(e.value("strength", tChar, 100.0f));
}

const LayerEffect* RansomEffect(const Layer& l) {
    const LayerEffect* found = nullptr;
    for (const LayerEffect& e : l.effects) {
        if (!e.hidden && e.id == "absent.ransomnote") found = &e;
    }
    return found;
}

const LayerEffect* Text3DProEffect(const Layer& l) {
    const LayerEffect* found = nullptr;
    for (const LayerEffect& e : l.effects) {
        if (!e.hidden && e.id == "absent.text3dpro") found = &e;
    }
    return found;
}

struct Piece {
    Paragraph* paragraph;
    float x, y;
    int base, line;
};

struct Glyph {
    SkFont font;
    SkGlyphID id;
    SkPoint at;
    SkRect bounds;
    int offset, line;
    SkMatrix matrix = SkMatrix::I();
    float alpha = 1, blur = 0, blurX = 0, blurY = 0;
    SkColor4f tint = {0, 0, 0, 0};
    float fillAlpha = 1;
    bool fillModified = false;
    SkColor4f fillRgb = {1, 1, 1, 1};
    bool strokeModified = false;
    float strokeWidth = 0;
    SkColor4f strokeRgb = {0, 0, 0, 1};
    float strokeAlpha = 1;
    float depth = 0;
    float advance = 0;
    SkPath piece{};
    int part = -1;
    float glowAmount = 0.0f;
    SkColor4f glowColor = {1.0f, 1.0f, 1.0f, 1.0f};
    SkRect clipRect = SkRect::MakeEmpty();
    bool has3dPro = false;
    SkM44 proWorld = SkM44();
    SkMatrix proPreMatrix = SkMatrix::I();
    float proInvDist = 0.0f;
    float proCapHeight = 0.0f;
    float proFocalLen = 0.0f;
    SkPoint proBlockCenter = {0.0f, 0.0f};
    SkPoint proGlyphCenter = {0.0f, 0.0f};
};

int Choice(const LayerEffect& e, const char* name, float t, int fallback, int last) {
    return std::clamp((int)std::lround(e.value(name, t, (float)fallback)), 0, last);
}

uint64_t Seed(const Layer& l, const LayerEffect& e, float t) {
    return textanim::Mix((uint64_t)l.id ^ textanim::Mix((uint64_t)std::llround((double)e.value("seed", t, 1) * 1000)));
}

std::string Shown(const Layer& l, float t, int fps, std::string text, bool* tabular) {
    const double begin = textanim::FrameMs(l.startTime, fps);
    const double now = textanim::FrameMs(l.startTime + (double)t * std::max(0, l.endTime - l.startTime), fps);
    const double local = (now - (std::floor(begin) == l.startTime ? begin : l.startTime)) / 1000.0;
    for (const LayerEffect& e : l.effects) {
        if (e.hidden) continue;
        if (e.id == "absent.countupdown") {
            text = textanim::CountNumbers(text, e.value("add", t, 0), e.value("multiply", t, 1), Choice(e, "decimals", t, 0, 4) - 1,
                                          Choice(e, "separator", t, 0, 3));
            *tabular = true;
        } else if (e.id == "absent.timecode") {
            const double clock = Choice(e, "source", t, 0, 1) == 1 ? now / 1000.0 : local;
            text = textanim::FormatTimecode(clock * e.value("speed", t, 1) + e.value("offset", t, 0), fps, Choice(e, "format", t, 0, 6));
            *tabular = true;
        } else if (e.id == "absent.textprogress" && e.value("style", t, 0) >= 0.5f) {
            const textanim::Segments parts = textanim::Split(text);
            const int n = parts.characters;
            const int from = std::clamp((int)std::lround(e.value("start", t, 0) * n), 0, n);
            const int to = std::clamp((int)std::lround(e.value("progress", t, 1) * n), from, n);
            std::string kept;
            for (size_t b = 0; b < text.size(); b++) {
                const int c = parts.character[b];
                if ((c >= from && c < to) || (c < from && text[b] == '\n')) kept += text[b];
            }
            text = kept;
        } else if (e.id == "absent.textrandomizer") {
            const Property* custom = e.prop("characters");
            const int64_t tick = (int64_t)std::floor(local * std::max(0.0f, e.value("speed", t, 12)) + 1e-6);
            const float evolution = e.value("evolution", t, 0);
            const uint64_t seed = Seed(l, e, t) ^ (evolution == 0 ? 0 : textanim::Mix(std::bit_cast<uint32_t>(evolution)));
            text = textanim::Scramble(text, std::clamp(e.value("progress", t, 0), 0.0f, 1.0f), Choice(e, "direction", t, 0, 3),
                                      seed, tick, Choice(e, "charset", t, 0, 6), custom ? custom->text : "",
                                      e.value("keepSpaces", t, 1) >= 0.5f, std::clamp(e.value("amount", t, 1), 0.0f, 1.0f),
                                      e.value("start", t, 0), e.value("end", t, 1));
        }
    }
    return text;
}

Paragraph* Laid(TextLayout& text, int index, const std::string& content, bool tabular, const float* letterSpacingOverride = nullptr) {
    if (!tabular && !letterSpacingOverride && content == text.lines[index].content) return text.lines[index].paragraph.get();
    const std::string lsTag = letterSpacingOverride ? ":" + std::to_string((long long)std::llround(*letterSpacingOverride * 1000.0)) : "";
    auto& slot = text.shown[std::to_string(index) + (tabular ? "t" : "p") + lsTag + ":" + content];
    if (!slot) slot = paragraph(text, content, text.lines[index].rtl, text.lines[index].wordSpacing, true, tabular, letterSpacingOverride);
    return slot.get();
}

std::vector<Piece> PiecesFrom(TextLayout& text, const Layer& l, float t, const std::string& content, bool tabular) {
    if (text.shown.size() > 16 + 2 * text.lines.size()) text.shown.clear();
    const LayerEffect* ransom = RansomEffect(l);
    const float ransomLs = ransom ? text.letterSpacing + ransom->value("letterSpacing", t, 0.25f) : text.letterSpacing;
    const float* lsOverride = ransom && std::fabs(ransomLs - text.letterSpacing) > 1e-5f ? &ransomLs : nullptr;
    std::vector<Piece> pieces;
    size_t base = 0;
    for (size_t i = 0; i < text.lines.size() && base <= content.size(); i++) {
        const size_t end = std::min(content.find('\n', base), content.size());
        Paragraph* p = Laid(text, (int)i, content.substr(base, end - base), tabular, lsOverride);
        pieces.push_back({p, LineX(text, text.lines[i], *p, lsOverride), text.lines[i].baseline - text.height / 2 - Baseline(text, *p), (int)base, (int)i});
        base = end + 1;
    }
    return pieces;
}

std::vector<Glyph> Collect(const std::vector<Piece>& pieces) {
    std::vector<Glyph> glyphs;
    for (const Piece& piece : pieces) {
        piece.paragraph->visit([&](int line, const Paragraph::VisitorInfo* info) {
            if (!info) return;
            std::vector<SkRect> bounds(info->count);
            std::vector<SkScalar> widths(info->count);
            info->font.getBounds({info->glyphs, (size_t)info->count}, bounds, nullptr);
            info->font.getWidths({info->glyphs, (size_t)info->count}, widths);
            for (int i = 0; i < info->count; i++) {
                const SkPoint at = {piece.x + info->origin.fX + info->positions[i].fX, piece.y + info->origin.fY + info->positions[i].fY};
                glyphs.push_back({info->font, info->glyphs[i], at, bounds[i].makeOffset(at.fX, at.fY), piece.base + (int)info->utf8Starts[i],
                                  piece.line >= 0 ? piece.line : line});
                glyphs.back().advance = widths[i];
                glyphs.back().font.setBaselineSnap(false);
                glyphs.back().font.setSubpixel(true);
            }
        });
    }
    return glyphs;
}

std::vector<int> Units(const std::vector<Glyph>& glyphs, const textanim::Segments& seg, int kind, bool letters, int* count) {
    std::vector<int> unit(glyphs.size(), -1);
    const bool cut = kind == 3 && std::any_of(glyphs.begin(), glyphs.end(), [](const Glyph& g) { return g.part >= 0; });
    int next = 0, last = -1;
    for (size_t i = 0; i < glyphs.size(); i++) {
        const int o = glyphs[i].offset;
        if (kind == 2) unit[i] = glyphs[i].line;
        else if (cut && glyphs[i].part >= 0) {
            unit[i] = next++;
            last = -1;
        } else if (o >= 0 && o < (int)seg.character.size()) {
            unit[i] = kind == 1 || (letters && seg.word[o] < 0) ? seg.word[o] : seg.character[o];
            if (cut && unit[i] >= 0) {
                if (unit[i] != last) next++;
                last = unit[i];
                unit[i] = next - 1;
            }
        }
    }
    std::vector<int> ids(unit);
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    if (!ids.empty() && ids.front() < 0) ids.erase(ids.begin());
    for (int& u : unit) u = u < 0 ? -1 : (int)(std::lower_bound(ids.begin(), ids.end(), u) - ids.begin());
    *count = (int)ids.size();
    return unit;
}

struct Look {
    SkVector move = {0, 0};
    float scale = 1, verticalStretch = 1, rotation = 0, alpha = 1, blur = 0;
    SkColor4f tint = {0, 0, 0, 0};
};

Look Progress(const LayerEffect& e, float t, float v) {
    Look k;
    const float eased = 1 - std::pow(1 - v, 3.0f), distance = e.value("distance", t, 40), back = v - 1;
    k.alpha = v;
    switch (Choice(e, "appearance", t, 1, 8)) {
        case 0: k.alpha = v > 0 ? 1 : 0; break;
        case 2: k.move.fY = distance * (1 - eased); break;
        case 3: k.move.fY = -distance * (1 - eased); break;
        case 4: k.move.fX = distance * (1 - eased); break;
        case 5: k.move.fX = -distance * (1 - eased); break;
        case 6: k.scale = 1 + 2.70158f * back * back * back + 1.70158f * back * back; k.alpha = std::min(1.0f, v * 4); break;
        case 7: k.scale = 2 - eased; break;
        case 8: k.blur = (1 - v) * std::max(distance, 0.0f) * 0.25f; break;
    }
    return k;
}

const int kCurveShapes[6] = {0, 5, 3, 1, 2, 4};

Look Transform(const LayerEffect& e, float t, float w) {
    w += (w * w * (3 - 2 * w) - w) * std::clamp(e.value("smoothness", t, 0), 0.0f, 1.0f);
    Look k;
    if (const Property* p = e.prop("position")) k.move = {p->anim.get(0, t, 0) * w, p->anim.get(1, t, 0) * w};
    k.scale = 1 + e.value("scaleBy", t, 0) * w;
    k.verticalStretch = std::max(0.0f, 1 + e.value("stretch", t, 0) * w);
    k.rotation = e.value("rotation", t, 0) * w;
    k.alpha = 1 + std::clamp(e.value("alpha", t, 0), -1.0f, 0.0f) * w;
    if (const Property* p = e.prop("tint")) {
        k.tint = {p->anim.get(1, t, 1), p->anim.get(2, t, 1), p->anim.get(3, t, 1), std::clamp(p->anim.get(0, t, 0) * w, 0.0f, 1.0f)};
    }
    return k;
}

float AlightWeight(const LayerEffect& e, float t, int shape, int rank, int count) {
    const float overlap = std::max(0.0f, e.value("overlap", t, 0)), span = 1 + overlap, total = count + 1 + 2 * overlap;
    const float phase = e.value("offset", t, 0);
    const float from = total * (e.value("start", t, 0) - phase), to = total * (e.value("end", t, 1) - phase) - span;
    float w = 0;
    if (shape == textanim::kSquare) {
        w = std::min(std::clamp((to - rank) / span, 0.0f, 1.0f), std::clamp((rank + span - from) / span, 0.0f, 1.0f));
    } else {
        const float middle = (from + to) / 2 - span, half = (to - from + span) / 2;
        const float d = half > 1e-6f ? (rank - middle) / half : (rank == middle ? 0.0f : 2.0f);
        if (shape == textanim::kTriangle) w = std::max(0.0f, 1 - std::fabs(d));
        else if (shape == textanim::kSmooth) w = std::exp(-4.9348022f * d * d);
        else if (shape == textanim::kRound) w = std::fabs(d) < 1 ? std::sqrt(1 - d * d) : 0;
        else w = std::clamp(shape == textanim::kRampUp ? (d + 1) / 2 : (1 - d) / 2, 0.0f, 1.0f);
    }
    const float in = std::clamp(e.value("easeIn", t, 0), -1.0f, 1.0f), out = std::clamp(e.value("easeOut", t, 0), -1.0f, 1.0f);
    if (e.value("style", t, 0) >= 0.5f) return 1 - std::pow(1 - std::pow(w, std::pow(1.6f, 1 + in)), std::exp2(out));
    w = std::pow(w, 1 + 0.8f * in);
    return 1 - std::pow(1 - w, 1 + 0.8f * out);
}

SkColor4f Blend(SkColor4f under, SkColor4f over) {
    const float a = 1 - (1 - under.fA) * (1 - over.fA);
    if (!(a > 0)) return under;
    const float u = under.fA * (1 - over.fA) / a, o = over.fA / a;
    return {under.fR * u + over.fR * o, under.fG * u + over.fG * o, under.fB * u + over.fB * o, a};
}

void Type(const LayerEffect& e, float t, float seconds, const std::string& shown, const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    if (e.value("reveal", t, 1) < 0.5f) return;
    const std::vector<float> at = textanim::TypeTimes(shown, e.value("speed", 0, 30), e.value("pause", 0, 0.25f));
    const float now = seconds - e.value("delay", 0, 0) + 1e-4f;
    for (Glyph& g : *glyphs) {
        const int c = g.offset >= 0 && g.offset < (int)seg.character.size() ? seg.character[g.offset] : -1;
        if (c >= 0 && c < (int)at.size() && at[c] > now) g.alpha = 0;
    }
}

float ExplodeHash01(uint64_t seed, int index, uint64_t salt) {
    const uint64_t h = textanim::Mix(seed ^ textanim::Mix((static_cast<uint64_t>(index) + 1ULL) * 0x9e3779b97f4a7c15ULL ^ salt));
    return static_cast<float>(h >> 40) * (1.0f / 16777216.0f);
}

// Strongly mixes the seed value into every per-letter property so a seed change of 1
// reshuffles the whole explosion. SplitMix64-style avalanche on (seed, salt).
float ExplodeSeed01(uint64_t seed, uint64_t salt) {
    const uint64_t h = textanim::Mix(seed ^ textanim::Mix(salt * 0xd1b54a32d192ed03ULL + 0x9e3779b97f4a7c15ULL));
    return static_cast<float>(h >> 40) * (1.0f / 16777216.0f);
}

void ApplyTextExplosion(const Layer& l, const LayerEffect& e, float t, float seconds, const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    const float progress = std::clamp(e.value("progress", t, 0.0f), 0.0f, 1.0f);
    if (!(progress > 1e-5f)) return;

    const float spread = std::max(0.0f, e.value("spread", t, 340.0f));
    const float randomness = std::clamp(e.value("randomness", t, 0.45f), 0.0f, 1.0f);
    const float maxRotation = std::max(0.0f, e.value("rotation", t, 200.0f));
    const float targetScale = std::max(0.0f, e.value("scale", t, 0.82f));
    const float fadeOut = std::clamp(e.value("fadeOut", t, 1.0f), 0.0f, 1.0f);
    const float drag = std::clamp(e.value("drag", t, 0.75f), 0.0f, 1.0f);
    const int64_t seedVal = static_cast<int64_t>(std::llround(static_cast<double>(e.value("seed", t, 0.0f))));
    const uint64_t baseSeed = textanim::Mix(static_cast<uint64_t>(l.id) ^ textanim::Mix(static_cast<uint64_t>(seedVal)));
    const float flicker = std::clamp(e.value("flicker", t, 0.0f), 0.0f, 1.0f);
    const float flickerSpeed = std::clamp(e.value("flickerSpeed", t, 14.0f), 1.0f, 40.0f);

    int count = 0;
    const std::vector<int> unit = Units(*glyphs, seg, 0, false, &count);
    if (count <= 0) return;

    std::vector<SkRect> box(static_cast<size_t>(count), SkRect::MakeEmpty());
    std::vector<SkPoint> fallback(static_cast<size_t>(count), {0.0f, 0.0f});
    for (size_t i = 0; i < glyphs->size(); ++i) {
        const int u = unit[i];
        if (u < 0) continue;
        const SkRect b = (*glyphs)[i].bounds;
        if (b.isFinite() && !b.isEmpty()) box[static_cast<size_t>(u)].join(b);
        fallback[static_cast<size_t>(u)] = (*glyphs)[i].at;
    }

    SkRect totalBox = SkRect::MakeEmpty();
    for (int u = 0; u < count; ++u) {
        const SkRect& b = box[static_cast<size_t>(u)];
        if (!b.isEmpty() && b.isFinite()) totalBox.join(b);
    }
    const SkPoint blockCenter = (!totalBox.isEmpty() && totalBox.isFinite()) ? totalBox.center() : SkPoint{0.0f, 0.0f};

    float maxRadius = 0.0f;
    for (int u = 0; u < count; ++u) {
        const SkRect& b = box[static_cast<size_t>(u)];
        const SkPoint c = b.isEmpty() ? fallback[static_cast<size_t>(u)] : b.center();
        maxRadius = std::max(maxRadius, std::hypot(c.fX - blockCenter.fX, c.fY - blockCenter.fY));
    }

    const float tPos = 1.0f - std::pow(1.0f - progress, 1.0f + 3.5f * drag);
    const float tRot = 1.0f - std::pow(1.0f - progress, 1.0f + 2.5f * drag);
    const float uFade = std::clamp((progress - 0.30f) / 0.70f, 0.0f, 1.0f);
    const float smoothFade = uFade * uFade * (3.0f - 2.0f * uFade);
    const float baseAlpha = std::clamp(1.0f - fadeOut * smoothFade, 0.0f, 1.0f);
    const float flickerDepth = flicker * std::min(1.0f, progress * 20.0f);
    constexpr float kTwoPi = 6.28318530718f;
    constexpr float kPi = 3.14159265359f;
    // Golden angle keeps the "no randomness" starburst evenly spread over all 360°.
    constexpr float kGoldenAngle = 2.39996322973f;
    const float seedSpin = ExplodeSeed01(baseSeed, 0x51ULL) * kTwoPi;
    const float seedSpread = 0.82f + 0.36f * ExplodeSeed01(baseSeed, 0x52ULL);

    std::vector<SkMatrix> matrices(static_cast<size_t>(count), SkMatrix::I());
    std::vector<float> alphas(static_cast<size_t>(count), 1.0f);
    for (int u = 0; u < count; ++u) {
        const SkRect& b = box[static_cast<size_t>(u)];
        const SkPoint c = b.isEmpty() ? fallback[static_cast<size_t>(u)] : b.center();
        const float vx = c.fX - blockCenter.fX;
        const float vy = c.fY - blockCenter.fY;
        const float dist = std::hypot(vx, vy);

        // Crisp 360° starburst: golden-angle spiral around the block centre, nudged by the
        // letter's own offset so multi-line blocks still read as radial. Independent of dy.
        const float radialBias = (dist > 1e-3f) ? std::atan2(vy, vx) : 0.0f;
        const float starburst = seedSpin + static_cast<float>(u) * kGoldenAngle + radialBias * 0.35f;
        // Independent uniform 360° direction; wrapped delta gives full ±π freedom at 100%.
        const float randAngle = ExplodeHash01(baseSeed, u, 0x53ULL) * kTwoPi;
        float delta = randAngle - starburst;
        delta -= kTwoPi * std::floor((delta + kPi) / kTwoPi);
        const float angle = starburst + randomness * delta;

        // Varied velocity/distance so letters scatter organically instead of a hollow ring.
        const float normDist = (maxRadius > 1e-3f) ? (dist / maxRadius) : 0.0f;
        const float speedMult = 1.0f + (0.35f + 1.15f * ExplodeHash01(baseSeed, u, 0x54ULL) - 1.0f) * randomness;
        const float radialGain = 0.75f + 0.45f * normDist;
        const float disp = spread * seedSpread * radialGain * speedMult * tPos;
        const float dx = std::cos(angle) * disp;
        const float dy = std::sin(angle) * disp;

        const float spinDir = (ExplodeSeed01(baseSeed, 0x55ULL + static_cast<uint64_t>(u)) < 0.5f) ? -1.0f : 1.0f;
        const float spinRate = 0.35f + 0.65f * ExplodeHash01(baseSeed, u, 0x56ULL);
        const float rotDeg = spinDir * spinRate * maxRotation * tRot;
        const float letterScale = std::max(0.0f, 1.0f + (targetScale - 1.0f) * tPos);

        SkMatrix m = SkMatrix::Translate(-c.fX, -c.fY);
        m.postScale(letterScale, letterScale);
        m.postRotate(rotDeg);
        m.postTranslate(c.fX + dx, c.fY + dy);
        matrices[static_cast<size_t>(u)] = m;

        float flickerMod = 1.0f;
        if (flickerDepth > 1e-4f) {
            const float speedMult2 = 0.35f + (2.40f - 0.35f) * ExplodeSeed01(baseSeed, 0x57ULL + static_cast<uint64_t>(u));
            const float charSpeed = flickerSpeed * speedMult2;
            const float phase = ExplodeSeed01(baseSeed, 0x58ULL + static_cast<uint64_t>(u)) * kTwoPi;
            const double cycle = static_cast<double>(seconds) * static_cast<double>(charSpeed) + static_cast<double>(phase) / static_cast<double>(kTwoPi);
            const int64_t tick = static_cast<int64_t>(std::floor(cycle));
            const uint64_t tickSalt = static_cast<uint64_t>(tick) * 0x9e3779b97f4a7c15ULL ^ 19ULL;
            const float r = ExplodeHash01(baseSeed, u, tickSalt);
            const float pulse = (r < 0.42f) ? 0.0f : ((r < 0.62f) ? 0.35f : 1.0f);
            flickerMod = 1.0f - flickerDepth * (1.0f - pulse);
        }
        alphas[static_cast<size_t>(u)] = std::clamp(baseAlpha * flickerMod, 0.0f, 1.0f);
    }

    for (size_t i = 0; i < glyphs->size(); ++i) {
        const int u = unit[i];
        if (u < 0) continue;
        Glyph& g = (*glyphs)[i];
        g.matrix.postConcat(matrices[static_cast<size_t>(u)]);
        g.alpha *= alphas[static_cast<size_t>(u)];
    }
}

SkColor4f AdjustHsbColor(SkColor4f rgb, float hueDeg, float satDelta, float briDelta) {
    float r = std::clamp(rgb.fR, 0.0f, 1.0f), g = std::clamp(rgb.fG, 0.0f, 1.0f), b = std::clamp(rgb.fB, 0.0f, 1.0f);
    const float cmax = std::max({r, g, b}), cmin = std::min({r, g, b}), delta = cmax - cmin;
    float h = 0.0f;
    if (delta > 1e-5f) {
        if (cmax == r) h = std::fmod((g - b) / delta, 6.0f);
        else if (cmax == g) h = (b - r) / delta + 2.0f;
        else h = (r - g) / delta + 4.0f;
        h /= 6.0f;
        if (h < 0.0f) h += 1.0f;
    }
    float s = cmax > 1e-5f ? (delta / cmax) : 0.0f;
    float v = cmax;
    h = std::fmod(h + hueDeg / 360.0f, 1.0f);
    if (h < 0.0f) h += 1.0f;
    s = std::clamp(s + satDelta, 0.0f, 1.0f);
    v = std::clamp(v + briDelta, 0.0f, 1.0f);
    const float c = v * s;
    const float x = c * (1.0f - std::fabs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
    const float m = v - c;
    float rr = 0.0f, gg = 0.0f, bb = 0.0f;
    const int sector = (int)std::floor(h * 6.0f) % 6;
    switch (sector) {
        case 0: rr = c; gg = x; break;
        case 1: rr = x; gg = c; break;
        case 2: gg = c; bb = x; break;
        case 3: gg = x; bb = c; break;
        case 4: rr = x; bb = c; break;
        default: rr = c; bb = x; break;
    }
    return {rr + m, gg + m, bb + m, rgb.fA};
}

constexpr float kTextAnimPi = 3.14159265359f;
constexpr float kTextAnimDegToRad = 0.01745329252f;

float ApplyMotionCurve(float baseW, int motionCurve, float* alphaOut) {
    float wg = baseW;
    float wa = baseW;
    if (motionCurve == 1) {
        wg = baseW * baseW * baseW;
    } else if (motionCurve == 2) {
        wg = baseW - 0.35f * std::sin(kTextAnimPi * baseW);
        wa = std::clamp(baseW, 0.0f, 1.0f);
    } else if (motionCurve == 3 || motionCurve == 4) {
        const float v = 1.0f - std::clamp(baseW, 0.0f, 1.0f);
        const float taper = std::max(0.0f, 1.0f - v * v * v * v);
        const float decay = (motionCurve == 3) ? 5.0f : 4.0f;
        const float freq = (motionCurve == 3) ? 5.0f : 4.0f;
        wg = std::exp(-decay * v) * std::cos(freq * kTextAnimPi * v) * taper;
        const float fadeWin = (motionCurve == 3) ? 0.30f : 0.40f;
        wa = std::clamp((baseW - (1.0f - fadeWin)) / fadeWin, 0.0f, 1.0f);
    }
    if (alphaOut) *alphaOut = wa;
    return wg;
}

uint64_t TextAnimSeed(const Layer& l, const TextSelector& sel, float t, size_t animIdx, size_t selIdx) {
    const double sVal = static_cast<double>(sel.randomSeed.get(0, t, 0.0f));
    return textanim::Mix(static_cast<uint64_t>(l.id) ^
                         textanim::Mix(static_cast<uint64_t>(std::llround(sVal * 1000.0)) +
                                       static_cast<uint64_t>(animIdx) * 0x9E3779B97F4A7C15ULL +
                                       static_cast<uint64_t>(selIdx) * 0xBF58476D1CE4E5B9ULL));
}

void EvalSelectorRangeOnUnits(const Layer& l, const TextSelector& sel, float t, float seconds, size_t animIdx, size_t selIdx,
                              int count, std::vector<SkV3>* outW, std::vector<float>* outAlpha) {
    outW->assign(static_cast<size_t>(count), {0.0f, 0.0f, 0.0f});
    outAlpha->assign(static_cast<size_t>(count), 0.0f);
    if (count <= 0) return;

    const uint64_t seed = TextAnimSeed(l, sel, t, animIdx, selIdx);
    if (sel.kind == TextSelector::Kind::Wiggly) {
        const float maxAmt = sel.maxAmount.get(0, t, 1.0f);
        const float minAmt = sel.minAmount.get(0, t, -1.0f);
        const float wps = sel.wigglesPerSecond.get(0, t, 2.0f);
        const float corr = sel.correlation.get(0, t, 0.5f);
        const float tPhase = sel.temporalPhase.get(0, t, 0.0f);
        const float sPhase = sel.spatialPhase.get(0, t, 0.0f);
        for (int u = 0; u < count; ++u) {
            const float wx = textanim::WigglyWeight(u, 0, seed, seconds, wps, corr, tPhase, sPhase, minAmt, maxAmt, sel.lockDimensions);
            const float wy = sel.lockDimensions ? wx : textanim::WigglyWeight(u, 1, seed, seconds, wps, corr, tPhase, sPhase, minAmt, maxAmt, false);
            const float wz = sel.lockDimensions ? wx : textanim::WigglyWeight(u, 2, seed, seconds, wps, corr, tPhase, sPhase, minAmt, maxAmt, false);
            (*outW)[static_cast<size_t>(u)] = {wx, wy, wz};
            (*outAlpha)[static_cast<size_t>(u)] = wx;
        }
        return;
    }

    float startNorm = 0.0f, endNorm = 1.0f;
    if (sel.units == 0) {
        const float off = sel.offset.get(0, t, 0.0f);
        startNorm = sel.start.get(0, t, 0.0f) + off;
        endNorm = sel.end.get(0, t, 1.0f) + off;
    } else {
        const float inv = 1.0f / static_cast<float>(count);
        const float off = sel.offsetIndex.get(0, t, 0.0f) * inv;
        startNorm = sel.startIndex.get(0, t, 0.0f) * inv + off;
        endNorm = sel.endIndex.get(0, t, 100.0f) * inv + off;
    }
    const float easeHigh = sel.easeHigh.get(0, t, 0.0f);
    const float easeLow = sel.easeLow.get(0, t, 0.0f);
    const float smoothness = sel.smoothness.get(0, t, 1.0f);
    const float amount = std::clamp(sel.amount.get(0, t, 1.0f), -1.0f, 1.0f);
    int steps = 0;
    const std::vector<int> rank = textanim::Ranks(count, sel.randomizeOrder ? textanim::kRandom : textanim::kFromStart, seed, &steps);
    for (int u = 0; u < count; ++u) {
        const float baseW = textanim::NovaRangeWeight(sel.shape, rank[static_cast<size_t>(u)], count,
                                                      startNorm, endNorm, easeHigh, easeLow, smoothness, 0) * amount;
        float wa = baseW;
        const float wg = ApplyMotionCurve(baseW, sel.motionCurve, &wa);
        (*outW)[static_cast<size_t>(u)] = {wg, wg, wg};
        (*outAlpha)[static_cast<size_t>(u)] = wa;
    }
}

void CombineUnitChannelWeights(const std::vector<int>& itemUnit, const std::vector<SkV3>& unitW, const std::vector<float>& unitAlpha,
                               int mode, bool firstSelector, std::vector<SkV3>* accW, std::vector<float>* accAlpha) {
    for (size_t i = 0; i < itemUnit.size(); ++i) {
        const int u = itemUnit[i];
        const SkV3 inc = u >= 0 ? unitW[static_cast<size_t>(u)] : SkV3{0.0f, 0.0f, 0.0f};
        const float incA = u >= 0 ? unitAlpha[static_cast<size_t>(u)] : 0.0f;
        if (firstSelector) {
            (*accW)[i] = {
                textanim::CombineSelectorFirst(inc.x, mode),
                textanim::CombineSelectorFirst(inc.y, mode),
                textanim::CombineSelectorFirst(inc.z, mode),
            };
            (*accAlpha)[i] = textanim::CombineSelectorFirst(incA, mode);
        } else {
            (*accW)[i] = {
                textanim::CombineSelectorWeight((*accW)[i].x, inc.x, mode),
                textanim::CombineSelectorWeight((*accW)[i].y, inc.y, mode),
                textanim::CombineSelectorWeight((*accW)[i].z, inc.z, mode),
            };
            (*accAlpha)[i] = textanim::CombineSelectorWeight((*accAlpha)[i], incA, mode);
        }
    }
}

std::string ApplyCharacterAnimators(const Layer& l, float t, float seconds, int fps, const std::string& input,
                                    const std::vector<int>& wordBreaks, int* alignModeOut) {
    const LayerEffect* evo = TextEvoEffect(l);
    const bool evoHasCharOps = evo && (std::fabs(evo->value("characterOffset", t, 0.0f)) > 1e-4f ||
                                       std::llround(static_cast<double>(evo->value("characterReplace", t, 0.0f))) > 0);
    bool hasCharOps = evoHasCharOps;
    if (l.textAnim) {
        for (const TextAnimator& a : l.textAnim->animators) {
            if (!a.enabled) continue;
            if (a.hasCharacterAlignment) *alignModeOut = std::clamp(static_cast<int>(std::lround(a.characterAlignment.get(0, t, 0.0f))), 0, 2);
            if (a.hasCharacterOffset || a.hasCharacterValue) hasCharOps = true;
        }
    }
    if (!hasCharOps) return input;

    std::string current = input;
    if (l.textAnim) {
    for (size_t animIdx = 0; animIdx < l.textAnim->animators.size(); ++animIdx) {
        const TextAnimator& anim = l.textAnim->animators[animIdx];
        if (!anim.enabled || (!anim.hasCharacterOffset && !anim.hasCharacterValue)) continue;
        const textanim::Segments seg = textanim::Split(current, wordBreaks);
        const int numChars = seg.characters;
        if (numChars <= 0) break;

        std::vector<int> charStart(static_cast<size_t>(numChars), 0);
        std::vector<int> charEnd(static_cast<size_t>(numChars), 0);
        std::vector<int> charLine(static_cast<size_t>(numChars), 0);
        int lineIdx = 0;
        int prevC = -1;
        for (size_t b = 0; b < current.size(); ++b) {
            const int c = seg.character[b];
            if (c >= 0 && c != prevC) {
                charStart[static_cast<size_t>(c)] = static_cast<int>(b);
                charLine[static_cast<size_t>(c)] = lineIdx;
                prevC = c;
            }
            if (c >= 0) charEnd[static_cast<size_t>(c)] = static_cast<int>(b + 1);
            if (current[b] == '\n') lineIdx++;
        }
        const int numLines = lineIdx + 1;

        std::vector<int> nonSpaceId(static_cast<size_t>(numChars), -1);
        int nonSpaceCount = 0;
        for (int c = 0; c < numChars; ++c) {
            if (seg.word[static_cast<size_t>(charStart[static_cast<size_t>(c)])] >= 0) nonSpaceId[static_cast<size_t>(c)] = nonSpaceCount++;
        }

        std::vector<SkV3> w3(static_cast<size_t>(numChars), {1.0f, 1.0f, 1.0f});
        std::vector<float> wa(static_cast<size_t>(numChars), 1.0f);
        if (!anim.selectors.empty()) {
            std::fill(w3.begin(), w3.end(), SkV3{0.0f, 0.0f, 0.0f});
            std::fill(wa.begin(), wa.end(), 0.0f);
            for (size_t selIdx = 0; selIdx < anim.selectors.size(); ++selIdx) {
                const TextSelector& sel = anim.selectors[selIdx];
                std::vector<int> itemUnit(static_cast<size_t>(numChars), -1);
                int count = 0;
                if (sel.basedOn == 0) {
                    count = numChars;
                    for (int c = 0; c < numChars; ++c) itemUnit[static_cast<size_t>(c)] = c;
                } else if (sel.basedOn == 1) {
                    count = nonSpaceCount;
                    itemUnit = nonSpaceId;
                } else if (sel.basedOn == 2) {
                    count = seg.words;
                    for (int c = 0; c < numChars; ++c) itemUnit[static_cast<size_t>(c)] = seg.word[static_cast<size_t>(charStart[static_cast<size_t>(c)])];
                } else {
                    count = numLines;
                    itemUnit = charLine;
                }
                std::vector<SkV3> unitW;
                std::vector<float> unitA;
                EvalSelectorRangeOnUnits(l, sel, t, seconds, animIdx, selIdx, count, &unitW, &unitA);
                CombineUnitChannelWeights(itemUnit, unitW, unitA, sel.mode, selIdx == 0, &w3, &wa);
            }
        }

        const int charRange = anim.hasCharacterRange
            ? std::clamp(static_cast<int>(std::lround(anim.characterRange.get(0, t, 0.0f))), 0, 1)
            : 0;
        const double charOffsetVal = anim.hasCharacterOffset ? static_cast<double>(anim.characterOffset.get(0, t, 0.0f)) : 0.0;
        const int64_t charValueTarget = anim.hasCharacterValue ? static_cast<int64_t>(std::llround(anim.characterValue.get(0, t, 0.0f))) : 0;

        std::string next;
        next.reserve(current.size());
        for (int c = 0; c < numChars; ++c) {
            const std::string cluster = current.substr(static_cast<size_t>(charStart[static_cast<size_t>(c)]),
                                                       static_cast<size_t>(charEnd[static_cast<size_t>(c)] - charStart[static_cast<size_t>(c)]));
            const std::vector<uint32_t> cps = textanim::CodePoints(cluster);
            if (cps.empty() || textanim::Space(cps[0])) {
                next += cluster;
                continue;
            }
            uint32_t cp = cps[0];
            const float w = w3[static_cast<size_t>(c)].x;
            if (anim.hasCharacterOffset) {
                const int64_t delta = static_cast<int64_t>(std::llround(charOffsetVal * static_cast<double>(w)));
                cp = textanim::ShiftCharacterCodepoint(cp, delta, charRange);
            }
            if (anim.hasCharacterValue && charValueTarget > 0) {
                cp = textanim::OverrideCharacterCodepoint(cp, charValueTarget, w, charRange);
            }
            if (cp == cps[0]) {
                next += cluster;
            } else {
                next += textanim::Utf8(cp);
                for (size_t k = 1; k < cps.size(); ++k) next += textanim::Utf8(cps[k]);
            }
        }
        current = std::move(next);
    }
    }
    if (evoHasCharOps) {
        const textanim::Segments seg = textanim::Split(current, wordBreaks);
        const int numChars = seg.characters;
        if (numChars > 0) {
            std::vector<int> charStart(static_cast<size_t>(numChars), 0);
            std::vector<int> charEnd(static_cast<size_t>(numChars), 0);
            std::vector<int> charLine(static_cast<size_t>(numChars), 0);
            int lineIdx = 0;
            int prevC = -1;
            for (size_t b = 0; b < current.size(); ++b) {
                const int c = seg.character[b];
                if (c >= 0 && c != prevC) {
                    charStart[static_cast<size_t>(c)] = static_cast<int>(b);
                    charLine[static_cast<size_t>(c)] = lineIdx;
                    prevC = c;
                }
                if (c >= 0) charEnd[static_cast<size_t>(c)] = static_cast<int>(b + 1);
                if (current[b] == '\n') lineIdx++;
            }
            const int numLines = lineIdx + 1;
            std::vector<int> nonSpaceId(static_cast<size_t>(numChars), -1);
            int nonSpaceCount = 0;
            for (int c = 0; c < numChars; ++c) {
                if (seg.word[static_cast<size_t>(charStart[static_cast<size_t>(c)])] >= 0) nonSpaceId[static_cast<size_t>(c)] = nonSpaceCount++;
            }
            int unitKind = 0;
            bool excludeSpaces = false;
            nova_fx::textevo::ResolveBasedOn(Choice(*evo, "basedOn", t, 0, 4), &unitKind, &excludeSpaces);
            int unitTotal = numChars;
            std::vector<int> itemUnit(static_cast<size_t>(numChars), -1);
            if (unitKind == 0 && !excludeSpaces) {
                for (int c = 0; c < numChars; ++c) itemUnit[static_cast<size_t>(c)] = c;
            } else if (unitKind == 0 && excludeSpaces) {
                unitTotal = nonSpaceCount;
                itemUnit = nonSpaceId;
            } else if (unitKind == 1) {
                unitTotal = seg.words;
                for (int c = 0; c < numChars; ++c) itemUnit[static_cast<size_t>(c)] = seg.word[static_cast<size_t>(charStart[static_cast<size_t>(c)])];
            } else {
                unitTotal = numLines;
                itemUnit = charLine;
            }
            const int dirSens = Choice(*evo, "direction", t, 0, 5) + 1;
            const float delayFrames = evo->value("delay", t, 1.0f);
            const int fromIdx = static_cast<int>(std::lround(static_cast<double>(evo->value("fromIndex", t, 0.0f))));
            const int64_t seed = static_cast<int64_t>(std::llround(static_cast<double>(evo->value("randomSeed", t, 0.0f))));
            const double charOffsetVal = static_cast<double>(evo->value("characterOffset", t, 0.0f));
            const int64_t charReplaceVal = static_cast<int64_t>(std::llround(static_cast<double>(evo->value("characterReplace", t, 0.0f))));
            std::string next;
            next.reserve(current.size());
            for (int c = 0; c < numChars; ++c) {
                const std::string cluster = current.substr(
                    static_cast<size_t>(charStart[static_cast<size_t>(c)]),
                    static_cast<size_t>(charEnd[static_cast<size_t>(c)] - charStart[static_cast<size_t>(c)]));
                const std::vector<uint32_t> cps = textanim::CodePoints(cluster);
                if (cps.empty() || textanim::Space(cps[0])) {
                    next += cluster;
                    continue;
                }
                const int u = itemUnit[static_cast<size_t>(c)];
                const float w = u >= 0 ? EvalTextEvoUnitWeight(l, *evo, t, fps, u, unitTotal, dirSens, delayFrames, fromIdx, seed) : 0.0f;
                uint32_t cp = cps[0];
                if (std::fabs(charOffsetVal) > 1e-4) {
                    const int64_t delta = static_cast<int64_t>(std::llround(charOffsetVal * static_cast<double>(w)));
                    cp = textanim::ShiftCharacterCodepoint(cp, delta, 0);
                }
                if (charReplaceVal > 0) {
                    cp = textanim::OverrideCharacterCodepoint(cp, charReplaceVal, w, 0);
                }
                if (cp == cps[0]) {
                    next += cluster;
                } else {
                    next += textanim::Utf8(cp);
                    for (size_t k = 1; k < cps.size(); ++k) next += textanim::Utf8(cps[k]);
                }
            }
            current = std::move(next);
        }
    }
    return current;
}

SkColor4f LerpColor4f(SkColor4f a, SkColor4f b, float u) {
    u = std::clamp(u, 0.0f, 1.0f);
    return {
        a.fR + (b.fR - a.fR) * u,
        a.fG + (b.fG - a.fG) * u,
        a.fB + (b.fB - a.fB) * u,
        a.fA + (b.fA - a.fA) * u,
    };
}

void ResolveBaseStroke(const Layer& l, float t, float* widthOut, SkColor4f* colorOut) {
    if (l.stroke.present && l.stroke.enabled) {
        *widthOut = std::max(0.0f, l.stroke.size.get(0, t, 0.0f));
        *colorOut = {l.stroke.color.get(1, t, 0.0f), l.stroke.color.get(2, t, 0.0f),
                     l.stroke.color.get(3, t, 0.0f), l.stroke.color.get(0, t, 1.0f)};
        return;
    }
    for (const Edge& b : l.borders) {
        if (!b.enabled) continue;
        const float defW = b.direction == "centered" ? 4.0f : 6.0f;
        *widthOut = std::max(0.0f, b.size.get(0, t, defW));
        *colorOut = {b.color.get(1, t, 1.0f), b.color.get(2, t, 1.0f),
                     b.color.get(3, t, 1.0f), b.color.get(0, t, 1.0f)};
        return;
    }
    *widthOut = 0.0f;
    *colorOut = {0.0f, 0.0f, 0.0f, 1.0f};
}

void ApplyTextAnimators(const Layer& l, float t, float seconds, const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    if (!l.textAnim || glyphs->empty()) return;
    const auto& cfg = *l.textAnim;
    const bool anyEnabled = std::any_of(cfg.animators.begin(), cfg.animators.end(), [](const TextAnimator& a) { return a.enabled; });
    if (!anyEnabled) return;

    const SkColor4f baseFillRgb = l.fillType == "color"
        ? SkColor4f{l.fillColor.get(1, t, 1.0f), l.fillColor.get(2, t, 1.0f), l.fillColor.get(3, t, 1.0f), 1.0f}
        : SkColor4f{1.0f, 1.0f, 1.0f, 1.0f};
    float baseStrokeW = 0.0f;
    SkColor4f baseStrokeCol = {0.0f, 0.0f, 0.0f, 1.0f};
    ResolveBaseStroke(l, t, &baseStrokeW, &baseStrokeCol);

    for (Glyph& g : *glyphs) {
        g.fillRgb = baseFillRgb;
        g.strokeWidth = baseStrokeW;
        g.strokeRgb = baseStrokeCol;
        g.strokeAlpha = baseStrokeCol.fA;
    }

    const float groupAlignX = std::clamp(cfg.groupingAlignment.get(0, t, 0.0f), -1.0f, 1.0f);
    const float groupAlignY = std::clamp(cfg.groupingAlignment.get(1, t, 0.0f), -1.0f, 1.0f);
    const float textSize = l.text ? std::max(1.0f, l.text->size) : 54.0f;
    const int alignKind = l.text && l.text->align == "center" ? 1 : (l.text && l.text->align == "right" ? 2 : 0);
    const float alignAnchor = alignKind == 1 ? 0.5f : (alignKind == 2 ? 1.0f : 0.0f);

    for (size_t animIdx = 0; animIdx < cfg.animators.size(); ++animIdx) {
        const TextAnimator& anim = cfg.animators[animIdx];
        if (!anim.enabled) continue;

        std::vector<SkV3> w3(glyphs->size(), {1.0f, 1.0f, 1.0f});
        std::vector<float> wAlpha(glyphs->size(), 1.0f);
        if (!anim.selectors.empty()) {
            std::fill(w3.begin(), w3.end(), SkV3{0.0f, 0.0f, 0.0f});
            std::fill(wAlpha.begin(), wAlpha.end(), 0.0f);
            for (size_t selIdx = 0; selIdx < anim.selectors.size(); ++selIdx) {
                const TextSelector& sel = anim.selectors[selIdx];
                const int unitKind = sel.basedOn <= 1 ? 0 : (sel.basedOn == 2 ? 1 : 2);
                const bool excludeSpaces = (sel.basedOn == 1);
                int count = 0;
                const std::vector<int> unit = Units(*glyphs, seg, unitKind, excludeSpaces, &count);
                std::vector<SkV3> unitW;
                std::vector<float> unitA;
                EvalSelectorRangeOnUnits(l, sel, t, seconds, animIdx, selIdx, count, &unitW, &unitA);
                CombineUnitChannelWeights(unit, unitW, unitA, sel.mode, selIdx == 0, &w3, &wAlpha);
            }
        }

        const float tracking = anim.hasTracking ? anim.tracking.get(0, t, 0.0f) : 0.0f;
        const float lineSpacing = anim.hasLineSpacing ? anim.lineSpacing.get(0, t, 0.0f) : 0.0f;
        if (std::fabs(lineSpacing) > 1e-4f || std::fabs(tracking) > 1e-4f) {
            int maxLine = 0;
            for (const Glyph& g : *glyphs) maxLine = std::max(maxLine, g.line);
            const float midLine = static_cast<float>(maxLine) * 0.5f;
            if (std::fabs(lineSpacing) > 1e-4f) {
                for (size_t i = 0; i < glyphs->size(); ++i) {
                    const float dy = (static_cast<float>((*glyphs)[i].line) - midLine) * lineSpacing * w3[i].y;
                    (*glyphs)[i].at.fY += dy;
                    if ((*glyphs)[i].bounds.isFinite() && !(*glyphs)[i].bounds.isEmpty()) (*glyphs)[i].bounds.offset(0.0f, dy);
                }
            }
            if (std::fabs(tracking) > 1e-4f) {
                for (int line = 0; line <= maxLine; ++line) {
                    std::vector<size_t> indices;
                    for (size_t i = 0; i < glyphs->size(); ++i) {
                        if ((*glyphs)[i].line == line) indices.push_back(i);
                    }
                    if (indices.size() <= 1) continue;
                    std::stable_sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
                        return (*glyphs)[a].at.fX < (*glyphs)[b].at.fX;
                    });
                    std::vector<float> shifts(indices.size(), 0.0f);
                    float accum = 0.0f;
                    for (size_t k = 1; k < indices.size(); ++k) {
                        const int offPrev = (*glyphs)[indices[k - 1]].offset;
                        const int offCur = (*glyphs)[indices[k]].offset;
                        const int prevChar = (offPrev >= 0 && offPrev < static_cast<int>(seg.character.size())) ? seg.character[static_cast<size_t>(offPrev)] : -1;
                        const int curChar = (offCur >= 0 && offCur < static_cast<int>(seg.character.size())) ? seg.character[static_cast<size_t>(offCur)] : -1;
                        if (curChar != prevChar || curChar < 0) {
                            const float stepW = 0.5f * (w3[indices[k - 1]].x + w3[indices[k]].x);
                            accum += tracking * stepW;
                        }
                        shifts[k] = accum;
                    }
                    const float baseShift = accum * alignAnchor;
                    for (size_t k = 0; k < indices.size(); ++k) {
                        const float dx = shifts[k] - baseShift;
                        Glyph& g = (*glyphs)[indices[k]];
                        g.at.fX += dx;
                        if (g.bounds.isFinite() && !g.bounds.isEmpty()) g.bounds.offset(dx, 0.0f);
                    }
                }
            }
        }

        const int groupKind = cfg.anchorPointGrouping;
        int groupCount = 0;
        std::vector<int> pivotUnit(glyphs->size(), 0);
        if (groupKind == 3) {
            groupCount = 1;
        } else {
            pivotUnit = Units(*glyphs, seg, groupKind, false, &groupCount);
        }
        std::vector<SkRect> groupBox(static_cast<size_t>(std::max(1, groupCount)), SkRect::MakeEmpty());
        std::vector<SkPoint> groupFallback(static_cast<size_t>(std::max(1, groupCount)), {0.0f, 0.0f});
        for (size_t i = 0; i < glyphs->size(); ++i) {
            const int gu = pivotUnit[i];
            if (gu < 0) continue;
            const SkRect& b = (*glyphs)[i].bounds;
            if (b.isFinite() && !b.isEmpty()) groupBox[static_cast<size_t>(gu)].join(b);
            groupFallback[static_cast<size_t>(gu)] = (*glyphs)[i].at;
        }

        const float anchorX = anim.hasAnchorPoint ? anim.anchorPoint.get(0, t, 0.0f) : 0.0f;
        const float anchorY = anim.hasAnchorPoint ? anim.anchorPoint.get(1, t, 0.0f) : 0.0f;
        const float anchorZ = (cfg.perCharacter3D && anim.hasAnchorPoint) ? anim.anchorPoint.get(2, t, 0.0f) : 0.0f;
        const float posX = anim.hasPosition ? anim.position.get(0, t, 0.0f) : 0.0f;
        const float posY = anim.hasPosition ? anim.position.get(1, t, 0.0f) : 0.0f;
        const float posZ = (cfg.perCharacter3D && anim.hasPosition) ? anim.position.get(2, t, 0.0f) : 0.0f;
        const float scaleX = anim.hasScale ? anim.scale.get(0, t, 1.0f) : 1.0f;
        const float scaleY = anim.hasScale ? anim.scale.get(1, t, 1.0f) : 1.0f;
        const float scaleZ = (cfg.perCharacter3D && anim.hasScale) ? anim.scale.get(2, t, 1.0f) : 1.0f;
        const float rotXDeg = (cfg.perCharacter3D && anim.hasXRotation) ? anim.xRotation.get(0, t, 0.0f) : 0.0f;
        const float rotYDeg = (cfg.perCharacter3D && anim.hasYRotation) ? anim.yRotation.get(0, t, 0.0f) : 0.0f;
        const float rotZDeg = anim.hasZRotation ? anim.zRotation.get(0, t, 0.0f) : 0.0f;
        const float skewDeg = anim.hasSkew ? anim.skew.get(0, t, 0.0f) : 0.0f;
        const float skewAxisDeg = anim.hasSkewAxis ? anim.skewAxis.get(0, t, 0.0f) : 0.0f;
        const float opacityTarget = anim.hasOpacity ? std::clamp(anim.opacity.get(0, t, 1.0f), 0.0f, 1.0f) : 1.0f;
        const float blurXVal = anim.hasBlur ? std::max(0.0f, anim.blur.get(0, t, 0.0f)) : 0.0f;
        const float blurYVal = anim.hasBlur ? std::max(0.0f, anim.blur.get(1, t, 0.0f)) : 0.0f;

        const SkColor4f fillRgbTarget = anim.hasFillColor
            ? SkColor4f{anim.fillColor.get(1, t, 1.0f), anim.fillColor.get(2, t, 1.0f), anim.fillColor.get(3, t, 1.0f), 1.0f}
            : SkColor4f{1.0f, 1.0f, 1.0f, 1.0f};
        const float fillHueDeg = anim.hasFillHue ? anim.fillHue.get(0, t, 0.0f) : 0.0f;
        const float fillSatDelta = anim.hasFillSaturation ? anim.fillSaturation.get(0, t, 0.0f) : 0.0f;
        const float fillBriDelta = anim.hasFillBrightness ? anim.fillBrightness.get(0, t, 0.0f) : 0.0f;
        const float fillOpacityTarget = anim.hasFillOpacity ? std::clamp(anim.fillOpacity.get(0, t, 1.0f), 0.0f, 1.0f) : 1.0f;

        const SkColor4f strokeRgbTarget = anim.hasStrokeColor
            ? SkColor4f{anim.strokeColor.get(1, t, 1.0f), anim.strokeColor.get(2, t, 1.0f), anim.strokeColor.get(3, t, 1.0f), 1.0f}
            : SkColor4f{1.0f, 0.0f, 0.0f, 1.0f};
        const float strokeHueDeg = anim.hasStrokeHue ? anim.strokeHue.get(0, t, 0.0f) : 0.0f;
        const float strokeSatDelta = anim.hasStrokeSaturation ? anim.strokeSaturation.get(0, t, 0.0f) : 0.0f;
        const float strokeBriDelta = anim.hasStrokeBrightness ? anim.strokeBrightness.get(0, t, 0.0f) : 0.0f;
        const float strokeOpacityTarget = anim.hasStrokeOpacity ? std::clamp(anim.strokeOpacity.get(0, t, 1.0f), 0.0f, 1.0f) : 1.0f;
        const float strokeWidthDelta = anim.hasStrokeWidth ? anim.strokeWidth.get(0, t, 0.0f) : 0.0f;
        const bool anyStrokeProp = anim.hasStrokeColor || anim.hasStrokeHue || anim.hasStrokeSaturation ||
                                   anim.hasStrokeBrightness || anim.hasStrokeOpacity || anim.hasStrokeWidth;

        for (size_t i = 0; i < glyphs->size(); ++i) {
            Glyph& g = (*glyphs)[i];
            const float wx = w3[i].x, wy = w3[i].y, wz = w3[i].z;
            const float wa = wAlpha[i];
            const float wClamped = std::clamp(wx, 0.0f, 1.0f);
            const float wBlurX = std::clamp(std::fabs(wx), 0.0f, 2.0f);
            const float wBlurY = std::clamp(std::fabs(wy), 0.0f, 2.0f);

            if (anim.hasOpacity) {
                g.alpha *= std::clamp(1.0f + (opacityTarget - 1.0f) * wa, 0.0f, 1.0f);
            }
            if (anim.hasBlur) {
                g.blurX = std::max(g.blurX, blurXVal * 0.45f * wBlurX);
                g.blurY = std::max(g.blurY, blurYVal * 0.45f * wBlurY);
            }

            if (anim.hasFillColor && wClamped > 1e-4f) {
                g.fillRgb = LerpColor4f(g.fillRgb, fillRgbTarget, wClamped);
                g.fillModified = true;
                const SkColor4f tintSample = {fillRgbTarget.fR, fillRgbTarget.fG, fillRgbTarget.fB, wClamped};
                g.tint = g.tint.fA > 0.0f ? Blend(g.tint, tintSample) : tintSample;
            }
            if ((anim.hasFillHue || anim.hasFillSaturation || anim.hasFillBrightness) && std::fabs(wx) > 1e-4f) {
                g.fillRgb = AdjustHsbColor(g.fillRgb, fillHueDeg * wx, fillSatDelta * wx, fillBriDelta * wx);
                g.fillModified = true;
                SkColor4f hsbTint = g.fillRgb;
                hsbTint.fA = std::clamp(std::fabs(wx), 0.0f, 1.0f);
                g.tint = g.tint.fA > 0.0f ? Blend(g.tint, hsbTint) : hsbTint;
            }
            if (anim.hasFillOpacity) {
                g.fillAlpha *= std::clamp(1.0f + (fillOpacityTarget - 1.0f) * std::clamp(wa, 0.0f, 1.0f), 0.0f, 1.0f);
                g.fillModified = true;
            }

            if (anyStrokeProp) {
                g.strokeModified = true;
                if (anim.hasStrokeWidth) {
                    g.strokeWidth = std::max(0.0f, g.strokeWidth + strokeWidthDelta * wx);
                }
                if (anim.hasStrokeColor && wClamped > 1e-4f) {
                    g.strokeRgb = LerpColor4f(g.strokeRgb, strokeRgbTarget, wClamped);
                }
                if ((anim.hasStrokeHue || anim.hasStrokeSaturation || anim.hasStrokeBrightness) && std::fabs(wx) > 1e-4f) {
                    g.strokeRgb = AdjustHsbColor(g.strokeRgb, strokeHueDeg * wx, strokeSatDelta * wx, strokeBriDelta * wx);
                }
                if (anim.hasStrokeOpacity) {
                    g.strokeAlpha *= std::clamp(1.0f + (strokeOpacityTarget - 1.0f) * std::clamp(wa, 0.0f, 1.0f), 0.0f, 1.0f);
                }
            }

            const int gu = pivotUnit[i];
            const SkRect& box = gu >= 0 ? groupBox[static_cast<size_t>(gu)] : g.bounds;
            const SkPoint ptFallback = gu >= 0 ? groupFallback[static_cast<size_t>(gu)] : g.at;
            const SkPoint baseCenter = box.isEmpty() ? ptFallback : box.center();
            const SkPoint pivot = box.isEmpty()
                ? baseCenter
                : SkPoint{baseCenter.fX + groupAlignX * box.width() * 0.5f, baseCenter.fY + groupAlignY * box.height() * 0.5f};

            const float ax = anchorX * wx;
            const float ay = anchorY * wy;
            const float az = anchorZ * wz;
            const float sx = std::max(0.0f, 1.0f + (scaleX - 1.0f) * wx);
            const float sy = std::max(0.0f, 1.0f + (scaleY - 1.0f) * wy);
            const float sz = cfg.perCharacter3D ? std::max(0.0f, 1.0f + (scaleZ - 1.0f) * wz) : 1.0f;
            const float sk = std::clamp(skewDeg * wx, -85.0f, 85.0f) * kTextAnimDegToRad;
            const float sa = skewAxisDeg * kTextAnimDegToRad;

            float s00 = sx, s01 = 0.0f, s10 = 0.0f, s11 = sy;
            if (std::fabs(sk) > 1e-4f) {
                const float ca = std::cos(sa), s_a = std::sin(sa), tsk = std::tan(sk);
                const float k00 = 1.0f - tsk * ca * s_a;
                const float k01 = tsk * ca * ca;
                const float k10 = -tsk * s_a * s_a;
                const float k11 = 1.0f + tsk * ca * s_a;
                s00 = k00 * sx;
                s01 = k01 * sy;
                s10 = k10 * sx;
                s11 = k11 * sy;
            }

            const float rx = rotXDeg * wx * kTextAnimDegToRad;
            const float ry = rotYDeg * wy * kTextAnimDegToRad;
            const float rz = rotZDeg * wz * kTextAnimDegToRad;
            const float cxr = std::cos(rx), sxr = std::sin(rx);
            const float cyr = std::cos(ry), syr = std::sin(ry);
            const float czr = std::cos(rz), szr = std::sin(rz);

            const float r00 = czr * cyr - szr * sxr * syr;
            const float r01 = -szr * cxr;
            const float r02 = czr * syr + szr * sxr * cyr;
            const float r10 = szr * cyr + czr * sxr * syr;
            const float r11 = czr * cxr;
            const float r12 = szr * syr - czr * sxr * cyr;
            const float r20 = -cxr * syr;
            const float r21 = sxr;
            const float r22 = cxr * cyr;

            const float p00 = r00 * s00 + r01 * s10;
            const float p01 = r00 * s01 + r01 * s11;
            const float p10 = r10 * s00 + r11 * s10;
            const float p11 = r10 * s01 + r11 * s11;
            const float p20 = r20 * s00 + r21 * s10;
            const float p21 = r20 * s01 + r21 * s11;

            const float pzLocal = -az * sz;
            const float tx = r02 * pzLocal + pivot.fX + posX * wx;
            const float ty = r12 * pzLocal + pivot.fY + posY * wy;
            const float tz = r22 * pzLocal + posZ * wz;

            if (!cfg.perCharacter3D) {
                SkMatrix m = SkMatrix::Translate(-(pivot.fX + ax), -(pivot.fY + ay));
                SkMatrix aff = SkMatrix::MakeAll(p00, p01, tx, p10, p11, ty, 0.0f, 0.0f, 1.0f);
                m.postConcat(aff);
                g.matrix.postConcat(m);
                continue;
            }

            const float halfW = (box.isEmpty() ? textSize : box.width() * 0.5f) * sx;
            const float halfH = (box.isEmpty() ? textSize : box.height() * 0.5f) * sy;
            const float dist = std::max({420.0f, textSize * 9.0f, std::hypot(halfW, halfH) * 2.5f});
            const float w0 = 1.0f + tz / dist;
            if (w0 <= 0.05f) {
                g.alpha = 0.0f;
                continue;
            }

            const SkRect& gb = g.bounds;
            if (gb.isFinite() && !gb.isEmpty()) {
                const float corners[4][2] = {
                    {gb.left() - (pivot.fX + ax), gb.top() - (pivot.fY + ay)},
                    {gb.right() - (pivot.fX + ax), gb.top() - (pivot.fY + ay)},
                    {gb.left() - (pivot.fX + ax), gb.bottom() - (pivot.fY + ay)},
                    {gb.right() - (pivot.fX + ax), gb.bottom() - (pivot.fY + ay)},
                };
                bool behind = false;
                for (const auto& c : corners) {
                    if ((p20 / dist) * c[0] + (p21 / dist) * c[1] + w0 <= 0.02f) {
                        behind = true;
                        break;
                    }
                }
                if (behind) {
                    g.alpha = 0.0f;
                    continue;
                }
            }

            SkMatrix persp = SkMatrix::MakeAll(
                p00, p01, 0.0f,
                p10, p11, 0.0f,
                p20 / dist, p21 / dist, w0
            );
            persp.postTranslate(tx, ty);
            SkMatrix m = SkMatrix::Translate(-(pivot.fX + ax), -(pivot.fY + ay));
            m.postConcat(persp);
            g.matrix.postConcat(m);
            g.depth += tz;
        }
    }

    if (cfg.perCharacter3D) {
        const bool anyDepth = std::any_of(glyphs->begin(), glyphs->end(), [](const Glyph& g) { return std::fabs(g.depth) > 1e-3f; });
        if (anyDepth) {
            std::stable_sort(glyphs->begin(), glyphs->end(), [](const Glyph& a, const Glyph& b) { return a.depth > b.depth; });
        }
    }
}

void ApplyTextEvo(const Layer& l, const LayerEffect& e, float t, int fps, const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    if (!glyphs || glyphs->empty()) return;

    int unitKind = 0;
    bool excludeSpaces = false;
    nova_fx::textevo::ResolveBasedOn(Choice(e, "basedOn", t, 0, 4), &unitKind, &excludeSpaces);
    int unitCount = 0;
    const std::vector<int> unit = Units(*glyphs, seg, unitKind, excludeSpaces, &unitCount);
    if (unitCount <= 0) return;

    const int dirSens = Choice(e, "direction", t, 0, 5) + 1;
    const float delayFrames = e.value("delay", t, 1.0f);
    const int fromIdx = static_cast<int>(std::lround(static_cast<double>(e.value("fromIndex", t, 0.0f))));
    const int64_t seed = static_cast<int64_t>(std::llround(static_cast<double>(e.value("randomSeed", t, 0.0f))));

    std::vector<float> unitW(static_cast<size_t>(unitCount), 0.0f);
    for (int u = 0; u < unitCount; ++u) {
        unitW[static_cast<size_t>(u)] = EvalTextEvoUnitWeight(l, e, t, fps, u, unitCount, dirSens, delayFrames, fromIdx, seed);
    }

    const float anchorX = e.value("anchorX", t, 0.0f);
    const float anchorY = e.value("anchorY", t, 0.0f);
    const float anchorZ = e.value("anchorZ", t, 0.0f);
    const float posX = e.value("positionX", t, 0.0f);
    const float posY = e.value("positionY", t, 0.0f);
    const float posZ = e.value("positionZ", t, 0.0f);
    const bool separateXYZ = e.value("separateXYZ", t, 0.0f) >= 0.5f;
    const float uniScale = e.value("scale", t, 100.0f) * 0.01f;
    const float scaleX = separateXYZ ? e.value("scaleX", t, 100.0f) * 0.01f : uniScale;
    const float scaleY = separateXYZ ? e.value("scaleY", t, 100.0f) * 0.01f : uniScale;
    const float scaleZ = separateXYZ ? e.value("scaleZ", t, 100.0f) * 0.01f : uniScale;
    const float skewDeg = e.value("skew", t, 0.0f);
    const float skewAxisDeg = e.value("skewAxis", t, 0.0f);
    const float rotXDeg = e.value("rotationX", t, 0.0f);
    const float rotYDeg = e.value("rotationY", t, 0.0f);
    const float rotZDeg = e.value("rotation", t, 0.0f) + e.value("rotationZ", t, 0.0f);
    const float opacityTarget = std::clamp(e.value("opacity", t, 100.0f) * 0.01f, 0.0f, 1.0f);
    const float strokeWidthDelta = e.value("strokeWidth", t, 0.0f);
    const float lineAnchor = std::clamp(e.value("lineAnchor", t, 50.0f) * 0.01f, 0.0f, 1.0f);
    const float tracking = e.value("tracking", t, 0.0f);
    const Property* lineSpProp = e.prop("lineSpacing");
    const float lineSpacingX = lineSpProp ? lineSpProp->anim.get(0, t, 0.0f) : 0.0f;
    const float lineSpacingY = lineSpProp ? lineSpProp->anim.get(1, t, 0.0f) : 0.0f;
    const Property* blurProp = e.prop("blur");
    const float blurXVal = blurProp ? std::max(0.0f, blurProp->anim.get(0, t, 0.0f)) : 0.0f;
    const float blurYVal = blurProp ? std::max(0.0f, blurProp->anim.get(1, t, 0.0f)) : 0.0f;

    const bool hasAnyChange =
        std::fabs(anchorX) > 1e-4f || std::fabs(anchorY) > 1e-4f || std::fabs(anchorZ) > 1e-4f ||
        std::fabs(posX) > 1e-4f || std::fabs(posY) > 1e-4f || std::fabs(posZ) > 1e-4f ||
        std::fabs(scaleX - 1.0f) > 1e-4f || std::fabs(scaleY - 1.0f) > 1e-4f || std::fabs(scaleZ - 1.0f) > 1e-4f ||
        std::fabs(skewDeg) > 1e-4f ||
        std::fabs(rotXDeg) > 1e-4f || std::fabs(rotYDeg) > 1e-4f || std::fabs(rotZDeg) > 1e-4f ||
        opacityTarget < 1.0f - 1e-4f || std::fabs(strokeWidthDelta) > 1e-4f ||
        std::fabs(tracking) > 1e-4f || std::fabs(lineSpacingX) > 1e-4f || std::fabs(lineSpacingY) > 1e-4f ||
        blurXVal > 1e-4f || blurYVal > 1e-4f;
    if (!hasAnyChange) return;

    const bool is3D = std::fabs(anchorZ) > 1e-4f || std::fabs(posZ) > 1e-4f ||
                      std::fabs(rotXDeg) > 1e-4f || std::fabs(rotYDeg) > 1e-4f ||
                      (separateXYZ && std::fabs(scaleZ - 1.0f) > 1e-4f);
    const float textSize = l.text ? std::max(1.0f, l.text->size) : 54.0f;

    if (std::fabs(strokeWidthDelta) > 1e-4f) {
        float baseStrokeW = 0.0f;
        SkColor4f baseStrokeCol = {0.0f, 0.0f, 0.0f, 1.0f};
        ResolveBaseStroke(l, t, &baseStrokeW, &baseStrokeCol);
        for (Glyph& g : *glyphs) {
            if (!g.strokeModified) {
                g.strokeWidth = baseStrokeW;
                g.strokeRgb = baseStrokeCol;
                g.strokeAlpha = baseStrokeCol.fA;
            }
        }
    }

    if (std::fabs(lineSpacingX) > 1e-4f || std::fabs(lineSpacingY) > 1e-4f || std::fabs(tracking) > 1e-4f) {
        int maxLine = 0;
        for (const Glyph& g : *glyphs) maxLine = std::max(maxLine, g.line);
        const float midLine = static_cast<float>(maxLine) * 0.5f;
        if (std::fabs(lineSpacingX) > 1e-4f || std::fabs(lineSpacingY) > 1e-4f) {
            for (size_t i = 0; i < glyphs->size(); ++i) {
                const int u = unit[i];
                const float w = u >= 0 ? unitW[static_cast<size_t>(u)] : 0.0f;
                const float dl = static_cast<float>((*glyphs)[i].line) - midLine;
                const float dx = dl * lineSpacingX * w;
                const float dy = dl * lineSpacingY * w;
                (*glyphs)[i].at.fX += dx;
                (*glyphs)[i].at.fY += dy;
                if ((*glyphs)[i].bounds.isFinite() && !(*glyphs)[i].bounds.isEmpty()) (*glyphs)[i].bounds.offset(dx, dy);
            }
        }
        if (std::fabs(tracking) > 1e-4f) {
            for (int line = 0; line <= maxLine; ++line) {
                std::vector<size_t> indices;
                for (size_t i = 0; i < glyphs->size(); ++i) {
                    if ((*glyphs)[i].line == line) indices.push_back(i);
                }
                if (indices.size() <= 1) continue;
                std::stable_sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
                    return (*glyphs)[a].at.fX < (*glyphs)[b].at.fX;
                });
                std::vector<float> shifts(indices.size(), 0.0f);
                float accum = 0.0f;
                for (size_t k = 1; k < indices.size(); ++k) {
                    const int offPrev = (*glyphs)[indices[k - 1]].offset;
                    const int offCur = (*glyphs)[indices[k]].offset;
                    const int prevChar = (offPrev >= 0 && offPrev < static_cast<int>(seg.character.size())) ? seg.character[static_cast<size_t>(offPrev)] : -1;
                    const int curChar = (offCur >= 0 && offCur < static_cast<int>(seg.character.size())) ? seg.character[static_cast<size_t>(offCur)] : -1;
                    if (curChar != prevChar || curChar < 0) {
                        const int uPrev = unit[indices[k - 1]];
                        const int uCur = unit[indices[k]];
                        const float wPrev = uPrev >= 0 ? unitW[static_cast<size_t>(uPrev)] : 0.0f;
                        const float wCur = uCur >= 0 ? unitW[static_cast<size_t>(uCur)] : 0.0f;
                        accum += tracking * 0.5f * (wPrev + wCur);
                    }
                    shifts[k] = accum;
                }
                const float baseShift = accum * lineAnchor;
                for (size_t k = 0; k < indices.size(); ++k) {
                    const float dx = shifts[k] - baseShift;
                    Glyph& g = (*glyphs)[indices[k]];
                    g.at.fX += dx;
                    if (g.bounds.isFinite() && !g.bounds.isEmpty()) g.bounds.offset(dx, 0.0f);
                }
            }
        }
    }

    std::vector<SkRect> unitBox(static_cast<size_t>(unitCount), SkRect::MakeEmpty());
    std::vector<SkPoint> unitFallback(static_cast<size_t>(unitCount), {0.0f, 0.0f});
    for (size_t i = 0; i < glyphs->size(); ++i) {
        const int u = unit[i];
        if (u < 0) continue;
        const SkRect& b = (*glyphs)[i].bounds;
        if (b.isFinite() && !b.isEmpty()) unitBox[static_cast<size_t>(u)].join(b);
        unitFallback[static_cast<size_t>(u)] = (*glyphs)[i].at;
    }

    for (size_t i = 0; i < glyphs->size(); ++i) {
        const int u = unit[i];
        if (u < 0) continue;
        const float w = unitW[static_cast<size_t>(u)];
        if (std::fabs(w) <= 1e-5f) continue;

        Glyph& g = (*glyphs)[i];
        const float wa = std::clamp(w, 0.0f, 1.0f);
        if (opacityTarget < 1.0f - 1e-4f) {
            g.alpha *= std::clamp(1.0f + (opacityTarget - 1.0f) * wa, 0.0f, 1.0f);
        }
        if (blurXVal > 1e-4f || blurYVal > 1e-4f) {
            const float wb = std::clamp(std::fabs(w), 0.0f, 2.0f);
            g.blurX = std::max(g.blurX, blurXVal * 0.45f * wb);
            g.blurY = std::max(g.blurY, blurYVal * 0.45f * wb);
        }
        if (std::fabs(strokeWidthDelta) > 1e-4f) {
            g.strokeModified = true;
            g.strokeWidth = std::max(0.0f, g.strokeWidth + strokeWidthDelta * w);
        }

        const SkRect& box = unitBox[static_cast<size_t>(u)];
        const SkPoint pivot = box.isEmpty() ? unitFallback[static_cast<size_t>(u)] : box.center();
        const float ax = anchorX * w;
        const float ay = anchorY * w;
        const float az = anchorZ * w;
        const float sx = std::max(0.0f, 1.0f + (scaleX - 1.0f) * w);
        const float sy = std::max(0.0f, 1.0f + (scaleY - 1.0f) * w);
        const float sz = is3D ? std::max(0.0f, 1.0f + (scaleZ - 1.0f) * w) : 1.0f;

        const nova_fx::textevo::Mat2 sm = nova_fx::textevo::SkewScaleMatrix(sx, sy, skewDeg * w, skewAxisDeg);
        const nova_fx::textevo::Mat3 rm = nova_fx::textevo::EulerXYZ(rotXDeg * w, rotYDeg * w, rotZDeg * w);

        const float p00 = rm.r00 * sm.m00 + rm.r01 * sm.m10;
        const float p01 = rm.r00 * sm.m01 + rm.r01 * sm.m11;
        const float p10 = rm.r10 * sm.m00 + rm.r11 * sm.m10;
        const float p11 = rm.r10 * sm.m01 + rm.r11 * sm.m11;
        const float p20 = rm.r20 * sm.m00 + rm.r21 * sm.m10;
        const float p21 = rm.r20 * sm.m01 + rm.r21 * sm.m11;

        const float pzLocal = -az * sz;
        const float tx = rm.r02 * pzLocal + pivot.fX + posX * w;
        const float ty = rm.r12 * pzLocal + pivot.fY + posY * w;
        const float tz = rm.r22 * pzLocal + posZ * w;

        if (!is3D) {
            SkMatrix m = SkMatrix::Translate(-(pivot.fX + ax), -(pivot.fY + ay));
            SkMatrix aff = SkMatrix::MakeAll(p00, p01, tx, p10, p11, ty, 0.0f, 0.0f, 1.0f);
            m.postConcat(aff);
            g.matrix.postConcat(m);
            continue;
        }

        const float halfW = (box.isEmpty() ? textSize : box.width() * 0.5f) * sx;
        const float halfH = (box.isEmpty() ? textSize : box.height() * 0.5f) * sy;
        const float dist = std::max({420.0f, textSize * 9.0f, std::hypot(halfW, halfH) * 2.5f});
        const float w0 = 1.0f + tz / dist;
        if (w0 <= 0.05f) {
            g.alpha = 0.0f;
            continue;
        }
        const SkRect& gb = g.bounds;
        if (gb.isFinite() && !gb.isEmpty()) {
            const float corners[4][2] = {
                {gb.left() - (pivot.fX + ax), gb.top() - (pivot.fY + ay)},
                {gb.right() - (pivot.fX + ax), gb.top() - (pivot.fY + ay)},
                {gb.left() - (pivot.fX + ax), gb.bottom() - (pivot.fY + ay)},
                {gb.right() - (pivot.fX + ax), gb.bottom() - (pivot.fY + ay)},
            };
            bool behind = false;
            for (const auto& c : corners) {
                if ((p20 / dist) * c[0] + (p21 / dist) * c[1] + w0 <= 0.02f) {
                    behind = true;
                    break;
                }
            }
            if (behind) {
                g.alpha = 0.0f;
                continue;
            }
        }
        SkMatrix persp = SkMatrix::MakeAll(p00, p01, 0.0f, p10, p11, 0.0f, p20 / dist, p21 / dist, w0);
        persp.postTranslate(tx, ty);
        SkMatrix m = SkMatrix::Translate(-(pivot.fX + ax), -(pivot.fY + ay));
        m.postConcat(persp);
        g.matrix.postConcat(m);
        g.depth += tz;
    }

    if (is3D) {
        const bool anyDepth = std::any_of(glyphs->begin(), glyphs->end(), [](const Glyph& g) { return std::fabs(g.depth) > 1e-3f; });
        if (anyDepth) {
            std::stable_sort(glyphs->begin(), glyphs->end(), [](const Glyph& a, const Glyph& b) { return a.depth > b.depth; });
        }
    }
}

void ApplyTextPresets(const Layer& l, const LayerEffect& e, float t, float seconds, const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    if (glyphs->empty()) return;

    const int preset = Choice(e, "preset", t, 0, 15);
    const int phase = Choice(e, "phase", t, 0, 3);
    const int splitBy = Choice(e, "splitBy", t, 0, 3);
    const int order = Choice(e, "order", t, 0, 3);
    const float inDur = std::clamp(e.value("inDuration", t, 0.65f), 0.05f, 30.0f);
    const float outDur = std::clamp(e.value("outDuration", t, 0.50f), 0.05f, 30.0f);
    const float stagger = std::clamp(e.value("stagger", t, 0.55f), 0.0f, 1.0f);
    const float intensity = std::clamp(e.value("intensity", t, 1.0f), 0.0f, 2.0f);
    const float blurAmount = std::clamp(e.value("blurAmount", t, 12.0f), 0.0f, 30.0f);
    const float glowAmount = std::clamp(e.value("glowAmount", t, 0.40f), 0.0f, 2.0f);
    const float speed = std::clamp(e.value("speed", t, 1.0f), 0.2f, 4.0f);
    const int accentMode = Choice(e, "accentMode", t, 0, 4);
    const int accentWordIdx = std::clamp(static_cast<int>(std::lround(e.value("accentWordIndex", t, 2.0f))), 1, 20);

    auto colorProp = [&](const char* name, SkColor4f fallback) -> SkColor4f {
        const Property* p = e.prop(name);
        if (!p) return fallback;
        return {
            std::clamp(p->anim.get(1, t, fallback.fR), 0.0f, 1.0f),
            std::clamp(p->anim.get(2, t, fallback.fG), 0.0f, 1.0f),
            std::clamp(p->anim.get(3, t, fallback.fB), 0.0f, 1.0f),
            std::clamp(p->anim.get(0, t, fallback.fA), 0.0f, 1.0f),
        };
    };
    const SkColor4f glowColor = colorProp("glowColor", {1.0f, 1.0f, 1.0f, 1.0f});
    const SkColor4f accentColor = colorProp("accentColor", {1.0f, 0.851f, 0.353f, 1.0f});

    int count = 0;
    std::vector<int> unit(glyphs->size(), -1);
    if (splitBy == 0) {
        unit = Units(*glyphs, seg, 1, false, &count);
    } else if (splitBy == 1) {
        unit = Units(*glyphs, seg, 0, true, &count);
    } else if (splitBy == 2) {
        std::vector<int> ids;
        for (size_t i = 0; i < glyphs->size(); ++i) {
            const int o = (*glyphs)[i].offset;
            const bool space = o >= 0 && o < static_cast<int>(seg.word.size()) && seg.word[static_cast<size_t>(o)] < 0;
            if (!space) {
                unit[i] = (*glyphs)[i].line;
                ids.push_back(unit[i]);
            }
        }
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (int& u : unit) {
            u = u < 0 ? -1 : static_cast<int>(std::lower_bound(ids.begin(), ids.end(), u) - ids.begin());
        }
        count = static_cast<int>(ids.size());
    } else {
        bool any = false;
        for (size_t i = 0; i < glyphs->size(); ++i) {
            const int o = (*glyphs)[i].offset;
            const bool space = o >= 0 && o < static_cast<int>(seg.word.size()) && seg.word[static_cast<size_t>(o)] < 0;
            if (!space) {
                unit[i] = 0;
                any = true;
            }
        }
        count = any ? 1 : 0;
    }
    if (count <= 0) return;

    const float textSize = l.text ? std::max(1.0f, l.text->size) : 54.0f;
    const float layerDurSec = std::max(0.0f, static_cast<float>(l.endTime - l.startTime) * 0.001f);
    const float elapsedSec = std::clamp(seconds, 0.0f, layerDurSec > 0.0f ? layerDurSec : 0.0f);
    const uint64_t seed = textanim::Mix(static_cast<uint64_t>(l.id) ^ 0x5450525355ULL);
    int steps = 0;
    const std::vector<int> rank = textanim::Ranks(count, order, seed, &steps);
    const float win = 1.0f - 0.85f * stagger;

    auto unitProgress = [&](int u) -> float {
        if (layerDurSec <= 1e-4f) return 1.0f;
        const float unitFrac = steps > 1 ? static_cast<float>(rank[static_cast<size_t>(u)]) / static_cast<float>(steps - 1) : 0.0f;
        const float uStartIn = unitFrac * (1.0f - win);
        const float uStartOut = (1.0f - unitFrac) * (1.0f - win);
        if (phase == 0) {
            const float useIn = std::min(inDur, layerDurSec);
            const float g = std::clamp(elapsedSec / std::max(useIn, 1e-4f), 0.0f, 1.0f);
            return std::clamp((g - uStartIn) / win, 0.0f, 1.0f);
        }
        if (phase == 1) {
            const float useOut = std::min(outDur, layerDurSec);
            const float outStart = std::max(0.0f, layerDurSec - useOut);
            const float g = std::clamp((elapsedSec - outStart) / std::max(useOut, 1e-4f), 0.0f, 1.0f);
            return 1.0f - std::clamp((g - uStartOut) / win, 0.0f, 1.0f);
        }
        if (phase == 2) {
            float useIn = inDur;
            float useOut = outDur;
            if (useIn + useOut > layerDurSec) {
                const float ratio = layerDurSec / std::max(useIn + useOut, 1e-4f);
                useIn *= ratio;
                useOut *= ratio;
            }
            const float gIn = std::clamp(elapsedSec / std::max(useIn, 1e-4f), 0.0f, 1.0f);
            const float pIn = std::clamp((gIn - uStartIn) / win, 0.0f, 1.0f);
            const float outStart = std::max(0.0f, layerDurSec - useOut);
            const float gOut = std::clamp((elapsedSec - outStart) / std::max(useOut, 1e-4f), 0.0f, 1.0f);
            const float pOut = 1.0f - std::clamp((gOut - uStartOut) / win, 0.0f, 1.0f);
            return std::min(pIn, pOut);
        }
        if (preset == 6 || preset == 7 || preset == 8 || preset == 13 || preset == 14) {
            return 1.0f;
        }
        const float period = std::max(inDur, 0.25f);
        const float cyc = std::fmod(elapsedSec * speed / period, 2.0f);
        const float gLoop = 1.0f - std::fabs(cyc - 1.0f);
        return std::clamp((gLoop - uStartIn) / win, 0.0f, 1.0f);
    };

    auto easeOutCubic = [](float p) {
        const float u = 1.0f - p;
        return 1.0f - u * u * u;
    };
    auto easeOutQuart = [](float p) {
        const float u = 1.0f - p;
        const float u2 = u * u;
        return 1.0f - u2 * u2;
    };
    auto easeInOutCubic = [](float p) {
        return p < 0.5f ? 4.0f * p * p * p : 1.0f - 0.5f * std::pow(-2.0f * p + 2.0f, 3.0f);
    };
    auto easeOutBack = [](float p) {
        constexpr float c1 = 1.70158f;
        constexpr float c3 = c1 + 1.0f;
        const float u = p - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    };
    auto easeOutBounce = [](float x) {
        constexpr float n1 = 7.5625f;
        constexpr float d1 = 2.75f;
        if (x < 1.0f / d1) return n1 * x * x;
        if (x < 2.0f / d1) {
            x -= 1.5f / d1;
            return n1 * x * x + 0.75f;
        }
        if (x < 2.5f / d1) {
            x -= 2.25f / d1;
            return n1 * x * x + 0.9375f;
        }
        x -= 2.625f / d1;
        return n1 * x * x + 0.984375f;
    };

    std::vector<float> pVals(static_cast<size_t>(count), 1.0f);
    for (int u = 0; u < count; ++u) pVals[static_cast<size_t>(u)] = unitProgress(u);

    if (preset == 5) {
        int maxLine = 0;
        for (const Glyph& g : *glyphs) maxLine = std::max(maxLine, g.line);
        const int alignKind = l.text && l.text->align == "center" ? 1 : (l.text && l.text->align == "right" ? 2 : 0);
        const float alignAnchor = alignKind == 1 ? 0.5f : (alignKind == 2 ? 1.0f : 0.0f);
        for (int line = 0; line <= maxLine; ++line) {
            std::vector<size_t> indices;
            for (size_t i = 0; i < glyphs->size(); ++i) {
                if ((*glyphs)[i].line == line) indices.push_back(i);
            }
            if (indices.size() <= 1) continue;
            std::stable_sort(indices.begin(), indices.end(), [&](size_t a, size_t b) {
                return (*glyphs)[a].at.fX < (*glyphs)[b].at.fX;
            });
            auto weightFor = [&](size_t idx) -> float {
                const int u = unit[idx];
                if (u >= 0) return 1.0f - easeOutCubic(pVals[static_cast<size_t>(u)]);
                for (size_t k = 0; k < indices.size(); ++k) {
                    if (indices[k] != idx) continue;
                    float sum = 0.0f;
                    int hits = 0;
                    if (k > 0 && unit[indices[k - 1]] >= 0) {
                        sum += 1.0f - easeOutCubic(pVals[static_cast<size_t>(unit[indices[k - 1]])]);
                        hits++;
                    }
                    if (k + 1 < indices.size() && unit[indices[k + 1]] >= 0) {
                        sum += 1.0f - easeOutCubic(pVals[static_cast<size_t>(unit[indices[k + 1]])]);
                        hits++;
                    }
                    return hits > 0 ? sum / static_cast<float>(hits) : 0.0f;
                }
                return 0.0f;
            };
            std::vector<float> shifts(indices.size(), 0.0f);
            float accum = 0.0f;
            for (size_t k = 1; k < indices.size(); ++k) {
                const int offPrev = (*glyphs)[indices[k - 1]].offset;
                const int offCur = (*glyphs)[indices[k]].offset;
                const int prevChar = (offPrev >= 0 && offPrev < static_cast<int>(seg.character.size())) ? seg.character[static_cast<size_t>(offPrev)] : -1;
                const int curChar = (offCur >= 0 && offCur < static_cast<int>(seg.character.size())) ? seg.character[static_cast<size_t>(offCur)] : -1;
                if (curChar != prevChar || curChar < 0) {
                    const float stepW = 0.5f * (weightFor(indices[k - 1]) + weightFor(indices[k]));
                    accum += textSize * 0.45f * intensity * stepW;
                }
                shifts[k] = accum;
            }
            const float baseShift = accum * alignAnchor;
            for (size_t k = 0; k < indices.size(); ++k) {
                const float dx = shifts[k] - baseShift;
                Glyph& g = (*glyphs)[indices[k]];
                g.at.fX += dx;
                if (g.bounds.isFinite() && !g.bounds.isEmpty()) g.bounds.offset(dx, 0.0f);
            }
        }
    }

    int maxLine = 0;
    for (const Glyph& g : *glyphs) maxLine = std::max(maxLine, g.line);
    std::vector<SkRect> lineBoxes(static_cast<size_t>(maxLine + 1), SkRect::MakeEmpty());
    std::vector<float> lineMinX(static_cast<size_t>(maxLine + 1), 0.0f);
    std::vector<float> lineMaxX(static_cast<size_t>(maxLine + 1), 0.0f);
    std::vector<bool> lineHasX(static_cast<size_t>(maxLine + 1), false);
    for (size_t i = 0; i < glyphs->size(); ++i) {
        const Glyph& g = (*glyphs)[i];
        if (g.line < 0 || g.line > maxLine) continue;
        const size_t ln = static_cast<size_t>(g.line);
        if (unit[i] >= 0) {
            if (g.bounds.isFinite() && !g.bounds.isEmpty()) lineBoxes[ln].join(g.bounds);
            const float x0 = g.at.fX;
            const float x1 = g.at.fX + std::max(0.0f, g.advance);
            if (!lineHasX[ln]) {
                lineMinX[ln] = x0;
                lineMaxX[ln] = x1;
                lineHasX[ln] = true;
            } else {
                lineMinX[ln] = std::min(lineMinX[ln], x0);
                lineMaxX[ln] = std::max(lineMaxX[ln], x1);
            }
        }
    }

    std::vector<SkRect> unitBox(static_cast<size_t>(count), SkRect::MakeEmpty());
    std::vector<SkPoint> unitFallback(static_cast<size_t>(count), {0.0f, 0.0f});
    for (size_t i = 0; i < glyphs->size(); ++i) {
        const int u = unit[i];
        if (u < 0) continue;
        const SkRect& b = (*glyphs)[i].bounds;
        if (b.isFinite() && !b.isEmpty()) unitBox[static_cast<size_t>(u)].join(b);
        unitFallback[static_cast<size_t>(u)] = (*glyphs)[i].at;
    }

    constexpr float kPi = 3.14159265359f;
    const float maxGlowSigma = std::max(2.0f, textSize * (0.14f + 0.22f * std::min(glowAmount + 1.1f, 2.0f)));
    const float maskPad = blurAmount * 2.0f + maxGlowSigma * 2.5f + textSize * 2.0f;

    struct UnitEval {
        SkMatrix matrix = SkMatrix::I();
        float alpha = 1.0f;
        float blur = 0.0f;
        float blurX = 0.0f;
        float blurY = 0.0f;
        float glowBoost = 0.0f;
        float karaoke = 0.0f;
        float revealScale = 1.0f;
        float revealDy = 0.0f;
    };
    std::vector<UnitEval> evals(static_cast<size_t>(count));

    for (int u = 0; u < count; ++u) {
        UnitEval& ev = evals[static_cast<size_t>(u)];
        const float p = pVals[static_cast<size_t>(u)];
        const SkRect& box = unitBox[static_cast<size_t>(u)];
        const SkPoint c = box.isEmpty() ? unitFallback[static_cast<size_t>(u)] : box.center();
        float dx = 0.0f, dy = 0.0f, sx = 1.0f, sy = 1.0f, rotDeg = 0.0f;

        switch (preset) {
            case 0: {
                const float eVal = easeOutCubic(p);
                ev.alpha = std::clamp(p * 1.45f, 0.0f, 1.0f);
                const float s = 1.0f + (0.08f * intensity) * (1.0f - eVal);
                sx = s;
                sy = s;
                ev.blur = blurAmount * std::pow(1.0f - eVal, 1.35f);
                break;
            }
            case 1: {
                const float eVal = easeOutCubic(p);
                ev.alpha = std::clamp(p * 1.5f, 0.0f, 1.0f);
                dy = textSize * 0.55f * intensity * (1.0f - eVal);
                const float decay = std::pow(1.0f - eVal, 1.2f);
                ev.blurY = blurAmount * 1.15f * decay;
                ev.blurX = blurAmount * 0.25f * std::pow(1.0f - eVal, 1.4f);
                break;
            }
            case 2: {
                const float eVal = easeOutQuart(p);
                const float lineH = box.isEmpty() ? textSize * 1.15f : std::max(textSize * 0.95f, box.height() * 1.25f);
                dy = lineH * 1.12f * intensity * (1.0f - eVal);
                ev.alpha = std::clamp(p * 6.0f, 0.0f, 1.0f);
                break;
            }
            case 3: {
                const float eVal = easeInOutCubic(p);
                ev.alpha = eVal;
                dy = textSize * 0.18f * intensity * (1.0f - eVal);
                const float s = std::max(0.1f, 1.0f - 0.03f * intensity * (1.0f - eVal));
                sx = s;
                sy = s;
                ev.blur = blurAmount * 0.65f * (1.0f - eVal);
                break;
            }
            case 4: {
                const float eVal = easeOutQuart(p);
                ev.alpha = std::clamp(p * 1.35f, 0.0f, 1.0f);
                const float s = 1.0f + (0.65f * intensity) * (1.0f - eVal);
                sx = s;
                sy = s;
                ev.blur = blurAmount * 1.5f * std::pow(1.0f - eVal, 1.25f);
                break;
            }
            case 5: {
                const float eVal = easeOutCubic(p);
                ev.alpha = std::clamp(p * 1.4f, 0.0f, 1.0f);
                ev.blur = blurAmount * 0.8f * std::pow(1.0f - eVal, 1.3f);
                break;
            }
            case 6: {
                const float eVal = easeOutBack(p);
                ev.alpha = std::clamp(p * 1.8f, 0.0f, 1.0f);
                ev.revealScale = std::max(0.05f, 1.0f + (-0.35f + 0.35f * eVal) * std::min(intensity, 1.5f));
                ev.glowBoost = (0.75f * intensity) * std::max(0.0f, std::sin(kPi * std::clamp(p * 1.15f, 0.0f, 1.0f)));
                break;
            }
            case 7: {
                const float eVal = easeOutCubic(p);
                ev.alpha = std::clamp(p * 1.6f, 0.0f, 1.0f);
                ev.revealScale = std::max(0.05f, 1.0f - 0.18f * std::min(intensity, 1.5f) * (1.0f - eVal));
                ev.revealDy = textSize * 0.25f * intensity * (1.0f - eVal);
                break;
            }
            case 8: {
                const float waveArg = elapsedSec * speed * 3.0f - static_cast<float>(rank[static_cast<size_t>(u)]) * (0.45f + 0.7f * stagger);
                const float gate = phase == 3 ? 1.0f : easeInOutCubic(p);
                ev.alpha = phase == 3 ? 1.0f : std::clamp(p * 1.8f, 0.0f, 1.0f);
                dy = std::sin(waveArg) * (textSize * 0.18f * intensity) * gate;
                dx = std::cos(waveArg * 0.5f) * (textSize * 0.04f * intensity) * gate;
                rotDeg = std::cos(waveArg) * (3.5f * intensity) * gate;
                break;
            }
            case 9: {
                const float eVal = easeOutBack(p);
                ev.alpha = std::clamp(p * 3.0f, 0.0f, 1.0f);
                const float s = std::max(0.05f, 1.0f + (-0.45f + 0.45f * eVal) * std::min(intensity, 1.5f));
                sx = s;
                sy = s;
                const float flashPeak = std::sin(kPi * std::clamp(p * 1.15f, 0.0f, 1.0f)) * (1.0f - 0.45f * p);
                ev.glowBoost = (0.95f * intensity) * std::max(0.0f, flashPeak);
                break;
            }
            case 10: {
                const float eVal = easeOutQuart(p);
                const float dirSign = order == 1 ? 1.0f : -1.0f;
                dx = dirSign * textSize * 2.4f * intensity * (1.0f - eVal);
                ev.alpha = std::clamp(p * 2.5f, 0.0f, 1.0f);
                ev.blurX = (blurAmount * 1.8f + 6.0f * intensity) * std::pow(1.0f - eVal, 1.15f);
                break;
            }
            case 11: {
                const float eVal = easeOutCubic(p);
                ev.alpha = std::clamp(p * 1.8f, 0.0f, 1.0f);
                const float angleDeg = 82.0f * std::min(intensity, 1.4f) * (1.0f - eVal);
                const float rad = angleDeg * (kPi / 180.0f);
                const float cosA = std::cos(rad);
                const float sinA = std::sin(rad);
                const float flipDy = textSize * 0.35f * intensity * (1.0f - eVal);
                const float dist = std::max(360.0f, textSize * 7.0f);
                SkMatrix persp = SkMatrix::MakeAll(1.0f, 0.0f, 0.0f, 0.0f, cosA, 0.0f, 0.0f, sinA / dist, 1.0f);
                persp.postTranslate(c.fX, c.fY + flipDy);
                ev.matrix = SkMatrix::Translate(-c.fX, -c.fY);
                ev.matrix.postConcat(persp);
                break;
            }
            case 12: {
                const float eVal = easeOutBounce(p);
                dy = -textSize * 0.95f * intensity * (1.0f - eVal);
                ev.alpha = std::clamp(p * 4.0f, 0.0f, 1.0f);
                sx = 1.0f + 0.08f * intensity * std::sin(kPi * p) * (1.0f - p);
                sy = 1.0f - 0.06f * intensity * std::sin(kPi * p) * (1.0f - p);
                break;
            }
            case 13: {
                if (phase == 3) {
                    const int64_t tick = static_cast<int64_t>(std::floor(elapsedSec * 24.0f * speed));
                    const float h = ExplodeHash01(seed, u, static_cast<uint64_t>(tick) * 0x9e3779b97f4a7c15ULL ^ 71ULL);
                    const bool on = h > 0.16f;
                    ev.alpha = on ? 1.0f : 0.25f;
                    ev.glowBoost = on ? (0.65f * intensity) : 0.0f;
                } else if (p <= 0.01f) {
                    ev.alpha = 0.0f;
                } else if (p < 0.88f) {
                    const int64_t tick = static_cast<int64_t>(std::floor(elapsedSec * 28.0f * speed));
                    const float h = ExplodeHash01(seed, u, static_cast<uint64_t>(tick) * 0x9e3779b97f4a7c15ULL ^ 73ULL);
                    const bool on = h < (0.30f + 0.65f * p);
                    ev.alpha = on ? (0.45f + 0.55f * p) : 0.08f;
                    ev.glowBoost = on ? (1.10f * intensity) : 0.0f;
                } else {
                    ev.alpha = 1.0f;
                    ev.glowBoost = 0.25f * intensity * (1.0f - (p - 0.88f) / 0.12f);
                }
                break;
            }
            case 14: {
                float kProg = 0.0f;
                if (phase == 3) {
                    const float period = std::max(inDur * std::max(1, count) * 0.45f, 0.5f);
                    kProg = std::fmod(elapsedSec * speed / period, 1.0f);
                } else if (layerDurSec > 1e-4f) {
                    kProg = std::clamp(elapsedSec / layerDurSec, 0.0f, 1.0f);
                }
                const float cursor = kProg * static_cast<float>(std::max(0, count - 1));
                const float d = static_cast<float>(rank[static_cast<size_t>(u)]) - cursor;
                const float h = count <= 1 ? 1.0f : std::exp(-3.2f * d * d);
                ev.karaoke = h;
                ev.alpha = 0.58f + 0.42f * h;
                const float s = 1.0f + (0.14f * intensity) * h;
                sx = s;
                sy = s;
                ev.glowBoost = (0.85f * intensity) * h;
                break;
            }
            case 15: {
                ev.alpha = p >= 0.05f ? 1.0f : 0.0f;
                break;
            }
            default:
                break;
        }

        if (preset != 11 && preset != 6 && preset != 7) {
            SkMatrix m = SkMatrix::Translate(-c.fX, -c.fY);
            m.postScale(sx, sy);
            m.postRotate(rotDeg);
            m.postTranslate(c.fX + dx, c.fY + dy);
            ev.matrix = m;
        }
    }

    for (size_t i = 0; i < glyphs->size(); ++i) {
        const int u = unit[i];
        if (u < 0) continue;
        Glyph& g = (*glyphs)[i];
        const UnitEval& ev = evals[static_cast<size_t>(u)];

        if (preset == 6 || preset == 7) {
            const size_t ln = static_cast<size_t>(std::clamp(g.line, 0, maxLine));
            const float minX = lineHasX[ln] ? lineMinX[ln] : g.at.fX;
            const float maxX = lineHasX[ln] ? lineMaxX[ln] : (g.at.fX + g.advance);
            const float lineCenterX = 0.5f * (minX + maxX);
            const float span = std::max(textSize * 3.0f, maxX - minX);
            const bool hasBounds = g.bounds.isFinite() && !g.bounds.isEmpty();
            const float xMid = hasBounds ? g.bounds.centerX() : (g.at.fX + g.advance * 0.5f);
            const float yMid = hasBounds ? g.bounds.centerY() : (g.at.fY - textSize * 0.35f);
            const float xNorm = std::clamp(2.0f * (xMid - lineCenterX) / span, -1.0f, 1.0f);
            float yCurve = 0.0f;
            float dyDx = 0.0f;
            if (preset == 6) {
                const float amp = textSize * 0.34f * intensity;
                const float phi = elapsedSec * speed * 2.5f;
                yCurve = amp * std::sin(kPi * xNorm - phi);
                dyDx = amp * kPi * (2.0f / span) * std::cos(kPi * xNorm - phi);
            } else {
                const float amp = textSize * 0.42f * intensity;
                yCurve = -amp * (1.0f - xNorm * xNorm);
                dyDx = amp * 2.0f * xNorm * (2.0f / span);
            }
            const float curveRot = std::clamp(std::atan2(dyDx, 1.0f) * (180.0f / kPi), -45.0f, 45.0f);
            SkMatrix m = SkMatrix::Translate(-xMid, -yMid);
            m.postScale(ev.revealScale, ev.revealScale);
            m.postRotate(curveRot);
            m.postTranslate(xMid, yMid + yCurve + ev.revealDy);
            g.matrix.postConcat(m);
        } else {
            g.matrix.postConcat(ev.matrix);
        }

        g.alpha *= ev.alpha;
        if (ev.blur >= 0.15f) g.blur = std::max(g.blur, ev.blur);
        if (ev.blurX >= 0.15f) g.blurX = std::max(g.blurX, ev.blurX);
        if (ev.blurY >= 0.15f) g.blurY = std::max(g.blurY, ev.blurY);
        const float totalGlow = glowAmount + ev.glowBoost;
        if (totalGlow > 0.001f) g.glowAmount = std::max(g.glowAmount, totalGlow);

        const int wIdx = (g.offset >= 0 && g.offset < static_cast<int>(seg.word.size())) ? seg.word[static_cast<size_t>(g.offset)] : -1;
        bool isAccented = false;
        if (wIdx >= 0) {
            if (accentMode == 1) isAccented = (wIdx == seg.words - 1);
            else if (accentMode == 2) isAccented = (wIdx == 0);
            else if (accentMode == 3) isAccented = ((wIdx % 2) == 1);
            else if (accentMode == 4) isAccented = (wIdx == accentWordIdx - 1);
        }

        if (preset == 14) {
            const float tw = std::max(isAccented ? 1.0f : 0.0f, ev.karaoke);
            if (tw > 1e-4f) {
                g.tint = Blend(g.tint, {accentColor.fR, accentColor.fG, accentColor.fB, accentColor.fA * tw});
                g.glowColor = LerpColor4f(glowColor, accentColor, tw);
            } else {
                g.glowColor = glowColor;
            }
        } else if (isAccented) {
            g.tint = Blend(g.tint, accentColor);
            g.glowColor = accentColor;
        } else {
            g.glowColor = glowColor;
        }

        if (preset == 2 && g.line >= 0 && g.line <= maxLine) {
            const SkRect& lb = lineBoxes[static_cast<size_t>(g.line)];
            if (lb.isFinite() && !lb.isEmpty()) {
                g.clipRect = SkRect::MakeLTRB(lb.left() - maskPad, lb.top() - maskPad, lb.right() + maskPad, lb.bottom() + 1.0f);
            }
        }
    }
}

SkMatrix ProSliceMatrix(const SkM44& world, const SkMatrix& preMatrix, SkPoint blockCenter, float invDist, float sliceZ, const SkRect& localBox, bool* behindCamera) {
    const float u0 = world.rc(0, 0);
    const float u1 = world.rc(0, 1);
    const float tx = world.rc(0, 3) + world.rc(0, 2) * sliceZ - blockCenter.fX;
    const float v0 = world.rc(1, 0);
    const float v1 = world.rc(1, 1);
    const float ty = world.rc(1, 3) + world.rc(1, 2) * sliceZ - blockCenter.fY;
    const float w0 = world.rc(2, 0);
    const float w1 = world.rc(2, 1);
    const float tz = world.rc(2, 3) + world.rc(2, 2) * sliceZ;

    const float pw0 = w0 * invDist;
    const float pw1 = w1 * invDist;
    const float pw2 = 1.0f + tz * invDist;
    if (pw2 <= 0.04f) {
        if (behindCamera) *behindCamera = true;
        return SkMatrix::I();
    }
    if (localBox.isFinite() && !localBox.isEmpty() && invDist > 1e-6f) {
        const SkRect mapped = preMatrix.isIdentity() ? localBox : preMatrix.mapRect(localBox);
        const float xs[2] = {mapped.left(), mapped.right()};
        const float ys[2] = {mapped.top(), mapped.bottom()};
        for (float cx : xs) {
            for (float cy : ys) {
                if (pw0 * cx + pw1 * cy + pw2 <= 0.03f) {
                    if (behindCamera) *behindCamera = true;
                    return SkMatrix::I();
                }
            }
        }
    }
    SkMatrix m = SkMatrix::MakeAll(u0, u1, tx, v0, v1, ty, pw0, pw1, pw2);
    m.postTranslate(blockCenter.fX, blockCenter.fY);
    if (!preMatrix.isIdentity()) m.preConcat(preMatrix);
    if (!m.isFinite()) {
        if (behindCamera) *behindCamera = true;
        return SkMatrix::I();
    }
    if (behindCamera) *behindCamera = false;
    return m;
}

std::vector<int> WordBreaks(const std::string& text);

std::string TrimProSegment(std::string_view sv) {
    size_t a = 0;
    size_t b = sv.size();
    while (a < b && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) ++a;
    while (b > a && (sv[b - 1] == ' ' || sv[b - 1] == '\t' || sv[b - 1] == '\r' || sv[b - 1] == '\n')) --b;
    return std::string(sv.substr(a, b - a));
}

std::vector<std::string> SplitProMorphSegments(const std::string& shown) {
    std::vector<std::string> out;
    if (shown.empty()) return out;
    const bool hasPipe = shown.find('|') != std::string::npos;
    if (hasPipe) {
        size_t pos = 0;
        while (pos <= shown.size()) {
            const size_t next = shown.find('|', pos);
            const size_t end = next == std::string::npos ? shown.size() : next;
            std::string seg = TrimProSegment(std::string_view(shown).substr(pos, end - pos));
            if (!seg.empty()) out.push_back(std::move(seg));
            if (next == std::string::npos) break;
            pos = next + 1;
        }
        return out;
    }
    if (shown.find('\n') != std::string::npos) {
        size_t pos = 0;
        while (pos <= shown.size()) {
            const size_t next = shown.find('\n', pos);
            const size_t end = next == std::string::npos ? shown.size() : next;
            std::string seg = TrimProSegment(std::string_view(shown).substr(pos, end - pos));
            if (!seg.empty()) out.push_back(std::move(seg));
            if (next == std::string::npos) break;
            pos = next + 1;
        }
    }
    return out;
}

std::vector<Glyph> BuildProSegmentGlyphs(TextLayout& text, const std::string& segStr) {
    if (text.lines.empty() || segStr.empty()) return {};
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= segStr.size()) {
        const size_t next = segStr.find('\n', pos);
        const size_t end = next == std::string::npos ? segStr.size() : next;
        std::string sub = segStr.substr(pos, end - pos);
        if (!sub.empty() && sub.back() == '\r') sub.pop_back();
        lines.push_back(std::move(sub));
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    if (lines.empty()) return {};

    struct LineMeasure {
        Paragraph* p = nullptr;
        int baseIdx = 0;
        float baseline = 0.0f;
    };
    std::vector<LineMeasure> laid(lines.size());
    float v = 0.0f;
    for (size_t i = 0; i < lines.size(); ++i) {
        const int baseIdx = std::min(static_cast<int>(i), static_cast<int>(text.lines.size()) - 1);
        Paragraph* p = Laid(text, baseIdx, lines[i], false);
        LineMetrics lm{};
        const bool hasLm = p->getLineMetricsAt(0, &lm);
        const float above = hasLm && lm.fAscent > 0.0 ? -static_cast<float>(lm.fAscent) : -text.size * 0.85f;
        const float below = hasLm && lm.fDescent > 0.0 ? static_cast<float>(lm.fDescent) : text.size * 0.22f;
        const float h = std::max(1.0f, below - above);
        laid[i] = {p, baseIdx, v - above};
        v += h + (i + 1 < lines.size() ? h * (text.lineSpacing - 1.0f) : 0.0f);
    }
    const float totalH = std::max(1.0f, v);
    std::vector<Piece> pieces;
    pieces.reserve(lines.size());
    int baseOffset = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        Paragraph* p = laid[i].p;
        const TextLine& refLine = text.lines[static_cast<size_t>(laid[i].baseIdx)];
        pieces.push_back({p, LineX(text, refLine, *p), laid[i].baseline - totalH * 0.5f - Baseline(text, *p), baseOffset, static_cast<int>(i)});
        baseOffset += static_cast<int>(lines[i].size()) + 1;
    }
    return Collect(pieces);
}

void ApplyText3DPro(const Layer& l, const LayerEffect& e, float t, float seconds, const std::string& shown,
                    const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    if (!glyphs || glyphs->empty()) return;

    const float persp = std::clamp(e.value("perspective", t, 0.65f), 0.0f, 1.0f);
    const float rotXDeg = std::clamp(e.value("rotateX", t, 6.0f), -180.0f, 180.0f);
    const float rotYDeg = std::clamp(e.value("rotateY", t, -12.0f), -180.0f, 180.0f);
    const float rotZDeg = std::clamp(e.value("rotateZ", t, 0.0f), -360.0f, 360.0f);

    const int motion = Choice(e, "motion", t, 0, 8);
    const int motionScope = Choice(e, "motionScope", t, 0, 1);
    const float letterStagger = std::clamp(e.value("letterStagger", t, 0.55f), 0.0f, 1.0f);
    const float motionSpeed = std::clamp(e.value("motionSpeed", t, 1.0f), 0.2f, 4.0f);
    const float multiScatter = std::clamp(e.value("multiObjectScatter", t, 0.0f), 0.0f, 1.0f);
    const float letterSpread = std::clamp(e.value("letterSpread", t, 0.0f), -0.5f, 2.0f);

    const int targetLetter = std::clamp(static_cast<int>(std::lround(e.value("targetLetter", t, 0.0f))), 0, 20);
    const float moveX = std::clamp(e.value("letterMoveX", t, 0.0f), -1200.0f, 1200.0f);
    const float moveY = std::clamp(e.value("letterMoveY", t, 0.0f), -1200.0f, 1200.0f);
    const float moveZ = std::clamp(e.value("letterMoveZ", t, 0.0f), -800.0f, 800.0f);
    const float letterTilt = std::clamp(e.value("letterTilt", t, 0.0f), -360.0f, 360.0f);

    const int deformMode = Choice(e, "deformMode", t, 0, 4);
    const float deformAmount = std::clamp(e.value("deformAmount", t, 0.0f), -100.0f, 100.0f);

    const int morphMode = Choice(e, "morphMode", t, 0, 4);
    const bool morphAuto = e.value("morphAuto", t, 1.0f) >= 0.5f;
    const float morphProgress = std::clamp(e.value("morphProgress", t, 0.0f), 0.0f, 1.0f);

    struct ProSegmentWork {
        std::vector<Glyph> list;
        std::vector<int> unit;
        int letterCount = 0;
        int role = 0;
        float morphM = 0.0f;
        uint64_t seedSalt = 0ULL;
    };

    std::vector<ProSegmentWork> works;
    const std::vector<std::string> morphSegments = (morphMode != 0 && l.text && !l.text->lines.empty())
        ? SplitProMorphSegments(shown)
        : std::vector<std::string>{};

    if (morphMode != 0 && morphSegments.size() >= 2) {
        const int nSeg = static_cast<int>(morphSegments.size());
        int segA = 0;
        int segB = 0;
        float morphM = 0.0f;
        if (morphAuto) {
            constexpr float kHoldRatio = 0.55f;
            constexpr float kTransRatio = 0.45f;
            const float totalLen = static_cast<float>(nSeg) * kHoldRatio + static_cast<float>(nSeg - 1) * kTransRatio;
            float uTime = std::clamp(t, 0.0f, 1.0f) * totalLen;
            for (int k = 0; k < nSeg; ++k) {
                if (uTime <= kHoldRatio || k == nSeg - 1) {
                    segA = k;
                    segB = k;
                    morphM = 0.0f;
                    break;
                }
                uTime -= kHoldRatio;
                if (uTime <= kTransRatio) {
                    segA = k;
                    segB = k + 1;
                    morphM = std::clamp(uTime / kTransRatio, 0.0f, 1.0f);
                    break;
                }
                uTime -= kTransRatio;
            }
        } else {
            const float scaled = morphProgress * static_cast<float>(nSeg - 1);
            segA = std::min(nSeg - 1, static_cast<int>(std::floor(scaled)));
            segB = std::min(nSeg - 1, segA + 1);
            morphM = std::clamp(scaled - static_cast<float>(segA), 0.0f, 1.0f);
        }

        auto addWork = [&](int idx, int role, float mVal) {
            const std::string& textStr = morphSegments[static_cast<size_t>(idx)];
            std::vector<Glyph> segGlyphs = BuildProSegmentGlyphs(*l.text, textStr);
            if (segGlyphs.empty()) return;
            const textanim::Segments localSeg = textanim::Split(textStr, WordBreaks(textStr));
            ProSegmentWork w;
            w.unit = Units(segGlyphs, localSeg, 0, true, &w.letterCount);
            w.list = std::move(segGlyphs);
            w.role = role;
            w.morphM = mVal;
            w.seedSalt = static_cast<uint64_t>(idx + 1) * 0x9E3779B97F4A7C15ULL;
            works.push_back(std::move(w));
        };

        if (segA == segB || morphM <= 1e-4f) {
            addWork(segA, 0, 0.0f);
        } else if (morphM >= 1.0f - 1e-4f) {
            addWork(segB, 0, 0.0f);
        } else {
            addWork(segA, 1, morphM);
            addWork(segB, 2, morphM);
        }
    }

    if (works.empty()) {
        ProSegmentWork w;
        w.unit = Units(*glyphs, seg, 0, true, &w.letterCount);
        w.list = std::move(*glyphs);
        works.push_back(std::move(w));
    }

    const float textSize = l.text ? std::max(1.0f, l.text->size) : 54.0f;
    const float layerDurSec = std::max(0.0f, static_cast<float>(l.endTime - l.startTime) * 0.001f);
    const float elapsedSec = std::clamp(seconds, 0.0f, layerDurSec > 0.0f ? layerDurSec : 0.0f);
    const uint64_t baseSeed = textanim::Mix(static_cast<uint64_t>(l.id) ^ 0x3344545052ULL);

    constexpr float kDegToRad = 0.017453292519943295f;
    constexpr float kPi = 3.14159265359f;

    auto easeOutCubic = [](float p) {
        const float u = 1.0f - p;
        return 1.0f - u * u * u;
    };
    auto easeInCubic = [](float p) {
        return p * p * p;
    };
    auto easeOutQuart = [](float p) {
        const float u = 1.0f - p;
        const float u2 = u * u;
        return 1.0f - u2 * u2;
    };
    auto easeOutBack = [](float p) {
        constexpr float c1 = 1.70158f;
        constexpr float c3 = c1 + 1.0f;
        const float u = p - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    };
    auto smooth01 = [](float p) {
        const float c = std::clamp(p, 0.0f, 1.0f);
        return c * c * (3.0f - 2.0f * c);
    };

    std::vector<Glyph> result;
    for (ProSegmentWork& w : works) {
        if (w.list.empty()) continue;

        SkRect totalBox = SkRect::MakeEmpty();
        float capHeight = 0.0f;
        for (const Glyph& g : w.list) {
            SkRect b = g.bounds;
            if (b.isFinite() && !b.isEmpty()) {
                if (!g.matrix.isIdentity()) b = g.matrix.mapRect(b);
                totalBox.join(b);
                capHeight = std::max(capHeight, b.height());
            }
        }
        if (totalBox.isEmpty() || !totalBox.isFinite()) {
            totalBox = SkRect::MakeXYWH(-textSize, -textSize * 0.5f, textSize * 2.0f, textSize);
        }
        if (capHeight < 1.0f) capHeight = std::max(1.0f, textSize * 0.72f);
        const SkPoint blockCenter = totalBox.center();
        const float blockWidth = std::max(capHeight, totalBox.width());
        const float perspLerp = 2.4f + (0.65f - 2.4f) * persp;
        const float focalLen = std::max(40.0f, std::max(blockWidth * 0.95f, capHeight * 3.2f) * perspLerp);
        const float invDist = persp > 1e-3f ? ((persp < 0.05f ? (persp / 0.05f) : 1.0f) / focalLen) : 0.0f;
        const float halfSpanX = std::max(textSize * 0.8f, totalBox.width() * 0.5f);

        std::vector<SkRect> unitBox(static_cast<size_t>(std::max(1, w.letterCount)), SkRect::MakeEmpty());
        for (size_t i = 0; i < w.list.size(); ++i) {
            const int u = w.unit[i];
            if (u < 0 || u >= w.letterCount) continue;
            const Glyph& g = w.list[i];
            if (g.bounds.isFinite() && !g.bounds.isEmpty()) {
                const SkRect b = g.matrix.isIdentity() ? g.bounds : g.matrix.mapRect(g.bounds);
                if (b.isFinite() && !b.isEmpty()) unitBox[static_cast<size_t>(u)].join(b);
            }
        }

        const uint64_t segSeed = textanim::Mix(baseSeed ^ w.seedSalt);

        auto evalMotion = [&](int u, float* lxOut, float* lyOut, float* lzOut,
                              float* rxOut, float* ryOut, float* rzOut,
                              float* sOut, float* aOut, float* byOut) {
            float lx = 0.0f, ly = 0.0f, lz = 0.0f;
            float lrx = 0.0f, lry = 0.0f, lrz = 0.0f;
            float ls = 1.0f, alpha = 1.0f, blurY = 0.0f;

            const bool perLetter = (motionScope == 0) && (w.letterCount > 1);
            const float frac = perLetter ? static_cast<float>(u) / static_cast<float>(w.letterCount - 1) : 0.0f;
            const float phase = perLetter ? static_cast<float>(u) * (0.35f + 0.65f * letterStagger) : 0.0f;
            const float stag = perLetter ? letterStagger : 0.0f;

            switch (motion) {
                case 1: {
                    const float wv = elapsedSec * motionSpeed * 2.4f - phase;
                    lry += std::sin(wv) * 18.0f;
                    lrx += std::cos(wv * 0.5f) * 8.0f;
                    lrz += std::sin(wv) * 3.5f;
                    ly += std::cos(wv) * textSize * 0.06f;
                    break;
                }
                case 2: {
                    const float p = std::clamp((elapsedSec * motionSpeed - frac * stag * 0.45f) / 0.55f, 0.0f, 1.0f);
                    const float eCub = easeOutCubic(p);
                    ls *= std::max(0.05f, 0.25f + 0.75f * easeOutBack(p));
                    lz -= (1.0f - eCub) * 180.0f;
                    lrx += (1.0f - eCub) * 28.0f;
                    lry += (1.0f - eCub) * ((u % 2 == 0) ? -22.0f : 22.0f);
                    alpha *= std::clamp(p * 4.0f, 0.0f, 1.0f);
                    break;
                }
                case 3: {
                    const float wv = elapsedSec * motionSpeed * 1.8f - phase;
                    ly += std::sin(wv) * textSize * 0.14f;
                    lx += std::cos(wv * 0.7f) * textSize * 0.06f;
                    lz += std::sin(wv * 0.85f + 0.8f) * 28.0f;
                    lrx += std::cos(wv * 0.8f) * 9.0f;
                    lry += std::sin(wv * 0.65f) * 12.0f;
                    lrz += std::sin(wv * 0.5f) * 4.0f;
                    break;
                }
                case 4: {
                    const float p = std::clamp((elapsedSec * motionSpeed - frac * stag * 0.55f) / 0.65f, 0.0f, 1.0f);
                    const float eVal = easeOutCubic(p);
                    lrx += (1.0f - eVal) * 90.0f;
                    lry += (1.0f - eVal) * 35.0f;
                    ly += (1.0f - eVal) * textSize * 0.25f;
                    alpha *= std::clamp(p * 2.8f, 0.0f, 1.0f);
                    break;
                }
                case 5: {
                    const float p = std::clamp((elapsedSec * motionSpeed - frac * stag * 0.60f) / 0.65f, 0.0f, 1.0f);
                    const float eBack = easeOutBack(p);
                    const float eSmooth = easeOutCubic(p);
                    ly += (1.0f - eBack) * textSize * 0.75f;
                    lz -= std::sin(kPi * std::clamp(p, 0.0f, 1.0f)) * 75.0f;
                    lrx += (1.0f - eSmooth) * -32.0f;
                    ls *= std::max(0.05f, 0.65f + 0.35f * eSmooth);
                    alpha *= std::clamp(p * 3.5f, 0.0f, 1.0f);
                    break;
                }
                case 6: {
                    const float p = std::clamp((elapsedSec * motionSpeed - frac * stag * 0.55f) / 0.75f, 0.0f, 1.0f);
                    const float eVal = easeOutQuart(p);
                    const float h0 = ExplodeHash01(segSeed, u, 11ULL);
                    const float h1 = ExplodeHash01(segSeed, u, 23ULL);
                    const float h2 = ExplodeHash01(segSeed, u, 37ULL);
                    const float h3 = ExplodeHash01(segSeed, u, 53ULL);
                    const float h4 = ExplodeHash01(segSeed, u, 71ULL);
                    const float h5 = ExplodeHash01(segSeed, u, 97ULL);
                    lx += (h0 - 0.5f) * textSize * 3.2f * (1.0f - eVal);
                    ly += (h1 - 0.5f) * textSize * 2.4f * (1.0f - eVal);
                    lz -= (140.0f + h2 * 220.0f) * (1.0f - eVal);
                    lrx += (h3 - 0.5f) * 140.0f * (1.0f - eVal);
                    lry += (h4 - 0.5f) * 160.0f * (1.0f - eVal);
                    lrz += (h5 - 0.5f) * 110.0f * (1.0f - eVal);
                    alpha *= std::clamp(p * 2.6f, 0.0f, 1.0f);
                    break;
                }
                case 7: {
                    constexpr float kEntryDur = 0.28f;
                    const float localSec = elapsedSec * motionSpeed;
                    const float delay = frac * stag * 0.12f;
                    const float tIn = std::max(0.0f, localSec - delay);
                    if (tIn < kEntryDur) {
                        const float p = std::clamp(tIn / kEntryDur, 0.0f, 1.0f);
                        const float eWhip = easeOutQuart(p);
                        const float overshoot = std::sin(p * kPi) * (1.0f - p) * 0.35f;
                        ly += (1.0f - eWhip) * capHeight * 2.8f - overshoot * capHeight * 0.18f;
                        lrx += (1.0f - eWhip) * -38.0f + overshoot * 14.0f;
                        ls *= (0.86f + 0.14f * eWhip);
                        alpha *= std::clamp(p * 5.0f, 0.0f, 1.0f);
                        const float vel = std::pow(1.0f - p, 1.35f);
                        blurY = std::max(blurY, vel * std::max(10.0f, capHeight * 0.48f));
                    }
                    const float entryRealSec = kEntryDur / std::max(0.2f, motionSpeed);
                    const float clipFrac = layerDurSec > entryRealSec + 0.05f
                        ? std::clamp((elapsedSec - entryRealSec) / (layerDurSec - entryRealSec), 0.0f, 1.0f)
                        : std::clamp(t, 0.0f, 1.0f);
                    ls *= (1.0f + 0.07f * clipFrac);
                    lry += std::sin(clipFrac * kPi * 0.85f) * 6.5f;
                    lz -= 14.0f * clipFrac;
                    break;
                }
                case 8: {
                    constexpr float kBeatDur = 0.24f;
                    const float localSec = elapsedSec * motionSpeed;
                    const float delay = frac * stag * 0.14f;
                    const float tIn = std::max(0.0f, localSec - delay);
                    const float p = std::clamp(tIn / kBeatDur, 0.0f, 1.0f);
                    const float eCub = easeOutCubic(p);
                    const float snapRing = std::sin(p * kPi) * (1.0f - p);
                    const float entryScale = 1.18f - 0.18f * eCub - 0.025f * snapRing;
                    lrx += (1.0f - eCub) * 14.0f - snapRing * 5.0f;
                    lry += (1.0f - eCub) * ((u % 2 == 0) ? -8.0f : 8.0f);
                    lrz += (1.0f - eCub) * -2.5f;
                    alpha *= std::clamp(p * 6.0f, 0.0f, 1.0f);
                    const float driftFrac = layerDurSec > 0.01f ? std::clamp(elapsedSec / layerDurSec, 0.0f, 1.0f) : std::clamp(t, 0.0f, 1.0f);
                    ls *= entryScale * (1.0f + 0.07f * driftFrac);
                    lry += driftFrac * 7.0f;
                    lz -= driftFrac * 18.0f;
                    break;
                }
                default:
                    break;
            }
            *lxOut = lx;
            *lyOut = ly;
            *lzOut = lz;
            *rxOut = lrx;
            *ryOut = lry;
            *rzOut = lrz;
            *sOut = ls;
            *aOut = alpha;
            *byOut = blurY;
        };

        float wholeLx = 0.0f, wholeLy = 0.0f, wholeLz = 0.0f;
        float wholeRx = 0.0f, wholeRy = 0.0f, wholeRz = 0.0f;
        float wholeScale = 1.0f, wholeAlpha = 1.0f, wholeBlurY = 0.0f;
        if (motion > 0 && motionScope == 1) {
            evalMotion(0, &wholeLx, &wholeLy, &wholeLz, &wholeRx, &wholeRy, &wholeRz, &wholeScale, &wholeAlpha, &wholeBlurY);
        }

        const SkM44 globalRot =
            SkM44::Translate(blockCenter.fX + wholeLx, blockCenter.fY + wholeLy, wholeLz) *
            SkM44::Rotate({0.0f, 0.0f, 1.0f}, (rotZDeg + wholeRz) * kDegToRad) *
            SkM44::Rotate({0.0f, 1.0f, 0.0f}, (rotYDeg + wholeRy) * kDegToRad) *
            SkM44::Rotate({1.0f, 0.0f, 0.0f}, (rotXDeg + wholeRx) * kDegToRad) *
            SkM44::Scale(wholeScale, wholeScale, wholeScale);

        for (size_t i = 0; i < w.list.size(); ++i) {
            Glyph& g = w.list[i];
            const int u = w.unit[i];
            const int letterIdx = u >= 0 ? (u + 1) : 0;

            SkPoint gCenter = g.at;
            if (u >= 0 && u < w.letterCount && !unitBox[static_cast<size_t>(u)].isEmpty()) {
                gCenter = unitBox[static_cast<size_t>(u)].center();
            } else if (g.bounds.isFinite() && !g.bounds.isEmpty()) {
                gCenter = g.bounds.center();
            }

            float lx = 0.0f, ly = 0.0f, lz = 0.0f;
            float lrx = 0.0f, lry = 0.0f, lrz = 0.0f;
            float ls = 1.0f, alpha = wholeAlpha, morphBlur = 0.0f, motionBlurY = wholeBlurY, morphBlurY = 0.0f;
            if (motion > 0 && motionScope == 0 && u >= 0) {
                evalMotion(u, &lx, &ly, &lz, &lrx, &lry, &lrz, &ls, &alpha, &motionBlurY);
            }

            const float uNorm = std::clamp((gCenter.fX - blockCenter.fX) / halfSpanX, -1.25f, 1.25f);
            if (deformMode != 0 && std::fabs(deformAmount) > 1e-4f) {
                const float dFrac = deformAmount * 0.01f;
                switch (deformMode) {
                    case 1: {
                        const float arcAngle = uNorm * dFrac * 1.15f;
                        const float radius = halfSpanX / std::max(0.08f, std::fabs(dFrac) * 1.15f);
                        const float sgn = dFrac >= 0.0f ? 1.0f : -1.0f;
                        ly += sgn * radius * (1.0f - std::cos(arcAngle)) * 0.55f;
                        lz += sgn * radius * (1.0f - std::cos(arcAngle)) * 0.45f;
                        lrz += (arcAngle * (180.0f / kPi)) * 0.65f;
                        lry -= (arcAngle * (180.0f / kPi)) * 0.35f;
                        break;
                    }
                    case 2: {
                        lrx += uNorm * deformAmount * 1.2f;
                        lrz += uNorm * deformAmount * 0.12f;
                        break;
                    }
                    case 3: {
                        ls *= std::max(0.15f, 1.0f + uNorm * deformAmount * 0.006f);
                        break;
                    }
                    case 4: {
                        const int nu = u >= 0 ? u : static_cast<int>(i);
                        const float n0 = ExplodeHash01(segSeed, nu, 0xD01ULL);
                        const float n1 = ExplodeHash01(segSeed, nu, 0xD02ULL);
                        const float n2 = ExplodeHash01(segSeed, nu, 0xD03ULL);
                        const float n3 = ExplodeHash01(segSeed, nu, 0xD04ULL);
                        const float n4 = ExplodeHash01(segSeed, nu, 0xD05ULL);
                        const float n5 = ExplodeHash01(segSeed, nu, 0xD06ULL);
                        lx += (n0 - 0.5f) * textSize * 1.1f * dFrac;
                        ly += (n1 - 0.5f) * textSize * 1.1f * dFrac;
                        lz += (n2 - 0.5f) * 110.0f * dFrac;
                        lrx += (n3 - 0.5f) * 55.0f * dFrac;
                        lry += (n4 - 0.5f) * 65.0f * dFrac;
                        lrz += (n5 - 0.5f) * 45.0f * dFrac;
                        break;
                    }
                    default:
                        break;
                }
            }

            if (multiScatter > 1e-4f) {
                const int su = u >= 0 ? u : static_cast<int>(i);
                const float s0 = ExplodeHash01(segSeed ^ 0xA3D05C47ULL, su, 0x511ULL);
                const float s1 = ExplodeHash01(segSeed ^ 0xA3D05C47ULL, su, 0x512ULL);
                const float s2 = ExplodeHash01(segSeed ^ 0xA3D05C47ULL, su, 0x513ULL);
                const float s3 = ExplodeHash01(segSeed ^ 0xA3D05C47ULL, su, 0x514ULL);
                const float s4 = ExplodeHash01(segSeed ^ 0xA3D05C47ULL, su, 0x515ULL);
                const float s5 = ExplodeHash01(segSeed ^ 0xA3D05C47ULL, su, 0x516ULL);
                lx += (s0 - 0.5f) * textSize * 4.2f * multiScatter;
                ly += (s1 - 0.5f) * textSize * 3.0f * multiScatter;
                lz += (s2 - 0.5f) * 320.0f * multiScatter;
                lrx += (s3 - 0.5f) * 160.0f * multiScatter;
                lry += (s4 - 0.5f) * 180.0f * multiScatter;
                lrz += (s5 - 0.5f) * 130.0f * multiScatter;
            }

            if (std::fabs(letterSpread) > 1e-4f) {
                lx += (gCenter.fX - blockCenter.fX) * letterSpread;
                ly += (gCenter.fY - blockCenter.fY) * letterSpread * 0.35f;
            }

            if (targetLetter > 0 && letterIdx == targetLetter) {
                lx += moveX;
                ly += moveY;
                lz -= moveZ;
                lry += letterTilt;
                lrz += letterTilt * 0.25f;
            }

            if (w.role != 0) {
                const int mu = u >= 0 ? u : static_cast<int>(i);
                const float m = w.morphM;
                if (morphMode == 1) {
                    const float m0 = ExplodeHash01(segSeed, mu, 0x701ULL);
                    const float m1 = ExplodeHash01(segSeed, mu, 0x702ULL);
                    const float m2 = ExplodeHash01(segSeed, mu, 0x703ULL);
                    const float m3 = ExplodeHash01(segSeed, mu, 0x704ULL);
                    const float m4 = ExplodeHash01(segSeed, mu, 0x705ULL);
                    const float m5 = ExplodeHash01(segSeed, mu, 0x706ULL);
                    if (w.role == 1) {
                        const float d = easeInCubic(m);
                        lx += (m0 - 0.5f) * textSize * 3.6f * d;
                        ly += (m1 - 0.5f) * textSize * 2.6f * d;
                        lz += (90.0f + m2 * 220.0f) * d;
                        lrx += (m3 - 0.5f) * 140.0f * d;
                        lry += (m4 - 0.5f) * 160.0f * d;
                        lrz += (m5 - 0.5f) * 110.0f * d;
                        alpha *= 1.0f - smooth01(m / 0.72f);
                    } else {
                        const float d = 1.0f - easeOutQuart(m);
                        lx += (m0 - 0.5f) * textSize * 3.6f * d;
                        ly += (m1 - 0.5f) * textSize * 2.6f * d;
                        lz -= (90.0f + m2 * 220.0f) * d;
                        lrx += (m3 - 0.5f) * 140.0f * d;
                        lry += (m4 - 0.5f) * 160.0f * d;
                        lrz += (m5 - 0.5f) * 110.0f * d;
                        alpha *= smooth01((m - 0.28f) / 0.72f);
                    }
                } else if (morphMode == 2) {
                    const float staggerShift = (uNorm * 0.5f + 0.5f) * 0.16f;
                    const float ml = std::clamp((m - staggerShift) / 0.84f, 0.0f, 1.0f);
                    if (w.role == 1) {
                        const float fp = std::clamp(ml / 0.55f, 0.0f, 1.0f);
                        lry += fp * 90.0f;
                        lrx += fp * 14.0f;
                        lz += fp * 35.0f;
                        alpha *= 1.0f - smooth01((fp - 0.35f) / 0.65f);
                    } else {
                        const float fp = std::clamp((ml - 0.45f) / 0.55f, 0.0f, 1.0f);
                        lry += (1.0f - fp) * -90.0f;
                        lrx += (1.0f - fp) * -14.0f;
                        lz -= (1.0f - fp) * 35.0f;
                        alpha *= smooth01(fp / 0.65f);
                    }
                } else if (morphMode == 3) {
                    if (w.role == 1) {
                        lz += 110.0f * m;
                        ls *= std::max(0.1f, 1.0f - 0.12f * m);
                        morphBlur = std::max(morphBlur, 8.0f * m);
                        alpha *= 1.0f - smooth01(m);
                    } else {
                        lz -= 110.0f * (1.0f - m);
                        ls *= std::max(0.1f, 1.0f + 0.12f * (1.0f - m));
                        morphBlur = std::max(morphBlur, 8.0f * (1.0f - m));
                        alpha *= smooth01(m);
                    }
                } else {
                    const float microStag = (uNorm * 0.5f + 0.5f) * 0.06f;
                    const float ml = std::clamp((m - microStag) / 0.94f, 0.0f, 1.0f);
                    if (w.role == 1) {
                        const float outP = std::clamp(ml / 0.58f, 0.0f, 1.0f);
                        const float eOut = easeInCubic(outP);
                        ly -= eOut * capHeight * 2.6f;
                        lrx += eOut * 28.0f;
                        lz -= eOut * 45.0f;
                        alpha *= 1.0f - smooth01((outP - 0.35f) / 0.65f);
                        morphBlurY = std::max(morphBlurY, std::sin(outP * kPi * 0.85f) * std::max(14.0f, capHeight * 0.65f));
                    } else {
                        const float inP = std::clamp((ml - 0.22f) / 0.78f, 0.0f, 1.0f);
                        const float eIn = easeOutQuart(inP);
                        const float settleBounce = std::sin(inP * kPi * 1.35f) * (1.0f - inP) * 0.22f;
                        ly += (1.0f - eIn) * capHeight * 2.8f - settleBounce * capHeight * 0.22f;
                        lrx += (1.0f - eIn) * -32.0f + settleBounce * 12.0f;
                        ls *= (0.90f + 0.10f * eIn);
                        alpha *= smooth01(inP / 0.35f);
                        const float inVel = (inP > 0.001f && inP < 0.88f) ? std::pow(1.0f - inP / 0.88f, 1.25f) : 0.0f;
                        morphBlurY = std::max(morphBlurY, inVel * std::max(14.0f, capHeight * 0.65f));
                    }
                }
            }

            if (alpha <= 0.002f) continue;

            const SkM44 world =
                globalRot *
                SkM44::Translate(gCenter.fX - blockCenter.fX + lx, gCenter.fY - blockCenter.fY + ly, lz) *
                SkM44::Rotate({0.0f, 0.0f, 1.0f}, lrz * kDegToRad) *
                SkM44::Rotate({0.0f, 1.0f, 0.0f}, lry * kDegToRad) *
                SkM44::Rotate({1.0f, 0.0f, 0.0f}, lrx * kDegToRad) *
                SkM44::Scale(ls, ls, ls) *
                SkM44::Translate(-gCenter.fX, -gCenter.fY, 0.0f);

            bool behind = false;
            const SkMatrix slice0 = ProSliceMatrix(world, g.matrix, blockCenter, invDist, 0.0f, g.bounds, &behind);
            if (behind) continue;

            g.has3dPro = true;
            g.proWorld = world;
            g.proPreMatrix = g.matrix;
            g.proInvDist = invDist;
            g.proCapHeight = capHeight;
            g.proFocalLen = focalLen;
            g.proBlockCenter = blockCenter;
            g.proGlyphCenter = gCenter;
            g.matrix = slice0;
            g.alpha *= alpha;
            if (morphBlur > 0.05f) g.blur = std::max(g.blur, morphBlur);
            if (motionBlurY > 0.05f) g.blurY = std::max(g.blurY, motionBlurY);
            if (morphBlurY > 0.05f) g.blurY = std::max(g.blurY, morphBlurY);

            const SkV4 pCenter = world.map(gCenter.fX, gCenter.fY, 0.0f, 1.0f);
            g.depth = std::isfinite(pCenter.z) ? pCenter.z : 0.0f;
            result.push_back(std::move(g));
        }
    }

    std::stable_sort(result.begin(), result.end(), [](const Glyph& a, const Glyph& b) {
        return a.depth > b.depth;
    });
    *glyphs = std::move(result);
}

void Apply(const Layer& l, float t, float seconds, int fps, const std::string& shown, const textanim::Segments& seg, std::vector<Glyph>* glyphs) {
    const LayerEffect* blips = nullptr;
    for (const LayerEffect& e : l.effects) {
        if (!e.hidden && e.id == "absent.textblips") blips = &e;
    }
    for (const LayerEffect& e : l.effects) {
        if (&e == blips) {
            Type(e, t, seconds, shown, seg, glyphs);
            continue;
        }
        if (!e.hidden && e.id == "absent.textexplosion") {
            ApplyTextExplosion(l, e, t, seconds, seg, glyphs);
            continue;
        }
        if (!e.hidden && e.id == "absent.textpresets") {
            ApplyTextPresets(l, e, t, seconds, seg, glyphs);
            continue;
        }
        if (!e.hidden && e.id == "absent.text3dpro") {
            ApplyText3DPro(l, e, t, seconds, shown, seg, glyphs);
            continue;
        }
        if (!e.hidden && e.id == "nova.effect.aetextevo") {
            ApplyTextEvo(l, e, t, fps, seg, glyphs);
            continue;
        }
        const bool progress = e.id == "absent.textprogress", shake = e.id == "absent.textshake";
        if (e.hidden || (!progress && !shake && e.id != "absent.texttransform") || (progress && e.value("style", t, 0) >= 0.5f)) continue;
        int count = 0, steps = 0;
        const bool alight = !progress && !shake && Choice(e, "version", t, 0, 1) == 1;
        const std::vector<int> unit = Units(*glyphs, seg, Choice(e, "unit", t, 0, 3), alight, &count);
        const int direction = progress ? Choice(e, "direction", t, 0, 3)
                                       : e.value("randomOrder", t, 0) >= 0.5f ? textanim::kRandom : textanim::kFromStart;
        std::vector<int> rank = textanim::Ranks(count, direction, Seed(l, e, t), &steps);
        if (alight && direction == textanim::kRandom) rank = textanim::ShuffledRanks(count, e.value("seed", t, 1));
        std::vector<SkRect> box(count, SkRect::MakeEmpty());
        std::vector<SkPoint> fallback(count);
        for (size_t i = 0; i < glyphs->size(); i++) {
            if (unit[i] < 0) continue;
            box[unit[i]].join((*glyphs)[i].bounds);
            fallback[unit[i]] = (*glyphs)[i].at;
        }
        const float amount = std::clamp(e.value("progress", t, 1), 0.0f, 1.0f), softness = e.value("softness", t, 0);
        const float start = e.value("start", t, 0), end = e.value("end", t, 1), offset = e.value("offset", t, 0);
        const int shape = kCurveShapes[Choice(e, "curve", t, 0, 5)], style = Choice(e, "style", t, 1, 4);
        const uint64_t seed = Seed(l, e, t);
        const float speed = e.value("speed", t, 24), cycles = e.value("cycles", t, 1), spread = e.value("spread", t, 30);
        const float size = e.value("amount", t, 4), turn = e.value("rotation", t, 0), letters = e.value("letters", t, 1), every = e.value("every", t, 0.6f);
        std::vector<Look> looks(count);
        std::vector<SkMatrix> matrices(count);
        for (int u = 0; u < count; u++) {
            if (shake) {
                const float w = textanim::RangeWeight(textanim::kSquare, u, count, start, end) *
                                (textanim::Picked(u, seed, seconds, letters, every) ? 1.0f : 0.0f);
                const textanim::Wiggle g = textanim::Shake(style, u, seed, seconds, speed, cycles, spread, size, style == 4 ? e.value("tilt", t, 15) : turn);
                looks[u].move = {g.x * w, g.y * w};
                looks[u].rotation = g.angle * w;
            } else {
                looks[u] = progress ? Progress(e, t, textanim::Reveal(amount, rank[u], steps, softness) *
                                                         (1 - textanim::Reveal(std::clamp(start, 0.0f, 1.0f), rank[u], steps, softness)))
                                    : Transform(e, t, alight ? AlightWeight(e, t, shape, rank[u], count)
                                                             : textanim::RangeWeight(shape, rank[u], count, start + offset, end + offset));
                if (alight && l.alight && e.value("style", t, 0) >= 0.5f) looks[u].alpha = std::sqrt(std::max(looks[u].alpha, 0.0f));
            }
            const SkPoint c = !progress && Choice(e, "anchorTo", t, 1, 1) == 0 ? SkPoint{0, 0}
                              : box[u].isEmpty() ? fallback[u] : box[u].center();
            matrices[u] = SkMatrix::Translate(-c.fX, -c.fY);
            matrices[u].postScale(looks[u].scale, looks[u].scale * looks[u].verticalStretch);
            matrices[u].postRotate(looks[u].rotation);
            matrices[u].postTranslate(c.fX + looks[u].move.fX, c.fY * looks[u].verticalStretch + looks[u].move.fY);
        }
        for (size_t i = 0; i < glyphs->size(); i++) {
            if (unit[i] < 0) continue;
            Glyph& g = (*glyphs)[i];
            const Look& k = looks[unit[i]];
            g.matrix.postConcat(matrices[unit[i]]);
            g.alpha *= k.alpha;
            g.blur = std::max(g.blur, k.blur);
            if (k.tint.fA > 0) g.tint = Blend(g.tint, k.tint);
        }
    }
    ApplyTextAnimators(l, t, seconds, seg, glyphs);
}

const LayerEffect* PathEffect(const Layer& l) {
    const LayerEffect* found = nullptr;
    for (const LayerEffect& e : l.effects) {
        if (!e.hidden && e.id == "absent.textpath") found = &e;
    }
    return found;
}

SkPoint PointOf(const LayerEffect& e, const char* name, float t, SkPoint fallback) {
    const Property* p = e.prop(name);
    return p ? SkPoint{p->anim.get(0, t, fallback.fX), p->anim.get(1, t, fallback.fY)} : fallback;
}

thread_local int gGuideDepth = 0;

SkPath Guide(const Layer& l, const LayerEffect& e, float t) {
    const int shape = Choice(e, "shape", t, 0, 2);
    if (shape == 2) {
        SkPath below;
        if (gGuideDepth > 3) return below;
        gGuideDepth++;
        const bool found = TextGuideBelow(l, t, &below);
        gGuideDepth--;
        return found ? below : SkPath();
    }
    SkPathBuilder b;
    if (shape == 1) {
        const SkPoint c = PointOf(e, "center", t, {0, 0});
        const float r = std::fabs(e.value("radius", t, 220));
        if (!(r > 0) || !std::isfinite(r) || !c.isFinite()) return {};
        const float w = SK_ScalarRoot2Over2;
        b.moveTo(c.fX, c.fY - r);
        b.conicTo({c.fX + r, c.fY - r}, {c.fX + r, c.fY}, w);
        b.conicTo({c.fX + r, c.fY + r}, {c.fX, c.fY + r}, w);
        b.conicTo({c.fX - r, c.fY + r}, {c.fX - r, c.fY}, w);
        b.conicTo({c.fX - r, c.fY - r}, {c.fX, c.fY - r}, w);
        b.close();
        return b.detach();
    }
    b.moveTo(PointOf(e, "start", t, {-300, 80}));
    b.cubicTo(PointOf(e, "control1", t, {-200, -120}), PointOf(e, "control2", t, {200, -120}), PointOf(e, "end", t, {300, 80}));
    return b.detach();
}

void OnPath(const Layer& l, float t, std::vector<Glyph>* glyphs) {
    const LayerEffect* e = PathEffect(l);
    if (!e || glyphs->empty()) return;
    const SkPath guide = Guide(l, *e, t);
    if (guide.isEmpty() || !guide.isFinite()) return;
    std::vector<sk_sp<SkContourMeasure>> parts;
    float length = 0;
    SkContourMeasureIter contours(guide, false, 4);
    while (sk_sp<SkContourMeasure> contour = contours.next()) {
        if (!(contour->length() > 0)) continue;
        length += contour->length();
        parts.push_back(std::move(contour));
    }
    if (parts.empty() || !std::isfinite(length)) return;
    const bool closed = parts.size() == 1 && parts[0]->isClosed();
    const bool reverse = e->value("reverse", t, 0) >= 0.5f, turn = e->value("rotate", t, 1) >= 0.5f;
    warp::Start top;
    if (closed) {
        constexpr int kSamples = 256;
        std::vector<float> xs(kSamples), ys(kSamples);
        for (int i = 0; i < kSamples; i++) {
            SkPoint p = {0, 0};
            parts[0]->getPosTan(length * i / kSamples, &p, nullptr);
            xs[i] = p.fX;
            ys[i] = p.fY;
        }
        top = warp::TopStart(xs, ys, length);
    }
    const bool backward = closed ? top.flip != reverse : reverse;
    auto place = [&](float d, SkPoint* at, SkVector* tangent) {
        for (size_t i = 0; i < parts.size(); i++) {
            const float part = parts[i]->length();
            if (d <= part || i + 1 == parts.size()) return parts[i]->getPosTan(std::min(d, part), at, tangent);
            d -= part;
        }
        return false;
    };
    const int align = Choice(*e, "align", t, 1, 2);
    const float position = e->value("position", t, 0.5f) * length, shift = e->value("baseline", t, 0);
    struct Extent {
        float left = INFINITY, right = -INFINITY, base = 0;
        bool seen = false;
    };
    std::map<int, Extent> lines;
    std::map<std::pair<int, int>, Extent> clusters;
    for (const Glyph& g : *glyphs) {
        Extent& line = lines[g.line];
        if (!line.seen) line.base = g.at.fY;
        line.seen = true;
        line.left = std::min(line.left, g.at.fX);
        line.right = std::max(line.right, g.at.fX + g.advance);
        Extent& cluster = clusters[{g.line, g.offset}];
        cluster.left = std::min(cluster.left, g.at.fX);
        cluster.right = std::max(cluster.right, g.at.fX + g.advance);
    }
    const float first = lines.begin()->second.base + (std::isfinite(shift) ? shift : 0);
    for (Glyph& g : *glyphs) {
        const Extent& line = lines[g.line];
        const Extent& cluster = clusters[{g.line, g.offset}];
        const float mid = (cluster.left + cluster.right) / 2;
        const float along = position + mid - warp::Anchor(align, line.left, line.right);
        const warp::Spot spot = closed ? warp::Along(top.at + (backward ? length / 2 - along : along - length / 2), length, true)
                                       : warp::Along(along, length, false);
        SkPoint at;
        SkVector tangent;
        if (!place(closed || !reverse ? spot.at : length - spot.at, &at, &tangent)) continue;
        if (backward) tangent = -tangent;
        at += tangent * spot.beyond;
        if (!turn) tangent = {1, 0};
        const SkVector normal = {-tangent.fY, tangent.fX};
        g.matrix.postConcat(SkMatrix::MakeAll(tangent.fX, normal.fX, at.fX - tangent.fX * mid - normal.fX * first,
                                              tangent.fY, normal.fY, at.fY - tangent.fY * mid - normal.fY * first, 0, 0, 1));
    }
}

std::vector<int> WordBreaks(const std::string& text) {
    std::vector<int> out;
    const std::vector<uint32_t> points = textanim::CodePoints(text);
    if (std::none_of(points.begin(), points.end(), textanim::Spaceless)) return out;
    std::vector<SkUnicode::Position> found;
    thread_local const sk_sp<SkUnicode> unicode = SkUnicodes::ICU::Make();
    if (unicode && unicode->getUtf8Words(text.data(), (int)text.size(), "th", &found)) {
        for (const SkUnicode::Position p : found) out.push_back((int)p);
    }
    return out;
}

std::vector<SkPath> Contours(const SkPath& path) {
    struct Outline {
        SkPath path;
        SkRect box;
        float area;
    };
    std::vector<Outline> outlines;
    SkPathBuilder b;
    std::vector<SkPoint> points;
    const auto finish = [&] {
        SkPath made = b.detach();
        if (points.size() > 2) {
            float area = 0;
            for (size_t i = 0; i < points.size(); i++) area += points[i].cross(points[(i + 1) % points.size()]);
            outlines.push_back({made, made.getBounds(), area / 2});
        }
        points.clear();
    };
    SkPath::Iter it(path, false);
    SkPoint p[4];
    for (SkPath::Verb v; (v = it.next(p)) != SkPath::kDone_Verb;) {
        if (v == SkPath::kMove_Verb) {
            finish();
            b.moveTo(p[0]);
            points.push_back(p[0]);
        } else if (v == SkPath::kLine_Verb) {
            b.lineTo(p[1]);
            points.push_back(p[1]);
        } else if (v == SkPath::kQuad_Verb) {
            b.quadTo(p[1], p[2]);
            points.insert(points.end(), {p[1], p[2]});
        } else if (v == SkPath::kConic_Verb) {
            b.conicTo(p[1], p[2], it.conicWeight());
            points.insert(points.end(), {p[1], p[2]});
        } else if (v == SkPath::kCubic_Verb) {
            b.cubicTo(p[1], p[2], p[3]);
            points.insert(points.end(), {p[1], p[2], p[3]});
        } else if (v == SkPath::kClose_Verb) {
            b.close();
        }
    }
    finish();
    if (outlines.empty()) return {};
    const float outer = std::max_element(outlines.begin(), outlines.end(), [](const Outline& a, const Outline& c) { return std::fabs(a.area) < std::fabs(c.area); })->area;
    std::vector<SkPath> pieces;
    std::vector<int> index(outlines.size(), -1);
    for (size_t i = 0; i < outlines.size(); i++) {
        if ((outlines[i].area > 0) != (outer > 0)) continue;
        index[i] = (int)pieces.size();
        pieces.push_back(outlines[i].path);
    }
    for (size_t i = 0; i < outlines.size(); i++) {
        if (index[i] >= 0) continue;
        int best = -1;
        for (size_t j = 0; j < outlines.size(); j++) {
            if (index[j] < 0 || !outlines[j].box.contains(outlines[i].box)) continue;
            if (best < 0 || outlines[j].box.width() * outlines[j].box.height() < outlines[best].box.width() * outlines[best].box.height()) best = (int)j;
        }
        if (best >= 0) pieces[index[best]] = SkPathBuilder(pieces[index[best]]).addPath(outlines[i].path).detach();
        else pieces.push_back(outlines[i].path);
    }
    return pieces;
}

void Cut(const Layer& l, float t, std::vector<Glyph>* glyphs) {
    if (std::none_of(l.effects.begin(), l.effects.end(), [&](const LayerEffect& e) {
            return !e.hidden && e.id == "absent.texttransform" && Choice(e, "version", t, 0, 1) == 1 && Choice(e, "unit", t, 0, 3) == 3; })) return;
    std::vector<Glyph> cut;
    int part = 0;
    for (const Glyph& g : *glyphs) {
        const std::optional<SkPath> path = Colored(g.font, g.id) ? std::nullopt : g.font.getPath(g.id);
        if (!path || path->isEmpty()) {
            cut.push_back(g);
            continue;
        }
        for (const SkPath& piece : Contours(Simplify(*path).value_or(*path))) {
            Glyph made = g;
            made.piece = piece;
            made.part = part++;
            made.bounds = piece.getBounds().makeOffset(g.at.fX, g.at.fY);
            cut.push_back(std::move(made));
        }
    }
    *glyphs = std::move(cut);
}

std::vector<Glyph> Animate(const Layer& l, float t, int fps, std::string* shownOut = nullptr) {
    const float seconds = (float)(t * std::max(0, l.endTime - l.startTime) / 1000.0);
    std::string all;
    for (size_t i = 0; i < l.text->lines.size(); i++) all += (i ? "\n" : "") + l.text->lines[i].content;
    bool tabular = false;
    const std::string baseShown = Shown(l, t, fps, all, &tabular);
    int charAlign = 0;
    std::string shown = ApplyCharacterAnimators(l, t, seconds, fps, baseShown, WordBreaks(baseShown), &charAlign);
    std::vector<Glyph> glyphs = Collect(PiecesFrom(*l.text, l, t, shown, tabular));
    if (charAlign != 0 && shown != baseShown) {
        const std::vector<Glyph> baseGlyphs = Collect(PiecesFrom(*l.text, l, t, baseShown, tabular));
        const textanim::Segments baseSeg = textanim::Split(baseShown, WordBreaks(baseShown));
        const textanim::Segments modSeg = textanim::Split(shown, WordBreaks(shown));
        if (baseSeg.characters > 0 && baseSeg.characters == modSeg.characters) {
            struct Slot { bool has = false; float minX = 0.0f, maxX = 0.0f; };
            std::vector<Slot> origSlots(static_cast<size_t>(baseSeg.characters));
            std::vector<Slot> modSlots(static_cast<size_t>(modSeg.characters));
            auto fillSlots = [](const std::vector<Glyph>& list, const textanim::Segments& seg, std::vector<Slot>& slots) {
                for (const Glyph& g : list) {
                    if (g.offset < 0 || g.offset >= static_cast<int>(seg.character.size())) continue;
                    const int c = seg.character[static_cast<size_t>(g.offset)];
                    if (c < 0 || c >= static_cast<int>(slots.size())) continue;
                    const float x0 = g.at.fX;
                    const float x1 = g.at.fX + g.advance;
                    Slot& s = slots[static_cast<size_t>(c)];
                    if (!s.has) { s.has = true; s.minX = x0; s.maxX = x1; }
                    else { s.minX = std::min(s.minX, x0); s.maxX = std::max(s.maxX, x1); }
                }
            };
            fillSlots(baseGlyphs, baseSeg, origSlots);
            fillSlots(glyphs, modSeg, modSlots);
            for (Glyph& g : glyphs) {
                if (g.offset < 0 || g.offset >= static_cast<int>(modSeg.character.size())) continue;
                const int c = modSeg.character[static_cast<size_t>(g.offset)];
                if (c < 0 || c >= static_cast<int>(origSlots.size())) continue;
                const Slot& os = origSlots[static_cast<size_t>(c)];
                const Slot& ms = modSlots[static_cast<size_t>(c)];
                if (!os.has || !ms.has) continue;
                const float dx = (charAlign == 2) ? (os.maxX - ms.maxX) : (os.minX - ms.minX);
                g.at.fX += dx;
                if (g.bounds.isFinite() && !g.bounds.isEmpty()) g.bounds.offset(dx, 0.0f);
            }
        }
    }
    Cut(l, t, &glyphs);
    Apply(l, t, seconds, fps, shown, textanim::Split(shown, WordBreaks(shown)), &glyphs);
    OnPath(l, t, &glyphs);
    if (shownOut) *shownOut = std::move(shown);
    return glyphs;
}

// --- Nova NotaDeResgate (Ransom Note) 1:1 implementation & bounded sprite cache ---

std::mutex gRansomAssetMutex;
std::string gRansomAssetRoot;
#ifdef __ANDROID__
AAssetManager* gRansomAssetManager = nullptr;
#endif

struct RansomCacheEntry {
    sk_sp<SkImage> image;
    size_t bytes = 0;
    bool missing = false;
    std::list<std::string>::iterator it;
};

struct RansomSpriteCache {
    static constexpr size_t kMaxSprites = 120;
    static constexpr size_t kMaxBytes = 24ULL * 1024ULL * 1024ULL;
    std::mutex mutex;
    std::list<std::string> lru;
    std::unordered_map<std::string, RansomCacheEntry> map;
    size_t totalBytes = 0;

    void clear() {
        std::lock_guard<std::mutex> lock(mutex);
        map.clear();
        lru.clear();
        totalBytes = 0;
    }

    void evictLocked() {
        while ((map.size() > kMaxSprites || totalBytes > kMaxBytes) && !lru.empty()) {
            const std::string oldest = lru.back();
            lru.pop_back();
            auto it = map.find(oldest);
            if (it != map.end()) {
                totalBytes -= std::min(totalBytes, it->second.bytes);
                map.erase(it);
            }
        }
    }

    sk_sp<SkImage> get(const std::string& relPath) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto found = map.find(relPath);
            if (found != map.end()) {
                lru.splice(lru.begin(), lru, found->second.it);
                return found->second.image;
            }
        }
        sk_sp<SkData> encoded;
        std::string root;
#ifdef __ANDROID__
        AAssetManager* mgr = nullptr;
#endif
        {
            std::lock_guard<std::mutex> lock(gRansomAssetMutex);
            root = gRansomAssetRoot;
#ifdef __ANDROID__
            mgr = gRansomAssetManager;
#endif
        }
        if (!root.empty()) {
            encoded = SkData::MakeFromFileName((root + "/" + relPath).c_str());
        }
#ifdef __ANDROID__
        if (!encoded && mgr) {
            AAsset* asset = AAssetManager_open(mgr, relPath.c_str(), AASSET_MODE_BUFFER);
            if (asset) {
                const off64_t len = AAsset_getLength64(asset);
                if (len > 0 && len <= 4 * 1024 * 1024) {
                    sk_sp<SkData> buf = SkData::MakeUninitialized(static_cast<size_t>(len));
                    const int read = AAsset_read(asset, buf->writable_data(), static_cast<size_t>(len));
                    if (read == len) encoded = std::move(buf);
                }
                AAsset_close(asset);
            }
        }
#endif
        sk_sp<SkImage> decoded;
        if (encoded) {
            sk_sp<SkImage> lazy = SkImages::DeferredFromEncodedData(std::move(encoded));
            if (lazy) decoded = lazy->makeRasterImage();
        }
        const size_t bytes = decoded ? static_cast<size_t>(decoded->width()) * static_cast<size_t>(decoded->height()) * 4ULL : 0ULL;
        std::lock_guard<std::mutex> lock(mutex);
        auto existing = map.find(relPath);
        if (existing != map.end()) {
            lru.splice(lru.begin(), lru, existing->second.it);
            return existing->second.image;
        }
        lru.push_front(relPath);
        RansomCacheEntry entry;
        entry.image = decoded;
        entry.bytes = bytes;
        entry.missing = !decoded;
        entry.it = lru.begin();
        totalBytes += bytes;
        map.emplace(relPath, std::move(entry));
        evictLocked();
        return decoded;
    }
};

RansomSpriteCache& RansomCache() {
    static RansomSpriteCache cache;
    return cache;
}

int64_t MixRansomSeed(int32_t seed, int32_t charIndex, int64_t step) {
    uint64_t x = static_cast<uint64_t>(static_cast<int64_t>(seed)) * 0x9e3779b97f4a7c15ULL;
    x = (x + static_cast<uint64_t>(static_cast<int64_t>(charIndex))) * 0x9e3779b97f4a7c15ULL;
    x += static_cast<uint64_t>(step);
    x ^= x >> 33;
    x *= 0x9e3779b97f4a7c15ULL;
    x ^= x >> 29;
    return static_cast<int64_t>(x);
}

struct KotlinXorWow {
    uint32_t x, y, z, w, v, addend;
    explicit KotlinXorWow(int64_t seed) {
        const uint64_t u = static_cast<uint64_t>(seed);
        x = static_cast<uint32_t>(u);
        y = static_cast<uint32_t>(u >> 32);
        z = 0;
        w = 0;
        v = ~x;
        addend = (x << 10) ^ (y >> 4);
        for (int i = 0; i < 64; ++i) nextU32();
    }
    uint32_t nextU32() {
        uint32_t t = x;
        t ^= t >> 2;
        x = y;
        y = z;
        z = w;
        const uint32_t v0 = v;
        w = v0;
        t = (t ^ (t << 1)) ^ v0 ^ (v0 << 4);
        v = t;
        addend += 362437u;
        return t + addend;
    }
    uint32_t nextBits(int bitCount) { return bitCount <= 0 ? 0 : (nextU32() >> (32 - bitCount)); }
    float nextFloat() { return static_cast<float>(nextBits(24)) / 16777216.0f; }
    int nextInt(int until) {
        if (until <= 0) return 0;
        const uint32_t u = static_cast<uint32_t>(until);
        if ((u & (0u - u)) == u) {
            return static_cast<int>(nextBits(31 - std::countl_zero(u)));
        }
        uint32_t bits = 0, r = 0;
        do {
            bits = nextBits(31);
            r = bits % u;
        } while (static_cast<int32_t>(bits - r + (u - 1u)) < 0);
        return static_cast<int>(r);
    }
};

constexpr std::array<uint32_t, 10> kRansomScrapColors = {
    0xFFE91E8C, 0xFF00BCD4, 0xFF1A1A1A, 0xFFFFFFFF, 0xFFF44336,
    0xFF4CAF50, 0xFF3F51B5, 0xFF9C27B0, 0xFFFFC107, 0xFFFF7043,
};
constexpr std::array<uint32_t, 2> kRansomInkColors = {0xFF1A2744, 0xFF7A1F2B};

const SkPath& RansomScrapShape(int shapeIndex) {
    static const std::array<SkPath, 4> shapes = [] {
        std::array<SkPath, 4> out;
        for (int s = 0; s < 4; ++s) {
            KotlinXorWow rng(static_cast<int64_t>(s * 104729 + 1));
            std::vector<SkPoint> pts;
            pts.reserve(32);
            const auto jitter = [&](float lo, float hi) { return lo + (hi - lo) * rng.nextFloat(); };
            for (int i = 0; i < 6; ++i) {
                pts.push_back({(4.48f + (112.64f / 6.0f) * i + jitter(0.0f, 5.5f)) / 128.0f - 0.5f,
                               (4.48f + jitter(-3.8f, 3.8f)) / 128.0f - 0.5f});
            }
            for (int i = 0; i < 6; ++i) {
                pts.push_back({(120.32f + jitter(-3.8f, 3.8f)) / 128.0f - 0.5f,
                               (4.48f + (112.64f / 6.0f) * i + jitter(0.0f, 5.5f)) / 128.0f - 0.5f});
            }
            for (int i = 0; i < 6; ++i) {
                pts.push_back({(120.32f - (112.64f / 6.0f) * i - jitter(0.0f, 5.5f)) / 128.0f - 0.5f,
                               (120.32f + jitter(-3.8f, 3.8f)) / 128.0f - 0.5f});
            }
            for (int i = 0; i < 6; ++i) {
                pts.push_back({(4.48f + jitter(-3.8f, 3.8f)) / 128.0f - 0.5f,
                               (120.32f - (112.64f / 6.0f) * i - jitter(0.0f, 5.5f)) / 128.0f - 0.5f});
            }
            SkPathBuilder b;
            b.moveTo(pts[0]);
            for (size_t i = 1; i < pts.size(); ++i) b.lineTo(pts[i]);
            b.close();
            out[static_cast<size_t>(s)] = b.detach();
        }
        return out;
    }();
    return shapes[static_cast<size_t>(std::clamp(shapeIndex, 0, 3))];
}

uint32_t Utf8CodepointAt(const std::string& s, int offset) {
    if (offset < 0 || static_cast<size_t>(offset) >= s.size()) return 0;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(s.data() + offset);
    const size_t rem = s.size() - static_cast<size_t>(offset);
    const unsigned char c = p[0];
    if (c < 0x80) return c;
    if ((c & 0xE0) == 0xC0 && rem >= 2) return ((c & 0x1F) << 6) | (p[1] & 0x3F);
    if ((c & 0xF0) == 0xE0 && rem >= 3) return ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    if ((c & 0xF8) == 0xF0 && rem >= 4) return ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
    return c;
}

bool IsRansomWhitespace(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x00A0 || cp == 0x3000;
}

char RansomFolderChar(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return static_cast<char>(cp);
    if (cp >= 'a' && cp <= 'z') return static_cast<char>(cp - 'a' + 'A');
    if (cp >= '0' && cp <= '9') return static_cast<char>(cp);
    return 0;
}

void DrawRansomNote(SkCanvas* canvas, const Layer& layer, const LayerEffect& ransom,
                    const std::vector<Glyph>& glyphs, const std::string& shown, float t,
                    SkColor4f color, int fps, TextPart part) {
    const double begin = textanim::FrameMs(layer.startTime, fps);
    const double now = textanim::FrameMs(layer.startTime + (double)t * std::max(0, layer.endTime - layer.startTime), fps);
    const double localSec = std::max(0.0, (now - (std::floor(begin) == layer.startTime ? begin : layer.startTime)) / 1000.0);

    const int32_t seed = static_cast<int32_t>(std::llround(ransom.value("seed", t, 0.0f)));
    const float maxRot = ransom.value("maxRotation", t, 12.0f);
    const float scaleVar = std::max(0.0f, ransom.value("scaleVariation", t, 0.15f));
    const float maxOff = std::max(0.0f, ransom.value("maxOffset", t, 6.0f));
    const bool paperScraps = ransom.value("paperScraps", t, 1.0f) >= 0.5f;
    const bool stopMotion = ransom.value("stopMotion", t, 1.0f) >= 0.5f;
    const float interval = std::max(0.01f, ransom.value("interval", t, 0.20f));
    const int64_t step = stopMotion ? static_cast<int64_t>(std::floor(localSec / static_cast<double>(interval) + 1e-6)) : 0;

    const float opacity = std::clamp(color.fA, 0.0f, 1.0f);
    SkColor4f layerColor = color;
    layerColor.fA = 1.0f;
    if (opacity < 1.0f) canvas->saveLayerAlphaf(nullptr, opacity);

    const textanim::Segments seg = textanim::Split(shown);
    const float textSize = layer.text ? layer.text->size : 54.0f;
    const SkSamplingOptions sampling(SkFilterMode::kLinear, SkMipmapMode::kLinear);

    for (const Glyph& g : glyphs) {
        if (!(g.alpha > 0.002f)) continue;
        const uint32_t cp = Utf8CodepointAt(shown, g.offset);
        if (IsRansomWhitespace(cp)) continue;
        const int32_t charIdx = (g.offset >= 0 && static_cast<size_t>(g.offset) < seg.character.size() && seg.character[static_cast<size_t>(g.offset)] >= 0)
            ? static_cast<int32_t>(seg.character[static_cast<size_t>(g.offset)])
            : static_cast<int32_t>(g.offset);

        KotlinXorWow rng(MixRansomSeed(seed, charIdx, step));
        (void)rng.nextInt(12);
        const float rotDeg = (rng.nextFloat() * 2.0f - 1.0f) * maxRot;
        const float randScale = std::max(0.05f, 1.0f + (rng.nextFloat() * 2.0f - 1.0f) * scaleVar);
        const float dx = (rng.nextFloat() * 2.0f - 1.0f) * maxOff;
        const float dy = (rng.nextFloat() * 2.0f - 1.0f) * maxOff;
        const int scrapColorIdx = rng.nextInt(10);
        const int scrapShapeIdx = rng.nextInt(4);
        const int inkIdx = rng.nextInt(5);
        const int spriteIdx = rng.nextInt(10) + 1;

        const bool hasBounds = g.bounds.isFinite() && !g.bounds.isEmpty();
        const float cx = hasBounds ? g.bounds.centerX() : (g.at.fX + g.advance * 0.5f);
        const float cy = hasBounds ? g.bounds.centerY() : (g.at.fY - textSize * 0.35f);
        const float glyphAlpha = std::min(g.alpha, 1.0f);

        sk_sp<SkImage> sprite;
        if (const char folder = RansomFolderChar(cp)) {
            const std::string rel = std::string("ransom-letters/") + folder + "/" + std::to_string(spriteIdx) + ".webp";
            sprite = RansomCache().get(rel);
        }

        if (sprite) {
            if (part == TextPart::kPlain) continue;
            const float targetH = std::max(1.0f, textSize * 0.9f * randScale);
            const float aspect = static_cast<float>(sprite->width()) / static_cast<float>(std::max(1, sprite->height()));
            const float targetW = std::max(1.0f, targetH * aspect);
            SkPaint p;
            p.setAntiAlias(true);
            p.setAlphaf(glyphAlpha);
            if (g.tint.fA > 0) p.setColorFilter(SkColorFilters::Blend(g.tint, nullptr, SkBlendMode::kSrcATop));
            if (g.blur > 0.05f) p.setImageFilter(SkImageFilters::Blur(g.blur, g.blur, nullptr));
            canvas->save();
            canvas->concat(g.matrix);
            canvas->translate(cx + dx, cy + dy);
            canvas->rotate(rotDeg);
            canvas->drawImageRect(sprite, SkRect::MakeXYWH(-targetW * 0.5f, -targetH * 0.5f, targetW, targetH), sampling, &p);
            canvas->restore();
            continue;
        }

        const bool colored = Colored(g.font, g.id);
        const bool selfColored = paperScraps || colored;
        if (part != TextPart::kAll && selfColored != (part == TextPart::kColor)) continue;

        canvas->save();
        canvas->concat(g.matrix);
        canvas->translate(cx + dx, cy + dy);
        canvas->rotate(rotDeg);

        if (paperScraps) {
            const float boxW = std::max(hasBounds ? g.bounds.width() : 0.0f, textSize * 0.52f) * 1.3f * randScale;
            const float boxH = std::max(hasBounds ? g.bounds.height() : 0.0f, textSize * 0.85f) * 1.3f * randScale;
            SkPaint scrapPaint;
            scrapPaint.setAntiAlias(true);
            const uint32_t scrapRgb = kRansomScrapColors[static_cast<size_t>(scrapColorIdx)];
            SkColor4f scrapCol = SkColor4f::FromColor(scrapRgb);
            scrapCol.fA = glyphAlpha;
            scrapPaint.setColor4f(scrapCol);
            canvas->save();
            canvas->scale(boxW, boxH);
            canvas->drawPath(RansomScrapShape(scrapShapeIdx), scrapPaint);
            canvas->restore();
        }

        SkPaint glyphPaint;
        glyphPaint.setAntiAlias(true);
        if (paperScraps && !colored) {
            const uint32_t scrapRgb = kRansomScrapColors[static_cast<size_t>(scrapColorIdx)];
            const float sr = ((scrapRgb >> 16) & 0xFF) / 255.0f;
            const float sg = ((scrapRgb >> 8) & 0xFF) / 255.0f;
            const float sb = (scrapRgb & 0xFF) / 255.0f;
            const float luma = 0.2126f * sr + 0.7152f * sg + 0.0722f * sb;
            const uint32_t inkRgb = luma < 0.42f ? 0xFFFFFFFFu : kRansomInkColors[inkIdx < 2 ? inkIdx : 0];
            SkColor4f ink = SkColor4f::FromColor(inkRgb);
            if (g.tint.fA > 0) ink = Blend(ink, g.tint);
            ink.fA = 1.0f;
            glyphPaint.setColorFilter(SkColorFilters::Blend(ink, nullptr, SkBlendMode::kSrcIn));
        } else if (colored) {
            glyphPaint.setColor4f(layerColor);
            if (g.tint.fA > 0) glyphPaint.setColorFilter(SkColorFilters::Blend(g.tint, nullptr, SkBlendMode::kSrcATop));
        } else {
            SkColor4f c = g.tint.fA > 0 ? Blend(layerColor, g.tint) : layerColor;
            c.fA = 1.0f;
            glyphPaint.setColorFilter(SkColorFilters::Blend(c, nullptr, SkBlendMode::kSrcIn));
        }
        glyphPaint.setAlphaf(glyphAlpha);
        if (g.blur > 0.05f && colored) glyphPaint.setImageFilter(SkImageFilters::Blur(g.blur, g.blur, nullptr));
        else if (g.blur > 0.05f) glyphPaint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, g.blur));

        canvas->scale(randScale, randScale);
        canvas->translate(-cx, -cy);
        if (g.part >= 0) {
            canvas->translate(g.at.fX, g.at.fY);
            canvas->drawPath(g.piece, glyphPaint);
        } else {
            canvas->drawGlyphs({&g.id, 1}, {&g.at, 1}, {0, 0}, g.font, glyphPaint);
        }
        canvas->restore();
    }

    if (opacity < 1.0f) canvas->restore();
}

struct ProMaterial {
    SkColor4f faceTop;
    SkColor4f faceMid;
    SkColor4f faceBot;
    SkColor4f sideFront;
    SkColor4f sideBack;
    SkColor4f bevelRim;
    SkColor4f bevel2Tint;
    SkColor4f glowTint;
    float metallic;
};

void RgbToHsl3D(SkColor4f c, float* hOut, float* sOut, float* lOut) {
    const float r = std::clamp(c.fR, 0.0f, 1.0f);
    const float g = std::clamp(c.fG, 0.0f, 1.0f);
    const float b = std::clamp(c.fB, 0.0f, 1.0f);
    const float maxC = std::max({r, g, b});
    const float minC = std::min({r, g, b});
    const float l = 0.5f * (maxC + minC);
    const float d = maxC - minC;
    float h = 0.0f, s = 0.0f;
    if (d > 1e-5f) {
        s = l > 0.5f ? d / std::max(1e-5f, 2.0f - maxC - minC) : d / std::max(1e-5f, maxC + minC);
        if (maxC == r) h = (g - b) / d + (g < b ? 6.0f : 0.0f);
        else if (maxC == g) h = (b - r) / d + 2.0f;
        else h = (r - g) / d + 4.0f;
        h /= 6.0f;
    }
    *hOut = h;
    *sOut = std::clamp(s, 0.0f, 1.0f);
    *lOut = std::clamp(l, 0.0f, 1.0f);
}

SkColor4f HslToRgb3D(float h, float s, float l) {
    h = h - std::floor(h);
    s = std::clamp(s, 0.0f, 1.0f);
    l = std::clamp(l, 0.0f, 1.0f);
    if (s <= 1e-5f) return {l, l, l, 1.0f};
    const auto hue2rgb = [](float p, float q, float tVal) -> float {
        if (tVal < 0.0f) tVal += 1.0f;
        if (tVal > 1.0f) tVal -= 1.0f;
        if (tVal < 1.0f / 6.0f) return p + (q - p) * 6.0f * tVal;
        if (tVal < 0.5f) return q;
        if (tVal < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - tVal) * 6.0f;
        return p;
    };
    const float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
    const float p = 2.0f * l - q;
    return {
        std::clamp(hue2rgb(p, q, h + 1.0f / 3.0f), 0.0f, 1.0f),
        std::clamp(hue2rgb(p, q, h), 0.0f, 1.0f),
        std::clamp(hue2rgb(p, q, h - 1.0f / 3.0f), 0.0f, 1.0f),
        1.0f,
    };
}

ProMaterial ResolveProMaterial(int material, bool autoColor, SkColor4f mainColor) {
    if (autoColor) {
        float h = 0.0f, s = 0.0f, l = 0.5f;
        RgbToHsl3D(mainColor, &h, &s, &l);
        const bool achromatic = s < 0.08f;
        const float glowS = achromatic ? s : std::clamp(std::max(s, 0.65f), 0.0f, 1.0f);
        return {
            HslToRgb3D(h, std::clamp(s * 0.72f, 0.0f, 1.0f), std::clamp(l + (1.0f - l) * 0.62f, 0.60f, 0.98f)),
            {mainColor.fR, mainColor.fG, mainColor.fB, 1.0f},
            HslToRgb3D(h, std::clamp(s * 1.12f, 0.0f, 1.0f), std::clamp(l * 0.55f, 0.06f, 0.65f)),
            HslToRgb3D(h, std::clamp(s * 1.08f, 0.0f, 1.0f), std::clamp(l * 0.34f, 0.04f, 0.40f)),
            HslToRgb3D(h, std::clamp(s * 1.05f, 0.0f, 1.0f), std::clamp(l * 0.10f, 0.015f, 0.14f)),
            HslToRgb3D(h, std::clamp(s * 0.38f, 0.0f, 1.0f), std::clamp(l + (1.0f - l) * 0.82f, 0.82f, 0.99f)),
            HslToRgb3D(h, std::clamp(s * 1.05f, 0.0f, 1.0f), std::clamp(l * 0.28f, 0.03f, 0.36f)),
            HslToRgb3D(h, glowS, std::clamp(l, 0.45f, 0.75f)),
            0.92f,
        };
    }

    static constexpr ProMaterial kMaterials[10] = {
        {
            {1.000f, 0.945f, 0.640f, 1.0f},
            {0.945f, 0.714f, 0.165f, 1.0f},
            {0.580f, 0.353f, 0.039f, 1.0f},
            {0.420f, 0.247f, 0.027f, 1.0f},
            {0.110f, 0.059f, 0.008f, 1.0f},
            {1.000f, 0.976f, 0.820f, 1.0f},
            {0.310f, 0.180f, 0.020f, 1.0f},
            {1.000f, 0.760f, 0.200f, 1.0f},
            0.95f,
        },
        {
            {0.680f, 1.000f, 0.820f, 1.0f},
            {0.082f, 0.780f, 0.380f, 1.0f},
            {0.024f, 0.390f, 0.180f, 1.0f},
            {0.016f, 0.250f, 0.118f, 1.0f},
            {0.006f, 0.075f, 0.035f, 1.0f},
            {0.860f, 1.000f, 0.920f, 1.0f},
            {0.016f, 0.180f, 0.090f, 1.0f},
            {0.120f, 0.920f, 0.450f, 1.0f},
            0.90f,
        },
        {
            {0.820f, 0.990f, 1.000f, 1.0f},
            {0.110f, 0.800f, 0.960f, 1.0f},
            {0.016f, 0.380f, 0.580f, 1.0f},
            {0.016f, 0.210f, 0.350f, 1.0f},
            {0.006f, 0.065f, 0.125f, 1.0f},
            {0.940f, 1.000f, 1.000f, 1.0f},
            {0.016f, 0.145f, 0.245f, 1.0f},
            {0.100f, 0.880f, 1.000f, 1.0f},
            0.92f,
        },
        {
            {1.000f, 1.000f, 1.000f, 1.0f},
            {0.740f, 0.785f, 0.845f, 1.0f},
            {0.330f, 0.375f, 0.440f, 1.0f},
            {0.240f, 0.275f, 0.330f, 1.0f},
            {0.065f, 0.078f, 0.102f, 1.0f},
            {1.000f, 1.000f, 1.000f, 1.0f},
            {0.180f, 0.210f, 0.255f, 1.0f},
            {0.800f, 0.880f, 1.000f, 1.0f},
            1.00f,
        },
        {
            {1.000f, 0.940f, 0.720f, 1.0f},
            {0.860f, 0.650f, 0.175f, 1.0f},
            {0.470f, 0.300f, 0.035f, 1.0f},
            {0.340f, 0.215f, 0.025f, 1.0f},
            {0.105f, 0.062f, 0.008f, 1.0f},
            {1.000f, 0.975f, 0.830f, 1.0f},
            {0.260f, 0.165f, 0.020f, 1.0f},
            {0.950f, 0.760f, 0.280f, 1.0f},
            0.94f,
        },
        {
            {1.000f, 0.760f, 0.790f, 1.0f},
            {0.860f, 0.110f, 0.210f, 1.0f},
            {0.440f, 0.028f, 0.085f, 1.0f},
            {0.300f, 0.020f, 0.060f, 1.0f},
            {0.095f, 0.006f, 0.020f, 1.0f},
            {1.000f, 0.900f, 0.920f, 1.0f},
            {0.230f, 0.018f, 0.050f, 1.0f},
            {0.960f, 0.180f, 0.280f, 1.0f},
            0.90f,
        },
        {
            {0.240f, 0.265f, 0.315f, 1.0f},
            {0.135f, 0.150f, 0.185f, 1.0f},
            {0.060f, 0.068f, 0.088f, 1.0f},
            {0.150f, 0.170f, 0.205f, 1.0f},
            {0.040f, 0.046f, 0.060f, 1.0f},
            {0.920f, 0.950f, 0.985f, 1.0f},
            {0.260f, 0.295f, 0.350f, 1.0f},
            {0.760f, 0.840f, 0.950f, 1.0f},
            0.78f,
        },
        {
            {0.165f, 0.175f, 0.195f, 1.0f},
            {0.085f, 0.092f, 0.105f, 1.0f},
            {0.035f, 0.038f, 0.046f, 1.0f},
            {0.115f, 0.125f, 0.145f, 1.0f},
            {0.025f, 0.028f, 0.034f, 1.0f},
            {0.680f, 0.720f, 0.780f, 1.0f},
            {0.055f, 0.060f, 0.072f, 1.0f},
            {0.500f, 0.540f, 0.600f, 1.0f},
            0.42f,
        },
        {
            {1.000f, 1.000f, 1.000f, 1.0f},
            {0.780f, 0.825f, 0.885f, 1.0f},
            {0.360f, 0.410f, 0.480f, 1.0f},
            {0.260f, 0.300f, 0.360f, 1.0f},
            {0.070f, 0.085f, 0.110f, 1.0f},
            {1.000f, 1.000f, 1.000f, 1.0f},
            {0.200f, 0.235f, 0.285f, 1.0f},
            {0.850f, 0.920f, 1.000f, 1.0f},
            1.00f,
        },
        {
            {0.940f, 0.780f, 1.000f, 1.0f},
            {0.660f, 0.210f, 0.920f, 1.0f},
            {0.280f, 0.055f, 0.540f, 1.0f},
            {0.185f, 0.035f, 0.365f, 1.0f},
            {0.055f, 0.010f, 0.130f, 1.0f},
            {0.975f, 0.890f, 1.000f, 1.0f},
            {0.150f, 0.030f, 0.290f, 1.0f},
            {0.800f, 0.350f, 1.000f, 1.0f},
            0.92f,
        },
    };
    return kMaterials[std::clamp(material, 0, 9)];
}

void ApplySpikeBuster(SkPaint& p, float spikeBuster, int bevelProfile) {
    if (spikeBuster > 0.25f) {
        p.setStrokeJoin(bevelProfile == 1 ? SkPaint::kRound_Join : SkPaint::kBevel_Join);
        p.setStrokeCap(SkPaint::kRound_Cap);
    } else {
        p.setStrokeJoin(SkPaint::kMiter_Join);
        p.setStrokeCap(bevelProfile == 1 ? SkPaint::kRound_Cap : SkPaint::kButt_Cap);
    }
    p.setStrokeMiter(std::clamp(4.0f - 2.9f * spikeBuster, 1.1f, 4.0f));
}

struct ProVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

float ProDot3(ProVec3 a, ProVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

ProVec3 ProNorm3(ProVec3 v) {
    const float lenSq = ProDot3(v, v);
    if (lenSq <= 1e-10f) return {0.0f, 0.0f, -1.0f};
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

struct ProContour2D {
    std::vector<SkPoint> pts;
    std::vector<SkPoint> edgeNorm;
    std::vector<SkPoint> miterVec;
    float minDim = 0.0f;
    bool isHole = false;
};

std::vector<ProContour2D> BuildProContours2D(const SkPath& path, float capHeight, float spikeBuster) {
    std::vector<ProContour2D> out;
    if (path.isEmpty()) return out;

    const float stepPx = std::max(1.5f, capHeight * 0.025f);
    std::vector<SkPoint> curPts;

    auto appendPt = [&](SkPoint pt) {
        if (!std::isfinite(pt.fX) || !std::isfinite(pt.fY)) return;
        if (!curPts.empty()) {
            const float dx = pt.fX - curPts.back().fX;
            const float dy = pt.fY - curPts.back().fY;
            if (dx * dx + dy * dy < 0.0225f) return;
        }
        curPts.push_back(pt);
    };

    auto appendCurve = [&](const SkPath& segPath, SkPoint endPt) {
        SkPathMeasure m(segPath, false);
        const float len = m.getLength();
        if (len > stepPx * 1.15f) {
            const int steps = std::clamp(static_cast<int>(std::ceil(len / stepPx)), 2, 28);
            for (int s = 1; s < steps; ++s) {
                SkPoint pt;
                if (m.getPosTan(len * (static_cast<float>(s) / static_cast<float>(steps)), &pt, nullptr)) {
                    appendPt(pt);
                }
            }
        }
        appendPt(endPt);
    };

    auto flushContour = [&]() {
        while (curPts.size() >= 2) {
            const float dx = curPts.front().fX - curPts.back().fX;
            const float dy = curPts.front().fY - curPts.back().fY;
            if (dx * dx + dy * dy < 0.0225f) {
                curPts.pop_back();
            } else {
                break;
            }
        }
        if (curPts.size() >= 3) {
            ProContour2D c;
            c.pts = std::move(curPts);
            out.push_back(std::move(c));
        }
        curPts.clear();
    };

    SkPath::Iter it(path, false);
    SkPoint p[4];
    for (SkPath::Verb v; (v = it.next(p)) != SkPath::kDone_Verb;) {
        if (v == SkPath::kMove_Verb) {
            flushContour();
            appendPt(p[0]);
        } else if (v == SkPath::kLine_Verb) {
            appendPt(p[1]);
        } else if (v == SkPath::kQuad_Verb) {
            SkPathBuilder sb;
            sb.moveTo(p[0]);
            sb.quadTo(p[1], p[2]);
            appendCurve(sb.detach(), p[2]);
        } else if (v == SkPath::kConic_Verb) {
            SkPathBuilder sb;
            sb.moveTo(p[0]);
            sb.conicTo(p[1], p[2], it.conicWeight());
            appendCurve(sb.detach(), p[2]);
        } else if (v == SkPath::kCubic_Verb) {
            SkPathBuilder sb;
            sb.moveTo(p[0]);
            sb.cubicTo(p[1], p[2], p[3]);
            appendCurve(sb.detach(), p[3]);
        } else if (v == SkPath::kClose_Verb) {
            flushContour();
        }
    }
    flushContour();

    const float maxMiterRatio = 3.2f - 2.1f * std::clamp(spikeBuster, 0.0f, 1.0f);
    for (ProContour2D& c : out) {
        const size_t n = c.pts.size();
        SkRect box = SkRect::MakeEmpty();
        box.setBounds(c.pts.data(), static_cast<int>(n));
        c.minDim = std::min(box.width(), box.height());

        float signedArea = 0.0f;
        c.edgeNorm.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const SkPoint a = c.pts[i];
            const SkPoint b = c.pts[(i + 1) % n];
            signedArea += a.fX * b.fY - a.fY * b.fX;
            const float ex = b.fX - a.fX;
            const float ey = b.fY - a.fY;
            const float len = std::hypot(ex, ey);
            if (len > 1e-5f) {
                c.edgeNorm[i] = {-ey / len, ex / len};
            } else {
                c.edgeNorm[i] = {0.0f, -1.0f};
            }
        }

        int votesLeftOut = 0;
        int votesRightOut = 0;
        const float eps = std::clamp(c.minDim * 0.02f, 0.08f, 0.55f);
        const size_t stride = std::max<size_t>(1, n / 8);
        for (size_t i = 0; i < n; i += stride) {
            const SkPoint a = c.pts[i];
            const SkPoint b = c.pts[(i + 1) % n];
            const SkPoint mid = {0.5f * (a.fX + b.fX), 0.5f * (a.fY + b.fY)};
            const SkPoint nl = c.edgeNorm[i];
            const bool inL = path.contains(mid.fX + nl.fX * eps, mid.fY + nl.fY * eps);
            const bool inR = path.contains(mid.fX - nl.fX * eps, mid.fY - nl.fY * eps);
            if (!inL && inR) ++votesLeftOut;
            else if (inL && !inR) ++votesRightOut;
        }
        if (votesLeftOut == votesRightOut) {
            const float eps2 = eps * 0.22f;
            for (size_t i = 0; i < n; i += stride) {
                const SkPoint a = c.pts[i];
                const SkPoint b = c.pts[(i + 1) % n];
                const SkPoint mid = {0.5f * (a.fX + b.fX), 0.5f * (a.fY + b.fY)};
                const SkPoint nl = c.edgeNorm[i];
                const bool inL = path.contains(mid.fX + nl.fX * eps2, mid.fY + nl.fY * eps2);
                const bool inR = path.contains(mid.fX - nl.fX * eps2, mid.fY - nl.fY * eps2);
                if (!inL && inR) ++votesLeftOut;
                else if (inL && !inR) ++votesRightOut;
            }
        }
        const float outSign = (votesLeftOut != votesRightOut)
            ? (votesLeftOut > votesRightOut ? 1.0f : -1.0f)
            : (signedArea >= 0.0f ? -1.0f : 1.0f);

        for (size_t i = 0; i < n; ++i) {
            c.edgeNorm[i].fX *= outSign;
            c.edgeNorm[i].fY *= outSign;
        }
        c.isHole = (signedArea >= 0.0f && outSign > 0.0f) || (signedArea < 0.0f && outSign < 0.0f);

        c.miterVec.resize(n);
        for (size_t i = 0; i < n; ++i) {
            const SkPoint nPrev = c.edgeNorm[(i + n - 1) % n];
            const SkPoint nCurr = c.edgeNorm[i];
            const float bx = nPrev.fX + nCurr.fX;
            const float by = nPrev.fY + nCurr.fY;
            const float blen = std::hypot(bx, by);
            if (blen > 1e-4f) {
                const float ux = bx / blen;
                const float uy = by / blen;
                const float cosHalf = ux * nCurr.fX + uy * nCurr.fY;
                const float miterLen = std::min(1.0f / std::max(0.15f, cosHalf), maxMiterRatio);
                c.miterVec[i] = {ux * miterLen, uy * miterLen};
            } else {
                c.miterVec[i] = nCurr;
            }
        }
    }
    return out;
}

sk_sp<SkImage> ProSurfaceTextureImage(int kind) {
    if (kind < 1 || kind > 3) return nullptr;
    auto makeBrushed = []() -> sk_sp<SkImage> {
        constexpr int kSz = 128;
        SkBitmap bm;
        if (!bm.tryAllocPixels(SkImageInfo::Make(kSz, kSz, kRGBA_8888_SkColorType, kPremul_SkAlphaType))) return nullptr;
        for (int y = 0; y < kSz; ++y) {
            const uint32_t rowSeed = static_cast<uint32_t>(textanim::Mix(static_cast<uint64_t>(y) * 0x9E3779B97F4A7C15ULL));
            const float rowBase = static_cast<float>((rowSeed >> 16) & 0xFFu) / 255.0f;
            const float fineWave = 0.5f + 0.5f * std::sin(static_cast<float>(y) * 1.5707963f);
            for (int x = 0; x < kSz; ++x) {
                const float streak = 0.5f + 0.5f * std::sin((static_cast<float>(x) * 0.14726f) + rowBase * 6.28318f);
                const float val = std::clamp(0.32f + 0.42f * rowBase + 0.16f * streak + 0.10f * fineWave, 0.0f, 1.0f);
                const uint8_t c = static_cast<uint8_t>(std::lround(val * 255.0f));
                uint8_t* px = static_cast<uint8_t*>(bm.getAddr(x, y));
                px[0] = c;
                px[1] = c;
                px[2] = c;
                px[3] = 255;
            }
        }
        bm.setImmutable();
        return bm.asImage();
    };
    auto makeCarbon = []() -> sk_sp<SkImage> {
        constexpr int kSz = 128;
        SkBitmap bm;
        if (!bm.tryAllocPixels(SkImageInfo::Make(kSz, kSz, kRGBA_8888_SkColorType, kPremul_SkAlphaType))) return nullptr;
        constexpr int kCell = 8;
        for (int y = 0; y < kSz; ++y) {
            for (int x = 0; x < kSz; ++x) {
                const int cx = (x / kCell) & 3;
                const int cy = (y / kCell) & 3;
                const int diag = (cx + cy) & 1;
                const float u = static_cast<float>(x % kCell) / static_cast<float>(kCell);
                const float v = static_cast<float>(y % kCell) / static_cast<float>(kCell);
                const float strand = diag == 0 ? std::sin(u * 3.1415926f) : std::sin(v * 3.1415926f);
                const float seam = (diag == 0 ? std::sin(v * 3.1415926f) : std::sin(u * 3.1415926f));
                const float lum = diag == 0
                    ? (0.20f + 0.52f * strand * (0.65f + 0.35f * seam))
                    : (0.08f + 0.24f * strand * (0.65f + 0.35f * seam));
                const uint8_t r = static_cast<uint8_t>(std::lround(std::clamp(lum * 0.94f, 0.0f, 1.0f) * 255.0f));
                const uint8_t g = static_cast<uint8_t>(std::lround(std::clamp(lum * 0.97f, 0.0f, 1.0f) * 255.0f));
                const uint8_t b = static_cast<uint8_t>(std::lround(std::clamp(lum * 1.05f, 0.0f, 1.0f) * 255.0f));
                uint8_t* px = static_cast<uint8_t*>(bm.getAddr(x, y));
                px[0] = r;
                px[1] = g;
                px[2] = b;
                px[3] = 255;
            }
        }
        bm.setImmutable();
        return bm.asImage();
    };
    auto makeGrunge = []() -> sk_sp<SkImage> {
        constexpr int kSz = 128;
        SkBitmap bm;
        if (!bm.tryAllocPixels(SkImageInfo::Make(kSz, kSz, kRGBA_8888_SkColorType, kPremul_SkAlphaType))) return nullptr;
        for (int y = 0; y < kSz; ++y) {
            for (int x = 0; x < kSz; ++x) {
                const uint64_t h1 = textanim::Mix((static_cast<uint64_t>(x >> 2) << 16) ^ static_cast<uint64_t>(y >> 2) ^ 0x4752554EULL);
                const uint64_t h2 = textanim::Mix((static_cast<uint64_t>(x) << 16) ^ static_cast<uint64_t>(y) ^ 0x53435254ULL);
                const float coarse = static_cast<float>((h1 >> 24) & 0xFFu) / 255.0f;
                const float fine = static_cast<float>((h2 >> 24) & 0xFFu) / 255.0f;
                const int d1 = (x + y * 2) & 63;
                const int d2 = (x * 3 - y + 256) & 63;
                const float scratch = (d1 == 7 || d2 == 19) ? 0.35f : 0.0f;
                const float lum = std::clamp(0.28f + 0.42f * coarse + 0.18f * fine + scratch, 0.0f, 1.0f);
                const uint8_t c = static_cast<uint8_t>(std::lround(lum * 255.0f));
                uint8_t* px = static_cast<uint8_t*>(bm.getAddr(x, y));
                px[0] = c;
                px[1] = c;
                px[2] = c;
                px[3] = 255;
            }
        }
        bm.setImmutable();
        return bm.asImage();
    };

    static const sk_sp<SkImage> sBrushed = makeBrushed();
    static const sk_sp<SkImage> sCarbon = makeCarbon();
    static const sk_sp<SkImage> sGrunge = makeGrunge();
    if (kind == 1) return sBrushed;
    if (kind == 2) return sCarbon;
    return sGrunge;
}

SkPath BuildExpandedProPath(const SkPath& src, float expandPx, float spikeBuster, int bevelProfile) {
    if (src.isEmpty() || std::fabs(expandPx) <= 0.05f) return src;
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(std::fabs(expandPx) * 2.0f);
    ApplySpikeBuster(p, spikeBuster, bevelProfile);
    const SkPath band = skpathutils::FillPathWithPaint(src, p);
    if (band.isEmpty()) return src;
    if (expandPx > 0.0f) {
        if (auto uni = Op(src, band, kUnion_SkPathOp); uni && !uni->isEmpty()) return *uni;
        return src;
    }
    if (auto diff = Op(src, band, kDifference_SkPathOp); diff && !diff->isEmpty()) return *diff;
    return src;
}

void DrawText3DPro(SkCanvas* canvas, const Layer& layer, const LayerEffect& e, const std::vector<Glyph>& glyphs,
                   float t, SkColor4f layerColor, TextPart part) {
    if (glyphs.empty()) return;
    const float opacity = std::clamp(layerColor.fA, 0.0f, 1.0f);
    if (opacity <= 0.002f) return;

    auto readColor = [&](const char* name, SkColor4f fallback) -> SkColor4f {
        const Property* p = e.prop(name);
        if (!p) return fallback;
        return {
            std::clamp(p->anim.get(1, t, fallback.fR), 0.0f, 1.0f),
            std::clamp(p->anim.get(2, t, fallback.fG), 0.0f, 1.0f),
            std::clamp(p->anim.get(3, t, fallback.fB), 0.0f, 1.0f),
            std::clamp(p->anim.get(0, t, fallback.fA), 0.0f, 1.0f),
        };
    };

    const int material = Choice(e, "material", t, 0, 9);
    const bool autoColor = e.value("autoColor", t, 0.0f) >= 0.5f;
    const SkColor4f mainColor = readColor("mainColor", {0.945f, 0.714f, 0.165f, 1.0f});
    const ProMaterial pal = ResolveProMaterial(material, autoColor, mainColor);

    const float depth = std::clamp(e.value("depth", t, 48.0f), 0.0f, 120.0f);
    const int bevelProfile = Choice(e, "bevelProfile", t, 0, 3);
    const float bevelSize = std::clamp(e.value("bevelSize", t, 2.5f), 0.0f, 12.0f);
    const float bevelDepth = std::clamp(e.value("bevelDepth", t, 0.35f), 0.0f, 1.0f);
    const float bevelCurve = std::clamp(e.value("bevelCurve", t, 0.35f), -1.0f, 1.0f);
    const float expandEdges = std::clamp(e.value("expandEdges", t, 0.0f), -6.0f, 18.0f);
    const bool hollowOutline = e.value("hollowOutline", t, 0.0f) >= 0.5f;
    const float outlineWidth = std::clamp(e.value("outlineWidth", t, 4.0f), 1.0f, 20.0f);
    const float spikeBuster = std::clamp(e.value("spikeBuster", t, 0.65f), 0.0f, 1.0f);

    const bool bevel2Enabled = e.value("bevel2Enabled", t, 1.0f) >= 0.5f;
    const float bevel2ZOffset = std::clamp(e.value("bevel2ZOffset", t, 6.0f), -60.0f, 30.0f);
    const float bevel2Expand = std::clamp(e.value("bevel2Expand", t, 3.0f), -6.0f, 18.0f);
    const SkColor4f bevel2Color = autoColor ? pal.bevel2Tint : readColor("bevel2Color", pal.bevel2Tint);
    const float bevel2Glow = std::clamp(e.value("bevel2Glow", t, 0.0f), 0.0f, 2.0f);

    const bool bevel3Enabled = e.value("bevel3Enabled", t, 1.0f) >= 0.5f;
    const float bevel3Expand = std::clamp(e.value("bevel3Expand", t, 0.8f), -4.0f, 8.0f);
    const SkColor4f bevel3Color = autoColor ? pal.bevelRim : readColor("bevel3Color", pal.bevelRim);

    const int surfaceTexture = Choice(e, "surfaceTexture", t, 0, 3);
    const float uvScale = std::clamp(e.value("uvScale", t, 1.0f), 0.25f, 4.0f);
    const float uvOffset = std::clamp(e.value("uvOffset", t, 0.0f), -2.0f, 2.0f);
    const float bevelGloss = std::clamp(e.value("bevelGloss", t, 0.75f), 0.0f, 1.0f);
    const float sideShading = std::clamp(e.value("sideShading", t, 0.70f), 0.0f, 1.0f);
    const float envBaseDeg = e.prop("envRotation") ? e.value("envRotation", t, 45.0f) : e.value("lightAngle", t, 45.0f);
    const float envSweepSpeed = std::clamp(e.value("envSweepSpeed", t, 0.0f), -3.0f, 3.0f);
    const float envIntensity = std::clamp(e.value("envIntensity", t, 0.85f), 0.0f, 2.0f);
    const float glowBloom = std::clamp(e.value("glowBloom", t, 0.0f), 0.0f, 2.0f);
    const int motion = Choice(e, "motion", t, 0, 8);
    const float textSize = layer.text ? std::max(1.0f, layer.text->size) : 54.0f;

    const float localSec = std::max(0.0f, t * static_cast<float>(std::max(0, layer.endTime - layer.startTime)) * 0.001f);
    const float driftEnvDeg = (motion == 8) ? (t * 55.0f) : 0.0f;
    const float envDeg = envBaseDeg + envSweepSpeed * localSec * 90.0f + driftEnvDeg;
    constexpr float kDegToRad = 0.017453292519943295f;
    const float envRad = envDeg * kDegToRad;
    const float lightDx = std::cos(envRad);
    const float lightDy = std::sin(envRad);

    struct ResolvedGlyph {
        const Glyph* g = nullptr;
        SkPath path;
        bool hasPath = false;
        bool colored = false;
        SkRect localBox = SkRect::MakeEmpty();
    };
    std::vector<ResolvedGlyph> items;
    items.reserve(glyphs.size());

    SkRect glowDevBox = SkRect::MakeEmpty();
    const float extraGeoOutset = std::max(0.0f, bevelSize) + std::max(0.0f, expandEdges) +
                                 std::max(0.0f, bevel2Expand) + (hollowOutline ? outlineWidth : 0.0f) + 6.0f;
    for (const Glyph& g : glyphs) {
        if (!(g.alpha > 0.002f)) continue;
        const bool colored = Colored(g.font, g.id);
        if (part != TextPart::kAll && colored != (part == TextPart::kColor)) continue;

        ResolvedGlyph item;
        item.g = &g;
        item.colored = colored;
        if (!colored) {
            SkPath rawPath;
            if (g.part >= 0) {
                rawPath = g.piece;
            } else if (auto opt = g.font.getPath(g.id); opt && !opt->isEmpty()) {
                rawPath = std::move(*opt);
            }
            if (rawPath.isEmpty()) continue;
            if (hollowOutline) {
                SkPaint hp;
                hp.setAntiAlias(true);
                hp.setStyle(SkPaint::kStroke_Style);
                hp.setStrokeWidth(std::max(1.0f, outlineWidth));
                ApplySpikeBuster(hp, spikeBuster, bevelProfile);
                SkPath band = skpathutils::FillPathWithPaint(rawPath, hp);
                if (!band.isEmpty()) {
                    if (auto simp = Simplify(band); simp && !simp->isEmpty()) {
                        item.path = std::move(*simp);
                    } else {
                        item.path = std::move(band);
                    }
                } else {
                    item.path = std::move(rawPath);
                }
            } else if (std::fabs(expandEdges) > 0.05f) {
                item.path = BuildExpandedProPath(rawPath, expandEdges, spikeBuster, bevelProfile);
            } else {
                item.path = std::move(rawPath);
            }
            item.hasPath = !item.path.isEmpty();
            if (!item.hasPath) continue;
            item.localBox = item.path.getBounds().makeOffset(g.at.fX, g.at.fY);
        } else {
            item.localBox = g.bounds;
        }
        if (item.localBox.isFinite() && !item.localBox.isEmpty()) {
            const SkRect mapped = g.matrix.mapRect(item.localBox.makeOutset(extraGeoOutset, extraGeoOutset));
            if (mapped.isFinite() && !mapped.isEmpty()) glowDevBox.join(mapped);
        }
        items.push_back(std::move(item));
    }
    if (items.empty()) return;

    if (opacity < 1.0f) canvas->saveLayerAlphaf(nullptr, opacity);

    auto drawItemShape = [&](SkCanvas* c, const ResolvedGlyph& item, const SkMatrix& m, const SkPaint& p) {
        c->save();
        c->concat(m);
        if (item.hasPath) {
            c->translate(item.g->at.fX, item.g->at.fY);
            c->drawPath(item.path, p);
        } else {
            c->drawGlyphs({&item.g->id, 1}, {&item.g->at, 1}, {0, 0}, item.g->font, p);
        }
        c->restore();
    };

    auto computeSliceMatrix = [&](const Glyph& g, float sliceZ, bool* behind) -> SkMatrix {
        if (!g.has3dPro) {
            if (behind) *behind = false;
            return g.matrix;
        }
        return ProSliceMatrix(g.proWorld, g.proPreMatrix, g.proBlockCenter, g.proInvDist, sliceZ, g.bounds, behind);
    };

    if (glowBloom > 0.001f && glowDevBox.isFinite() && !glowDevBox.isEmpty()) {
        const float sigma1 = std::max(3.0f, textSize * (0.18f + 0.30f * glowBloom));
        const float sigma2 = std::max(1.5f, textSize * (0.05f + 0.09f * glowBloom));
        const SkRect wideBounds = glowDevBox.makeOutset(std::ceil(sigma1 * 3.0f + 10.0f), std::ceil(sigma1 * 3.0f + 10.0f));
        const SkRect innerBounds = glowDevBox.makeOutset(std::ceil(sigma2 * 3.0f + 6.0f), std::ceil(sigma2 * 3.0f + 6.0f));

        SkPaint wideLayerPaint;
        wideLayerPaint.setAlphaf(std::clamp(0.42f * glowBloom, 0.0f, 1.0f));
        wideLayerPaint.setImageFilter(SkImageFilters::Blur(sigma1, sigma1, nullptr));
        canvas->saveLayer(&wideBounds, &wideLayerPaint);
        for (const ResolvedGlyph& item : items) {
            SkPaint gp;
            gp.setAntiAlias(true);
            if (bevelSize > 0.05f) {
                gp.setStyle(SkPaint::kStrokeAndFill_Style);
                gp.setStrokeWidth(bevelSize * 0.9f);
                ApplySpikeBuster(gp, spikeBuster, bevelProfile);
            } else {
                gp.setStyle(SkPaint::kFill_Style);
            }
            gp.setColor4f(pal.glowTint);
            gp.setAlphaf(std::clamp(item.g->alpha, 0.0f, 1.0f));
            drawItemShape(canvas, item, item.g->matrix, gp);
        }
        canvas->restore();

        const SkColor4f innerTint = LerpColor4f(pal.glowTint, pal.bevelRim, 0.35f);
        SkPaint innerLayerPaint;
        innerLayerPaint.setAlphaf(std::clamp(0.65f * glowBloom, 0.0f, 1.0f));
        innerLayerPaint.setImageFilter(SkImageFilters::Blur(sigma2, sigma2, nullptr));
        canvas->saveLayer(&innerBounds, &innerLayerPaint);
        for (const ResolvedGlyph& item : items) {
            SkPaint gp;
            gp.setAntiAlias(true);
            gp.setStyle(SkPaint::kFill_Style);
            gp.setColor4f(innerTint);
            gp.setAlphaf(std::clamp(item.g->alpha, 0.0f, 1.0f));
            drawItemShape(canvas, item, item.g->matrix, gp);
        }
        canvas->restore();
    }

    if (bevel2Enabled && bevel2Glow > 0.001f && glowDevBox.isFinite() && !glowDevBox.isEmpty()) {
        const float b2Sigma = std::max(1.8f, textSize * (0.06f + 0.14f * bevel2Glow));
        const SkRect b2Bounds = glowDevBox.makeOutset(std::ceil(b2Sigma * 3.0f + 8.0f), std::ceil(b2Sigma * 3.0f + 8.0f));
        SkPaint b2LayerPaint;
        b2LayerPaint.setAlphaf(std::clamp(0.55f * bevel2Glow * bevel2Color.fA, 0.0f, 1.0f));
        b2LayerPaint.setImageFilter(SkImageFilters::Blur(b2Sigma, b2Sigma, nullptr));
        canvas->saveLayer(&b2Bounds, &b2LayerPaint);
        for (const ResolvedGlyph& item : items) {
            if (item.colored) continue;
            bool behind = false;
            const SkMatrix b2Mat = computeSliceMatrix(*item.g, bevel2ZOffset, &behind);
            if (behind) continue;
            SkPaint bp;
            bp.setAntiAlias(true);
            bp.setStyle(SkPaint::kStroke_Style);
            bp.setStrokeWidth(std::max(1.5f, std::fabs(bevel2Expand) + 2.2f));
            ApplySpikeBuster(bp, spikeBuster, bevelProfile);
            bp.setColor4f({bevel2Color.fR, bevel2Color.fG, bevel2Color.fB, std::clamp(item.g->alpha, 0.0f, 1.0f)});
            drawItemShape(canvas, item, b2Mat, bp);
        }
        canvas->restore();
    }

    const sk_sp<SkImage> texImg = ProSurfaceTextureImage(surfaceTexture);

    const ProVec3 lightKey = ProNorm3({lightDx * 0.72f, lightDy * 0.72f - 0.35f, -0.78f});
    const ProVec3 lightRim = ProNorm3({-std::cos(envRad + 0.55f) * 0.85f, -std::sin(envRad + 0.55f) * 0.65f + 0.25f, -0.42f});
    const float cosEnv = std::cos(envRad);
    const float sinEnv = std::sin(envRad);

    auto drawBevel2Pass = [&](const ResolvedGlyph& item, bool asBacking, float shapeAlpha) {
        if (!bevel2Enabled || item.colored) return;
        const Glyph& g = *item.g;
        const float visAlpha = std::clamp(shapeAlpha * bevel2Color.fA, 0.0f, 1.0f);
        if (visAlpha <= 0.002f) return;

        bool behind = false;
        const SkMatrix bm = computeSliceMatrix(g, bevel2ZOffset, &behind);
        if (behind) return;

        if (asBacking && bevel2Expand >= 0.0f && !hollowOutline) {
            SkPaint backPaint;
            backPaint.setAntiAlias(true);
            const float totalExp = std::max(0.0f, bevelSize) + bevel2Expand;
            if (totalExp > 0.03f) {
                backPaint.setStyle(SkPaint::kStrokeAndFill_Style);
                backPaint.setStrokeWidth(totalExp * 2.0f);
                ApplySpikeBuster(backPaint, spikeBuster, bevelProfile);
            } else {
                backPaint.setStyle(SkPaint::kFill_Style);
            }
            const SkRect pb = item.path.getBounds();
            if (pb.isFinite() && !pb.isEmpty() && bevelGloss > 0.04f) {
                const float halfSpan = std::max(2.0f, 0.5f * (std::fabs(lightDx) * pb.width() + std::fabs(lightDy) * pb.height()));
                const SkPoint c = pb.center();
                const SkPoint ends[2] = {
                    {c.fX - lightDx * halfSpan, c.fY - lightDy * halfSpan},
                    {c.fX + lightDx * halfSpan, c.fY + lightDy * halfSpan},
                };
                const SkColor4f hiB2 = LerpColor4f(bevel2Color, pal.bevelRim, 0.28f * bevelGloss);
                const SkColor4f midB2 = bevel2Color;
                const SkColor4f loB2 = {bevel2Color.fR * 0.45f, bevel2Color.fG * 0.45f, bevel2Color.fB * 0.45f, 1.0f};
                const SkColor4f cols[3] = {hiB2, midB2, loB2};
                const float stops[3] = {0.0f, 0.48f, 1.0f};
                backPaint.setShader(SkShaders::LinearGradient(
                    ends, SkGradient(SkGradient::Colors(cols, stops, SkTileMode::kClamp), {})));
                backPaint.setAlphaf(visAlpha);
            } else {
                const SkColor4f litB2 = LerpColor4f(bevel2Color, {1.0f, 1.0f, 1.0f, 1.0f}, 0.16f * bevel2Glow);
                backPaint.setColor4f({litB2.fR, litB2.fG, litB2.fB, visAlpha});
            }
            drawItemShape(canvas, item, bm, backPaint);
            return;
        }

        SkPaint rimPaint;
        rimPaint.setAntiAlias(true);
        rimPaint.setStyle(SkPaint::kStroke_Style);
        rimPaint.setStrokeWidth(std::max(1.0f, std::fabs(bevel2Expand) * 0.75f + 1.2f));
        ApplySpikeBuster(rimPaint, spikeBuster, bevelProfile);
        const SkColor4f rimCol = LerpColor4f(bevel2Color, {1.0f, 1.0f, 1.0f, 1.0f}, std::clamp(0.24f * bevel2Glow, 0.0f, 0.55f));
        rimPaint.setColor4f({rimCol.fR, rimCol.fG, rimCol.fB, visAlpha});

        if (bevel2Expand < -0.05f && !hollowOutline && item.hasPath) {
            canvas->save();
            canvas->concat(bm);
            canvas->translate(g.at.fX, g.at.fY);
            canvas->clipPath(item.path, true);
            canvas->drawPath(item.path, rimPaint);
            canvas->restore();
        } else {
            drawItemShape(canvas, item, bm, rimPaint);
        }
    };

    auto drawFace = [&](const ResolvedGlyph& item, const SkMatrix& m, float shapeAlpha, bool isBackCap) {
        if (item.colored) {
            SkPaint cp;
            cp.setAntiAlias(true);
            cp.setAlphaf(shapeAlpha);
            drawItemShape(canvas, item, m, cp);
            return;
        }
        SkPaint facePaint;
        facePaint.setAntiAlias(true);
        facePaint.setStyle(SkPaint::kFill_Style);
        const SkRect pb = item.path.getBounds();
        if (isBackCap) {
            const SkColor4f backC = LerpColor4f(pal.sideFront, pal.sideBack, 0.45f + 0.55f * sideShading);
            facePaint.setColor4f({backC.fR, backC.fG, backC.fB, shapeAlpha});
            drawItemShape(canvas, item, m, facePaint);
            return;
        }

        if (bevelGloss > 0.04f && pb.isFinite() && !pb.isEmpty()) {
            const float halfSpan = std::max(2.0f, 0.5f * (std::fabs(lightDx) * pb.width() + std::fabs(lightDy) * pb.height()));
            const SkPoint c = pb.center();
            const SkPoint ends[2] = {
                {c.fX - lightDx * halfSpan, c.fY - lightDy * halfSpan},
                {c.fX + lightDx * halfSpan, c.fY + lightDy * halfSpan},
            };
            const SkColor4f specTop = LerpColor4f(pal.faceTop, pal.bevelRim, 0.65f * bevelGloss * pal.metallic);
            const SkColor4f midTone = pal.faceMid;
            const SkColor4f horizonDark = LerpColor4f(pal.faceBot, pal.sideFront, 0.45f * pal.metallic);
            const SkColor4f bounce = LerpColor4f(pal.faceMid, pal.faceTop, 0.55f * std::clamp(0.40f + 0.45f * envIntensity, 0.0f, 1.0f));
            const SkColor4f baseRich = pal.faceBot;
            const SkColor4f gradColors[5] = {specTop, midTone, horizonDark, bounce, baseRich};
            const float gradStops[5] = {0.0f, 0.28f, 0.52f, 0.74f, 1.0f};
            facePaint.setShader(SkShaders::LinearGradient(
                ends, SkGradient(SkGradient::Colors(gradColors, gradStops, SkTileMode::kClamp), {})));
        } else {
            facePaint.setColor4f(pal.faceMid);
        }
        facePaint.setAlphaf(shapeAlpha);
        drawItemShape(canvas, item, m, facePaint);

        if (texImg && pb.isFinite() && !pb.isEmpty()) {
            const float tilePx = std::max(14.0f, textSize * 0.45f) / uvScale;
            const float pxScale = tilePx / static_cast<float>(texImg->width());
            const SkPoint c = pb.center();
            SkMatrix uvMat = SkMatrix::Scale(pxScale, pxScale);
            uvMat.postTranslate(c.fX + uvOffset * tilePx, c.fY + uvOffset * tilePx * 0.5f);
            SkPaint texPaint;
            texPaint.setAntiAlias(true);
            texPaint.setStyle(SkPaint::kFill_Style);
            texPaint.setShader(texImg->makeShader(
                SkTileMode::kRepeat, SkTileMode::kRepeat, SkSamplingOptions(SkFilterMode::kLinear), &uvMat));
            texPaint.setBlendMode(surfaceTexture == 2 ? SkBlendMode::kSoftLight : SkBlendMode::kOverlay);
            texPaint.setAlphaf(std::clamp((surfaceTexture == 2 ? 0.72f : 0.45f) * shapeAlpha, 0.0f, 1.0f));
            drawItemShape(canvas, item, m, texPaint);
        }

        if (envIntensity > 0.01f && pb.isFinite() && !pb.isEmpty()) {
            const float halfSpan = std::max(2.0f, 0.55f * (std::fabs(lightDx) * pb.width() + std::fabs(lightDy) * pb.height()));
            const SkPoint c = pb.center();
            const SkPoint ends[2] = {
                {c.fX - lightDx * halfSpan, c.fY - lightDy * halfSpan},
                {c.fX + lightDx * halfSpan, c.fY + lightDy * halfSpan},
            };
            const float sweepCenter = std::clamp(0.5f + 0.34f * std::sin(envRad * 1.0f), 0.16f, 0.84f);
            const float bandHalf = std::clamp(0.18f - 0.05f * bevelGloss, 0.07f, 0.22f);
            const float specA = std::clamp(0.32f * envIntensity * (0.35f + 0.65f * pal.metallic) * shapeAlpha, 0.0f, 0.88f);
            if (specA > 0.005f) {
                const SkColor4f clearC = {1.0f, 1.0f, 1.0f, 0.0f};
                const SkColor4f peakC = {1.0f, 1.0f, 1.0f, specA};
                const SkColor4f rimSpecC = {pal.bevelRim.fR, pal.bevelRim.fG, pal.bevelRim.fB, specA * 0.55f};
                const SkColor4f sweepColors[5] = {clearC, rimSpecC, peakC, rimSpecC, clearC};
                const float sweepStops[5] = {
                    std::max(0.0f, sweepCenter - bandHalf * 1.6f),
                    std::max(0.01f, sweepCenter - bandHalf * 0.6f),
                    sweepCenter,
                    std::min(0.99f, sweepCenter + bandHalf * 0.6f),
                    std::min(1.0f, sweepCenter + bandHalf * 1.6f),
                };
                SkPaint sweepPaint;
                sweepPaint.setAntiAlias(true);
                sweepPaint.setStyle(SkPaint::kFill_Style);
                sweepPaint.setBlendMode(SkBlendMode::kScreen);
                sweepPaint.setShader(SkShaders::LinearGradient(
                    ends, SkGradient(SkGradient::Colors(sweepColors, sweepStops, SkTileMode::kClamp), {})));
                drawItemShape(canvas, item, m, sweepPaint);
            }
        }

        if (bevel3Enabled && !hollowOutline) {
            const float rimA = std::clamp((0.45f + 0.55f * bevelGloss) * bevel3Color.fA * shapeAlpha, 0.0f, 1.0f);
            if (rimA > 0.002f) {
                SkPaint rimPaint;
                rimPaint.setAntiAlias(true);
                rimPaint.setStyle(SkPaint::kStroke_Style);
                rimPaint.setStrokeWidth(std::clamp(std::fabs(bevel3Expand) * 1.15f + 0.55f, 0.45f, 10.0f));
                ApplySpikeBuster(rimPaint, spikeBuster, bevelProfile);
                if (pb.isFinite() && !pb.isEmpty() && envIntensity > 0.02f) {
                    const float halfSpan = std::max(2.0f, 0.5f * (std::fabs(lightDx) * pb.width() + std::fabs(lightDy) * pb.height()));
                    const SkPoint c = pb.center();
                    const SkPoint ends[2] = {
                        {c.fX - lightDx * halfSpan, c.fY - lightDy * halfSpan},
                        {c.fX + lightDx * halfSpan, c.fY + lightDy * halfSpan},
                    };
                    const SkColor4f hiC = {bevel3Color.fR, bevel3Color.fG, bevel3Color.fB, rimA};
                    const SkColor4f loC = {bevel3Color.fR * 0.42f, bevel3Color.fG * 0.42f, bevel3Color.fB * 0.42f, rimA * 0.50f};
                    const SkColor4f rCols[3] = {hiC, loC, hiC};
                    const float rStops[3] = {0.0f, 0.52f, 1.0f};
                    rimPaint.setShader(SkShaders::LinearGradient(
                        ends, SkGradient(SkGradient::Colors(rCols, rStops, SkTileMode::kClamp), {})));
                } else {
                    rimPaint.setColor4f({bevel3Color.fR, bevel3Color.fG, bevel3Color.fB, rimA});
                }
                if (bevel3Expand < -0.05f && item.hasPath) {
                    canvas->save();
                    canvas->concat(m);
                    canvas->translate(item.g->at.fX, item.g->at.fY);
                    canvas->clipPath(item.path, true);
                    canvas->drawPath(item.path, rimPaint);
                    canvas->restore();
                } else {
                    drawItemShape(canvas, item, m, rimPaint);
                }
            }
        }
    };

    struct ProQuad3D {
        SkPoint s[4];
        float avgZ = 0.0f;
        SkColor4f color = {0.0f, 0.0f, 0.0f, 1.0f};
    };

    auto shadeQuad = [&](ProVec3 nWorld, ProVec3 wMid, bool isBevel, float depthFrac) -> SkColor4f {
        const float specPow = 10.0f + 54.0f * bevelGloss;
        const ProVec3 V = (items.front().g->proInvDist > 1e-6f)
            ? ProNorm3({items.front().g->proBlockCenter.fX - wMid.x,
                        items.front().g->proBlockCenter.fY - wMid.y,
                        -items.front().g->proFocalLen - wMid.z})
            : ProVec3{0.0f, 0.0f, -1.0f};

        const float ndotl1 = std::max(0.0f, ProDot3(nWorld, lightKey));
        const float ndotl2 = std::max(0.0f, ProDot3(nWorld, lightRim));
        const ProVec3 H1 = ProNorm3({lightKey.x + V.x, lightKey.y + V.y, lightKey.z + V.z});
        const ProVec3 H2 = ProNorm3({lightRim.x + V.x, lightRim.y + V.y, lightRim.z + V.z});
        const float spec1 = std::pow(std::max(0.0f, ProDot3(nWorld, H1)), specPow);
        const float spec2 = std::pow(std::max(0.0f, ProDot3(nWorld, H2)), specPow * 0.75f);

        const float nv2 = 2.0f * ProDot3(nWorld, V);
        const ProVec3 R = {nv2 * nWorld.x - V.x, nv2 * nWorld.y - V.y, nv2 * nWorld.z - V.z};
        const float rxRot = R.x * cosEnv + R.y * sinEnv;
        const float ryRot = -R.x * sinEnv + R.y * cosEnv;
        const float band1 = std::exp(-18.0f * (rxRot - 0.38f) * (rxRot - 0.38f));
        const float band2 = std::exp(-24.0f * (rxRot + 0.52f) * (rxRot + 0.52f));
        const float horizonDark = 1.0f - 0.55f * std::exp(-14.0f * ryRot * ryRot);
        const float hdriEnv = (0.18f + 0.82f * (0.75f * band1 + 0.55f * band2)) * horizonDark;

        if (isBevel) {
            const SkColor4f baseBevel = LerpColor4f(pal.sideFront, pal.faceMid, 0.55f);
            const float diff = 0.22f + 0.68f * ndotl1 + 0.30f * ndotl2;
            const float envScale = hdriEnv * pal.metallic * envIntensity * 0.70f;
            const float specScale = (spec1 * 1.35f + spec2 * 0.75f) * (0.20f + 0.95f * bevelGloss) * (0.45f + 0.55f * envIntensity);
            return {
                std::clamp(baseBevel.fR * diff + pal.faceTop.fR * envScale + pal.bevelRim.fR * specScale, 0.0f, 1.0f),
                std::clamp(baseBevel.fG * diff + pal.faceTop.fG * envScale + pal.bevelRim.fG * specScale, 0.0f, 1.0f),
                std::clamp(baseBevel.fB * diff + pal.faceTop.fB * envScale + pal.bevelRim.fB * specScale, 0.0f, 1.0f),
                1.0f,
            };
        }

        const SkColor4f albedoFront = LerpColor4f(pal.faceMid, pal.sideFront, 0.35f + 0.65f * sideShading);
        const SkColor4f baseCol = LerpColor4f(albedoFront, pal.sideBack, depthFrac * (0.45f + 0.55f * sideShading));
        const float ao = 1.0f - depthFrac * (0.38f * sideShading + 0.14f);
        const float diff = (0.18f + 0.54f * ndotl1 + 0.26f * ndotl2) * ao;
        const SkColor4f envTint = LerpColor4f(pal.sideFront, pal.faceTop, 0.65f);
        const float envScale = hdriEnv * pal.metallic * envIntensity * 0.55f * ao;
        const float specScale = (spec1 * 0.85f + spec2 * 0.45f) * (0.25f + 0.75f * bevelGloss) * envIntensity * ao;
        return {
            std::clamp(baseCol.fR * diff + envTint.fR * envScale + pal.bevelRim.fR * specScale, 0.0f, 1.0f),
            std::clamp(baseCol.fG * diff + envTint.fG * envScale + pal.bevelRim.fG * specScale, 0.0f, 1.0f),
            std::clamp(baseCol.fB * diff + envTint.fB * envScale + pal.bevelRim.fB * specScale, 0.0f, 1.0f),
            1.0f,
        };
    };

    for (const ResolvedGlyph& item : items) {
        const Glyph& g = *item.g;
        const float visAlpha = std::clamp(g.alpha, 0.0f, 1.0f);
        const float capH = g.proCapHeight > 1.0f ? g.proCapHeight : std::max(1.0f, textSize * 0.72f);
        const float effDepth = g.has3dPro ? (depth / 100.0f) * capH * 1.15f : 0.0f;
        const float bx = std::max(g.blur, g.blurX);
        const float by = std::max(g.blur, g.blurY);
        const bool needGlyphBlur = bx > 0.05f || by > 0.05f;
        const bool needAlphaLayer = visAlpha < 0.998f;
        const bool useLayer = needGlyphBlur || needAlphaLayer;

        if (useLayer) {
            SkRect devBox = g.matrix.mapRect(item.localBox.makeOutset(extraGeoOutset + effDepth * 1.15f, extraGeoOutset + effDepth * 1.15f));
            if (g.has3dPro && effDepth > 0.25f) {
                bool backBehind = false;
                const SkMatrix backM = computeSliceMatrix(g, effDepth, &backBehind);
                if (!backBehind) {
                    const SkRect backDev = backM.mapRect(item.localBox.makeOutset(extraGeoOutset, extraGeoOutset));
                    if (backDev.isFinite() && !backDev.isEmpty()) devBox.join(backDev);
                }
            }
            if (devBox.isFinite() && !devBox.isEmpty()) {
                devBox.outset(std::ceil(bx * 3.0f + 8.0f), std::ceil(by * 3.0f + 8.0f));
                SkPaint layerPaint;
                layerPaint.setAlphaf(visAlpha);
                if (needGlyphBlur) {
                    layerPaint.setImageFilter(SkImageFilters::Blur(bx, by, nullptr));
                }
                canvas->saveLayer(&devBox, &layerPaint);
            } else {
                canvas->saveLayerAlphaf(nullptr, visAlpha);
            }
        }
        const float shapeAlpha = useLayer ? 1.0f : visAlpha;

        if (!g.has3dPro || item.colored || !item.hasPath || (effDepth < 0.25f && bevelSize < 0.05f)) {
            if (bevel2Enabled && bevel2ZOffset >= 0.0f) drawBevel2Pass(item, true, shapeAlpha);
            drawFace(item, g.matrix, shapeAlpha, false);
            if (bevel2Enabled && bevel2ZOffset < 0.0f) drawBevel2Pass(item, false, shapeAlpha);
            if (useLayer) canvas->restore();
            continue;
        }

        const SkV4 pFront = g.proWorld.map(g.proGlyphCenter.fX, g.proGlyphCenter.fY, 0.0f, 1.0f);
        const SkV4 pBack = g.proWorld.map(g.proGlyphCenter.fX, g.proGlyphCenter.fY, effDepth, 1.0f);
        const bool frontFacesCamera = pBack.z >= pFront.z;

        const float focalLen = g.proFocalLen > 1.0f ? g.proFocalLen : 400.0f;
        const float bevExpand = bevelSize * std::clamp(capH / 54.0f, 0.75f, 2.5f);
        const float bevZ = effDepth > 0.25f
            ? std::min(effDepth * 0.44f, std::max(0.4f, bevExpand * (0.65f + 1.15f * bevelDepth)))
            : 0.0f;

        const std::vector<ProContour2D> contours = BuildProContours2D(item.path, capH, spikeBuster);
        std::vector<ProQuad3D> quads;
        quads.reserve(256);

        const float m00 = g.proWorld.rc(0, 0), m01 = g.proWorld.rc(0, 1), m02 = g.proWorld.rc(0, 2);
        const float m10 = g.proWorld.rc(1, 0), m11 = g.proWorld.rc(1, 1), m12 = g.proWorld.rc(1, 2);
        const float m20 = g.proWorld.rc(2, 0), m21 = g.proWorld.rc(2, 1), m22 = g.proWorld.rc(2, 2);
        const bool hasPreMat = !g.proPreMatrix.isIdentity();

        auto mapLocalPoint = [&](SkPoint pt2d, float zLocal, ProVec3* worldOut, SkPoint* screenOut) -> bool {
            SkPoint lp = {pt2d.fX + g.at.fX, pt2d.fY + g.at.fY};
            if (hasPreMat) lp = g.proPreMatrix.mapPoint(lp);
            const SkV4 w = g.proWorld.map(lp.fX, lp.fY, zLocal, 1.0f);
            if (!std::isfinite(w.x) || !std::isfinite(w.y) || !std::isfinite(w.z)) return false;
            const float denom = 1.0f + w.z * g.proInvDist;
            if (denom <= 0.04f) return false;
            *worldOut = {w.x, w.y, w.z};
            *screenOut = {
                g.proBlockCenter.fX + (w.x - g.proBlockCenter.fX) / denom,
                g.proBlockCenter.fY + (w.y - g.proBlockCenter.fY) / denom,
            };
            return true;
        };

        auto emitQuad = [&](SkPoint a2, float wA, float zA,
                            SkPoint b2, float wB, float zB,
                            SkPoint miterA, SkPoint miterB,
                            ProVec3 nLocal, bool isBevel, float depthFrac) {
            const SkPoint p0 = {a2.fX + miterA.fX * wA, a2.fY + miterA.fY * wA};
            const SkPoint p1 = {b2.fX + miterB.fX * wA, b2.fY + miterB.fY * wA};
            const SkPoint p2 = {b2.fX + miterB.fX * wB, b2.fY + miterB.fY * wB};
            const SkPoint p3 = {a2.fX + miterA.fX * wB, a2.fY + miterA.fY * wB};

            ProVec3 W0, W1, W2, W3;
            SkPoint S0, S1, S2, S3;
            if (!mapLocalPoint(p0, zA, &W0, &S0) ||
                !mapLocalPoint(p1, zA, &W1, &S1) ||
                !mapLocalPoint(p2, zB, &W2, &S2) ||
                !mapLocalPoint(p3, zB, &W3, &S3)) {
                return;
            }

            const ProVec3 wMid = {
                0.25f * (W0.x + W1.x + W2.x + W3.x),
                0.25f * (W0.y + W1.y + W2.y + W3.y),
                0.25f * (W0.z + W1.z + W2.z + W3.z),
            };
            const ProVec3 nWorld = ProNorm3({
                m00 * nLocal.x + m01 * nLocal.y + m02 * nLocal.z,
                m10 * nLocal.x + m11 * nLocal.y + m12 * nLocal.z,
                m20 * nLocal.x + m21 * nLocal.y + m22 * nLocal.z,
            });
            const ProVec3 V = g.proInvDist > 1e-6f
                ? ProNorm3({g.proBlockCenter.fX - wMid.x, g.proBlockCenter.fY - wMid.y, -focalLen - wMid.z})
                : ProVec3{0.0f, 0.0f, -1.0f};
            if (ProDot3(nWorld, V) < -0.02f) return;

            ProQuad3D q;
            q.s[0] = S0;
            q.s[1] = S1;
            q.s[2] = S2;
            q.s[3] = S3;
            q.avgZ = wMid.z;
            q.color = shadeQuad(nWorld, wMid, isBevel, depthFrac);
            quads.push_back(q);
        };

        for (const ProContour2D& c : contours) {
            const size_t n = c.pts.size();
            const float localBevW = c.isHole ? std::min(bevExpand, std::max(0.0f, c.minDim * 0.20f)) : bevExpand;
            const float slope = (localBevW > 0.05f && bevZ > 0.05f) ? (bevZ / localBevW) : 1.0f;
            const float curveBias = std::clamp(bevelCurve, -1.0f, 1.0f) * 0.14f;

            for (size_t i = 0; i < n; ++i) {
                const size_t j = (i + 1) % n;
                const SkPoint a = c.pts[i];
                const SkPoint b = c.pts[j];
                const SkPoint en = c.edgeNorm[i];
                const SkPoint mA = c.miterVec[i];
                const SkPoint mB = c.miterVec[j];

                if (bevZ > 0.04f || localBevW > 0.04f) {
                    if (bevelProfile == 1) {
                        const float wM = localBevW * std::clamp(0.68f + curveBias, 0.35f, 0.88f);
                        const float zM = bevZ * std::clamp(0.35f - curveBias * 0.5f, 0.15f, 0.65f);
                        const ProVec3 n1 = ProNorm3({en.fX * slope * 0.45f, en.fY * slope * 0.45f, -1.0f});
                        const ProVec3 n2 = ProNorm3({en.fX * slope * 1.45f, en.fY * slope * 1.45f, -1.0f});
                        emitQuad(a, 0.0f, 0.0f, b, wM, zM, mA, mB, n1, true, 0.0f);
                        emitQuad(a, wM, zM, b, localBevW, bevZ, mA, mB, n2, true, 0.0f);
                    } else if (bevelProfile == 2) {
                        const float w1 = localBevW * 0.45f;
                        const float w2 = localBevW * 0.78f;
                        const float z1 = bevZ * 0.45f;
                        const float z2 = bevZ * 0.50f;
                        const ProVec3 n1 = ProNorm3({en.fX * slope * 1.15f, en.fY * slope * 1.15f, -1.0f});
                        const ProVec3 n2 = ProNorm3({en.fX * slope * 0.22f, en.fY * slope * 0.22f, -1.0f});
                        const ProVec3 n3 = ProNorm3({en.fX * slope * 1.25f, en.fY * slope * 1.25f, -1.0f});
                        emitQuad(a, 0.0f, 0.0f, b, w1, z1, mA, mB, n1, true, 0.0f);
                        emitQuad(a, w1, z1, b, w2, z2, mA, mB, n2, true, 0.0f);
                        emitQuad(a, w2, z2, b, localBevW, bevZ, mA, mB, n3, true, 0.0f);
                    } else if (bevelProfile == 3) {
                        const float wM = localBevW * std::clamp(0.32f + curveBias * 0.5f, 0.15f, 0.55f);
                        const float zM = bevZ * std::clamp(0.65f - curveBias * 0.5f, 0.35f, 0.85f);
                        const ProVec3 n1 = ProNorm3({en.fX * slope * 1.60f, en.fY * slope * 1.60f, -1.0f});
                        const ProVec3 n2 = ProNorm3({en.fX * slope * 0.40f, en.fY * slope * 0.40f, -1.0f});
                        emitQuad(a, 0.0f, 0.0f, b, wM, zM, mA, mB, n1, true, 0.0f);
                        emitQuad(a, wM, zM, b, localBevW, bevZ, mA, mB, n2, true, 0.0f);
                    } else {
                        const ProVec3 nB = ProNorm3({en.fX * slope, en.fY * slope, -1.0f});
                        emitQuad(a, 0.0f, 0.0f, b, localBevW, bevZ, mA, mB, nB, true, 0.0f);
                    }
                }

                if (effDepth > bevZ + 0.15f) {
                    const ProVec3 nSide = {en.fX, en.fY, 0.0f};
                    const float midZ = 0.5f * (bevZ + effDepth);
                    emitQuad(a, localBevW, bevZ, b, localBevW, midZ, mA, mB, nSide, false, 0.25f);
                    emitQuad(a, localBevW, midZ, b, localBevW, effDepth, mA, mB, nSide, false, 0.80f);
                }
            }
        }

        std::stable_sort(quads.begin(), quads.end(), [](const ProQuad3D& a, const ProQuad3D& b) {
            return a.avgZ > b.avgZ;
        });

        auto drawQuads = [&]() {
            SkPaint qpPaint;
            qpPaint.setAntiAlias(true);
            qpPaint.setStyle(SkPaint::kStrokeAndFill_Style);
            qpPaint.setStrokeWidth(0.45f);
            qpPaint.setStrokeJoin(SkPaint::kBevel_Join);
            for (const ProQuad3D& q : quads) {
                SkPathBuilder qb;
                qb.moveTo(q.s[0]);
                qb.lineTo(q.s[1]);
                qb.lineTo(q.s[2]);
                qb.lineTo(q.s[3]);
                qb.close();
                qpPaint.setColor4f(q.color);
                canvas->drawPath(qb.detach(), qpPaint);
            }
        };

        if (frontFacesCamera) {
            if (bevel2Enabled && bevel2ZOffset >= 0.0f) drawBevel2Pass(item, true, shapeAlpha);
            drawQuads();
            drawFace(item, g.matrix, shapeAlpha, false);
            if (bevel2Enabled && bevel2ZOffset < 0.0f) drawBevel2Pass(item, false, shapeAlpha);
        } else {
            if (bevel2Enabled && bevel2ZOffset < 0.0f) drawBevel2Pass(item, false, shapeAlpha);
            drawFace(item, g.matrix, shapeAlpha, false);
            drawQuads();
            bool backBehind = false;
            const SkMatrix backMat = computeSliceMatrix(g, effDepth, &backBehind);
            if (!backBehind) drawFace(item, backMat, shapeAlpha, true);
            if (bevel2Enabled && bevel2ZOffset >= 0.0f) drawBevel2Pass(item, true, shapeAlpha);
        }

        if (useLayer) {
            canvas->restore();
        }
    }

    if (opacity < 1.0f) canvas->restore();
}

bool OnPathBounds(const Layer& layer, float t, SkRect* bounds) {
    if (!PathEffect(layer)) return false;
    SkRect placed = SkRect::MakeEmpty();
    for (const Glyph& g : Animate(layer, t, ProjectFps())) {
        SkRect box = g.piece.getBounds();
        if (g.part < 0) g.font.getBounds({&g.id, 1}, {&box, 1}, nullptr);
        placed.join(g.matrix.mapRect(box.makeOffset(g.at.fX, g.at.fY)));
    }
    if (placed.isEmpty() || !placed.isFinite()) return false;
    *bounds = placed.makeOutset(2, 2);
    return true;
}

void DrawGlyphs(SkCanvas* canvas, const std::vector<Glyph>& glyphs, SkColor4f color, TextPart part, float textSize) {
    const float opacity = color.fA;
    color.fA = 1;
    if (opacity < 1) canvas->saveLayerAlphaf(nullptr, opacity);
    const sk_sp<SkColorFilter> plain = SkColorFilters::Blend(color, nullptr, SkBlendMode::kSrcIn);
    for (const Glyph& g : glyphs) {
        if (!(g.alpha > 0.002f)) continue;
        const bool colored = Colored(g.font, g.id);
        if (part != TextPart::kAll && colored != (part == TextPart::kColor)) continue;

        const bool hasStroke = g.strokeModified && g.strokeWidth > 0.05f && g.strokeAlpha > 0.002f && !colored;
        const float fillVisAlpha = std::clamp(g.alpha * g.fillAlpha, 0.0f, 1.0f);
        const bool hasFill = fillVisAlpha > 0.002f;
        if (!hasFill && !hasStroke) continue;

        SkPaint paint;
        paint.setAntiAlias(true);
        if (colored) {
            paint.setColor4f(color);
            if (g.tint.fA > 0) paint.setColorFilter(SkColorFilters::Blend(g.tint, nullptr, SkBlendMode::kSrcATop));
        } else if (g.fillModified) {
            SkColor4f fc = g.fillRgb;
            fc.fA = 1.0f;
            paint.setColorFilter(SkColorFilters::Blend(fc, nullptr, SkBlendMode::kSrcIn));
        } else if (g.tint.fA > 0) {
            SkColor4f mixed = Blend(color, g.tint);
            mixed.fA = 1;
            paint.setColorFilter(SkColorFilters::Blend(mixed, nullptr, SkBlendMode::kSrcIn));
        } else {
            paint.setColorFilter(plain);
        }

        auto drawStrokeFor = [&](SkCanvas* c, float strokeAlphaScale) {
            if (!hasStroke) return;
            std::optional<SkPath> pathOpt;
            const SkPath* strokePath = nullptr;
            if (g.part >= 0) {
                strokePath = &g.piece;
            } else {
                pathOpt = g.font.getPath(g.id);
                if (pathOpt && !pathOpt->isEmpty()) strokePath = &(*pathOpt);
            }
            if (!strokePath || strokePath->isEmpty()) return;
            SkPaint sp;
            sp.setAntiAlias(true);
            sp.setStyle(SkPaint::kStroke_Style);
            sp.setStrokeJoin(SkPaint::kRound_Join);
            sp.setStrokeCap(SkPaint::kRound_Cap);
            sp.setStrokeWidth(g.strokeWidth);
            SkColor4f sc = g.strokeRgb;
            sc.fA = std::clamp(g.strokeAlpha * strokeAlphaScale, 0.0f, 1.0f);
            sp.setColor4f(sc);
            if (g.blur > 0.05f) sp.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, g.blur));
            c->save();
            c->translate(g.at.fX, g.at.fY);
            c->drawPath(*strokePath, sp);
            c->restore();
        };

        auto drawGlyphShape = [&](SkCanvas* c, const SkPaint& p) {
            if (g.part >= 0) {
                c->translate(g.at.fX, g.at.fY);
                c->drawPath(g.piece, p);
            } else {
                c->drawGlyphs({&g.id, 1}, {&g.at, 1}, {0, 0}, g.font, p);
            }
        };

        auto computeLocalBox = [&]() -> SkRect {
            SkRect localBox = g.part >= 0 ? g.piece.getBounds().makeOffset(g.at.fX, g.at.fY) : g.bounds;
            if (!localBox.isFinite() || localBox.isEmpty()) {
                const float fallbackSz = std::max(12.0f, g.advance);
                localBox = SkRect::MakeXYWH(g.at.fX - fallbackSz * 0.5f, g.at.fY - fallbackSz, std::max(fallbackSz, g.advance), fallbackSz * 1.4f);
            }
            if (hasStroke) localBox.outset(g.strokeWidth, g.strokeWidth);
            return localBox;
        };

        const bool hasClip = g.clipRect.isFinite() && !g.clipRect.isEmpty();
        if (hasClip) {
            canvas->save();
            canvas->clipRect(g.clipRect);
        }

        const float bx = std::max(g.blur, g.blurX), by = std::max(g.blur, g.blurY);
        if (g.glowAmount > 0.001f && hasFill) {
            const float glowSigma = std::max(2.0f, textSize * (0.14f + 0.22f * std::min(g.glowAmount, 2.0f)));
            const float glowVisAlpha = std::clamp(fillVisAlpha * g.glowColor.fA * std::min(g.glowAmount, 2.0f) * 0.65f, 0.0f, 1.0f);
            if (glowVisAlpha > 0.002f) {
                SkPaint glowPaint;
                glowPaint.setAntiAlias(true);
                if (colored) {
                    glowPaint.setColor4f(g.glowColor);
                } else {
                    SkColor4f gc = g.glowColor;
                    gc.fA = 1.0f;
                    glowPaint.setColorFilter(SkColorFilters::Blend(gc, nullptr, SkBlendMode::kSrcIn));
                }
                const float gbx = std::hypot(bx, glowSigma);
                const float gby = std::hypot(by, glowSigma);
                if (g.matrix.hasPerspective() || std::fabs(gbx - gby) > 0.1f || colored) {
                    SkRect devBox = g.matrix.mapRect(computeLocalBox());
                    if (devBox.isFinite() && !devBox.isEmpty()) {
                        devBox.outset(std::ceil(3.0f * gbx + 4.0f), std::ceil(3.0f * gby + 4.0f));
                        glowPaint.setAlphaf(1.0f);
                        SkPaint blurPaint;
                        blurPaint.setAlphaf(glowVisAlpha);
                        blurPaint.setImageFilter(SkImageFilters::Blur(gbx, gby, nullptr));
                        canvas->saveLayer(&devBox, &blurPaint);
                        canvas->save();
                        canvas->concat(g.matrix);
                        drawGlyphShape(canvas, glowPaint);
                        canvas->restore();
                        canvas->restore();
                    }
                } else {
                    glowPaint.setAlphaf(glowVisAlpha);
                    glowPaint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, gbx));
                    canvas->save();
                    canvas->concat(g.matrix);
                    drawGlyphShape(canvas, glowPaint);
                    canvas->restore();
                }
            }
        }

        const bool needLayerBlur = bx > 0.05f || by > 0.05f;
        const bool anisoOrPerspBlur = needLayerBlur && (std::fabs(bx - by) > 0.05f || g.matrix.hasPerspective() || g.blurX > 0.05f || g.blurY > 0.05f);
        if (anisoOrPerspBlur) {
            SkRect devBox = g.matrix.mapRect(computeLocalBox());
            if (devBox.isFinite() && !devBox.isEmpty()) {
                devBox.outset(std::ceil(3.0f * bx + 4.0f), std::ceil(3.0f * by + 4.0f));
                paint.setAlphaf(std::clamp(g.fillAlpha, 0.0f, 1.0f));
                SkPaint blurPaint;
                blurPaint.setAlphaf(std::min(g.alpha, 1.0f));
                blurPaint.setImageFilter(SkImageFilters::Blur(bx, by, nullptr));
                canvas->saveLayer(&devBox, &blurPaint);
                canvas->save();
                canvas->concat(g.matrix);
                drawStrokeFor(canvas, 1.0f);
                if (hasFill) drawGlyphShape(canvas, paint);
                canvas->restore();
                canvas->restore();
            }
        } else {
            paint.setAlphaf(std::min(fillVisAlpha, 1.0f));
            if (g.blur > 0.05f && colored) paint.setImageFilter(SkImageFilters::Blur(g.blur, g.blur, nullptr));
            else if (g.blur > 0.05f) paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, g.blur));
            canvas->save();
            canvas->concat(g.matrix);
            drawStrokeFor(canvas, std::min(g.alpha, 1.0f));
            if (hasFill) drawGlyphShape(canvas, paint);
            canvas->restore();
        }
        if (hasClip) canvas->restore();
    }
    if (opacity < 1) canvas->restore();
}
}
bool TextEffect(const std::string& id) {
    return std::any_of(std::begin(kTextIds), std::end(kTextIds), [&](const char* k) { return id == k; });
}
bool TextAnimated(const Layer& layer) {
    if (!layer.text) return false;
    if (layer.textAnim && std::any_of(layer.textAnim->animators.begin(), layer.textAnim->animators.end(),
                                      [](const TextAnimator& a) { return a.enabled; })) {
        return true;
    }
    return std::any_of(layer.effects.begin(), layer.effects.end(), [](const LayerEffect& e) {
        return !e.hidden && TextEffect(e.id) && e.id != "absent.fontweight" && e.id != "absent.textspacing";
    });
}
bool TextAnimatorHandlesStroke(const Layer& layer) {
    if (!layer.text || !layer.textAnim) return false;
    for (const TextAnimator& a : layer.textAnim->animators) {
        if (!a.enabled) continue;
        if (a.hasStrokeWidth || a.hasStrokeColor || a.hasStrokeHue || a.hasStrokeSaturation || a.hasStrokeBrightness || a.hasStrokeOpacity) {
            return true;
        }
    }
    return false;
}
SkVector TextPresetsPad(const Layer& layer, float t) {
    const LayerEffect* tp = layer.effect("absent.textpresets");
    if (!tp || tp->hidden || !layer.text) return {0.0f, 0.0f};
    const float textSize = std::max(1.0f, layer.text->size);
    const int preset = Choice(*tp, "preset", t, 0, 15);
    const float intensity = std::clamp(tp->value("intensity", t, 1.0f), 0.0f, 2.0f);
    const float blur = std::clamp(tp->value("blurAmount", t, 12.0f), 0.0f, 30.0f);
    const float glow = std::clamp(tp->value("glowAmount", t, 0.40f), 0.0f, 2.0f);
    const float extraGlow = (preset == 6 || preset == 9 || preset == 13 || preset == 14) ? 1.1f * intensity : 0.0f;
    const float glowSigma = (glow + extraGlow > 0.001f) ? std::max(2.0f, textSize * (0.14f + 0.22f * std::min(glow + extraGlow, 2.0f))) : 0.0f;
    float padX = glowSigma * 2.5f;
    float padY = glowSigma * 2.5f;
    if (preset == 0 || preset == 1 || preset == 3 || preset == 4 || preset == 5 || preset == 10) {
        padX += blur * 2.2f;
        padY += blur * 2.2f;
    }
    if (preset == 4) {
        padX += textSize * 0.55f * intensity;
        padY += textSize * 0.55f * intensity;
    } else if (preset == 5 || preset == 10) {
        padX += textSize * 2.5f * intensity;
    } else if (preset == 6 || preset == 7) {
        padY += textSize * 0.65f * intensity;
    } else if (preset == 8) {
        padY += textSize * 0.30f * intensity;
    } else if (preset == 1 || preset == 12) {
        padY += textSize * 1.05f * intensity;
    }
    return {std::min(1600.0f, padX + 8.0f), std::min(1600.0f, padY + 8.0f)};
}
SkVector Text3DProPad(const Layer& layer, float t) {
    const LayerEffect* pro = layer.effect("absent.text3dpro");
    if (!pro || pro->hidden || !layer.text) return {0.0f, 0.0f};
    const float textSize = std::max(1.0f, layer.text->size);
    const float depth = std::clamp(pro->value("depth", t, 48.0f), 0.0f, 120.0f);
    const float glow = std::clamp(pro->value("glowBloom", t, 0.0f), 0.0f, 2.0f);
    const float bevelSize = std::max(0.0f, pro->value("bevelSize", t, 2.5f));
    const float expandEdges = std::max(0.0f, pro->value("expandEdges", t, 0.0f));
    const bool hollow = pro->value("hollowOutline", t, 0.0f) >= 0.5f;
    const float outlineW = hollow ? std::max(0.0f, pro->value("outlineWidth", t, 4.0f)) : 0.0f;
    const bool b2On = pro->value("bevel2Enabled", t, 1.0f) >= 0.5f;
    const float b2Expand = b2On ? std::max(0.0f, pro->value("bevel2Expand", t, 3.0f)) : 0.0f;
    const float b2Z = b2On ? std::fabs(pro->value("bevel2ZOffset", t, 6.0f)) : 0.0f;
    const float b2Glow = b2On ? std::clamp(pro->value("bevel2Glow", t, 0.0f), 0.0f, 2.0f) : 0.0f;
    const float scatter = std::clamp(pro->value("multiObjectScatter", t, 0.0f), 0.0f, 1.0f);
    const int deformMode = Choice(*pro, "deformMode", t, 0, 4);
    const float deformAmt = deformMode != 0 ? std::fabs(pro->value("deformAmount", t, 0.0f)) * 0.01f : 0.0f;
    const int morphMode = Choice(*pro, "morphMode", t, 0, 4);
    const float spread = std::fabs(std::clamp(pro->value("letterSpread", t, 0.0f), -0.5f, 2.0f));
    const float moveX = std::fabs(pro->value("letterMoveX", t, 0.0f));
    const float moveY = std::fabs(pro->value("letterMoveY", t, 0.0f));
    const float moveZ = std::fabs(pro->value("letterMoveZ", t, 0.0f));
    const int motion = Choice(*pro, "motion", t, 0, 8);
    const float glowSigma = glow > 0.001f ? std::max(3.0f, textSize * (0.18f + 0.30f * glow)) : 0.0f;
    const float b2Sigma = b2Glow > 0.001f ? std::max(1.8f, textSize * (0.06f + 0.14f * b2Glow)) : 0.0f;
    const float effDepthPad = (depth / 100.0f) * textSize * 1.15f;
    const float geoPad = bevelSize * 2.5f + expandEdges + outlineW + b2Expand + b2Z * 0.65f;
    const float motionPad = (motion > 0 || morphMode > 0) ? textSize * 3.2f : 0.0f;
    const float scatterPad = scatter * textSize * 2.4f;
    const float deformPad = deformAmt * textSize * 1.4f;
    const float spreadPad = spread * std::max(layer.text->width, textSize * 2.5f) * 0.65f;
    const float padX = effDepthPad + std::max(glowSigma, b2Sigma) * 3.0f + geoPad + moveX + moveZ * 0.65f + spreadPad + motionPad + scatterPad + deformPad + textSize * 0.95f + 12.0f;
    const float padY = effDepthPad + std::max(glowSigma, b2Sigma) * 3.0f + geoPad + moveY + moveZ * 0.65f + spreadPad * 0.45f + motionPad + scatterPad + deformPad + textSize * 0.95f + 12.0f;
    return {std::min(1600.0f, padX), std::min(1600.0f, padY)};
}
SkVector TextAnimatorPad(const Layer& layer, float t) {
    if (!layer.text || !layer.textAnim) return {0.0f, 0.0f};
    const auto& cfg = *layer.textAnim;
    const float textSize = std::max(1.0f, layer.text->size);
    float posX = 0.0f, posY = 0.0f, maxScaleX = 1.0f, maxScaleY = 1.0f;
    float blurX = 0.0f, blurY = 0.0f, trackPad = 0.0f, linePad = 0.0f, strokePad = 0.0f;
    bool found = false;
    for (const TextAnimator& a : cfg.animators) {
        if (!a.enabled) continue;
        found = true;
        float wMax = 1.0f;
        for (const TextSelector& s : a.selectors) {
            if (s.kind == TextSelector::Kind::Wiggly) {
                wMax = std::max(wMax, std::max(std::fabs(s.maxAmount.get(0, t, 1.0f)), std::fabs(s.minAmount.get(0, t, -1.0f))));
            }
        }
        if (a.hasPosition) {
            posX += std::fabs(a.position.get(0, t, 0.0f)) * wMax;
            posY += std::fabs(a.position.get(1, t, 0.0f)) * wMax;
            if (cfg.perCharacter3D) {
                const float pz = std::fabs(a.position.get(2, t, 0.0f)) * wMax;
                posX += pz * 0.5f;
                posY += pz * 0.5f;
            }
        }
        if (a.hasAnchorPoint) {
            posX += std::fabs(a.anchorPoint.get(0, t, 0.0f)) * wMax;
            posY += std::fabs(a.anchorPoint.get(1, t, 0.0f)) * wMax;
            if (cfg.perCharacter3D) {
                const float az = std::fabs(a.anchorPoint.get(2, t, 0.0f)) * wMax;
                posX += az * 0.5f;
                posY += az * 0.5f;
            }
        }
        if (a.hasScale) {
            maxScaleX *= std::max(1.0f, 1.0f + std::fabs(a.scale.get(0, t, 1.0f) - 1.0f) * wMax);
            maxScaleY *= std::max(1.0f, 1.0f + std::fabs(a.scale.get(1, t, 1.0f) - 1.0f) * wMax);
        }
        if (a.hasBlur) {
            blurX += 3.0f * std::max(0.0f, a.blur.get(0, t, 0.0f)) * 0.45f * std::min(wMax, 2.0f);
            blurY += 3.0f * std::max(0.0f, a.blur.get(1, t, 0.0f)) * 0.45f * std::min(wMax, 2.0f);
        }
        if (a.hasTracking) trackPad += std::fabs(a.tracking.get(0, t, 0.0f)) * 4.0f * wMax;
        if (a.hasLineSpacing) linePad += std::fabs(a.lineSpacing.get(0, t, 0.0f)) * 2.0f * wMax;
        if (a.hasStrokeWidth) strokePad += std::max(0.0f, a.strokeWidth.get(0, t, 0.0f)) * wMax;
    }
    if (!found) return {0.0f, 0.0f};
    const float perspPad = cfg.perCharacter3D ? textSize * 0.75f : 0.0f;
    const float padX = std::min(1600.0f, posX + textSize * std::max(0.0f, maxScaleX - 1.0f) * 0.75f + blurX + trackPad + strokePad + perspPad + 16.0f);
    const float padY = std::min(1600.0f, posY + textSize * std::max(0.0f, maxScaleY - 1.0f) * 0.90f + blurY + linePad + strokePad + perspPad + 16.0f);
    return {padX, padY};
}
SkPath TextGlyphPath(const Layer& layer, float t, int fps) {
    auto& text = *layer.text;
    layout(text);
    SkPathBuilder b;
    if (TextAnimated(layer)) {
        for (const Glyph& g : Animate(layer, t, fps)) {
            if (!(g.alpha > 0.002f) || Colored(g.font, g.id)) continue;
            SkMatrix m = SkMatrix::Translate(g.at.fX, g.at.fY);
            m.postConcat(g.matrix);
            if (g.part >= 0) b.addPath(g.piece, m);
            else if (auto path = g.font.getPath(g.id)) b.addPath(*path, m);
        }
        return b.detach();
    }
    EachGlyph(text, [&](const SkFont& font, SkGlyphID glyph, float x, float y) {
        if (Colored(font, glyph)) return;
        if (auto path = font.getPath(glyph)) b.addPath(*path, SkMatrix::Translate(x, y));
    });
    return b.detach();
}
std::vector<SkPath> TextGlyphPaths(const Layer& layer, float t, int fps) {
    std::vector<SkPath> out;
    if (!layer.text) return out;
    auto& text = *layer.text;
    layout(text);
    if (TextAnimated(layer)) {
        for (const Glyph& g : Animate(layer, t, fps)) {
            if (!(g.alpha > 0.002f) || Colored(g.font, g.id)) continue;
            SkMatrix m = SkMatrix::Translate(g.at.fX, g.at.fY);
            m.postConcat(g.matrix);
            SkPath p;
            if (g.part >= 0) {
                p = g.piece.makeTransform(m);
            } else if (auto path = g.font.getPath(g.id)) {
                p = path->makeTransform(m);
            }
            if (!p.isEmpty()) out.push_back(std::move(p));
        }
        return out;
    }
    EachGlyph(text, [&](const SkFont& font, SkGlyphID glyph, float x, float y) {
        if (Colored(font, glyph)) return;
        if (auto path = font.getPath(glyph)) {
            SkPath p = path->makeTransform(SkMatrix::Translate(x, y));
            if (!p.isEmpty()) out.push_back(std::move(p));
        }
    });
    return out;
}
SkPath TextHitPath(const Layer& layer, float t) {
    layout(*layer.text);
    if (!PathEffect(layer)) return TextPath(layer, t);
    SkPathBuilder b;
    for (const Glyph& g : Animate(layer, t, ProjectFps())) {
        if (!(g.alpha > 0.002f)) continue;
        SkFontMetrics metrics;
        g.font.getMetrics(&metrics);
        SkPoint q[4];
        SkRect::MakeLTRB(g.at.fX, g.at.fY + metrics.fAscent, g.at.fX + g.advance, g.at.fY + metrics.fDescent).toQuad(q);
        g.matrix.mapPoints(q);
        if ((q[1] - q[0]).cross(q[2] - q[1]) < 0) std::swap(q[1], q[3]);
        b.addPolygon({q, 4}, true);
    }
    SkPath path = b.detach();
    return path.isEmpty() ? TextPath(layer, t) : path;
}
sk_sp<SkImageFilter> AlightLift(const SkMatrix& m, SkPoint at) {
    if (!m.isScaleTranslate() || m.getScaleY() == 0) return nullptr;
    const float y = m.mapPoint(at).fY, lift = y - std::floor(y + 0.5f);
    if (std::fabs(lift) < 0.01f) return nullptr;
    return SkImageFilters::MatrixTransform(SkMatrix::Translate(0, lift / m.getScaleY()), SkSamplingOptions(SkFilterMode::kLinear), nullptr);
}
sk_sp<SkColorFilter> AlightEdges() {
    static const sk_sp<SkColorFilter> filter = SkRuntimeEffect::MakeForColorFilter(SkString("half4 main(half4 c) { return half4(c.rgb * c.a, c.a); }")).effect->makeColorFilter(nullptr);
    return filter;
}
void DrawText(SkCanvas* canvas, const Layer& layer, float t, const SkPaint& paint, int fps, TextPart part) {
    auto& text = *layer.text;
    layout(text);
    if (const LayerEffect* e = layer.effect("absent.drawingprogress"); e && e->value("style", t, 0) >= 0.5f &&
        (e->value("start", t, 0) > 0 || e->value("end", t, 1) < 1)) {
        if (part == TextPart::kColor) return;
        SkPaint fill(paint);
        fill.setStyle(SkPaint::kFill_Style);
        fill.setAntiAlias(true);
        canvas->drawPath(DrawingProgressPath(layer, TextGlyphPath(layer, t, fps), t), fill);
        return;
    }
    if (TextAnimated(layer)) {
        std::string shown;
        const std::vector<Glyph> glyphs = Animate(layer, t, fps, &shown);
        if (const LayerEffect* ransom = RansomEffect(layer)) {
            DrawRansomNote(canvas, layer, *ransom, glyphs, shown, t, paint.getColor4f(), fps, part);
            return;
        }
        if (const LayerEffect* pro = Text3DProEffect(layer)) {
            DrawText3DPro(canvas, layer, *pro, glyphs, t, paint.getColor4f(), part);
            return;
        }
        const bool alight = layer.alight && part != TextPart::kColor;
        if (alight) {
            SkPaint edges;
            edges.setColorFilter(AlightEdges());
            if (text.androidLayout && !glyphs.empty()) edges.setImageFilter(AlightLift(canvas->getTotalMatrix(), glyphs[0].matrix.mapPoint(glyphs[0].at)));
            canvas->saveLayer(nullptr, &edges);
        }
        const float textSize = std::max(1.0f, text.size);
        DrawGlyphs(canvas, glyphs, paint.getColor4f(), alight && part == TextPart::kAll ? TextPart::kPlain : part, textSize);
        if (alight) canvas->restore();
        if (alight && part == TextPart::kAll) DrawGlyphs(canvas, glyphs, paint.getColor4f(), TextPart::kColor, textSize);
        return;
    }
    if (part != TextPart::kColor) {
        SkPaint tint;
        const sk_sp<SkColorFilter> color = SkColorFilters::Blend(paint.getColor4f(), nullptr, SkBlendMode::kSrcIn);
        tint.setColorFilter(layer.alight ? AlightEdges()->makeComposed(color) : color);
        if (text.androidLayout) {
            SkPoint first = {0, 0};
            bool found = false;
            EachGlyph(text, [&](const SkFont&, SkGlyphID, float x, float y) {
                if (!found) first = {x, y};
                found = true;
            });
            if (found) tint.setImageFilter(AlightLift(canvas->getTotalMatrix(), first));
        }
        const float scale = canvas->getTotalMatrix().getMinScale();
        if (scale > 0) {
            const float room = 2 / scale;
            const SkRect area = InkBounds(text).makeOutset(room, room);
            canvas->saveLayer(&area, &tint);
        } else {
            canvas->saveLayer(nullptr, &tint);
        }
        SkPaint white;
        white.setColor(SK_ColorWHITE);
        DrawRuns(canvas, text, false, white);
        canvas->restore();
    }
    if (part != TextPart::kPlain) DrawRuns(canvas, text, true, paint);
}
sk_sp<SkTypeface> MonoFace(int32_t character) {
    static const sk_sp<SkTypeface> mono = [] {
        for (const char* family : {"monospace", "Menlo", "Courier New"}) {
            if (sk_sp<SkTypeface> face = systemFonts()->matchFamilyStyle(family, SkFontStyle())) return face;
        }
        return systemFonts()->legacyMakeTypeface(nullptr, SkFontStyle());
    }();
    if (!mono || mono->unicharToGlyph(character)) return mono;
    static std::mutex lock;
    static std::map<int32_t, sk_sp<SkTypeface>> fallbacks;
    std::lock_guard<std::mutex> hold(lock);
    if (fallbacks.size() >= 1024) fallbacks.clear();
    auto [entry, fresh] = fallbacks.try_emplace(character, mono);
    if (fresh) {
        if (sk_sp<SkTypeface> face = systemFonts()->matchFamilyStyleCharacter("monospace", SkFontStyle(), nullptr, 0, character)) entry->second = face;
    }
    return entry->second;
}
SkRect TextInkBounds(const Layer& layer) {
    auto& text = *layer.text;
    layout(text);
    if (const LayerEffect* ransom = RansomEffect(layer)) {
        SkRect out = InkBounds(text);
        const float maxOff = std::max(0.0f, ransom->value("maxOffset", 0.0f, 6.0f));
        const float scaleVar = std::max(0.0f, ransom->value("scaleVariation", 0.0f, 0.15f));
        const float pad = maxOff + text.size * 0.75f * (1.0f + scaleVar) * 1.35f;
        for (const Glyph& g : Animate(layer, 0.0f, ProjectFps())) {
            SkRect b = g.bounds.isFinite() && !g.bounds.isEmpty() ? g.bounds : SkRect::MakeXYWH(g.at.fX, g.at.fY - text.size, std::max(text.size * 0.6f, g.advance), text.size);
            b = g.matrix.mapRect(b).makeOutset(pad, pad);
            if (b.isFinite() && !b.isEmpty()) out.join(b);
        }
        return out;
    }
    return InkBounds(text);
}
std::vector<SkRect> TextGlyphBounds(const Layer& layer, float t, int fps) {
    std::vector<SkRect> out;
    if (!layer.text) return out;
    auto& text = *layer.text;
    layout(text);
    if (TextAnimated(layer)) {
        for (const Glyph& g : Animate(layer, t, fps)) {
            if (!(g.alpha > 0.002f)) continue;
            SkRect b = g.bounds;
            if (!b.isFinite() || b.isEmpty()) continue;
            if (!g.matrix.isIdentity()) {
                SkMatrix m = SkMatrix::Translate(g.at.fX, g.at.fY);
                m.postConcat(g.matrix);
                m.postTranslate(-g.at.fX, -g.at.fY);
                b = m.mapRect(b);
            }
            if (b.isFinite() && !b.isEmpty()) out.push_back(b);
        }
        return out;
    }
    EachGlyph(text, [&](const SkFont& font, SkGlyphID glyph, float x, float y) {
        SkRect bounds;
        font.getBounds({&glyph, 1}, {&bounds, 1}, nullptr);
        bounds.offset(x, y);
        if (bounds.isFinite() && !bounds.isEmpty()) out.push_back(bounds);
    });
    return out;
}
bool FontOpens(const void* data, size_t size, int faces) {
    const sk_sp<SkData> bytes = SkData::MakeWithCopy(data, size);
    for (int i = 0; i < faces; i++) {
        const sk_sp<SkTypeface> face = FileFonts(systemFonts())->makeFromData(bytes, i);
        if (!face || face->countGlyphs() <= 0) return false;
    }
    return faces > 0;
}
void SetAssetRoot(const std::string& dir) {
    std::lock_guard<std::mutex> lock(gRansomAssetMutex);
    gRansomAssetRoot = dir;
}
#ifdef __ANDROID__
void SetAndroidAssetManager(void* mgr) {
    std::lock_guard<std::mutex> lock(gRansomAssetMutex);
    gRansomAssetManager = static_cast<AAssetManager*>(mgr);
}
#endif
bool ReadAssetBytes(const std::string& relPath, std::vector<uint8_t>& out) {
    out.clear();
    std::string root;
#ifdef __ANDROID__
    AAssetManager* mgr = nullptr;
#endif
    {
        std::lock_guard<std::mutex> lock(gRansomAssetMutex);
        root = gRansomAssetRoot;
#ifdef __ANDROID__
        mgr = gRansomAssetManager;
#endif
    }
    if (!root.empty()) {
        if (sk_sp<SkData> d = SkData::MakeFromFileName((root + "/" + relPath).c_str())) {
            const uint8_t* p = d->bytes();
            out.assign(p, p + d->size());
            return !out.empty();
        }
    }
#ifdef __ANDROID__
    if (mgr) {
        AAsset* asset = AAssetManager_open(mgr, relPath.c_str(), AASSET_MODE_BUFFER);
        if (asset) {
            const off64_t len = AAsset_getLength64(asset);
            if (len > 0 && len <= 16LL * 1024LL * 1024LL) {
                out.resize(static_cast<size_t>(len));
                const int read = AAsset_read(asset, out.data(), static_cast<size_t>(len));
                if (static_cast<off64_t>(read) == len) {
                    AAsset_close(asset);
                    return true;
                }
                out.clear();
            }
            AAsset_close(asset);
        }
    }
#endif
    return false;
}
bool ReadAssetText(const std::string& relPath, std::string& out) {
    out.clear();
    std::vector<uint8_t> bytes;
    if (!ReadAssetBytes(relPath, bytes)) return false;
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}
void TrimRansomCache() {
    RansomCache().clear();
}
}
