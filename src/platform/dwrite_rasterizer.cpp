#ifdef _WIN32

#include "dwrite_rasterizer.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace prismaui {

namespace {

std::wstring utf8_to_wide_dw(const std::string& s) {
    if (s.empty()) return L"Segoe UI";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

class MemoryFontStream final : public IDWriteFontFileStream {
public:
    explicit MemoryFontStream(std::shared_ptr<std::vector<uint8_t>> bytes)
        : bytes_(std::move(bytes)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteFontFileStream)) {
            *ppvObject = static_cast<IDWriteFontFileStream*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_count_;
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE ReadFileFragment(const void** fragmentStart, UINT64 fileOffset,
                                               UINT64 fragmentSize, void** fragmentContext) override {
        if (!fragmentStart || !fragmentContext || !bytes_) return E_INVALIDARG;
        if (fileOffset > bytes_->size() || fragmentSize > bytes_->size() - fileOffset) {
            *fragmentStart = nullptr;
            *fragmentContext = nullptr;
            return E_FAIL;
        }
        *fragmentStart = bytes_->data() + static_cast<size_t>(fileOffset);
        *fragmentContext = nullptr;
        return S_OK;
    }

    void STDMETHODCALLTYPE ReleaseFileFragment(void* /*fragmentContext*/) override {}

    HRESULT STDMETHODCALLTYPE GetFileSize(UINT64* fileSize) override {
        if (!fileSize || !bytes_) return E_INVALIDARG;
        *fileSize = static_cast<UINT64>(bytes_->size());
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetLastWriteTime(UINT64* lastWriteTime) override {
        if (!lastWriteTime) return E_INVALIDARG;
        *lastWriteTime = 0;
        return E_NOTIMPL;
    }

private:
    std::atomic<ULONG> ref_count_{1};
    std::shared_ptr<std::vector<uint8_t>> bytes_;
};

class SimpleAnalysisSourceSink final : public IDWriteTextAnalysisSource, public IDWriteTextAnalysisSink {
public:
    SimpleAnalysisSourceSink(const wchar_t* text, UINT32 len) : text_(text), len_(len) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteTextAnalysisSource)) {
            *ppvObject = static_cast<IDWriteTextAnalysisSource*>(this);
            return S_OK;
        }
        if (riid == __uuidof(IDWriteTextAnalysisSink)) {
            *ppvObject = static_cast<IDWriteTextAnalysisSink*>(this);
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    // IDWriteTextAnalysisSource
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 textPosition, const WCHAR** textString,
                                                UINT32* textLength) override {
        if (textPosition >= len_) {
            *textString = nullptr;
            *textLength = 0;
        } else {
            *textString = text_ + textPosition;
            *textLength = len_ - textPosition;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 textPosition, const WCHAR** textString,
                                                    UINT32* textLength) override {
        if (textPosition == 0 || textPosition > len_) {
            *textString = nullptr;
            *textLength = 0;
        } else {
            *textString = text_;
            *textLength = textPosition;
        }
        return S_OK;
    }

    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }

    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 textPosition, UINT32* textLength,
                                            const WCHAR** localeName) override {
        *textLength = (textPosition < len_) ? (len_ - textPosition) : 0;
        *localeName = L"en-US";
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 textPosition, UINT32* textLength,
                                                    IDWriteNumberSubstitution** numberSubstitution) override {
        *textLength = (textPosition < len_) ? (len_ - textPosition) : 0;
        *numberSubstitution = nullptr;
        return S_OK;
    }

    // IDWriteTextAnalysisSink
    HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32 textPosition, UINT32 textLength,
                                                const DWRITE_SCRIPT_ANALYSIS* scriptAnalysis) override {
        if (scriptAnalysis && textLength > 0) {
            runs.push_back({textPosition, textLength, *scriptAnalysis});
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32, UINT32, const DWRITE_LINE_BREAKPOINT*) override {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32, UINT32, UINT8, UINT8) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution*) override {
        return S_OK;
    }

    struct ScriptRun {
        UINT32 pos = 0;
        UINT32 len = 0;
        DWRITE_SCRIPT_ANALYSIS analysis{};
    };
    std::vector<ScriptRun> runs;

private:
    const wchar_t* text_ = nullptr;
    UINT32 len_ = 0;
};

} // namespace

