#pragma once
#include <cstdint>
#include <vector>
#include <iostream>
#include <cstdint>
#include <array>
#include <atomic>
#include <memory>

#include "Core/Literals.hpp"

namespace wallpaper
{
struct SpriteFrame {
    i32   imageId { 0 };
    float frametime { 0 };
    float x { 0 };
    float y { 0 };
    float width { 1 };
    float height { 1 };
    float rate { 1 }; // real h / w

    std::array<float, 2> xAxis { 1, 0 };
    std::array<float, 2> yAxis { 0, 1 };
};

// Shared playback control, so scripts (getTextureAnimation()) can drive the
// animation of every copy of a SpriteAnimation used by a layer.
struct SpriteControl {
    std::atomic<bool> paused { false };
    std::atomic<i32>  frame { 0 };    // requested frame
    std::atomic<u32>  seq { 0 };      // bumped on every setFrame
    std::atomic<i32>  current { 0 };  // last shown frame
    std::atomic<i32>  numFrames { 0 };
    std::atomic<float> rate { 1.0f };
};

class SpriteAnimation {
public:
    void NewControl() {
        m_control = std::make_shared<SpriteControl>();
        m_control->numFrames = (i32)m_frames.size();
    }
    const std::shared_ptr<SpriteControl>& Control() const { return m_control; }

    const auto& GetAnimateFrame(double newtime) {
        if (m_control) {
            auto& c = *m_control;
            u32   s = c.seq.load();
            if (s != m_seq) {
                m_seq = s;
                i32 f = c.frame.load();
                if (f >= 0 && f < std::ssize(m_frames)) {
                    m_curFrame   = f;
                    m_remainTime = m_frames.at((usize)m_curFrame).frametime;
                }
            }
            newtime *= c.rate.load();
            if (c.paused.load()) {
                c.current = (i32)m_curFrame;
                return m_frames.at((usize)m_curFrame);
            }
        }
        if ((m_remainTime -= newtime) < 0.0f) {
            SwitchToNext();
            const auto& frame = m_frames.at((usize)m_curFrame);
            m_remainTime      = frame.frametime;
        }
        const auto& frame = m_frames.at((usize)m_curFrame);
        if (m_control) m_control->current = (i32)m_curFrame;
        return frame;
    }
    const auto& GetCurFrame() const { return m_frames.at((usize)m_curFrame); }
    void        AppendFrame(const SpriteFrame& frame) { m_frames.push_back(frame); }

    usize numFrames() const { return m_frames.size(); }

private:
    void SwitchToNext() {
        if (m_curFrame >= std::ssize(m_frames) - 1)
            m_curFrame = 0;
        else
            m_curFrame++;
    }
    idx    m_curFrame { 0 };
    double m_remainTime { 0 };
    u32    m_seq { 0 };

    std::shared_ptr<SpriteControl> m_control;

    std::vector<SpriteFrame> m_frames;
};
} // namespace wallpaper
