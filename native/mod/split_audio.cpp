// Split screen's volume (split_audio.hpp).
#include "split_audio.hpp"

#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <spatialaudioclient.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>

#include "MinHook.h"
#include "automation.hpp"
#include "log.hpp"
#include "split_gain.hpp"

namespace st::splitaudio {
namespace {

using FnInitialize = HRESULT(STDMETHODCALLTYPE*)(IAudioClient*, AUDCLNT_SHAREMODE, DWORD, REFERENCE_TIME, REFERENCE_TIME, const WAVEFORMATEX*, LPCGUID);
using FnGetService = HRESULT(STDMETHODCALLTYPE*)(IAudioClient*, REFIID, void**);
using FnInitShared = HRESULT(STDMETHODCALLTYPE*)(IAudioClient3*, DWORD, UINT32, const WAVEFORMATEX*, LPCGUID);
using FnGetBuffer = HRESULT(STDMETHODCALLTYPE*)(IAudioRenderClient*, UINT32, BYTE**);
using FnReleaseBuffer = HRESULT(STDMETHODCALLTYPE*)(IAudioRenderClient*, UINT32, DWORD);
using FnGetDefault = HRESULT(STDMETHODCALLTYPE*)(IMMDeviceEnumerator*, EDataFlow, ERole, IMMDevice**);
using FnActivate = HRESULT(STDMETHODCALLTYPE*)(IMMDevice*, REFIID, DWORD, PROPVARIANT*, void**);
FnGetDefault o_get_default = nullptr;
FnActivate o_activate = nullptr;
FnInitialize o_initialize = nullptr;
FnGetService o_get_service = nullptr;
FnInitShared o_init_shared = nullptr;
FnGetBuffer o_get_buffer = nullptr;
FnReleaseBuffer o_release = nullptr;

// Streams: a few per game. A slot belongs to an object's address; an address used again for a new stream is written anew by the
// set-up calls. No locks: this runs on the game's sound threads.
constexpr int kSlots = 8;
struct ClientSlot {
    std::atomic<void*> client{nullptr};
    std::atomic<std::uint32_t> format{0};
};
struct RenderSlot {
    std::atomic<void*> render{nullptr};
    std::atomic<std::uint32_t> format{0};
    std::atomic<BYTE*> buffer{nullptr};
    std::atomic<float> gain{1.0f};  // where the last buffer ended
};
ClientSlot g_clients[kSlots];
RenderSlot g_renders[kSlots];
std::atomic<unsigned> g_next_client{0}, g_next_render{0};

std::atomic<bool> g_on{false};
std::atomic<int> g_state{0};         // 0 not yet, 1 the hooks are on, -1 failed
HANDLE g_done = nullptr;             // set when g_state is final
std::atomic<float> g_gain{1.0f};
std::atomic<int> g_percent{100};
std::atomic<bool> g_mute{false}, g_silent{false};
std::atomic<bool> g_covered{false};  // one screen: the other player's sound is heard alone
std::atomic<std::uint32_t> g_mix{0};  // the device's own format
std::atomic<unsigned long> g_buffers{0}, g_scaled{0}, g_silenced{0}, g_unknown{0}, g_streams{0};
std::atomic<bool> g_last_unknown{false};

// The output devices (split_audio, split_audio_peer), empty: the Windows default. Written by Install before the thread starts.
wchar_t g_chosen[56] = {}, g_peer[56] = {};
std::atomic<int> g_redirect{0};        // the game's last way to the chosen device: 0 none yet, 1 it went there, -1 it did not
std::atomic<bool> g_separate{false};   // the two games play on different devices
std::atomic<unsigned> g_said_chosen{0}, g_said_missing{0};
SRWLOCK g_gain_lock = SRWLOCK_INIT;    // ApplyGain: not taken on the sound threads
thread_local bool t_bypass = false;    // this thread's calls go straight to Windows
thread_local bool t_ours = false;      // this thread's calls are not the game's: not counted, not logged

void ApplyGain() noexcept {
    AcquireSRWLockExclusive(&g_gain_lock);
    g_gain.store(GainNow(g_percent.load(), g_mute.load(), g_covered.load(), g_separate.load()));
    ReleaseSRWLockExclusive(&g_gain_lock);
}

// ---- the output device
void NoteRedirect(bool ok) noexcept {
    if (t_ours) return;
    g_redirect.store(ok ? 1 : -1);
    if ((ok ? g_said_chosen : g_said_missing).fetch_add(1) < 4)
        Log(ok ? "[split] sound: plays on the chosen device" : "[split] sound: the chosen device is not there: the Windows default is used");
}
// The chosen device while it can play, else null.
IMMDevice* ChosenDevice(IMMDeviceEnumerator* en) noexcept {
    IMMDevice* dev = nullptr;
    DWORD state = 0;
    if (FAILED(en->GetDevice(g_chosen, &dev)) || !dev) return nullptr;
    if (SUCCEEDED(dev->GetState(&state)) && state == DEVICE_STATE_ACTIVE) return dev;
    dev->Release();
    return nullptr;
}
HRESULT RealDefault(IMMDeviceEnumerator* en, ERole role, IMMDevice** out) noexcept {
    return o_get_default ? o_get_default(en, eRender, role, out) : en->GetDefaultAudioEndpoint(eRender, role, out);
}
HRESULT STDMETHODCALLTYPE HookGetDefault(IMMDeviceEnumerator* self, EDataFlow flow, ERole role, IMMDevice** out) {
    if (flow == eRender && out && !t_bypass) {
        IMMDevice* const dev = ChosenDevice(self);
        NoteRedirect(dev != nullptr);
        if (dev) {
            *out = dev;
            return S_OK;
        }
    }
    return o_get_default(self, flow, role, out);
}

bool IsStreamIid(REFIID iid) noexcept {
    return IsEqualIID(iid, __uuidof(IAudioClient)) || IsEqualIID(iid, __uuidof(IAudioClient2)) || IsEqualIID(iid, __uuidof(IAudioClient3)) ||
           IsEqualIID(iid, __uuidof(ISpatialAudioClient));
}
bool IsRender(IMMDevice* dev) noexcept {
    IMMEndpoint* end = nullptr;
    EDataFlow flow = eAll;
    if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&end))) || !end) return false;
    const bool render = SUCCEEDED(end->GetDataFlow(&flow)) && flow == eRender;
    end->Release();
    return render;
}
// Is `id` the Windows default for games or for music and films?
bool IsRealDefault(IMMDeviceEnumerator* en, const wchar_t* id) noexcept {
    for (const ERole role : {eMultimedia, eConsole}) {
        IMMDevice* dev = nullptr;
        LPWSTR its = nullptr;
        const bool same = SUCCEEDED(RealDefault(en, role, &dev)) && dev && SUCCEEDED(dev->GetId(&its)) && its && _wcsicmp(its, id) == 0;
        if (its) CoTaskMemFree(its);
        if (dev) dev->Release();
        if (same) return true;
    }
    return false;
}
// A stream asked from the Windows default is made on the chosen device; a stream the chosen one refuses, on the Windows default. Any
// other device is left alone: a PlayStation controller's speaker and vibration are an output device too. In both cases the device the game asked stays the last resort, so a missing device never leaves the game without sound.
HRESULT STDMETHODCALLTYPE HookActivate(IMMDevice* self, REFIID iid, DWORD ctx, PROPVARIANT* params, void** out) {
    LPWSTR id = nullptr;
    if (t_bypass || !out || !IsStreamIid(iid) || !IsRender(self) || FAILED(self->GetId(&id)) || !id) return o_activate(self, iid, ctx, params, out);
    const bool mine = _wcsicmp(id, g_chosen) == 0;
    t_bypass = true;  // whatever Windows asks itself on the way is left alone
    HRESULT hr = E_FAIL;
    if (mine) {
        hr = o_activate(self, iid, ctx, params, out);
        NoteRedirect(SUCCEEDED(hr));
    }
    if (!mine || FAILED(hr)) {
        bool done = false, moves = true;
        IMMDeviceEnumerator* en = nullptr;
        IMMDevice* other = nullptr;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && en) {
            if (mine) RealDefault(en, eMultimedia, &other);
            else if ((moves = IsRealDefault(en, id))) other = ChosenDevice(en);
            if (other) {
                const HRESULT there = o_activate(other, iid, ctx, params, out);
                if (SUCCEEDED(there)) hr = there, done = true;
                other->Release();
            }
            en->Release();
        }
        if (!mine && moves) NoteRedirect(done);
        if (!mine && !done) hr = o_activate(self, iid, ctx, params, out);
    }
    t_bypass = false;
    CoTaskMemFree(id);
    return hr;
}