class DWriteFontRasterizer::MemoryFontLoader final : public IDWriteFontFileLoader {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteFontFileLoader)) {
            *ppvObject = static_cast<IDWriteFontFileLoader*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --ref_count_;
        if (r == 0) delete this;
        return r;
    }

    uint64_t store_blob(const uint8_t* data, size_t size) {
        std::lock_guard<std::mutex> lock(mutex_);
        uint64_t id = next_id_++;
        blobs_[id] = std::make_shared<std::vector<uint8_t>>(data, data + size);
        return id;
    }

    void erase_blob(uint64_t id) {
        std::lock_guard<std::mutex> lock(mutex_);
        blobs_.erase(id);
    }

    HRESULT STDMETHODCALLTYPE CreateStreamFromKey(const void* fontFileReferenceKey,
                                                  UINT32 fontFileReferenceKeySize,
                                                  IDWriteFontFileStream** fontFileStream) override {
        if (!fontFileReferenceKey || fontFileReferenceKeySize != sizeof(uint64_t) || !fontFileStream) {
            return E_INVALIDARG;
        }
        uint64_t id = 0;
        std::memcpy(&id, fontFileReferenceKey, sizeof(uint64_t));
        std::shared_ptr<std::vector<uint8_t>> blob;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = blobs_.find(id);
            if (it == blobs_.end()) return E_FAIL;
            blob = it->second;
        }
        *fontFileStream = new MemoryFontStream(std::move(blob));
        return S_OK;
    }

private:
    std::atomic<ULONG> ref_count_{1};
    std::mutex mutex_;
    uint64_t next_id_ = 1;
    std::unordered_map<uint64_t, std::shared_ptr<std::vector<uint8_t>>> blobs_;
};

DWriteFontRasterizer::DWriteFontRasterizer() {
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(factory_.GetAddressOf())))) {
        return;
    }
    factory_->GetSystemFontCollection(&system_fonts_, FALSE);
    factory_->CreateTextAnalyzer(&analyzer_);

    auto* loader = new MemoryFontLoader();
    mem_loader_.Attach(loader);
    if (SUCCEEDED(factory_->RegisterFontFileLoader(mem_loader_.Get()))) {
        mem_loader_impl_ = loader;
    } else {
        mem_loader_.Reset();
    }
}

DWriteFontRasterizer::~DWriteFontRasterizer() {
    memory_faces_.clear();
    face_cache_.clear();
    if (factory_ && mem_loader_ && mem_loader_impl_) {
        factory_->UnregisterFontFileLoader(mem_loader_.Get());
    }
    mem_loader_.Reset();
    mem_loader_impl_ = nullptr;
}

bool DWriteFontRasterizer::register_font_bytes(const uint8_t* data, size_t size, std::string alias) {
    if (!factory_ || !mem_loader_impl_ || !data || size < 16) return false;
    uint64_t key = mem_loader_impl_->store_blob(data, size);

    Microsoft::WRL::ComPtr<IDWriteFontFile> font_file;
    if (FAILED(factory_->CreateCustomFontFileReference(&key, sizeof(key), mem_loader_.Get(), &font_file)) ||
        !font_file) {
        mem_loader_impl_->erase_blob(key);
        return false;
    }

    BOOL is_supported = FALSE;
    DWRITE_FONT_FILE_TYPE file_type = DWRITE_FONT_FILE_TYPE_UNKNOWN;
    DWRITE_FONT_FACE_TYPE face_type = DWRITE_FONT_FACE_TYPE_UNKNOWN;
    UINT32 num_faces = 0;
    if (FAILED(font_file->Analyze(&is_supported, &file_type, &face_type, &num_faces)) ||
        !is_supported || num_faces == 0) {
        mem_loader_impl_->erase_blob(key);
        return false;
    }

    IDWriteFontFile* files[1] = {font_file.Get()};
    Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    if (FAILED(factory_->CreateFontFace(face_type, 1, files, 0, DWRITE_FONT_SIMULATIONS_NONE, &face)) || !face) {
        mem_loader_impl_->erase_blob(key);
        return false;
    }

    if (!alias.empty()) {
        auto old_it = memory_face_keys_.find(alias);
        if (old_it != memory_face_keys_.end()) {
            mem_loader_impl_->erase_blob(old_it->second);
        }
        memory_faces_[alias] = face;
        memory_face_keys_[alias] = key;
    } else {
        mem_loader_impl_->erase_blob(key);
    }
    return true;
}

