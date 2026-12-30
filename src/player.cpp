#include "player.h"
#include <algorithm>
#include <cmath>
#include <cstring>

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

void Pcm::buildPeaks() {
    size_t n = frames();
    peaks.assign((n + kBlock - 1) / kBlock, 0.f);
    for (size_t i = 0; i < peaks.size(); i++) {
        int m = 0;
        for (size_t k = i * kBlock * channels, e = std::min((i + 1) * kBlock, n) * channels; k < e; k++) m = std::max(m, std::abs((int)samples[k]));
        peaks[i] = m / 32768.f;
    }
}
float Pcm::peak(double a, double b) const {
    if (peaks.empty() || b <= 0 || a >= seconds()) return 0;
    size_t i = (size_t)(std::max(0.0, a) * rate / kBlock), j = (size_t)(b * rate / kBlock) + 1;
    float m = 0;
    for (; i < std::min(j, peaks.size()); i++) m = std::max(m, peaks[i]);
    return m;
}

struct Player::Impl { ma_device dev{}; bool ok = false; };

Player::Player() : impl(new Impl) {}
Player::~Player() { unload(); }

void Player::unload() {
    on = false;
    if (impl->ok) ma_device_uninit(&impl->dev); // waits for the audio thread to let go
    impl->ok = false;
    pcm.reset();
}

bool Player::load(std::shared_ptr<const Pcm> p) {
    unload();
    pcm = std::move(p);
    pos = 0;
    ma_device_config c = ma_device_config_init(ma_device_type_playback);
    c.playback.format = ma_format_s16;
    c.playback.channels = (ma_uint32)pcm->channels;
    c.sampleRate = (ma_uint32)pcm->rate;
    c.pUserData = this;
    c.dataCallback = [](ma_device* d, void* out, const void*, ma_uint32 n) { ((Player*)d->pUserData)->fill(out, n); };
    impl->ok = ma_device_init(nullptr, &c, &impl->dev) == MA_SUCCESS;
    return impl->ok;
}

// Runs on the audio thread: no locks, no allocation.
void Player::fill(void* out, unsigned n) {
    auto* o = (int16_t*)out;
    size_t ch = pcm->channels, p = pos, end = std::min(stop.load(), pcm->frames());
    unsigned k = 0;
    if (on) for (; k < n && p < end; k++, p++) for (size_t c = 0; c < ch; c++) *o++ = int16_t(pcm->samples[p * ch + c] * volume);
    if (k < n) { std::memset(o, 0, (n - k) * ch * 2); if (on) on = false; }
    if (k) pos = p;
}

void Player::play(double from, double until) {
    if (!impl->ok || !pcm) return;
    on = false;
    pos = std::min((size_t)(std::max(0.0, from) * pcm->rate), pcm->frames());
    stop = (size_t)(std::max(0.0, until) * pcm->rate);
    on = true;
    if (!ma_device_is_started(&impl->dev)) ma_device_start(&impl->dev);
}
void Player::pause() { on = false; if (impl->ok && ma_device_is_started(&impl->dev)) ma_device_stop(&impl->dev); }
double Player::position() const { return pcm ? double(pos) / pcm->rate : 0; }
void Player::seek(double t) { if (pcm) pos = std::min((size_t)(std::max(0.0, t) * pcm->rate), pcm->frames()); }
