#include "TextLayer.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include "Image.hpp"
#include "Scene/Scene.h"
#include "Utils/Logging.h"

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

using namespace wallpaper;

struct TextLayer::Font {
    std::vector<uint8_t> data;
    stbtt_fontinfo       info {};
    bool                 ok { false };
};

namespace
{
std::vector<u32> DecodeUtf8(const std::string& s) {
    std::vector<u32> out;
    out.reserve(s.size());
    for (usize i = 0; i < s.size();) {
        u8  c   = (u8)s[i];
        u32 cp  = 0;
        int len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c >> 5) == 0x6) {
            cp  = c & 0x1F;
            len = 2;
        } else if ((c >> 4) == 0xE) {
            cp  = c & 0x0F;
            len = 3;
        } else if ((c >> 3) == 0x1E) {
            cp  = c & 0x07;
            len = 4;
        } else {
            i++;
            continue;
        }
        if (i + (usize)len > s.size()) break;
        for (int k = 1; k < len; k++) cp = (cp << 6) | ((u8)s[i + (usize)k] & 0x3F);
        out.push_back(cp);
        i += (usize)len;
    }
    return out;
}

// Wallpaper Engine renders text at 300 dpi
constexpr float PointToPixel = 300.0f / 72.0f;
} // namespace

TextLayer::TextLayer(Desc desc): m_font(std::make_unique<Font>()), m_desc(std::move(desc)) {
    m_font->data = std::move(m_desc.font);
    if (! m_font->data.empty()) {
        int off = stbtt_GetFontOffsetForIndex(m_font->data.data(), 0);
        m_font->ok =
            off >= 0 && stbtt_InitFont(&m_font->info, m_font->data.data(), off) != 0;
    }
    if (! m_font->ok) LOG_ERROR("text layer: can't load font");

    // leave room for text longer/taller than the authored box
    m_canvas_w = std::max(m_desc.boxw, 1.0f) * 4.0f;
    m_canvas_h = std::max(m_desc.boxh, 1.0f) * 2.0f;

    float res = std::clamp(m_desc.resolution, 0.1f, 1.0f);
    m_tex_w   = std::max(4, (i32)std::lround(m_canvas_w * res));
    m_tex_h   = std::max(4, (i32)std::lround(m_canvas_h * res));
}

TextLayer::~TextLayer() = default;

bool TextLayer::valid() const { return m_font && m_font->ok; }

std::shared_ptr<Image> TextLayer::CreateImage(const std::string& key, const std::string& text) {
    auto img                   = std::make_shared<Image>();
    img->key                   = key;
    auto& h                    = img->header;
    h.width                    = m_tex_w;
    h.height                   = m_tex_h;
    h.mapWidth                 = m_tex_w;
    h.mapHeight                = m_tex_h;
    h.format                   = TextureFormat::RGBA8;
    h.count                    = 1;
    h.sample.wrapS             = TextureWrap::CLAMP_TO_EDGE;
    h.sample.wrapT             = TextureWrap::CLAMP_TO_EDGE;
    h.sample.magFilter         = TextureFilter::LINEAR;
    h.sample.minFilter         = TextureFilter::LINEAR;
    h.extraHeader["texb"].val  = 0;
    img->slots.resize(1);
    auto& slot  = img->slots[0];
    slot.width  = m_tex_w;
    slot.height = m_tex_h;
    slot.mipmaps.resize(1);
    auto& mip  = slot.mipmaps[0];
    mip.width  = m_tex_w;
    mip.height = m_tex_h;
    mip.size   = (isize)m_tex_w * m_tex_h * 4;
    mip.data   = ImageDataPtr(new uint8_t[(usize)mip.size], [](uint8_t* d) {
        delete[] d;
    });
    m_text = text;
    render(*img, text);
    return img;
}

void TextLayer::SetText(const std::string& text) {
    if (text == m_text || ! m_tex) return;
    m_text = text;
    {
        std::lock_guard<std::mutex> lock(m_tex->mutex);
        if (! m_tex->image) return;
        render(*m_tex->image, text);
    }
    m_tex->dirty = true;
}

