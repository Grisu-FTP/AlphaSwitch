#include "platform/switch/audio.hpp"

#include "core/audio/sound_engine.hpp"
#include "core/audio/voice_pick.hpp"
#include "core/util/worker.hpp"
#include "platform/switch/log.hpp"

#include <switch.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mc::nx {

namespace {

constexpr u32 kOutputRate = 48000;
constexpr u32 kChunkFrames = 1024;                       // 21 ms at 48 kHz
constexpr usize kChunkBytes = kChunkFrames * 2 * sizeof(i16);  // one page exactly
constexpr int kBufferCount = 4;

AudioOutBuffer gBuffers[kBufferCount];
void* gBufferMemory[kBufferCount];

int clamp16(int v)
{
    return v < -32768 ? -32768 : (v > 32767 ? 32767 : v);
}

}  // namespace

bool AudioOutBackend::init(bool enabled)
{
    shutdown();
    if (!enabled) {
        logPrintf("audio: turned off in the settings");
        return false;
    }
    if (R_FAILED(audoutInitialize()) || R_FAILED(audoutStartAudioOut())) {
        logPrintf("audio: audout would not start; silent");
        audoutExit();
        return false;
    }
    if (audoutGetSampleRate() != kOutputRate || audoutGetChannelCount() != 2) {
        logPrintf("audio: unexpected output format (%u Hz, %u ch); silent",
                  unsigned(audoutGetSampleRate()), unsigned(audoutGetChannelCount()));
        audoutStopAudioOut();
        audoutExit();
        return false;
    }
    musicRing_.assign(usize(kMusicRingFrames) * 2, 0);
    for (int i = 0; i < kBufferCount; ++i) {
        gBufferMemory[i] = std::aligned_alloc(0x1000, kChunkBytes);
        if (gBufferMemory[i] == nullptr) {
            logPrintf("audio: no memory for the output buffers");
            shutdown();
            return false;
        }
        std::memset(gBufferMemory[i], 0, kChunkBytes);
        gBuffers[i] = AudioOutBuffer{};
        gBuffers[i].buffer = gBufferMemory[i];
        gBuffers[i].buffer_size = kChunkBytes;
        gBuffers[i].data_size = kChunkBytes;
        gBuffers[i].data_offset = 0;
        audoutAppendAudioOutBuffer(&gBuffers[i]);
    }
    ready_ = true;
    mixerStop_.store(false);
    mixerThread_ = workerSpawn() == nullptr
                       ? nullptr
                       : workerSpawn()(&AudioOutBackend::mixerEntry, this, WorkerRole::Audio);
    if (mixerThread_ == nullptr) {
        logPrintf("audio: no mixer thread; silent");
        shutdown();
        return false;
    }
    logPrintf("audio: audout at %u Hz, %u effect voices", unsigned(kOutputRate),
              unsigned(kEffectVoices));
    return true;
}

void AudioOutBackend::shutdown()
{
    stopMusic();
    mixerStop_.store(true);
    if (mixerThread_ != nullptr) {
        workerJoin()(mixerThread_);
        mixerThread_ = nullptr;
    }
    if (ready_) {
        audoutStopAudioOut();
        audoutExit();
    }
    for (void*& memory : gBufferMemory) {
        std::free(memory);
        memory = nullptr;
    }
    samples_.clear();
    for (Voice& voice : voices_) {
        voice = Voice{};
    }
    ready_ = false;
}

// ---------------------------------------------------------------------------
// The mixer
// ---------------------------------------------------------------------------

void AudioOutBackend::runMixer()
{
    while (!mixerStop_.load()) {
        AudioOutBuffer* released = nullptr;
        u32 count = 0;
        // 100 ms rather than forever, so the stop flag is looked at.
        if (R_FAILED(audoutWaitPlayFinish(&released, &count, 100000000ULL)) || released == nullptr
            || count == 0) {
            continue;
        }
        mix(static_cast<i16*>(released->buffer), kChunkFrames);
        released->data_size = kChunkBytes;
        released->data_offset = 0;
        audoutAppendAudioOutBuffer(released);
    }
}

