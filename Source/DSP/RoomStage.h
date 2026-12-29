#pragma once

#include "../Core/AudioBuffer.h"
#include "../Core/PhoqerTypes.h"
#include "FdnSpace.h"

namespace phoqer
{
// SPACE's other rooms. The engine plays CAVE itself (FdnSpace); everything else is handed to this stage, which the
// plugin supplies (RoomReverb), so the engine stays free of JUCE. Without one, every room is CAVE.
struct RoomStage
{
    virtual ~RoomStage() = default;
    virtual void prepare(double sampleRate, int maxBlockSize) = 0;
    virtual void reset() noexcept = 0;
    virtual bool ringing() const noexcept = 0;     // a room left behind still sounds, or a value is on its way back
    virtual void process(AudioBuffer&, const MacroState&, FdnSpace& cave) noexcept = 0;

    // CAVE with nothing changed: the engine's own path, sample for sample what older songs were made with.
    static bool plainCave(const MacroState& m) noexcept
    {
        return m.room == 0 && m.roomLength == 0.5f && m.roomTone == 0.0f && m.roomWidth == 1.0f && m.roomDuck == 0.0f;
    }
};
}
