#pragma once
#include <memory>
#include <string>
#include <vector>

#include "Core/Literals.hpp"

namespace wallpaper
{
struct Image;
struct DynamicTexture;

// Rasterizes the text of a Wallpaper Engine text layer into an RGBA image.
// The text is white; colour/alpha/brightness come from the layer material.
class TextLayer {
public:
    struct Desc {
        std::vector<uint8_t> font;
        float                pointsize { 32.0f };
        std::string          halign { "center" };
        std::string          valign { "center" };
        i32                  padding { 0 };
        // box of the layer as authored ("size"), in layer units
        float boxw { 256.0f };
        float boxh { 64.0f };
        // texture resolution relative to layer units
        float resolution { 1.0f };
        // text colour (0..1)
        float color[3] { 1.0f, 1.0f, 1.0f };
    };

    explicit TextLayer(Desc);
    ~TextLayer();

    bool valid() const;

    // size of the quad (layer units): the authored box plus room to grow
    float canvasWidth() const { return m_canvas_w; }
    float canvasHeight() const { return m_canvas_h; }

    // texture shared with the renderer
    const std::shared_ptr<DynamicTexture>& texture() const { return m_tex; }
    void SetTexture(std::shared_ptr<DynamicTexture> t) { m_tex = std::move(t); }

    // creates the image object for the given key with the current text
    std::shared_ptr<Image> CreateImage(const std::string& key, const std::string& text);

    // re-renders if the text changed, marks the texture dirty
    void SetText(const std::string& text);

    const std::string& text() const { return m_text; }

private:
    void render(Image&, const std::string&) const;

    struct Font;
    std::unique_ptr<Font>           m_font;
    Desc                            m_desc;
    float                           m_canvas_w { 0 };
    float                           m_canvas_h { 0 };
    i32                             m_tex_w { 0 };
    i32                             m_tex_h { 0 };
    std::string                     m_text;
    std::shared_ptr<DynamicTexture> m_tex;
};

} // namespace wallpaper