IDWriteFontFace* DWriteFontRasterizer::resolve_face(const std::string& family, uint16_t weight, bool italic) {
    if (!family.empty()) {
        auto mit = memory_faces_.find(family);
        if (mit != memory_faces_.end()) return mit->second.Get();
    }
    if (!system_fonts_) return nullptr;

    FaceKey key{family, weight, italic};
    auto it = face_cache_.find(key);
    if (it != face_cache_.end()) return it->second.Get();

    UINT32 index = 0;
    BOOL exists = FALSE;
    std::wstring wfam = utf8_to_wide_dw(family);
    system_fonts_->FindFamilyName(wfam.c_str(), &index, &exists);
    if (!exists) {
        system_fonts_->FindFamilyName(L"Segoe UI", &index, &exists);
        if (!exists) index = 0;
    }

    Microsoft::WRL::ComPtr<IDWriteFontFamily> font_family;
    if (FAILED(system_fonts_->GetFontFamily(index, &font_family))) return nullptr;

    Microsoft::WRL::ComPtr<IDWriteFont> dw_font;
    DWRITE_FONT_WEIGHT dw_weight = static_cast<DWRITE_FONT_WEIGHT>(std::clamp<int>(weight, 100, 950));
    DWRITE_FONT_STYLE dw_style = italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
    if (FAILED(font_family->GetFirstMatchingFont(dw_weight, DWRITE_FONT_STRETCH_NORMAL, dw_style, &dw_font))) {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    if (FAILED(dw_font->CreateFontFace(&face))) return nullptr;

    IDWriteFontFace* raw = face.Get();
    face_cache_.emplace(std::move(key), std::move(face));
    return raw;
}

FontMetrics DWriteFontRasterizer::measure_font(const FontKey& font, float /*dpi_scale*/) {
    FontMetrics out{};
    IDWriteFontFace* face = resolve_face(font.family, font.effective_weight(), font.italic);
    if (!face) {
        out.ascent = font.size_px * 0.8f;
        out.descent = font.size_px * 0.2f;
        out.line_height = font.size_px * 1.25f;
        return out;
    }

    DWRITE_FONT_METRICS dm{};
    face->GetMetrics(&dm);
    const float scale = font.size_px / static_cast<float>(std::max<UINT16>(1, dm.designUnitsPerEm));
    out.ascent = static_cast<float>(dm.ascent) * scale;
    out.descent = static_cast<float>(dm.descent) * scale;
    out.line_height = std::ceil(out.ascent + out.descent + static_cast<float>(dm.lineGap) * scale);
    return out;
}

RasterizedGlyph DWriteFontRasterizer::rasterize_dw_face_glyph(IDWriteFontFace* face, UINT16 glyph_index,
                                                              float size_px, float dpi_scale,
                                                              uint8_t subpixel_phase) {
    RasterizedGlyph out{};
    if (!factory_ || !face) return out;

    const float clamped_dpi = std::max(0.5f, dpi_scale);
    const float em_px = size_px * clamped_dpi;

    DWRITE_FONT_METRICS dm{};
    face->GetMetrics(&dm);
    const float du_to_dip = size_px / static_cast<float>(std::max<UINT16>(1, dm.designUnitsPerEm));

    DWRITE_GLYPH_METRICS gm{};
    if (SUCCEEDED(face->GetDesignGlyphMetrics(&glyph_index, 1, &gm, FALSE))) {
        out.metrics.advance_x = static_cast<float>(gm.advanceWidth) * du_to_dip;
    } else {
        out.metrics.advance_x = size_px * 0.5f;
    }

    if (glyph_index == 0) return out;

    FLOAT advance_px = out.metrics.advance_x * clamped_dpi;
    DWRITE_GLYPH_OFFSET offset{0.0f, 0.0f};
    DWRITE_GLYPH_RUN run{};
    run.fontFace = face;
    run.fontEmSize = em_px;
    run.glyphCount = 1;
    run.glyphIndices = &glyph_index;
    run.glyphAdvances = &advance_px;
    run.glyphOffsets = &offset;
    run.isSideways = FALSE;
    run.bidiLevel = 0;

    const FLOAT phase_offset_x = static_cast<FLOAT>(subpixel_phase & 3u) * 0.25f;
    Microsoft::WRL::ComPtr<IDWriteGlyphRunAnalysis> analysis;
    HRESULT hr = factory_->CreateGlyphRunAnalysis(
        &run,
        1.0f,
        nullptr,
        DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
        DWRITE_MEASURING_MODE_NATURAL,
        phase_offset_x, 0.0f,
        &analysis);
    if (FAILED(hr) || !analysis) return out;

    RECT bounds{};
    bool use_aliased = false;
    hr = analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds);
    if (FAILED(hr) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
        hr = analysis->GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1, &bounds);
        if (FAILED(hr) || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
            return out;
        }
        use_aliased = true;
    }

    int w = static_cast<int>(bounds.right - bounds.left);
    int h = static_cast<int>(bounds.bottom - bounds.top);
    out.metrics.width_px = w;
    out.metrics.height_px = h;
    out.metrics.bearing_x_px = static_cast<float>(bounds.left);
    out.metrics.bearing_y_px = static_cast<float>(-bounds.top);
    out.alpha8.resize(static_cast<size_t>(w) * h);
    if (use_aliased) {
        hr = analysis->CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, &bounds,
                                          out.alpha8.data(), static_cast<UINT32>(out.alpha8.size()));
        if (FAILED(hr)) {
            out.alpha8.clear();
            return out;
        }
    } else {
        std::vector<uint8_t> rgb3(static_cast<size_t>(w) * h * 3, 0);
        hr = analysis->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &bounds,
                                          rgb3.data(), static_cast<UINT32>(rgb3.size()));
        if (FAILED(hr)) {
            out.alpha8.clear();
            return out;
        }
        for (size_t i = 0; i < out.alpha8.size(); ++i) {
            uint32_t avg = (static_cast<uint32_t>(rgb3[i * 3 + 0]) +
                            static_cast<uint32_t>(rgb3[i * 3 + 1]) +
                            static_cast<uint32_t>(rgb3[i * 3 + 2]) + 1u) / 3u;
            out.alpha8[i] = static_cast<uint8_t>(avg);
        }
    }
    return out;
}

