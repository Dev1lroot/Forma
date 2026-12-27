// SPDX-License-Identifier: AGPL-3.0-or-later
#include "sound.h"

#include "miniaudio.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <set>

namespace game {

namespace {
struct Voice {
    ma_decoder decoder{};
    ma_sound sound{};
    int entity = -1;
    uint32_t handle = 0;
    bool decoding = false, sounding = false, held = false;
    ~Voice() {
        if (sounding) ma_sound_uninit(&sound);
        if (decoding) ma_decoder_uninit(&decoder);
    }
};
} // namespace

struct Sound::Impl {
    Pack& pack;
    ma_engine engine{};
    bool on = false;
    std::list<Voice> voices;
    std::set<std::string> missing;

    const Pack::Bytes* file(const std::string& name) {
        for (const char* ext : {"", ".wav", ".mp3", ".flac"})
            if (const std::string path = "sounds/" + name + ext; pack.has(path)) return pack.read(path);
        if (missing.insert(name).second) std::fprintf(stderr, "sound: there is no \"%s\" in the game's sounds\n", name.c_str());
        return nullptr;
    }
};

Sound::Sound(Pack& pack) : d_(new Impl{pack, {}, false, {}, {}}) {
    ma_engine_config c = ma_engine_config_init();
    if (std::getenv("FORMA_GAME_SILENT")) c.noDevice = MA_TRUE, c.channels = 2, c.sampleRate = 48000;   // (tests: mixed, not heard)
    d_->on = ma_engine_init(&c, &d_->engine) == MA_SUCCESS;
    if (!d_->on) std::fprintf(stderr, "sound: no way to play sounds here\n");
    else ma_engine_listener_set_world_up(&d_->engine, 0, 0, 0, 1);
}

Sound::~Sound() {
    d_->voices.clear();
    if (d_->on) ma_engine_uninit(&d_->engine);
}

void Sound::take(const animus::SoundRequest& r) {
    if (r.stop) {
        d_->voices.remove_if([&](const Voice& v) { return v.entity == r.entity && (r.handle == 0 || v.handle == r.handle); });
        return;
    }
    const Pack::Bytes* data = d_->file(r.name);
    if (!d_->on || !data || d_->voices.size() >= 128) return;
    Voice& v = d_->voices.emplace_back();
    v.entity = r.entity, v.handle = r.handle;
    v.decoding = ma_decoder_init_memory(data->data(), data->size(), nullptr, &v.decoder) == MA_SUCCESS;
    v.sounding = v.decoding && ma_sound_init_from_data_source(&d_->engine, &v.decoder, r.spatial ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &v.sound) == MA_SUCCESS;
    if (!v.sounding) {
        if (d_->missing.insert(r.name).second) std::fprintf(stderr, "sound: \"%s\" cannot be played\n", r.name.c_str());
        d_->voices.pop_back();
        return;
    }
    ma_sound_set_volume(&v.sound, float(r.gain));
    ma_sound_set_pitch(&v.sound, float(r.pitch));
    ma_sound_set_looping(&v.sound, r.loop);
    if (r.spatial) {   // full within a metre, gone at its range
        ma_sound_set_position(&v.sound, float(r.pos.x), float(r.pos.y), float(r.pos.z));
        ma_sound_set_attenuation_model(&v.sound, ma_attenuation_model_linear);
        ma_sound_set_min_distance(&v.sound, float(std::min(1.0, r.range / 2)));
        ma_sound_set_max_distance(&v.sound, float(r.range));
    }
    ma_sound_start(&v.sound);
}

void Sound::listener(const animus::Vec3& eye, const animus::Vec3& f) {
    if (!d_->on) return;
    ma_engine_listener_set_position(&d_->engine, 0, float(eye.x), float(eye.y), float(eye.z));
    ma_engine_listener_set_direction(&d_->engine, 0, float(f.x), float(f.y), float(f.z));
}

void Sound::update() {
    d_->voices.remove_if([](const Voice& v) { return !v.held && ma_sound_at_end(&v.sound); });
}

void Sound::stopWorld() {
    d_->voices.remove_if([](const Voice& v) { return v.entity >= 0; });
}

void Sound::pause(bool on) {
    for (Voice& v : d_->voices) {
        if (v.entity < 0 || v.held == on) continue;
        v.held = on;
        if (on) ma_sound_stop(&v.sound);
        else ma_sound_start(&v.sound);
    }
}

void Sound::volume(double v) {
    if (d_->on) ma_engine_set_volume(&d_->engine, float(std::clamp(v, 0.0, 1.0)));
}

int Sound::playing() const { return int(d_->voices.size()); }

} // namespace game