Format Of(const WAVEFORMATEX* w) noexcept {
    if (!w) return {};
    std::uint32_t sub = 0;
    if (w->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        if (w->cbSize < sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX)) return {};
        sub = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(w)->SubFormat.Data1;
    }
    return FormatOf(w->wFormatTag, sub, w->wBitsPerSample, w->nChannels, w->nBlockAlign);
}
const char* Name(Sample s) noexcept {
    switch (s) {
        case Sample::f32: return "float";
        case Sample::s16: return "16 bit";
        case Sample::s24: return "24 bit";
        case Sample::s32: return "32 bit";
        case Sample::unknown: break;
    }
    return "unknown";
}

template <class Slot, class Key>
Slot* Find(Slot (&table)[kSlots], std::atomic<void*> Slot::* key, const Key* k) noexcept {
    for (Slot& s : table)
        if ((s.*key).load(std::memory_order_acquire) == static_cast<const void*>(k)) return &s;
    return nullptr;
}
// A free slot, else the oldest one's.
template <class Slot, class Key>
Slot* Take(Slot (&table)[kSlots], std::atomic<void*> Slot::* key, std::atomic<unsigned>& next, Key* k) noexcept {
    if (Slot* s = Find(table, key, k)) return s;
    for (Slot& s : table) {
        void* none = nullptr;
        if ((s.*key).compare_exchange_strong(none, k, std::memory_order_acq_rel)) return &s;
    }
    Slot* s = &table[next.fetch_add(1, std::memory_order_relaxed) % kSlots];
    (s->*key).store(k, std::memory_order_release);
    return s;
}

