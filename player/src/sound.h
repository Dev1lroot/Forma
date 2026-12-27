// SPDX-License-Identifier: AGPL-3.0-or-later
// The game's sounds (WAV, MP3, FLAC from the pack's sounds/), in the world or the same everywhere.
#pragma once

#include "core/Animation.h"
#include "pack.h"

#include <memory>
#include <string>

namespace game {

class Sound {
public:
    explicit Sound(Pack& pack);
    ~Sound();
    // Starts or stops what was asked for. A sound that is not there is told of once.
    void take(const animus::SoundRequest& r);
    void listener(const animus::Vec3& eye, const animus::Vec3& forward);
    void update();                 // lets go of what has ended
    void stopWorld();              // a level left: its sounds end (the HUD's go on)
    void pause(bool on);           // the world's sounds held
    void volume(double v);
    int playing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

} // namespace game
