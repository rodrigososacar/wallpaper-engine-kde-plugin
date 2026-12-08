#pragma once
#include "Image.hpp"
// #include "Fs/VFS.h"
#include <memory>
#include <string>
#include <unordered_map>

namespace wallpaper
{
class IImageParser {
public:
    IImageParser()                                                 = default;
    virtual ~IImageParser()                                        = default;
    virtual std::shared_ptr<Image> Parse(const std::string&)       = 0;
    virtual ImageHeader            ParseHeader(const std::string&) = 0;

    // images generated at runtime (e.g. text layers), looked up before files
    void SetOverride(const std::string& key, std::shared_ptr<Image> img) {
        m_overrides[key] = std::move(img);
    }

protected:
    std::shared_ptr<Image> FindOverride(const std::string& key) const {
        auto it = m_overrides.find(key);
        return it == m_overrides.end() ? nullptr : it->second;
    }
    std::unordered_map<std::string, std::shared_ptr<Image>> m_overrides;
};
} // namespace wallpaper