void NoteClient(void* client, const WAVEFORMATEX* w) noexcept {
    Take(g_clients, &ClientSlot::client, g_next_client, client)->format.store(PackFormat(Of(w)), std::memory_order_release);
}
RenderSlot* NewRender(void* render, std::uint32_t format, bool assumed) noexcept {
    RenderSlot* s = Take(g_renders, &RenderSlot::render, g_next_render, render);
    s->buffer.store(nullptr, std::memory_order_relaxed);
    s->gain.store(g_gain.load(std::memory_order_relaxed), std::memory_order_relaxed);
    s->format.store(format, std::memory_order_release);
    const Format f = UnpackFormat(format);
    if (g_streams.fetch_add(1, std::memory_order_relaxed) < 12)
        Log("[split] sound: a stream of %s samples, %u channels%s%s", Name(f.sample), static_cast<unsigned>(f.channels),
            assumed ? " (set up before the hooks: the device's own format is assumed)" : "",
            f.sample == Sample::unknown ? ": its volume cannot be changed" : "");
    return s;
}

HRESULT STDMETHODCALLTYPE HookInitialize(IAudioClient* self, AUDCLNT_SHAREMODE mode, DWORD flags, REFERENCE_TIME dur, REFERENCE_TIME period, const WAVEFORMATEX* w,
                                         LPCGUID session) {
    const HRESULT hr = o_initialize(self, mode, flags, dur, period, w, session);
    if (SUCCEEDED(hr)) NoteClient(self, w);
    return hr;
}
HRESULT STDMETHODCALLTYPE HookInitShared(IAudioClient3* self, DWORD flags, UINT32 period, const WAVEFORMATEX* w, LPCGUID session) {
    const HRESULT hr = o_init_shared(self, flags, period, w, session);
    if (SUCCEEDED(hr)) NoteClient(static_cast<IAudioClient*>(self), w);
    return hr;
}
HRESULT STDMETHODCALLTYPE HookGetService(IAudioClient* self, REFIID iid, void** out) {
    const HRESULT hr = o_get_service(self, iid, out);
    if (SUCCEEDED(hr) && out && *out && IsEqualIID(iid, __uuidof(IAudioRenderClient))) {
        const ClientSlot* c = Find(g_clients, &ClientSlot::client, self);
        NewRender(*out, c ? c->format.load(std::memory_order_acquire) : g_mix.load(std::memory_order_relaxed), c == nullptr);
    }
    return hr;
}
HRESULT STDMETHODCALLTYPE HookGetBuffer(IAudioRenderClient* self, UINT32 frames, BYTE** data) {
    const HRESULT hr = o_get_buffer(self, frames, data);
    RenderSlot* s = Find(g_renders, &RenderSlot::render, self);
    if (!s && SUCCEEDED(hr)) s = NewRender(self, g_mix.load(std::memory_order_relaxed), true);
    if (s) s->buffer.store(SUCCEEDED(hr) && data ? *data : nullptr, std::memory_order_release);
    return hr;
}
HRESULT STDMETHODCALLTYPE HookReleaseBuffer(IAudioRenderClient* self, UINT32 frames, DWORD flags) {
    g_buffers.fetch_add(1, std::memory_order_relaxed);
    RenderSlot* s = Find(g_renders, &RenderSlot::render, self);
    BYTE* const data = s ? s->buffer.exchange(nullptr, std::memory_order_acq_rel) : nullptr;
    if (data && frames && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
        const float to = g_gain.load(std::memory_order_relaxed), from = s->gain.load(std::memory_order_relaxed);
        if (from != 1.0f || to != 1.0f) {
            const Format f = UnpackFormat(s->format.load(std::memory_order_acquire));
            if (Scale(data, frames, f, from, to)) {
                g_scaled.fetch_add(1, std::memory_order_relaxed);
                g_last_unknown.store(false, std::memory_order_relaxed);
            } else {
                g_unknown.fetch_add(1, std::memory_order_relaxed);
                g_last_unknown.store(true, std::memory_order_relaxed);
            }
            s->gain.store(to, std::memory_order_relaxed);
            if (from == 0.0f && to == 0.0f) flags |= AUDCLNT_BUFFERFLAGS_SILENT;  // also for a format nobody knows
        }
    }
    if (g_silent.load(std::memory_order_relaxed)) {
        g_silenced.fetch_add(1, std::memory_order_relaxed);
        flags |= AUDCLNT_BUFFERFLAGS_SILENT;
    }
    return o_release(self, frames, flags);
}

