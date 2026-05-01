#pragma once

#include <furi.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <subghz/subghz.h>
#include <subghz/devices/cc1101_configs.h>
#include <lib/subghz/subghz_tx_rx_worker.h>
#include <furi_hal_subghz.h>
#include <furi_hal_resources.h>
#include <math.h>
#include <applications/services/power/power_service/power.h>
#include <applications/drivers/subghz/cc1101_ext/cc1101_ext_interconnect.h>
#include <lib/subghz/devices/cc1101_int/cc1101_int_interconnect.h>
#include <notification/notification.h>
#include <notification/notification_messages.h>

#define MAX_DETECTED_FREQUENCIES 10
#define SPECTRUM_WIDTH 60
#define SPECTRUM_HEIGHT 40
#define SPECTRUM_X 65
#define SPECTRUM_Y 10

typedef enum {
    AppModeSplash,
    AppModeIdle,
    AppModeScanning,
    AppModeJamming,
} AppMode;

typedef enum {
    JammerModeOok650Async,
    JammerMode2FSKDev238Async,
    JammerMode2FSKDev476Async,
    JammerModeMSK99_97KbAsync,
    JammerModeGFSK9_99KbAsync,
    JammerModeBruteforce,
    JammerModeSineWave,
    JammerModeSquareWave,
    JammerModeSawtoothWave,
    JammerModeWhiteNoise,
    JammerModeTriangleWave,
    JammerModeChirp,
    JammerModeGaussianNoise,
    JammerModeBurst
} JammerMode;

typedef struct {
    uint32_t frequency;
    bool selected;
    uint8_t rssi_peak;
} DetectedFrequency;

typedef struct {
    Gui* gui;
    ViewPort* view_port;
    FuriMessageQueue* event_queue;
    NotificationApp* notifications;

    AppMode mode;
    bool running;

    DetectedFrequency detected[MAX_DETECTED_FREQUENCIES];
    uint8_t detected_count;
    int8_t list_index;

    uint8_t spectrum[SPECTRUM_WIDTH];
    uint8_t spectrum_index;

    bool show_manual_popup;
    uint32_t manual_frequency;
    uint8_t manual_cursor;
    bool manual_tx_running;

    const SubGhzDevice* device;

    FuriThread* tx_thread;
    bool tx_running;
    JammerMode jamming_mode;

    uint8_t hopping_index;
    bool hopping_enabled;
    uint32_t jamming_frequency;
    bool ext_power_on;
} JammerApp;

JammerApp* jammer_app_alloc();
void jammer_app_free(JammerApp* app);
int32_t rf_jammer_app(void* p);
