#include "gba-sound.h"
#include "gamecube.h"
#include "second-pad.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <malloc.h>
#include <coreinit/cache.h>
#include <coreinit/event.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <padscore/wpad.h>
#include <proc_ui/procui.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>
#include "choices.h"
#include "gamecube.h"
#include "handhelds.h"
#include "system.h"

GbaSoundStats gbaSoundStats;

// A GBA makes 280896 cycles' worth of samples for each of the TV's frames, a little more than 32768 a second
static const float GBA_RATE = 280896 / 512.0f * 60000 / 1001;

// Samples on their way from one thread to another
template <int SIZE> class Queue {
public:
    int count() const { return in - out; }
    void add(int16_t s) {
        if (count() == SIZE) return;
        samples[in % SIZE] = s;
        in++;
    }
    int16_t take() {
        const int16_t s = samples[out % SIZE];
        out++;
        return s;
    }

private:
    int16_t samples[SIZE];
    std::atomic<uint32_t> in{ 0 }, out{ 0 };
};

// --- The GamePad and the TV: a voice of the console for each GBA, going round a ring that's written ahead of it ---

class Speaker {
public:
    void prepare() {
        ring = (int16_t *)MEMAllocFromDefaultHeapEx(RING * 2, 64);
        voice = ring ? AXAcquireVoice(31, nullptr, nullptr) : nullptr;
        if (!voice) return;
        AXVoiceBegin(voice);
        AXSetVoiceType(voice, 0);
        AXSetVoiceSrcType(voice, AX_VOICE_SRC_TYPE_LINEAR);
        AXSetVoiceSrcRatio(voice, GBA_RATE / 32000);
        AXSetVoiceState(voice, AX_VOICE_STATE_STOPPED);
        AXVoiceEnd(voice);
    }
    void play(Queue<4096> &from, int pad) { // On a GamePad, 0 or 1, or on the TV with -1
        if (!voice) return;
        if (!playing) begin(pad);
        AXVoiceOffsets now;
        AXGetVoiceOffsets(voice, &now);
        const int waiting = (writeAt - int(now.currentOffset) + RING) % RING;
        if (waiting < 96 || waiting > RING - 1200) writeAt = (now.currentOffset + AHEAD) % RING; // It ran dry
        while (from.count()) {
            ring[writeAt] = from.take() * 48;
            writeAt = (writeAt + 1) % RING;
        }
        DCStoreRange(ring, RING * 2);
    }
    void stop() {
        if (playing) setState(AX_VOICE_STATE_STOPPED);
        playing = false;
    }
    void free() {
        stop();
        if (voice) AXFreeVoice(voice);
        voice = nullptr;
    }

private:
    static const int RING = 4096, AHEAD = 1400; // Samples
    int16_t *ring = nullptr;
    AXVoice *voice = nullptr;
    int writeAt = 0;
    bool playing = false;

    void setState(AXVoiceState state) {
        AXVoiceBegin(voice);
        AXSetVoiceState(voice, state);
        AXVoiceEnd(voice);
    }
    void begin(int pad) {
        memset(ring, 0, RING * 2);
        DCStoreRange(ring, RING * 2);
        writeAt = AHEAD;
        AXVoiceDeviceMixData on[6] = {}, off[6] = {};
        on[0].bus[0].volume = on[1].bus[0].volume = pad >= 0 ? 0x8000 : 0x4000; // Quieter among the game's own sounds
        AXVoiceVeData volume = { 0x8000, 0 };
        AXVoiceOffsets all = { AX_VOICE_FORMAT_LPCM16, AX_VOICE_LOOP_ENABLED, 0, RING - 1, 0, ring };
        AXVoiceBegin(voice);
        AXSetVoiceVe(voice, &volume);
        AXSetVoiceDeviceMix(voice, AX_DEVICE_TYPE_TV, 0, pad >= 0 ? off : on);
        AXSetVoiceDeviceMix(voice, AX_DEVICE_TYPE_DRC, 0, pad == 0 ? on : off);
        if (twoPads) AXSetVoiceDeviceMix(voice, AX_DEVICE_TYPE_DRC, 1, pad == 1 ? on : off);
        AXSetVoiceOffsets(voice, &all);
        AXSetVoiceState(voice, AX_VOICE_STATE_PLAYING);
        AXVoiceEnd(voice);
        playing = true;
    }
};

// --- Wii Remotes. They take 6000 samples a second, in packets of 40 as 20 bytes ---

