// Lightweight OpenAL 1.1 3D Software Mixer over PlayStation 3 native libaudio (48 kHz float32 stereo).
// Author: Tsifrokayf | Thanks: babasha, lesad710, OGSR Engine Team

#define AL_DISABLE_NOEXCEPT 1
#include <AL/al.h>
#include <AL/alc.h>

#include <audio/audio.h>
#include <sys/event_queue.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace
{

constexpr u32 kOutRate = 48000;

struct ALBuf
{
    std::vector<int16_t> pcm;
    int channels = 1;
    int freq = 44100;
};

struct ALSrc
{
    std::vector<ALuint> queue;
    size_t qPos = 0;        // index of currently playing buffer in queue (processed count = qPos)
    double samplePos = 0.0; // fractional frame position inside queue[qPos]
    ALenum state = AL_INITIAL;
    ALboolean looping = AL_FALSE;
    ALboolean relative = AL_FALSE;
    float gain = 1.0f;
    float pitch = 1.0f;
    float minGain = 0.0f;
    float maxGain = 1.0f;
    float refDist = 1.0f;
    float maxDist = 100.0f;
    float rolloff = 1.0f;
    float pos[3] = {0.f, 0.f, 0.f};
};

struct PS3AudioState
{
    std::mutex mx;
    std::unordered_map<ALuint, ALBuf> buffers;
    std::unordered_map<ALuint, ALSrc> sources;
    ALuint nextId = 1;

    float listenerPos[3] = {0.f, 0.f, 0.f};
    float listenerAt[3]  = {0.f, 0.f, -1.f};
    float listenerUp[3]  = {0.f, 1.f, 0.f};
    float listenerGain   = 1.0f;

    std::atomic<bool> running{false};
    std::thread mixThread;
    u32 portNum = 0;
    audioPortConfig portCfg{};
    sys_event_queue_t evq = 0;
    u64 evqKey = 0;
    bool portOpened = false;

    void MixBlock(float* outStereo)
    {
        memset(outStereo, 0, AUDIO_BLOCK_SAMPLES * 2 * sizeof(float));

        std::lock_guard<std::mutex> lk(mx);
        if (listenerGain <= 0.0001f)
            return;

        // Compute listener right vector = cross(at, up)
        float rx = listenerAt[1] * listenerUp[2] - listenerAt[2] * listenerUp[1];
        float ry = listenerAt[2] * listenerUp[0] - listenerAt[0] * listenerUp[2];
        float rz = listenerAt[0] * listenerUp[1] - listenerAt[1] * listenerUp[0];
        const float rLen = std::sqrt(rx * rx + ry * ry + rz * rz);
        if (rLen > 1e-4f) { rx /= rLen; ry /= rLen; rz /= rLen; }
        else { rx = 1.f; ry = 0.f; rz = 0.f; }

        for (auto& kv : sources)
        {
            ALSrc& S = kv.second;
            if (S.state != AL_PLAYING || S.queue.empty())
                continue;

            // 3D attenuation + stereo panning
            float att = 1.0f;
            float pan = 0.0f;
            if (!S.relative)
            {
                const float dx = S.pos[0] - listenerPos[0];
                const float dy = S.pos[1] - listenerPos[1];
                const float dz = S.pos[2] - listenerPos[2];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist > 1e-3f)
                {
                    pan = std::clamp((dx * rx + dy * ry + dz * rz) / dist, -1.0f, 1.0f);
                    const float clamped = std::clamp(dist, S.refDist, std::max(S.refDist + 0.01f, S.maxDist));
                    const float denom = S.refDist + S.rolloff * (clamped - S.refDist);
                    att = (denom > 1e-4f) ? (S.refDist / denom) : 1.0f;
                }
            }

            const float g = std::clamp(S.gain * att, S.minGain, S.maxGain) * listenerGain;
            if (g <= 0.0005f)
            {
                // Still advance playback position so streaming buffers unqueue normally
                while (S.qPos < S.queue.size())
                {
                    auto bi = buffers.find(S.queue[S.qPos]);
                    if (bi == buffers.end() || bi->second.pcm.empty()) { ++S.qPos; S.samplePos = 0.0; continue; }
                    const ALBuf& B = bi->second;
                    const size_t nFrames = B.pcm.size() / size_t(B.channels);
                    const double step = (double(B.freq) * double(std::max(0.1f, S.pitch))) / double(kOutRate);
                    S.samplePos += step * double(AUDIO_BLOCK_SAMPLES);
                    if (S.samplePos >= double(nFrames))
                    {
                        S.samplePos -= double(nFrames);
                        ++S.qPos;
                    }
                    else break;
                }
                if (S.qPos >= S.queue.size())
                {
                    if (S.looping) { S.qPos = 0; S.samplePos = 0.0; }
                    else { S.state = AL_STOPPED; }
                }
                continue;
            }

            const float gL = g * std::sqrt(0.5f * (1.0f - pan));
            const float gR = g * std::sqrt(0.5f * (1.0f + pan));
            constexpr float kInv32768 = 1.0f / 32768.0f;

            for (u32 i = 0; i < AUDIO_BLOCK_SAMPLES; ++i)
            {
                while (S.qPos < S.queue.size())
                {
                    auto bi = buffers.find(S.queue[S.qPos]);
                    if (bi == buffers.end() || bi->second.pcm.empty())
                    {
                        ++S.qPos;
                        S.samplePos = 0.0;
                        continue;
                    }
                    const ALBuf& B = bi->second;
                    const size_t nFrames = B.pcm.size() / size_t(B.channels);
                    const size_t idx = size_t(S.samplePos);
                    if (idx >= nFrames)
                    {
                        S.samplePos -= double(nFrames);
                        ++S.qPos;
                        continue;
                    }
                    float sL = 0.f, sR = 0.f;
                    if (B.channels == 1)
                    {
                        sL = sR = float(B.pcm[idx]) * kInv32768;
                    }
                    else
                    {
                        sL = float(B.pcm[idx * 2 + 0]) * kInv32768;
                        sR = float(B.pcm[idx * 2 + 1]) * kInv32768;
                    }
                    outStereo[i * 2 + 0] += sL * gL;
                    outStereo[i * 2 + 1] += sR * gR;
                    S.samplePos += (double(B.freq) * double(std::max(0.1f, S.pitch))) / double(kOutRate);
                    break;
                }
                if (S.qPos >= S.queue.size())
                {
                    if (S.looping) { S.qPos = 0; S.samplePos = 0.0; }
                    else { S.state = AL_STOPPED; break; }
                }
            }
        }

        // Soft limiter to prevent clipping
        for (u32 i = 0; i < AUDIO_BLOCK_SAMPLES * 2; ++i)
            outStereo[i] = std::clamp(outStereo[i], -0.98f, 0.98f);
    }

    void StartOutput()
    {
        if (portOpened)
            return;
        if (audioInit() != 0)
            return;
        audioPortParam param{};
        param.numChannels = AUDIO_PORT_2CH;
        param.numBlocks   = AUDIO_BLOCK_8;
        param.attrib      = AUDIO_PORT_INITLEVEL;
        param.level       = 1.0f;
        if (audioPortOpen(&param, &portNum) != 0)
            return;
        if (audioGetPortConfig(portNum, &portCfg) != 0)
            return;
        if (audioCreateNotifyEventQueue(&evq, &evqKey) != 0)
            return;
        audioSetNotifyEventQueue(evqKey);
        sysEventQueueDrain(evq);
        audioPortStart(portNum);
        portOpened = true;
        running.store(true, std::memory_order_release);

        mixThread = std::thread([this]() {
            u32 blockIdx = 0;
            const u32 numBlocks = u32(portCfg.numBlocks ? portCfg.numBlocks : 8);
            const uintptr_t baseAddr = uintptr_t(portCfg.audioDataStart);
            const size_t blockStride = AUDIO_BLOCK_SAMPLES * 2 * sizeof(float);
            while (running.load(std::memory_order_acquire))
            {
                sys_event_t ev{};
                if (sysEventQueueReceive(evq, &ev, 50000) == 0)
                {
                    float* dst = reinterpret_cast<float*>(baseAddr + size_t(blockIdx) * blockStride);
                    MixBlock(dst);
                    blockIdx = (blockIdx + 1u) % numBlocks;
                }
            }
        });
    }

    void StopOutput()
    {
        if (!portOpened)
            return;
        running.store(false, std::memory_order_release);
        if (mixThread.joinable())
            mixThread.join();
        audioPortStop(portNum);
        audioRemoveNotifyEventQueue(evqKey);
        audioPortClose(portNum);
        sysEventQueueDestroy(evq, 0);
        audioQuit();
        portOpened = false;
    }
};