RasterizedGlyph DWriteFontRasterizer::rasterize_glyph(const FontKey& font, uint32_t codepoint, float dpi_scale) {
    RasterizedGlyph out{};
    if (!factory_) return out;

    const uint16_t eff_weight = font.effective_weight();
    IDWriteFontFace* face = resolve_face(font.family, eff_weight, font.italic);
    if (!face) return out;

    UINT32 cp = codepoint;
    UINT16 glyph_index = 0;
    if (FAILED(face->GetGlyphIndices(&cp, 1, &glyph_index))) return out;

    if (glyph_index == 0 && codepoint > 0x20u) {
        static constexpr const char* kFallbacks[] = {
            "Segoe UI", "Segoe UI Symbol", "Segoe UI Emoji", "Yu Gothic UI", "Consolas"
        };
        for (const char* fb_name : kFallbacks) {
            if (font.family == fb_name) continue;
            if (IDWriteFontFace* fb = resolve_face(fb_name, eff_weight, font.italic)) {
                UINT16 fb_idx = 0;
                if (SUCCEEDED(fb->GetGlyphIndices(&cp, 1, &fb_idx)) && fb_idx != 0) {
                    face = fb;
                    glyph_index = fb_idx;
                    break;
                }
            }
        }
    }

    if (codepoint <= 0x20u) {
        DWRITE_FONT_METRICS dm{};
        face->GetMetrics(&dm);
        const float du_to_dip = font.size_px / static_cast<float>(std::max<UINT16>(1, dm.designUnitsPerEm));
        DWRITE_GLYPH_METRICS gm{};
        if (SUCCEEDED(face->GetDesignGlyphMetrics(&glyph_index, 1, &gm, FALSE))) {
            out.metrics.advance_x = static_cast<float>(gm.advanceWidth) * du_to_dip;
        } else {
            out.metrics.advance_x = font.size_px * 0.3f;
        }
        return out;
    }
    return rasterize_dw_face_glyph(face, glyph_index, font.size_px, dpi_scale, 0);
}

