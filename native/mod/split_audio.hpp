// Split screen: this game's own volume (split_rules.hpp split_volume), so the two games on one PC can be told apart by ear. Nothing
// is installed without split_player.
//
// Every sound ds.exe makes ends in IAudioRenderClient::ReleaseBuffer; the samples are scaled there, in the game's own buffer
// (split_gain.hpp). Not the volume Windows keeps for a program: it remembers that one, and the player's next normal game would be
// quiet too. The sample format of a stream is read when the game sets it up; for a stream that was there before the hooks, the
// device's own format is taken, which is what the game asks for in shared mode.
// In a hidden run the same code runs, and every buffer is still silent (it then stands in for automation's own mute hook: one
// function takes one hook).
//
// Output device (split_audio): the game takes the Windows default, so IMMDeviceEnumerator::GetDefaultAudioEndpoint answers with the
// chosen device instead, and IMMDevice::Activate makes a stream asked from that default on it (other devices, such as a controller's speaker, are left alone). A device that is not there
// (unplugged, disabled) means the Windows default, never silence. These two hooks go in first, and only with the key.
#pragma once

#include <cstddef>

#include "split_rules.hpp"

namespace st::splitaudio {

void Install(const split::SplitConfig& cfg) noexcept;       // dllmain, before the overlay; the hooks go in on a thread of their own
void SetVolume(int percent, bool mute) noexcept;            // any thread
// Any thread: while one screen shows player 1's picture, player 2's game is silent, whatever its volume is; the volume itself is kept
// (and may change meanwhile) and counts again afterwards. When the two games play on different devices (split_audio,
// split_audio_peer) it is not silenced: that would take away player 2's only sound.
void SetCovered(bool covered) noexcept;
// Hidden runs (automation.cpp InstallMute): waits for the hooks at most `ms`; true: they are on and every buffer is silent.
bool WaitSilent(unsigned long ms) noexcept;
unsigned long Silenced() noexcept;  // buffers made silent in a hidden run
void FillReport(split::SplitReport* r) noexcept;  // kRepGain / kErrAudio
void Describe(char* out, std::size_t cap) noexcept;

}  // namespace st::splitaudio
