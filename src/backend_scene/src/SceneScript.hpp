#pragma once
#include <array>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Scene/Scene.h"

namespace wallpaper
{
class TextLayer;
namespace fs
{
class VFS;
}

// A layer as seen by SceneScript (thisLayer), with the scripts attached to
// its properties.
struct ScriptLayerDesc {
    i32                        id { 0 };
    std::string                name;
    std::array<float, 3>       origin { 0, 0, 0 };
    std::array<float, 3>       scale { 1, 1, 1 };
    std::array<float, 3>       angles { 0, 0, 0 };
    std::array<float, 2>       size { 0, 0 };
    float                      alpha { 1.0f };
    bool                       visible { true };
    std::shared_ptr<TextLayer> text;

    struct Prop {
        std::string    name;   // property the script is attached to ("text", "origin"...)
        std::string    source; // module source
        nlohmann::json scriptproperties;
        nlohmann::json value;
    };
    std::vector<Prop> props;
};

class SceneScriptRuntime : public ISceneScript {
public:
    SceneScriptRuntime(std::vector<ScriptLayerDesc>, fs::VFS& vfs, std::string scene_id,
                       std::array<i32, 2> ortho);
    ~SceneScriptRuntime() override;

    void Update(Scene&, double frametime) override;
    void MouseMove(float nx, float ny) override;
    void MouseButton(float nx, float ny, bool pressed) override;

    struct Impl;

private:
    std::unique_ptr<Impl> m_impl;
};

} // namespace wallpaper