void TextLayer::render(Image& img, const std::string& text) const {
    auto& mip = img.slots.at(0).mipmaps.at(0);
    u8*   px  = mip.data.get();
    std::memset(px, 0, (usize)mip.size);
    // rgb = text colour, alpha = coverage
    const u8 cr = (u8)std::lround(std::clamp(m_desc.color[0], 0.0f, 1.0f) * 255.0f);
    const u8 cg = (u8)std::lround(std::clamp(m_desc.color[1], 0.0f, 1.0f) * 255.0f);
    const u8 cb = (u8)std::lround(std::clamp(m_desc.color[2], 0.0f, 1.0f) * 255.0f);
    for (isize i = 0; i < mip.size; i += 4) {
        px[i]     = cr;
        px[i + 1] = cg;
        px[i + 2] = cb;
        px[i + 3] = 0;
    }
    if (! valid() || text.empty()) return;

    const auto&  font  = m_font->info;
    const float  res   = (float)m_tex_w / m_canvas_w;
    const float  scale = stbtt_ScaleForMappingEmToPixels(&font, m_desc.pointsize * PointToPixel * res);
    int          asc, desc, gap;
    stbtt_GetFontVMetrics(&font, &asc, &desc, &gap);
    const float line_h  = (float)(asc - desc) * scale;
    const float padding = (float)m_desc.padding * res;

    // split lines
    std::vector<std::vector<u32>> lines(1);
    for (u32 cp : DecodeUtf8(text)) {
        if (cp == '\n') {
            lines.emplace_back();
            continue;
        }
        if (cp == '\r') continue;
        lines.back().push_back(cp);
    }
    auto line_width = [&](const std::vector<u32>& l) {
        float w = 0;
        for (usize i = 0; i < l.size(); i++) {
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&font, (int)l[i], &adv, &lsb);
            w += (float)adv * scale;
            if (i + 1 < l.size())
                w += (float)stbtt_GetCodepointKernAdvance(&font, (int)l[i], (int)l[i + 1]) * scale;
        }
        return w;
    };

    const float W = (float)m_tex_w, H = (float)m_tex_h;
    // authored box, centred in the canvas
    const float box_l = (W - m_desc.boxw * res) * 0.5f, box_r = (W + m_desc.boxw * res) * 0.5f;
    const float box_t = (H - m_desc.boxh * res) * 0.5f, box_b = (H + m_desc.boxh * res) * 0.5f;
    const float block_h = line_h * (float)lines.size();

    float y0;
    if (m_desc.valign == "top")
        y0 = box_t + padding;
    else if (m_desc.valign == "bottom")
        y0 = box_b - padding - block_h;
    else
        y0 = (H - block_h) * 0.5f;

    for (usize li = 0; li < lines.size(); li++) {
        const auto& l  = lines[li];
        const float lw = line_width(l);
        float       x;
        if (m_desc.halign == "left")
            x = box_l + padding;
        else if (m_desc.halign == "right")
            x = box_r - padding - lw;
        else
            x = (W - lw) * 0.5f;
        const float baseline = y0 + line_h * (float)li + (float)asc * scale;

        for (usize i = 0; i < l.size(); i++) {
            int cp = (int)l[i];
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&font, cp, &adv, &lsb);
            float xshift = x - std::floor(x);
            int   x0, y0b, x1, y1;
            stbtt_GetCodepointBitmapBoxSubpixel(
                &font, cp, scale, scale, xshift, 0, &x0, &y0b, &x1, &y1);
            int gw = x1 - x0, gh = y1 - y0b;
            if (gw > 0 && gh > 0) {
                std::vector<u8> glyph((usize)gw * (usize)gh);
                stbtt_MakeCodepointBitmapSubpixel(
                    &font, glyph.data(), gw, gh, gw, scale, scale, xshift, 0, cp);
                int ox = (int)std::floor(x) + x0;
                int oy = (int)std::lround(baseline) + y0b;
                for (int gy = 0; gy < gh; gy++) {
                    int py = oy + gy;
                    if (py < 0 || py >= m_tex_h) continue;
                    for (int gx = 0; gx < gw; gx++) {
                        int pxx = ox + gx;
                        if (pxx < 0 || pxx >= m_tex_w) continue;
                        u8& a = px[((usize)py * (usize)m_tex_w + (usize)pxx) * 4 + 3];
                        a     = std::max(a, glyph[(usize)gy * (usize)gw + (usize)gx]);
                    }
                }
            }
            x += (float)adv * scale;
            if (i + 1 < l.size())
                x += (float)stbtt_GetCodepointKernAdvance(&font, cp, (int)l[i + 1]) * scale;
        }
    }
}
