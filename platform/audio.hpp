#pragma once
#include <SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>

#include "platform/audio_limit.hpp"
#include "platform/resource_pack.hpp"

namespace heroroad {
// All samples are preconverted to 22050 Hz signed 16-bit mono. Only the SDL
// callback consumes cursors; producers change them while the device is locked.
class GameAudio {
public:
    // New music clips are appended to preserve the existing effect ids.
    // levelDate.bgMusic of the ported levels is music1 (lvDate1/2/11), music2
    // (lvDate3) and music3 (lvDate12).
    enum Clip { MusicBegin, MusicLevel1, Select, Get, Hit1, Hit2, Attack1, Attack2, Attack3, Win, Lose,
                Skill2, Skill3, Skill4, LevelUp, OtherSkill1, MusicLevel2, MusicLevel3, Count };
    ~GameAudio() { close(); }
    void close() { if (device_) { SDL_CloseAudioDevice(device_); device_ = 0; } }
    int loadedCount() const { int count = 0; for (const auto& clip : clips_) { if (!clip.empty()) { ++count; } } return count; }
    bool ready() const { return device_ != 0; }
    unsigned renderedBuffers() const { return renderedBuffers_.load(); }
    unsigned audibleBuffers() const { return audibleBuffers_.load(); }
    // Samples the soft limiter compressed because overlapping effects summed
    // past the knee. A healthy battle mix keeps this well below the total.
    unsigned limitedSamples() const { return limitedSamples_.load(); }
    bool open(const char* directory) {
        if (!directory || SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { return false; }
        const std::array<const char*, Count> names{{"musicBegin", "music1", "selectOk", "get1", "behit1", "behit2",
                                                    "att1", "att2", "att3", "win", "lose",
                                                    "skill2", "skill3", "skill4", "lvup", "otherskill1",
                                                    "music2", "music3"}};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const std::string path = std::string(directory) + "/" + names[i] + ".wav";
            SDL_AudioSpec spec{}; Uint8* bytes = nullptr; Uint32 length = 0;
            if (!ResourceStore::instance().loadWav(path, &spec, &bytes, &length)) { SDL_Log("Audio load failed: %s", path.c_str()); continue; }
            if (spec.freq == 22050 && spec.format == AUDIO_S16SYS && spec.channels == 1 && length <= 16u * 1024u * 1024u && !(length & 1)) {
                clips_[i].assign(bytes, bytes + length);
            } else { SDL_Log("Unsupported audio format: %s", path.c_str()); }
            SDL_FreeWAV(bytes);
        }
        SDL_AudioSpec desired{}; desired.freq = 22050; desired.format = AUDIO_S16SYS; desired.channels = 1;
        desired.samples = 1024; desired.callback = callback; desired.userdata = this;
        device_ = SDL_OpenAudioDevice(nullptr, 0, &desired, nullptr, 0);
        if (!device_) { return false; }
        // The callback mixes into this scratch buffer, so size it before the
        // device is unpaused; the callback itself never allocates.
        mix_.assign(std::max<int>(desired.samples, 1024), 0);
        SDL_PauseAudioDevice(device_, 0);
        return true;
    }
    void music(Clip clip) {
        if (!device_ || (clip != MusicBegin && clip != MusicLevel1 &&
                         clip != MusicLevel2 && clip != MusicLevel3)) { return; }
        SDL_LockAudioDevice(device_);
        if (music_ != clip) { music_ = clip; musicPosition_ = 0; }
        SDL_UnlockAudioDevice(device_);
    }
    void play(Clip clip) {
        if (!device_ || clip < Select || clip >= MusicLevel2 || clips_[clip].empty()) { return; }
        SDL_LockAudioDevice(device_);
        for (auto& voice : voices_) {
            if (voice.clip == clip) { SDL_UnlockAudioDevice(device_); return; }
        }
        for (auto& voice : voices_) {
            if (voice.clip == Count) { voice = {clip, 0}; break; }
        }
        SDL_UnlockAudioDevice(device_);
    }
    bool muted() const { return muted_; }
    void toggleMute() {
        if (!device_) { return; }
        SDL_LockAudioDevice(device_); muted_ = !muted_; SDL_UnlockAudioDevice(device_);
    }
private:
    struct Voice { Clip clip = Count; std::size_t position = 0; };
    // Mix one 16-bit mono clip into the 32-bit accumulator. SDL_MixAudioFormat
    // saturates at each call, so mixing music and voices through it clips as
    // soon as their sum passes full scale; accumulate first and limit once.
    static void mixInto(Sint32* destination, const Uint8* source, std::size_t frames, int volume) {
        for (std::size_t i = 0; i < frames; ++i) {
            Sint16 sample = 0;
            std::memcpy(&sample, source + i * sizeof(Sint16), sizeof(sample));
            destination[i] += Sint32(sample) * volume / 128;
        }
    }
    // Hard clipping turns overlapping loud effects into a crackle (the
    // reported "attack, then jump" artefact). Leave everything below the knee
    // untouched and compress the excess smoothly towards full scale instead.
    static void callback(void* user, Uint8* stream, int length) {
        auto& self = *static_cast<GameAudio*>(user);
        SDL_memset(stream, 0, static_cast<std::size_t>(length));
        if (self.muted_ || self.mix_.empty()) { return; }
        auto* out = reinterpret_cast<Sint16*>(stream);
        const std::size_t frames = std::size_t(length) / sizeof(Sint16);
        std::size_t done = 0;
        unsigned limited = 0;
        while (done < frames) {
            const std::size_t chunk = std::min(frames - done, self.mix_.size());
            Sint32* scratch = self.mix_.data();
            std::fill(scratch, scratch + chunk, 0);
            const auto& music = self.clips_[self.music_];
            if (!music.empty()) {
                std::size_t mixed = 0;
                while (mixed < chunk) {
                    const auto amount = std::min(chunk - mixed, (music.size() - self.musicPosition_) / sizeof(Sint16));
                    mixInto(scratch + mixed, music.data() + self.musicPosition_, amount, 48);
                    mixed += amount;
                    self.musicPosition_ = (self.musicPosition_ + amount * sizeof(Sint16)) % music.size();
                }
            }
            for (auto& voice : self.voices_) {
                if (voice.clip == Count) { continue; }
                const auto& clip = self.clips_[voice.clip];
                const auto amount = std::min(chunk, (clip.size() - voice.position) / sizeof(Sint16));
                mixInto(scratch, clip.data() + voice.position, amount, 96);
                voice.position += amount * sizeof(Sint16);
                if (voice.position >= clip.size()) { voice = {}; }
            }
            for (std::size_t i = 0; i < chunk; ++i) {
                const Sint32 mixed = scratch[i];
                if (mixed > kAudioLimitKnee || mixed < -kAudioLimitKnee) { ++limited; }
                out[done + i] = audioSoftLimit(mixed);
            }
            done += chunk;
        }
        if (limited) { self.limitedSamples_ += limited; }
        ++self.renderedBuffers_;
        for (int i = 0; i < length; ++i) {
            if (stream[i] != 0) { ++self.audibleBuffers_; break; }
        }
    }
    SDL_AudioDeviceID device_ = 0;
    std::array<std::vector<Uint8>, Count> clips_{};
    std::array<Voice, 5> voices_{};
    std::vector<Sint32> mix_{};
    Clip music_ = MusicBegin;
    std::size_t musicPosition_ = 0;
    bool muted_ = false;
    std::atomic<unsigned> renderedBuffers_{0}, audibleBuffers_{0}, limitedSamples_{0};
};
}
