#pragma once

// "Ghi âm" (Thêm › Ghi âm): a test of the microphone and the speaker.
// Hold the round button to record (up to 10 s), let go to hear it back;
// a level meter moves meanwhile and the status bar shows the mic mark.
// Each recording is saved as a 16 kHz mono WAV in "/sd/Ghi âm". The volume
// (software, Settings kVolume) is set with −/+ or the volume keys. Opening
// the screen also runs the Opus smoke test (opus_check.h).
//
// Run() owns the touch and keys until the user leaves (back button, BOOT,
// the left touch key, or the power key, whose click / long press is left for
// the app), or the standby delay passes with no input; like the touch-key
// loop in app_main. The audio path is off again after.

#include <cstdint>
#include <string>

#include "ui.h"

class RecorderView {
public:
    /** True when it left on its own after the standby delay with no input. */
    bool Run(bool sd_ok);

private:
    enum class State { kIdle, kRecording, kPlaying };

    void DrawAll();
    void DrawButton();
    void DrawTime(int samples);
    void DrawMeter(int level);
    void DrawVolume();
    void DrawInfo();
    /** The button, time and meter (DU while recording / playing, GL16 after). */
    void RefreshLive(bool final);
    void RefreshStatus();

    void Record();
    void Play();
    bool SaveWav(std::string* path);
    void StepVolume(int delta);

    bool sd_ok_ = false;
    bool audio_ok_ = false;
    State state_ = State::kIdle;
    int16_t* clip_ = nullptr; // PSRAM, 10 s
    int samples_ = 0;         // in clip_
    int level_ = 0;
    std::string file_note_, opus_note_, state_note_;
    ui::Rect button_, live_, meter_, stepper_, replay_;
};
