// Plays decoded sound from memory for the trimmer.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

struct Pcm {
    std::vector<int16_t> samples;   // interleaved
    int rate = 32000, channels = 2;
    std::vector<float> peaks;       // loudest value in each block of kBlock frames, 0..1
    static constexpr int kBlock = 128;
    size_t frames() const { return channels ? samples.size() / channels : 0; }
    double seconds() const { return rate ? double(frames()) / rate : 0; }
    void buildPeaks();
    float peak(double from, double to) const; // seconds
};

class Player {
public:
    Player();
    ~Player();
    bool load(std::shared_ptr<const Pcm> pcm); // false when there is no sound device
    void unload();
    void play(double from, double until);
    void pause();
    bool playing() const { return on; }
    double position() const;
    void seek(double t);
    float volume = 0.8f;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    std::shared_ptr<const Pcm> pcm;
    std::atomic<bool> on{false};
    std::atomic<size_t> pos{0}, stop{0};
    void fill(void* out, unsigned frames);
};