// The packets have 4 bits for each sample, which can't follow a GBA's square waves: they crackle. So this rounds them off first,
// leaving out what's above 1300 Hz. It also leaves out what's below 600 Hz, as the small speaker hardly plays that, which makes
// room for the rest to be louder
class Smoother {
public:
    float next(float in) {
        return 28000 * tanhf(second.next(first.next(deep.next(in))) * 320 / 28000); // Rounds off peaks that would be too loud
    }

private:
    struct Filter {
        float b0, b1, a1, a2, x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        Filter(float frequency, float quality, bool high) { // Leaves out what's below the frequency, or else what's above
            const float angle = 2 * float(M_PI) * frequency / GBA_RATE, part = sinf(angle) / 2 / quality, c = cosf(angle);
            b0 = (high ? 1 + c : 1 - c) / 2 / (1 + part);
            b1 = high ? -2 * b0 : 2 * b0;
            a1 = -2 * c / (1 + part);
            a2 = (1 - part) / (1 + part);
        }
        float next(float x) {
            const float y = b0 * (x + x2) + b1 * x1 - a1 * y1 - a2 * y2;
            x2 = x1, x1 = x;
            y2 = y1, y1 = y;
            return y;
        }
    };
    Filter deep{ 600, 0.7071f, true }, first{ 1300, 0.5412f, false }, second{ 1300, 1.3066f, false }; // The two make a steeper one
};
class RemoteSpeaker {
public:
    void turnOn(WPADChan c, bool wanted) {
        // Or off. Tried again about every second until it works, also after the remote was gone
        WPADExtensionType kind;
        if (WPADProbe(c, &kind) != WPAD_ERROR_NONE || kind == WPAD_EXT_PRO_CONTROLLER || bool(WPADIsSpeakerEnabled(c)) == wanted) {
            wait = 60;
            return;
        }
        if (--wait > 0) return;
        wait = 60;
        if (!wanted) {
            WPADControlSpeaker(c, WPAD_SPEAKER_CMD_OFF, nullptr);
            return;
        }
        WPADControlSpeaker(c, WPAD_SPEAKER_CMD_ON, [](WPADChan c, WPADError error) {
            if (error == WPAD_ERROR_NONE) WPADControlSpeaker(c, WPAD_SPEAKER_CMD_PLAY, nullptr);
        });
    }
    bool isOn(WPADChan c) const {
        WPADExtensionType kind;
        return WPADProbe(c, &kind) == WPAD_ERROR_NONE && kind != WPAD_EXT_PRO_CONTROLLER && WPADIsSpeakerEnabled(c);
    }
    void add(int sample) {
        // About one in five is sent
        const float smooth = smoother.next(sample);
        position += 6000 / GBA_RATE;
        if (position < 1) return;
        position -= 1;
        queue.add(smooth * 0.8f * choices.remoteVolume / MOST_VOLUME); // As loud as they can be is a bit too loud
    }
    void beep() {
        if (queue.count()) return; // Still at the last one
        // Three notes like the game's tune, so that it's as loud
        static const int notes[] = { 134, 93, 68 }, LONG = 3000; // In samples a wave
        for (int i = 0; i < LONG * 3; i++) add(i % notes[i / LONG] * 4 < notes[i / LONG] ? 85 : -85);
    }
    bool send(WPADChan c, OSTime now, OSTime &next) {
        // Returns if there's more, and moves `next` up to when. It begins when there's enough for the time until the next frame
        if (!sending && queue.count() < AHEAD) return false;
        if (!queue.count()) return sending = false;
        if (!sending) due = now;
        if (now >= due) {
            if (!WPADCanSendStreamData(c)) {
                // With several remotes at once this is often so for a moment. A packet that's much too late leaves a hole in the sound
                gbaSoundStats.busy++;
                if (++refused > 400) {
                    while (queue.count()) queue.take(); // It's gone
                    refused = 0;
                    return sending = false;
                }
                next = std::min(next, now + OSTime(OSMillisecondsToTicks(1)));
                return true;
            }
            sendPacket(c);
            due = std::max(due + EVERY, now - EVERY * 2); // Catches up if it was late
        }
        next = std::min(next, due);
        return true;
    }

private:
    static const int PACKET = 40, AHEAD = 320;
    const OSTime EVERY = OSNanosecondsToTicks(6666667); // What a packet's samples last
    OSTime due = 0; // When the next one should go
    Queue<2048> queue;
    WENCParams progress = {};
    std::atomic<bool> sending{ false };
    int wait = 60, refused = 0;
    Smoother smoother;
    float position = 0;

    void sendPacket(WPADChan c) {
        refused = 0;
        int16_t samples[PACKET];
        uint8_t packet[PACKET / 2];
        for (int16_t &s : samples) s = queue.count() ? queue.take() : 0;
        WENCGetEncodeData(&progress, sending ? WENC_MODE_CONTINUE : WENC_MODE_RESET, samples, PACKET, packet);
        WPADSendStreamData(c, packet, sizeof(packet));
        gbaSoundStats.packets++;
        sending = true;
    }
};