void AudioOutBackend::mix(i16* out, u32 frames)
{
    int* accumulator = accumulator_;
    std::memset(accumulator, 0, sizeof(int) * frames * 2);

    // Music: read the ring through a linear resampler.
    if (musicActive_.load()) {
        const float gain = musicGain_.load();
        const double step = double(musicRate_.load()) / double(kOutputRate);
        u64 read = musicRead_.load();
        const u64 write = musicWrite_.load();
        for (u32 i = 0; i < frames; ++i) {
            const u64 whole = u64(musicPosition_);
            const u64 at = read + whole;
            if (at + 1 >= write) {
                // Underrun, or the end of the track: hold what has been consumed
                // and let the decoder get ahead.
                break;
            }
            const float frac = float(musicPosition_ - double(whole));
            const i16* a = &musicRing_[usize(at % kMusicRingFrames) * 2];
            const i16* b = &musicRing_[usize((at + 1) % kMusicRingFrames) * 2];
            const float l = float(a[0]) + (float(b[0]) - float(a[0])) * frac;
            const float r = float(a[1]) + (float(b[1]) - float(a[1])) * frac;
            accumulator[i * 2] += int(l * gain);
            accumulator[i * 2 + 1] += int(r * gain);
            musicPosition_ += step;
        }
        const u64 consumed = u64(musicPosition_);
        musicPosition_ -= double(consumed);
        read += consumed;
        musicRead_.store(read);
        // Playing until the decoder is finished *and* the mixer has eaten it.
        if (musicDecoded_.load() && read + 1 >= musicWrite_.load()) {
            musicActive_.store(false);
            musicPlaying_.store(false);
        }
    }

    // Effects.
    {
        std::lock_guard<std::mutex> lock(voiceMutex_);
        for (Voice& voice : voices_) {
            if (voice.pcm == nullptr) {
                continue;
            }
            if (voice.positional) {
                float distance = 0.0f;
                float pan = 0.0f;
                audio::heardFrom(listeners_, listenerCount_, voice.sx, voice.sy, voice.sz,
                                 &distance, &pan);
                voice.gain = audio::positionalGain(voice.volume, distance, voice.soundVolume);
                audio::panGains(pan, &voice.left, &voice.right);
            }
            for (u32 i = 0; i < frames; ++i) {
                const u64 whole = u64(voice.position);
                if (whole + 1 >= voice.frames) {
                    voice.pcm = nullptr;
                    break;
                }
                const float frac = float(voice.position - double(whole));
                const float s = float(voice.pcm[whole])
                                + (float(voice.pcm[whole + 1]) - float(voice.pcm[whole])) * frac;
                accumulator[i * 2] += int(s * voice.gain * voice.left);
                accumulator[i * 2 + 1] += int(s * voice.gain * voice.right);
                voice.position += voice.step;
            }
        }
    }

    for (u32 i = 0; i < frames * 2; ++i) {
        out[i] = i16(clamp16(accumulator[i]));
    }
}

// ---------------------------------------------------------------------------
// Music
// ---------------------------------------------------------------------------

bool AudioOutBackend::playMusic(std::unique_ptr<audio::PcmSource> source, float gain)
{
    if (!ready_ || source == nullptr) {
        return false;
    }
    stopMusic();
    musicGain_.store(gain);
    {
        std::lock_guard<std::mutex> lock(musicMutex_);
        musicSource_ = std::move(source);
    }
    musicStop_.store(false);
    musicDecoded_.store(false);
    musicPlaying_.store(true);
    logPrintf("audio: music starts at gain %.2f", double(gain));
    // Through the worker seam, not std::thread, for the placement it gives.
    musicThread_ = workerSpawn() == nullptr
                       ? nullptr
                       : workerSpawn()(&AudioOutBackend::musicEntry, this, WorkerRole::Audio);
    if (musicThread_ == nullptr) {
        logPrintf("audio: no music thread; music will not play");
        musicPlaying_.store(false);
        return false;
    }
    return true;
}