struct Targets {
    void *initialize = nullptr, *get_service = nullptr, *init_shared = nullptr, *get_buffer = nullptr, *release = nullptr;
};
// The functions behind the interfaces, from a stream of our own that never plays (as automation.cpp's FindReleaseBuffer).
bool FindTargets(Targets* t, char* why, std::size_t cap) noexcept {
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    IAudioClient* client = nullptr;
    IAudioClient3* client3 = nullptr;
    IAudioRenderClient* render = nullptr;
    WAVEFORMATEX* fmt = nullptr;
    const char* step = "MMDeviceEnumerator";
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (SUCCEEDED(hr)) step = "GetDefaultAudioEndpoint", hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    if (SUCCEEDED(hr)) step = "Activate(IAudioClient)", hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (SUCCEEDED(hr)) step = "GetMixFormat", hr = client->GetMixFormat(&fmt);
    if (SUCCEEDED(hr)) step = "Initialize", hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 10000000, 0, fmt, nullptr);
    if (SUCCEEDED(hr)) step = "GetService(IAudioRenderClient)", hr = client->GetService(IID_PPV_ARGS(&render));
    if (SUCCEEDED(hr) && render) {
        g_mix.store(PackFormat(Of(fmt)), std::memory_order_relaxed);
        void** const c = *reinterpret_cast<void***>(client);
        void** const r = *reinterpret_cast<void***>(render);
        t->initialize = c[3], t->get_service = c[14];
        t->get_buffer = r[3], t->release = r[4];
        if (SUCCEEDED(client->QueryInterface(IID_PPV_ARGS(&client3))) && client3) t->init_shared = (*reinterpret_cast<void***>(client3))[20];
    } else {
        std::snprintf(why, cap, "%s failed (hr=0x%08lX)", step, static_cast<unsigned long>(hr));
    }
    if (client3) client3->Release();
    if (render) render->Release();
    if (fmt) CoTaskMemFree(fmt);
    if (client) client->Release();
    if (dev) dev->Release();
    if (en) en->Release();
    return t->release != nullptr;
}