static Speaker speakers[4]; // For each GBA
static RemoteSpeaker remotes[4]; // For each Wii Remote
static Queue<4096> played[4];
static int silent[4] = { 1 << 20, 1 << 20, 1 << 20, 1 << 20 }; // Samples since each GBA's last sound
static OSThread *sender = nullptr;
static OSEvent wake;
static std::atomic<bool> stopping{ false }, away{ false }; // Away in the HOME menu

static int sendToRemotes(int, void *) {
    while (!stopping) {
        OSWaitEvent(&wake);
        for (bool more = true; more && !stopping && !away;) {
            more = false;
            const OSTime now = OSGetTime();
            OSTime next = now + OSMillisecondsToTicks(7);
            for (int i = 0; i < 4; i++) more |= remotes[i].send(WPADChan(i), now, next);
            const OSTime left = next - OSGetTime();
            if (more && left > 0) OSSleepTicks(left);
        }
    }
    return 0;
}

void gbaPlays(int port, int sample) {
    // Silence is passed on for a third of a second, which goes round the ring once, and then no more
    static const int LONG = 11000;
    if (sample) {
        if (silent[port] >= LONG) gbaSoundStats.tunes++;
        silent[port] = 0;
    }
    else if (silent[port] >= LONG) return;
    else silent[port]++;
    played[port].add(sample);
}

void updateGbaSound(const int *controllers, bool quiet) {
    static int idle[4];
    bool sent = false;
    gbaSoundStats.speakers = 0;
    for (int i = 0; i < 4; i++) {
        remotes[i].turnOn(WPADChan(i), choices.remoteSound);
        gbaSoundStats.speakers |= remotes[i].isOn(WPADChan(i)) << i;
    }
    for (int i = 0; i < 4; i++) {
        const int to = controllers[i];
        if (!played[i].count()) {
            if (++idle[i] > 10) speakers[i].stop();
            continue;
        }
        idle[i] = 0;
        if (quiet) while (played[i].count()) played[i].take();
        else if (choices.remoteSound && to >= 0 && to < 4 && (gbaSoundStats.speakers >> to & 1)) {
            while (played[i].count()) remotes[to].add(played[i].take());
            sent = true;
        }
        else if (is3ds(to) && handheldHears(to - FIRST_3DS)) {
            speakers[i].stop();
            while (played[i].count()) soundToHandheld(to - FIRST_3DS, played[i].take());
        }
        else speakers[i].play(played[i], to == GAMEPAD ? 0 : to == SECOND_PAD ? 1 : -1);
    }
    if (quiet) for (Speaker &s : speakers) s.stop();
    if (sent) OSSignalEvent(&wake);
}

void tryRemoteSound() {
    if (!sender || !choices.remoteSound) return;
    for (int i = 0; i < 4; i++)
        if (remotes[i].isOn(WPADChan(i))) remotes[i].beep();
    OSSignalEvent(&wake);
}

void startGbaSound() {
    for (Speaker &s : speakers) s.prepare();
    ProcUIRegisterCallback(
        PROCUI_CALLBACK_RELEASE,
        [](void *) -> uint32_t {
            away = true;
            for (Speaker &s : speakers) s.stop();
            return 0;
        },
        nullptr, 45);
    ProcUIRegisterCallback(
        PROCUI_CALLBACK_ACQUIRE,
        [](void *) -> uint32_t {
            away = false;
            return 0;
        },
        nullptr, 205);
    OSInitEvent(&wake, FALSE, OS_EVENT_MODE_AUTO);
    static const int STACK = 0x4000;
    sender = (OSThread *)memalign(16, sizeof(OSThread));
    memset(sender, 0, sizeof(OSThread));
    // It has little to do, but on time, so it comes before the GBAs of its core
    OSCreateThread(sender, sendToRemotes, 0, nullptr, (uint8_t *)memalign(16, STACK) + STACK, STACK, 12, OS_THREAD_ATTRIB_AFFINITY_CPU2);
    OSResumeThread(sender);
}

void stopGbaSound() {
    if (!sender) return;
    stopping = true;
    OSSignalEvent(&wake);
    waitForEnd(sender, "GBA sound");
    sender = nullptr;
    for (int i = 0; i < 4; i++)
        if (remotes[i].isOn(WPADChan(i))) WPADControlSpeaker(WPADChan(i), WPAD_SPEAKER_CMD_OFF, nullptr);
    for (Speaker &s : speakers) s.free();
}