void AudioOutBackend::stopMusic()
{
    {
        // Under the lock, or the decoder could miss it on its way to sleep.
        std::lock_guard<std::mutex> lock(musicMutex_);
        musicStop_.store(true);
    }
    musicWake_.notify_all();
    if (musicThread_ != nullptr) {
        workerJoin()(musicThread_);
        musicThread_ = nullptr;
    }
    musicActive_.store(false);
    {
        std::lock_guard<std::mutex> lock(musicMutex_);
        musicSource_.reset();
    }
    musicPlaying_.store(false);
}

void AudioOutBackend::setMusicGain(float gain)
{
    musicGain_.store(gain);
    if (gain <= 0.0f) {
        // a1.1.2 stops the track outright at zero rather than playing it
        // silently -- see the seam's note on `setMusicGain`.
        stopMusic();
    }
}

// The decode thread: prepare the source, fill the ring ahead of the mixer, and
// hold the track open until the mixer has consumed the last of it.
void AudioOutBackend::runMusic()
{
    audio::PcmSource* source = nullptr;
    {
        std::lock_guard<std::mutex> lock(musicMutex_);
        source = musicSource_.get();
    }
    if (source == nullptr || !source->prepare()) {
        musicPlaying_.store(false);
        return;
    }
    const int channels = source->channels() >= 2 ? 2 : 1;
    musicRate_.store(source->sampleRate() > 0 ? source->sampleRate() : 44100);
    musicWrite_.store(0);
    musicRead_.store(0);
    musicPosition_ = 0.0;

    std::vector<i16> scratch(usize(kMusicRingFrames / 8) * 2, 0);
    u32 fills = 0;
    bool started = false;
    while (!musicStop_.load()) {
        const u64 write = musicWrite_.load();
        const u64 read = musicRead_.load();
        // One frame short of catching the mixer, so a full ring is never
        // mistaken for an empty one.
        const u64 used = write - read;
        u64 room = used + 1 < kMusicRingFrames ? kMusicRingFrames - used - 1 : 0;
        room = std::min<u64>(room, scratch.size() / 2);
        if (room > 0 && !source->finished()) {
            const usize decoded = source->read(scratch.data(), usize(room));
            for (usize i = 0; i < decoded; ++i) {
                const i16 left = scratch[i * usize(channels)];
                const i16 right = channels == 2 ? scratch[i * 2 + 1] : left;
                const usize at = usize((write + i) % kMusicRingFrames) * 2;
                musicRing_[at] = left;
                musicRing_[at + 1] = right;
            }
            musicWrite_.store(write + decoded);
            ++fills;
            if (decoded == 0 || source->finished()) {
                musicDecoded_.store(true);
            }
        } else if (source->finished()) {
            musicDecoded_.store(true);
        }
        // Half a ring before a note is heard, so a card busy elsewhere cannot
        // let the mixer catch the decoder in the first tenth of a second.
        if (!started && (musicWrite_.load() >= kMusicRingFrames / 2 || musicDecoded_.load())) {
            started = true;
            musicActive_.store(true);
        }
        if (!musicPlaying_.load()) {
            break;  // the mixer ate the last frame
        }
        // **Seldom once the ring is well filled**: a tenth of a second is less than
        // one fill, and three quarters of the ring is far more than that ahead.
        const bool ahead = started
                           && (musicDecoded_.load()
                               || musicWrite_.load() - musicRead_.load()
                                      >= kMusicRingFrames / 4 * 3);
        std::unique_lock<std::mutex> lock(musicMutex_);
        musicWake_.wait_for(lock, std::chrono::milliseconds(ahead ? 100 : 10),
                            [this] { return musicStop_.load(); });
    }
    logPrintf("audio: music %s after %u fills", musicStop_.load() ? "stopped" : "ended",
              unsigned(fills));
    musicActive_.store(false);
    musicPlaying_.store(false);
}