template <class F>
MH_STATUS Hook(void* target, F detour, F* original) noexcept {
    const MH_STATUS s = MH_CreateHook(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(original));
    return s;
}

// The two device hooks, each on its own: one that cannot go in is logged, and the volume hooks do not depend on them.
void HookDevice() noexcept {
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    void *get_default = nullptr, *activate = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) && en) {
        get_default = (*reinterpret_cast<void***>(en))[4];
        dev = ChosenDevice(en);
        if (!dev) en->GetDefaultAudioEndpoint(eRender, eMultimedia, &dev);
        if (dev) activate = (*reinterpret_cast<void***>(dev))[3];
    }
    MH_STATUS s = MH_Initialize();
    if (s == MH_ERROR_ALREADY_INITIALIZED) s = MH_OK;
    const auto add = [&](void* target, auto detour, auto* original, const char* name) {
        MH_STATUS o = s != MH_OK ? s : !target ? MH_ERROR_FUNCTION_NOT_FOUND : Hook(target, detour, original);
        if (o == MH_OK) {
            o = MH_EnableHook(target);
            if (o != MH_OK) MH_RemoveHook(target), *original = nullptr;
        }
        if (o != MH_OK) Log("[split] sound: %s not hooked (%s): the chosen device may not be used", name, MH_StatusToString(o));
    };
    add(get_default, &HookGetDefault, &o_get_default, "GetDefaultAudioEndpoint");
    add(activate, &HookActivate, &o_activate, "Activate");
    if (dev) dev->Release();
    if (en) en->Release();
}

// Are the two games on one device or on two? Looked up again and again: devices come and go, and so does the Windows default.
// 1: it can play, 0: it is not there, -1: Windows did not say.
int ActiveState(IMMDeviceEnumerator* en, const wchar_t* id) noexcept {
    IMMDevice* dev = nullptr;
    DWORD state = 0;
    const HRESULT hr = en->GetDevice(id, &dev);
    if (FAILED(hr) || !dev) return hr == HRESULT_FROM_WIN32(ERROR_NOT_FOUND) ? 0 : -1;
    const bool ok = SUCCEEDED(dev->GetState(&state));
    dev->Release();
    return !ok ? -1 : state == DEVICE_STATE_ACTIVE ? 1 : 0;
}
// The device `want` while it can play, else the Windows default. False: Windows did not say.
bool Resolve(IMMDeviceEnumerator* en, const wchar_t* want, wchar_t (&out)[128]) noexcept {
    if (want[0]) {
        const int s = ActiveState(en, want);
        if (s < 0) return false;
        if (s > 0) return wcsncpy_s(out, want, _TRUNCATE) == 0;
    }
    IMMDevice* dev = nullptr;
    LPWSTR id = nullptr;
    const bool ok = SUCCEEDED(RealDefault(en, eMultimedia, &dev)) && dev && SUCCEEDED(dev->GetId(&id)) && id;
    if (ok) wcsncpy_s(out, id, _TRUNCATE);
    if (id) CoTaskMemFree(id);
    if (dev) dev->Release();
    return ok;
}
void CheckDevices() noexcept {
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return;
    wchar_t own[128] = {}, peer[128] = {};
    const bool known = Resolve(en, g_redirect.load() == 1 ? g_chosen : L"", own) && Resolve(en, g_peer, peer);
    en->Release();
    if (!known) return;
    const bool separate = _wcsicmp(own, peer) != 0;
    if (g_separate.exchange(separate) == separate) return;
    ApplyGain();
    Log("[split] sound: the two games play on %s (gain %.2f)", separate ? "different devices" : "one device", static_cast<double>(g_gain.load()));
}