PS3AudioState& Audio()
{
    static PS3AudioState s;
    return s;
}

struct DummyDevice  { int id = 1; };
struct DummyContext { DummyDevice* dev = nullptr; };
static DummyDevice  g_Dev;
static DummyContext g_Ctx{&g_Dev};

} // namespace

extern "C" {

ALCdevice* alcOpenDevice(const ALCchar*) { Audio().StartOutput(); return reinterpret_cast<ALCdevice*>(&g_Dev); }
ALCboolean alcCloseDevice(ALCdevice*)    { Audio().StopOutput(); return ALC_TRUE; }
ALCcontext* alcCreateContext(ALCdevice*, const ALCint*) { return reinterpret_cast<ALCcontext*>(&g_Ctx); }
ALCboolean alcMakeContextCurrent(ALCcontext*) { return ALC_TRUE; }
void alcDestroyContext(ALCcontext*) {}
ALCdevice* alcGetContextsDevice(ALCcontext*) { return reinterpret_cast<ALCdevice*>(&g_Dev); }
void alcProcessContext(ALCcontext*) {}
void alcSuspendContext(ALCcontext*) {}
ALCenum alcGetError(ALCdevice*) { return ALC_NO_ERROR; }
ALCboolean alcIsExtensionPresent(ALCdevice*, const ALCchar*) { return ALC_FALSE; }
void* alcGetProcAddress(ALCdevice*, const ALCchar*) { return nullptr; }
void alcGetIntegerv(ALCdevice*, ALCenum param, ALCsizei size, ALCint* values)
{
    if (!values || size <= 0) return;
    if (param == ALC_MAJOR_VERSION) values[0] = 1;
    else if (param == ALC_MINOR_VERSION) values[0] = 1;
    else values[0] = 0;
}
const ALCchar* alcGetString(ALCdevice*, ALCenum param)
{
    if (param == ALC_DEVICE_SPECIFIER || param == ALC_DEFAULT_DEVICE_SPECIFIER ||
        param == ALC_ALL_DEVICES_SPECIFIER || param == ALC_DEFAULT_ALL_DEVICES_SPECIFIER)
        return "PS3 Cell libaudio\0";
    return "PS3 OpenAL";
}

ALenum alGetError(void) { return AL_NO_ERROR; }
ALboolean alIsExtensionPresent(const ALchar*) { return AL_FALSE; }
void* alGetProcAddress(const ALchar*) { return nullptr; }
const ALchar* alGetString(ALenum param)
{
    switch (param) {
    case AL_VENDOR:   return "Tsifrokayf PS3 Audio";
    case AL_VERSION:  return "1.1 PS3 libaudio";
    case AL_RENDERER: return "PS3 Cell 48kHz Stereo Mixer";
    default:          return "No Error";
    }
}
void alDistanceModel(ALenum) {}
void alDisable(ALenum) {}
void alDopplerFactor(ALfloat) {}
void alSpeedOfSound(ALfloat) {}

void alListenerf(ALenum param, ALfloat value)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    if (param == AL_GAIN) Audio().listenerGain = value;
}
void alListener3f(ALenum param, ALfloat x, ALfloat y, ALfloat z)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    if (param == AL_POSITION) { Audio().listenerPos[0] = x; Audio().listenerPos[1] = y; Audio().listenerPos[2] = z; }
}
void alListenerfv(ALenum param, const ALfloat* values)
{
    if (!values) return;
    std::lock_guard<std::mutex> lk(Audio().mx);
    if (param == AL_ORIENTATION)
    {
        Audio().listenerAt[0] = values[0]; Audio().listenerAt[1] = values[1]; Audio().listenerAt[2] = values[2];
        Audio().listenerUp[0] = values[3]; Audio().listenerUp[1] = values[4]; Audio().listenerUp[2] = values[5];
    }
    else if (param == AL_POSITION)
    {
        Audio().listenerPos[0] = values[0]; Audio().listenerPos[1] = values[1]; Audio().listenerPos[2] = values[2];
    }
}

