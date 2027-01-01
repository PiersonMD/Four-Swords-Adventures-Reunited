#include "adapter.h"
#include "gamecube.h"
#include "log.h"
#include <cstring>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <nsyshid/hid.h>

volatile uint32_t adapterReports = 0, adapterErrors = 0;
volatile bool adapterThere = false;
static HIDClient client;
static volatile uint32_t handle = 0;
static volatile bool on = false, reading = false;
// The USB system writes here by itself, so nothing else may share its cache lines
alignas(64) static uint8_t report[128], command[64];
alignas(64) static uint8_t motors[64];
static volatile bool telling = false;
static uint32_t told = 0; // The ports that rumble
static GameCubePort ports[4];
static OSMutex lock;

static void gone() {
    OSLockMutex(&lock);
    for (auto &p : ports) p.there = false, p.keys = 0;
    OSUnlockMutex(&lock);
}
static void hasRead(uint32_t from, int32_t error, uint8_t *data, uint32_t size, void *);
static void read() {
    if (!on || !adapterThere) return;
    reading = true;
    if (HIDRead(handle, report, ADAPTER_REPORT, hasRead, nullptr) < 0) reading = false, adapterErrors = adapterErrors + 1;
}
static void hasRead(uint32_t from, int32_t error, uint8_t *data, uint32_t size, void *) {
    if (from != handle) return; // An adapter that's gone
    reading = false;
    if (error || !data) {
        adapterErrors = adapterErrors + 1;
        return;
    } // updateAdapter tries again
    if (size >= uint32_t(ADAPTER_REPORT) && data[0] == 0x21) {
        OSLockMutex(&lock);
        for (int i = 0; i < 4; i++) ports[i].read(data + 1 + i * 9);
        OSUnlockMutex(&lock);
        adapterReports = adapterReports + 1;
    }
    read();
}
static void hasStarted(uint32_t from, int32_t error, uint8_t *, uint32_t, void *) {
    if (from != handle) return;
    if (error) adapterErrors = adapterErrors + 1;
    read();
}
static void start() {
    // It reports nothing until it's told to
    command[0] = 0x13;
    reading = true;
    if (HIDWrite(handle, command, 1, hasStarted, nullptr) < 0) reading = false, adapterErrors = adapterErrors + 1;
}
static int32_t attach(HIDClient *, HIDDevice *device, HIDAttachEvent event) {
    // The console leaves these numbers as USB sends them, low byte first
    auto is = [](uint16_t v, uint16_t want) { return v == want || v == uint16_t(want << 8 | want >> 8); };
    if (!is(device->vid, 0x057E) || !is(device->pid, 0x0337)) return 0; // Something else's
    if (event == HID_DEVICE_ATTACH) {
        if (adapterThere) return 0; // One is enough for four players
        handle = device->handle;
        adapterThere = true;
        told = 0;
        telling = false;
        start();
        return 1;
    }
    if (device->handle != handle) return 0;
    adapterThere = false;
    reading = false;
    handle = 0;
    gone();
    return 1;
}

void startAdapter() {
    OSInitMutex(&lock);
    on = true;
    HIDAddClient(&client, attach);
}
void stopAdapter() {
    if (!on) return;
    on = false;
    // Its last report is still on the way. It comes within some milliseconds, and after it nothing asks for another. Otherwise it could
    // arrive when the game's variables are gone
    for (int wait = 0; wait < 100 && adapterThere && (reading || telling); wait++) OSSleepTicks(OSMillisecondsToTicks(2));
    if (adapterThere && (reading || telling)) noteStep("  the adapter's last report DIDN'T COME");
    HIDDelClient(&client);
}
void updateAdapter() {
    static uint32_t last = 0, quiet = 0;
    if (!on || !adapterThere || adapterReports != last) {
        last = adapterReports;
        quiet = 0;
        return;
    }
    // It reports many times a second, also when nothing is pressed. Start it again if it stopped, as after the HOME menu
    if (++quiet == 15) gone(); // Rather than keep walking
    if (quiet >= 30 && quiet % 30 == 0 && (!reading || quiet % 120 == 0)) start();
}
void adapterRumble(uint32_t which) {
    // Its last message may still be on the way. Then this waits for the next frame
    if (!on || !adapterThere || which == told || telling) return;
    motors[0] = 0x11;
    for (int i = 0; i < 4; i++) motors[1 + i] = which >> i & 1;
    telling = true;
    const auto done = [](uint32_t from, int32_t, uint8_t *, uint32_t, void *) {
        if (from == handle) telling = false;
    };
    if (HIDWrite(handle, motors, 5, done, nullptr) < 0) telling = false;
    else told = which;
}
uint32_t gameCubeKeys(int port, bool &connected) {
    OSLockMutex(&lock);
    connected = ports[port].there;
    uint32_t keys = ports[port].keys;
    OSUnlockMutex(&lock);
    return keys;
}
void adapterTest(int port, const uint8_t *nine) {
    OSLockMutex(&lock);
    ports[port].read(nine);
    OSUnlockMutex(&lock);
}