bool HookAll(char* why, std::size_t cap) noexcept {
    Targets t;
    if (!FindTargets(&t, why, cap)) return false;
    MH_STATUS s = MH_Initialize();
    if (s == MH_ERROR_ALREADY_INITIALIZED) s = MH_OK;
    void* done[5] = {};
    int n = 0;
    const auto add = [&](void* target, auto detour, auto* original) {
        if (s != MH_OK) return;
        s = Hook(target, detour, original);
        if (s == MH_OK) done[n++] = target;
    };
    add(t.initialize, &HookInitialize, &o_initialize);
    add(t.get_service, &HookGetService, &o_get_service);
    add(t.get_buffer, &HookGetBuffer, &o_get_buffer);
    add(t.release, &HookReleaseBuffer, &o_release);
    if (s == MH_OK && t.init_shared && t.init_shared != t.initialize) {  // only newer Windows has it, and the game may not use it
        const MH_STATUS o = Hook(t.init_shared, &HookInitShared, &o_init_shared);
        if (o == MH_OK) done[n++] = t.init_shared;
        else Log("[split] sound: InitializeSharedAudioStream not hooked (%s): a stream made with it is taken for the device's own format", MH_StatusToString(o));
    }
    for (int i = 0; i < n && s == MH_OK; ++i) s = MH_EnableHook(done[i]);
    if (s != MH_OK) {
        for (int i = 0; i < n; ++i) {
            MH_DisableHook(done[i]);
            MH_RemoveHook(done[i]);
        }
        std::snprintf(why, cap, "hook failed (%s)", MH_StatusToString(s));
        return false;
    }
    return true;
}

DWORD WINAPI InstallThread(LPVOID) {
    // COM on a thread of our own: no other thread's apartment is touched, and a sound device that does not answer holds nothing up.
    char why[160] = "COM did not start on the thread";
    bool ok = false;
    t_ours = true;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (com) {
        if (g_chosen[0]) HookDevice();  // first: the game must find the device, and the format below is that device's
        ok = HookAll(why, sizeof(why));
        if (!ok && o_get_default) {  // the chosen device does not take our stream: the Windows default shows the functions too
            t_bypass = true;
            ok = HookAll(why, sizeof(why));
            t_bypass = false;
        }
    }
    if (ok) {
        const Format f = UnpackFormat(g_mix.load());
        Log("[split] sound: this game's volume is %d%%%s (the device plays %s samples, %u channels)", g_percent.load(), g_mute.load() ? ", muted" : "", Name(f.sample),
            static_cast<unsigned>(f.channels));
    } else {
        Log("[split] sound: the volume does nothing in this game: %s", why);
    }
    g_state.store(ok ? 1 : -1, std::memory_order_release);
    SetEvent(g_done);
    // With a device key the thread stays, to know whether player 2's sound is the only one on its device.
    while (com && (g_chosen[0] || g_peer[0])) {
        CheckDevices();
        Sleep(2000);
    }
    if (com) CoUninitialize();
    return 0;
}

}  // namespace