void alGenBuffers(ALsizei n, ALuint* buffers)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    for (ALsizei i = 0; i < n; ++i)
    {
        const ALuint id = Audio().nextId++;
        Audio().buffers.emplace(id, ALBuf{});
        buffers[i] = id;
    }
}
void alDeleteBuffers(ALsizei n, const ALuint* buffers)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    for (ALsizei i = 0; i < n; ++i)
        Audio().buffers.erase(buffers[i]);
}
ALboolean alIsBuffer(ALuint buffer)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    return Audio().buffers.count(buffer) ? AL_TRUE : AL_FALSE;
}
void alBufferData(ALuint buffer, ALenum format, const ALvoid* data, ALsizei size, ALsizei freq)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().buffers.find(buffer);
    if (it == Audio().buffers.end()) return;
    ALBuf& B = it->second;
    B.freq = freq > 0 ? freq : 44100;
    B.channels = (format == AL_FORMAT_STEREO16 || format == AL_FORMAT_STEREO8) ? 2 : 1;
    if (!data || size <= 0) { B.pcm.clear(); return; }
    if (format == AL_FORMAT_MONO8 || format == AL_FORMAT_STEREO8)
    {
        const u8* src = static_cast<const u8*>(data);
        B.pcm.resize(size_t(size));
        for (ALsizei i = 0; i < size; ++i) B.pcm[i] = int16_t((int(src[i]) - 128) << 8);
    }
    else
    {
        const size_t nSamp = size_t(size) / 2u;
        B.pcm.resize(nSamp);
        memcpy(B.pcm.data(), data, nSamp * 2u);
    }
}