RasterizedGlyph DWriteFontRasterizer::rasterize_glyph_by_id(const FontKey& font, uint32_t glyph_id,
                                                            float dpi_scale, uint8_t subpixel_phase,
                                                            uint32_t fallback_codepoint) {
    const uint16_t eff_weight = font.effective_weight();
    IDWriteFontFace* face = resolve_face(font.family, eff_weight, font.italic);
    if (!face) return {};
    if (glyph_id == 0 && fallback_codepoint != 0) {
        return rasterize_glyph(font, fallback_codepoint, dpi_scale);
    }
    return rasterize_dw_face_glyph(face, static_cast<UINT16>(glyph_id), font.size_px, dpi_scale, subpixel_phase);
}

bool DWriteFontRasterizer::shape_text_run(std::string_view utf8, const FontKey& font, float dpi_scale,
                                          std::vector<ShapedGlyph>& out_glyphs) {
    out_glyphs.clear();
    if (utf8.empty()) return true;
    if (!factory_ || !analyzer_) return false;

    IDWriteFontFace* face = resolve_face(font.family, font.effective_weight(), font.italic);
    if (!face) return false;

    // Convert UTF-8 -> UTF-16 while recording exact UTF-8 byte offset for every UTF-16 code unit
    std::wstring wtext;
    std::vector<uint32_t> utf16_to_utf8_byte;
    std::vector<uint32_t> utf16_to_cp;
    wtext.reserve(utf8.size());
    utf16_to_utf8_byte.reserve(utf8.size());
    utf16_to_cp.reserve(utf8.size());

    size_t bi = 0;
    while (bi < utf8.size()) {
        const uint32_t start_b = static_cast<uint32_t>(bi);
        uint8_t c0 = static_cast<uint8_t>(utf8[bi++]);
        uint32_t cp = 0xFFFDu;
        if (c0 < 0x80u) {
            cp = c0;
        } else if ((c0 & 0xE0u) == 0xC0u && bi < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[bi]);
            if ((c1 & 0xC0u) == 0x80u) {
                uint32_t cand = ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
                if (cand >= 0x80u) { cp = cand; ++bi; }
            }
        } else if ((c0 & 0xF0u) == 0xE0u && bi + 1 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[bi]);
            uint8_t c2 = static_cast<uint8_t>(utf8[bi + 1]);
            if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u) {
                uint32_t cand = ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
                if (cand >= 0x800u && (cand < 0xD800u || cand > 0xDFFFu)) { cp = cand; bi += 2; }
            }
        } else if ((c0 & 0xF8u) == 0xF0u && bi + 2 < utf8.size()) {
            uint8_t c1 = static_cast<uint8_t>(utf8[bi]);
            uint8_t c2 = static_cast<uint8_t>(utf8[bi + 1]);
            uint8_t c3 = static_cast<uint8_t>(utf8[bi + 2]);
            if ((c1 & 0xC0u) == 0x80u && (c2 & 0xC0u) == 0x80u && (c3 & 0xC0u) == 0x80u) {
                uint32_t cand = ((c0 & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
                if (cand >= 0x10000u && cand <= 0x10FFFFu) { cp = cand; bi += 3; }
            }
        }
        if (cp <= 0xFFFFu) {
            wtext.push_back(static_cast<wchar_t>(cp));
            utf16_to_utf8_byte.push_back(start_b);
            utf16_to_cp.push_back(cp);
        } else {
            uint32_t v = cp - 0x10000u;
            wtext.push_back(static_cast<wchar_t>(0xD800u | (v >> 10)));
            wtext.push_back(static_cast<wchar_t>(0xDC00u | (v & 0x3FFu)));
            utf16_to_utf8_byte.push_back(start_b);
            utf16_to_utf8_byte.push_back(start_b);
            utf16_to_cp.push_back(cp);
            utf16_to_cp.push_back(cp);
        }
    }
    if (wtext.empty()) return true;

    SimpleAnalysisSourceSink src_sink(wtext.data(), static_cast<UINT32>(wtext.size()));
    if (FAILED(analyzer_->AnalyzeScript(&src_sink, 0, static_cast<UINT32>(wtext.size()), &src_sink)) ||
        src_sink.runs.empty()) {
        return false;
    }

    const float safe_dpi = std::max(0.5f, dpi_scale);
    const float em_px = font.size_px * safe_dpi;

    DWRITE_FONT_FEATURE tnum_feat{DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1};
    DWRITE_TYPOGRAPHIC_FEATURES typo_feats{&tnum_feat, 1};
    const DWRITE_TYPOGRAPHIC_FEATURES* feat_ptrs[1] = {&typo_feats};

    for (const auto& srun : src_sink.runs) {
        UINT32 max_glyphs = srun.len * 3 / 2 + 16;
        std::vector<UINT16> cluster_map(srun.len, 0);
        std::vector<DWRITE_SHAPING_TEXT_PROPERTIES> text_props(srun.len);
        std::vector<UINT16> glyph_indices(max_glyphs, 0);
        std::vector<DWRITE_SHAPING_GLYPH_PROPERTIES> glyph_props(max_glyphs);
        UINT32 actual_glyphs = 0;

        UINT32 feat_range_len = srun.len;
        const DWRITE_TYPOGRAPHIC_FEATURES** pp_feats = font.tabular_nums ? feat_ptrs : nullptr;
        const UINT32* p_feat_lens = font.tabular_nums ? &feat_range_len : nullptr;
        const UINT32 feat_ranges = font.tabular_nums ? 1u : 0u;

        HRESULT hr = E_FAIL;
        for (int attempt = 0; attempt < 6; ++attempt) {
            hr = analyzer_->GetGlyphs(
                wtext.data() + srun.pos,
                srun.len,
                face,
                FALSE,
                FALSE,
                &srun.analysis,
                L"en-US",
                nullptr,
                pp_feats,
                p_feat_lens,
                feat_ranges,
                max_glyphs,
                cluster_map.data(),
                text_props.data(),
                glyph_indices.data(),
                glyph_props.data(),
                &actual_glyphs);
            if (hr != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) break;
            if (max_glyphs > (1u << 20)) break;
            max_glyphs = std::max<UINT32>(max_glyphs * 2u, actual_glyphs + 16u);
            glyph_indices.resize(max_glyphs, 0);
            glyph_props.resize(max_glyphs);
        }
        if (FAILED(hr) || actual_glyphs == 0) return false;

        std::vector<FLOAT> advances(actual_glyphs, 0.0f);
        std::vector<DWRITE_GLYPH_OFFSET> offsets(actual_glyphs);
        hr = analyzer_->GetGlyphPlacements(
            wtext.data() + srun.pos,
            cluster_map.data(),
            text_props.data(),
            srun.len,
            glyph_indices.data(),
            glyph_props.data(),
            actual_glyphs,
            face,
            em_px,
            FALSE,
            FALSE,
            &srun.analysis,
            L"en-US",
            pp_feats,
            p_feat_lens,
            feat_ranges,
            advances.data(),
            offsets.data());
        if (FAILED(hr)) return false;

        // Map each shaped glyph index back to the earliest UTF-16 index whose cluster_map points to <= g
        std::vector<UINT32> glyph_to_u16(actual_glyphs, srun.pos);
        for (UINT32 ci = 0; ci < srun.len; ++ci) {
            UINT16 g_start = cluster_map[ci];
            if (g_start < actual_glyphs) {
                UINT32 abs_u16 = srun.pos + ci;
                if (glyph_to_u16[g_start] == srun.pos && ci > 0 && cluster_map[0] != g_start) {
                    glyph_to_u16[g_start] = abs_u16;
                } else if (ci == 0) {
                    glyph_to_u16[g_start] = srun.pos;
                }
            }
        }
        for (UINT32 gi = 1; gi < actual_glyphs; ++gi) {
            if (glyph_to_u16[gi] < glyph_to_u16[gi - 1]) {
                glyph_to_u16[gi] = glyph_to_u16[gi - 1];
            }
        }

        for (UINT32 gi = 0; gi < actual_glyphs; ++gi) {
            const UINT32 u16_idx = std::min<UINT32>(glyph_to_u16[gi], static_cast<UINT32>(utf16_to_utf8_byte.size() - 1));
            ShapedGlyph sg{};
            sg.glyph_id = glyph_indices[gi];
            sg.codepoint = utf16_to_cp[u16_idx];
            sg.cluster_byte = utf16_to_utf8_byte[u16_idx];
            sg.is_glyph_index = true;
            sg.x_advance = advances[gi] / safe_dpi;
            sg.x_offset  = offsets[gi].advanceOffset / safe_dpi;
            sg.y_offset  = offsets[gi].ascenderOffset / safe_dpi;
            out_glyphs.push_back(sg);
        }
    }
    return true;
}

} // namespace prismaui

#endif // _WIN32