void Install(const split::SplitConfig& cfg) noexcept {
    if (!cfg.player || g_on.exchange(true)) return;
    g_percent.store(cfg.volume);
    g_gain.store(GainOf(cfg.volume, false));
    g_silent.store(automation::Enabled() && automation::MuteRequested());
    for (std::size_t i = 0; i < 55; ++i) {  // ASCII (split_rules.hpp AudioIdOk)
        g_chosen[i] = static_cast<wchar_t>(cfg.audio[i]);
        g_peer[i] = static_cast<wchar_t>(cfg.audio_peer[i]);
    }
    g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE t = g_done ? CreateThread(nullptr, 0, &InstallThread, nullptr, 0, nullptr) : nullptr;
    if (!t) {
        Log("[split] sound: the volume does nothing in this game: no thread (error %lu)", GetLastError());
        g_state.store(-1);
        if (g_done) SetEvent(g_done);
        return;
    }
    CloseHandle(t);
}

void SetCovered(bool covered) noexcept {
    if (!g_on.load() || g_covered.exchange(covered) == covered) return;
    ApplyGain();
    if (covered && g_separate.load()) Log("[split] sound: one screen shows the cutscene: this game keeps playing on its own device (gain %.2f)", static_cast<double>(g_gain.load()));
    else if (covered) Log("[split] sound: silent while one screen shows the cutscene (gain %.2f)", static_cast<double>(g_gain.load()));
    else Log("[split] sound: volume %d%%%s again (gain %.2f)", g_percent.load(), g_mute.load() ? ", muted" : "", static_cast<double>(g_gain.load()));
}

void SetVolume(int percent, bool mute) noexcept {
    if (!g_on.load()) return;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    const bool changed = g_percent.exchange(percent) != percent || g_mute.load() != mute;
    g_mute.store(mute);
    ApplyGain();
    if (changed) Log("[split] sound: volume %d%%%s", percent, mute ? ", muted" : "");
}

bool WaitSilent(unsigned long ms) noexcept {
    if (!g_on.load() || !g_done) return false;
    WaitForSingleObject(g_done, ms);
    return g_state.load(std::memory_order_acquire) == 1 && g_silent.load();
}
unsigned long Silenced() noexcept { return g_silenced.load(std::memory_order_relaxed); }

void FillReport(split::SplitReport* r) noexcept {
    const int s = g_state.load(std::memory_order_relaxed);
    if (s == 1 && !g_last_unknown.load(std::memory_order_relaxed)) r->state |= split::kRepGain;
    if (s < 0 || g_last_unknown.load(std::memory_order_relaxed)) r->errors |= split::kErrAudio;
}

void Describe(char* out, std::size_t cap) noexcept {
    const int s = g_state.load();
    const int n = std::snprintf(out, cap, "sound %s, volume %d%%%s, buffers %lu, scaled %lu, of an unknown format %lu, streams %lu, gain %.2f%s%s", s == 1 ? "hooked" : s < 0 ? "NOT hooked" : "not yet hooked",
                  g_percent.load(), g_mute.load() ? " muted" : "", g_buffers.load(), g_scaled.load(), g_unknown.load(), g_streams.load(),
                  static_cast<double>(g_gain.load()), g_covered.load() && !g_separate.load() ? " (silent: one screen)" : "", g_silent.load() ? ", silent (hidden run)" : "");
    if ((g_chosen[0] || g_peer[0]) && n >= 0 && static_cast<std::size_t>(n) < cap) {
        const int r = g_redirect.load();
        std::snprintf(out + n, cap - n, ", output %s, the two games on %s",
                      !g_chosen[0] ? "the Windows default" : r > 0 ? "the chosen device" : r < 0 ? "the Windows default (the chosen device is not there)" : "not opened yet",
                      g_separate.load() ? "different devices" : "one device");
    }
}

}  // namespace st::splitaudio