void alGenSources(ALsizei n, ALuint* sources)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    for (ALsizei i = 0; i < n; ++i)
    {
        const ALuint id = Audio().nextId++;
        Audio().sources.emplace(id, ALSrc{});
        sources[i] = id;
    }
}
void alDeleteSources(ALsizei n, const ALuint* sources)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    for (ALsizei i = 0; i < n; ++i)
        Audio().sources.erase(sources[i]);
}
ALboolean alIsSource(ALuint source)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    return Audio().sources.count(source) ? AL_TRUE : AL_FALSE;
}
void alSourcei(ALuint source, ALenum param, ALint value)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) return;
    ALSrc& S = it->second;
    switch (param) {
    case AL_BUFFER:
        S.queue.clear();
        S.qPos = 0;
        S.samplePos = 0.0;
        if (value != 0) S.queue.push_back(ALuint(value));
        break;
    case AL_LOOPING:         S.looping = value ? AL_TRUE : AL_FALSE; break;
    case AL_SOURCE_RELATIVE: S.relative = value ? AL_TRUE : AL_FALSE; break;
    default: break;
    }
}
void alSource3i(ALuint, ALenum, ALint, ALint, ALint) {}
void alSourcef(ALuint source, ALenum param, ALfloat value)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) return;
    ALSrc& S = it->second;
    switch (param) {
    case AL_GAIN:               S.gain = value; break;
    case AL_PITCH:              S.pitch = value; break;
    case AL_MIN_GAIN:           S.minGain = value; break;
    case AL_MAX_GAIN:           S.maxGain = value; break;
    case AL_REFERENCE_DISTANCE: S.refDist = std::max(0.01f, value); break;
    case AL_MAX_DISTANCE:       S.maxDist = std::max(0.1f, value); break;
    case AL_ROLLOFF_FACTOR:     S.rolloff = value; break;
    default: break;
    }
}
void alSource3f(ALuint source, ALenum param, ALfloat x, ALfloat y, ALfloat z)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) return;
    if (param == AL_POSITION) { it->second.pos[0] = x; it->second.pos[1] = y; it->second.pos[2] = z; }
}
void alSourcefv(ALuint source, ALenum param, const ALfloat* v)
{
    if (v && param == AL_POSITION) alSource3f(source, param, v[0], v[1], v[2]);
}
void alGetSourcei(ALuint source, ALenum param, ALint* value)
{
    if (!value) return;
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) { *value = 0; return; }
    const ALSrc& S = it->second;
    switch (param) {
    case AL_SOURCE_STATE:      *value = S.state; break;
    case AL_BUFFERS_QUEUED:    *value = ALint(S.queue.size()); break;
    case AL_BUFFERS_PROCESSED: *value = ALint(std::min(S.qPos, S.queue.size())); break;
    case AL_LOOPING:           *value = S.looping; break;
    default:                   *value = 0; break;
    }
}
void alGetSourcef(ALuint source, ALenum param, ALfloat* value)
{
    if (!value) return;
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) { *value = 0.f; return; }
    if (param == AL_GAIN) *value = it->second.gain;
    else if (param == AL_PITCH) *value = it->second.pitch;
    else *value = 0.f;
}
void alSourcePlay(ALuint source)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) return;
    if (it->second.state != AL_PAUSED) { it->second.qPos = 0; it->second.samplePos = 0.0; }
    it->second.state = AL_PLAYING;
}
void alSourceStop(ALuint source)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) return;
    it->second.state = AL_STOPPED;
    it->second.qPos = it->second.queue.size();
    it->second.samplePos = 0.0;
}
void alSourcePause(ALuint source)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it != Audio().sources.end()) it->second.state = AL_PAUSED;
}
void alSourceRewind(ALuint source)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end()) return;
    it->second.state = AL_INITIAL;
    it->second.qPos = 0;
    it->second.samplePos = 0.0;
}
void alSourceQueueBuffers(ALuint source, ALsizei nb, const ALuint* buffers)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end() || !buffers) return;
    for (ALsizei i = 0; i < nb; ++i)
        it->second.queue.push_back(buffers[i]);
}
void alSourceUnqueueBuffers(ALuint source, ALsizei nb, ALuint* buffers)
{
    std::lock_guard<std::mutex> lk(Audio().mx);
    auto it = Audio().sources.find(source);
    if (it == Audio().sources.end() || nb <= 0) return;
    ALSrc& S = it->second;
    const size_t cnt = std::min(size_t(nb), std::min(S.qPos, S.queue.size()));
    for (size_t i = 0; i < cnt; ++i)
        if (buffers) buffers[i] = S.queue[i];
    if (cnt > 0)
    {
        S.queue.erase(S.queue.begin(), S.queue.begin() + cnt);
        S.qPos = (S.qPos > cnt) ? (S.qPos - cnt) : 0;
    }
}

} // extern "C"