// ---------------------------------------------------------------------------
// Effects
// ---------------------------------------------------------------------------

audio::SampleId AudioOutBackend::addSample(const audio::Sample& sample)
{
    if (!ready_ || sample.empty()) {
        return audio::kNoSample;
    }
    const int channels = sample.channels >= 2 ? 2 : 1;
    const usize frames = sample.frames();
    Loaded loaded;
    loaded.pcm.reset(new (std::nothrow) i16[frames]);
    if (loaded.pcm == nullptr) {
        return audio::kNoSample;
    }
    // **Mixed down to mono**, because an effect is one voice. a1.1.2's effects
    // are mono files anyway; a stereo one a player dropped in is averaged rather
    // than half-played.
    for (usize i = 0; i < frames; ++i) {
        if (channels == 1) {
            loaded.pcm[i] = sample.pcm[i];
        } else {
            loaded.pcm[i] = i16((int(sample.pcm[i * 2]) + int(sample.pcm[i * 2 + 1])) / 2);
        }
    }
    loaded.frames = u32(frames);
    loaded.sampleRate = sample.sampleRate;
    samples_.push_back(std::move(loaded));
    return audio::SampleId(samples_.size() - 1);
}

void AudioOutBackend::playSample(audio::SampleId id, float gain, float pitch)
{
    playSamplePanned(id, gain, pitch, 0.0f);
}

// Starts an effect on the voice `audio::pickVoice` gives up for it.
// Caller holds `voiceMutex_`.
AudioOutBackend::Voice* AudioOutBackend::startVoiceLocked(audio::SampleId id, float gain,
                                                          float pitch, float pan)
{
    if (!ready_ || id < 0 || usize(id) >= samples_.size() || gain <= 0.0f) {
        return nullptr;
    }
    const Loaded& sample = samples_[usize(id)];
    if (sample.frames < 2) {
        return nullptr;
    }
    audio::VoiceUse use[kEffectVoices];
    for (usize i = 0; i < kEffectVoices; ++i) {
        const Voice& v = voices_[i];
        use[i].playing = v.pcm != nullptr;
        use[i].progress = use[i].playing ? float(v.position / double(v.frames)) : 0.0f;
    }
    const float rate = float(sample.sampleRate) * (pitch > 0.0f ? pitch : 1.0f);
    Voice& voice = voices_[audio::pickVoice(use, int(kEffectVoices))];
    voice.pcm = sample.pcm.get();
    voice.frames = sample.frames;
    voice.position = 0.0;
    voice.step = double(rate) / double(kOutputRate);
    voice.gain = gain;
    voice.positional = false;
    audio::panGains(pan, &voice.left, &voice.right);
    return &voice;
}

void AudioOutBackend::playSamplePanned(audio::SampleId id, float gain, float pitch, float pan)
{
    std::lock_guard<std::mutex> lock(voiceMutex_);
    startVoiceLocked(id, gain, pitch, pan);
}

void AudioOutBackend::playSampleAt(audio::SampleId id, float pitch, float volume,
                                   float soundVolume, double x, double y, double z, float gain0,
                                   float pan0)
{
    std::lock_guard<std::mutex> lock(voiceMutex_);
    Voice* voice = startVoiceLocked(id, gain0, pitch, pan0);
    if (voice == nullptr) {
        return;
    }
    voice->positional = true;
    voice->volume = volume;
    voice->soundVolume = soundVolume;
    voice->sx = x;
    voice->sy = y;
    voice->sz = z;
}

void AudioOutBackend::setListeners(const audio::Listener* listeners, int count)
{
    std::lock_guard<std::mutex> lock(voiceMutex_);
    listenerCount_ = count > audio::kMaxListeners ? audio::kMaxListeners : count;
    for (int i = 0; i < listenerCount_; ++i) {
        listeners_[i] = listeners[i];
    }
}

}  // namespace mc::nx
