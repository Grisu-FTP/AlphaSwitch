#pragma once

// The Switch's audio output behind core/audio/backend.hpp: libnx's `audout`
// service, with a small software mixer in front of it, in place of the Wii U's
// AX voices and the 3DS's ndsp.
//
// `audout` is a queue of PCM buffers, not a voice mixer, so the mixing the other
// two consoles' hardware did is done here, on a thread of its own:
//
//   * **One mixer thread.** It keeps four short buffers (1024 frames of 48 kHz
//     stereo, about 21 ms each) in flight, and every time the system hands one
//     back it mixes the next 1024 frames into it and queues it again. That is
//     the whole real-time path; nothing else here has a deadline.
//   * **Music is a ring the decoder writes ahead of the mixer.** A second thread
//     decodes the `PcmSource` into a second of stereo frames at the source's own
//     rate; the mixer reads it through a linear resampler. A decoder that falls
//     behind is heard as a gap rather than as a click, and `musicPlaying()` means
//     "the mixer has not yet consumed the last frame", not "the file has more
//     bytes" -- which is what the seam asks for.
//   * **An effect is a voice out of a fixed ring**, set to the sample and
//     started. a1.1.2 rotates 256 source names and never looks at them again;
//     this rotates eight voices on the same bargain.
//
// The seam's one rule still holds: `available()` false is silence, never an
// error. The Switch has no firmware to dump, so that is only the player's own
// Audio setting or a service that would not open.

#include "core/audio/backend.hpp"
#include "core/util/types.hpp"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>

namespace mc::nx {

class AudioOutBackend final : public audio::Backend {
public:
    ~AudioOutBackend() override { shutdown(); }

    // `enabled` is the player's Audio setting: false brings nothing up at all,
    // which is the same silence a console without the service would give.
    bool init(bool enabled);
    void shutdown();

    bool available() const override { return ready_; }

    bool playMusic(std::unique_ptr<audio::PcmSource> source, float gain) override;
    void stopMusic() override;
    bool musicPlaying() const override { return musicPlaying_.load(); }
    void setMusicGain(float gain) override;

    audio::SampleId addSample(const audio::Sample& sample) override;
    void playSample(audio::SampleId id, float gain, float pitch) override;
    void playSamplePanned(audio::SampleId id, float gain, float pitch, float pan) override;
    void playSampleAt(audio::SampleId id, float pitch, float volume, float soundVolume, double x,
                      double y, double z, float gain0, float pan0) override;
    void setListeners(const audio::Listener* listeners, int count) override;

    void update() override {}

private:
    struct Loaded {
        std::unique_ptr<i16[]> pcm;  // mono
        u32 frames = 0;
        int sampleRate = 44100;
    };
    struct Voice {
        const i16* pcm = nullptr;
        u32 frames = 0;
        double position = 0.0;
        double step = 0.0;
        float gain = 0.0f;
        float left = 1.0f;   // per-channel factors from the pan; 1, 1 is centred
        float right = 1.0f;
        // A positional voice is re-attenuated and re-panned against the
        // listener every mix block, as paulscode does.
        bool positional = false;
        float volume = 0.0f, soundVolume = 0.0f;
        double sx = 0.0, sy = 0.0, sz = 0.0;
    };
    audio::Listener listeners_[audio::kMaxListeners];  // guarded by voiceMutex_, as the count
    int listenerCount_ = 1;

    static void mixerEntry(void* self) { static_cast<AudioOutBackend*>(self)->runMixer(); }
    static void musicEntry(void* self) { static_cast<AudioOutBackend*>(self)->runMusic(); }
    void runMixer();
    void runMusic();
    // Mixes `frames` stereo frames into `out`.
    void mix(i16* out, u32 frames);

    bool ready_ = false;

    // The mixer. `accumulator_` is the sum of every source before it is clamped
    // to 16 bits: a member because a chunk of it is the frame budget on its own.
    int accumulator_[1024 * 2] = {};
    void* mixerThread_ = nullptr;
    std::atomic<bool> mixerStop_{false};
    std::mutex voiceMutex_;
    static constexpr usize kEffectVoices = 32;
    Voice voices_[kEffectVoices];
    Voice* startVoiceLocked(audio::SampleId id, float gain, float pitch, float pan);
    std::vector<Loaded> samples_;

    // Music. The ring holds interleaved stereo frames at the source's rate;
    // `write_` and `read_` count frames since the track began and only grow.
    static constexpr u32 kMusicRingFrames = 48000;
    std::vector<i16> musicRing_;
    std::atomic<u64> musicWrite_{0};
    std::atomic<u64> musicRead_{0};
    std::atomic<bool> musicDecoded_{false};  // the source has been read to its end
    std::atomic<bool> musicPlaying_{false};
    std::atomic<bool> musicStop_{false};
    std::condition_variable musicWake_;      // with musicMutex_: musicStop_ was set
    std::atomic<bool> musicActive_{false};   // the mixer should be reading the ring
    std::atomic<float> musicGain_{1.0f};
    std::atomic<int> musicRate_{44100};
    double musicPosition_ = 0.0;  // mixer-thread only: fractional frame past `read_`
    std::unique_ptr<audio::PcmSource> musicSource_;
    void* musicThread_ = nullptr;
    std::mutex musicMutex_;  // guards the source handover
};

}  // namespace mc::nx
