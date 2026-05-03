#include "jammer_app.h"
#include <furi_hal.h>
#include <input/input.h>
#include <stdlib.h>

#define TAG "RFJammer"

static const uint32_t common_frequencies[] = {
    315000000, 318000000, 390000000, 433075000, 433420000, 
    433889000, 433920000, 434420000, 434775000, 438900000,
    868350000, 868850000, 868950000, 915000000, 925000000
};
#define COMMON_FREQ_COUNT (sizeof(common_frequencies) / sizeof(common_frequencies[0]))

static const char* jamming_modes[] = {
    "OOK 650kHz", "2FSK 2.38kHz", "2FSK 47.6kHz", "MSK 99.97Kb", "GFSK 9.99Kb",
    "Bruteforce", "Sine Wave", "Square Wave", "Sawtooth", "White Noise",
    "Triangle", "Chirp", "Gaussian", "Burst"
};

static void jammer_stop_tx(JammerApp* app);
static int32_t jammer_tx_thread(void* context);
static void jammer_start_tx(JammerApp* app, uint32_t freq);

static void jammer_draw_callback(Canvas* canvas, void* context) {
    JammerApp* app = (JammerApp*)context;
    canvas_clear(canvas);

    if(app->mode == AppModeSplash) {
        if((furi_get_tick() / 333) % 2 == 0) {
            canvas_set_font(canvas, FontPrimary);
            canvas_draw_str_aligned(canvas, 64, 32, AlignCenter, AlignCenter, "Frequency Analyzing");
            canvas_draw_str_aligned(canvas, 64, 44, AlignCenter, AlignCenter, "Started !");
        }
        return;
    }

    canvas_set_color(canvas, ColorBlack);
    canvas_draw_frame(canvas, SPECTRUM_X, SPECTRUM_Y, SPECTRUM_WIDTH, SPECTRUM_HEIGHT);
    canvas_set_font(canvas, FontSecondary);
    if(app->list_index >= 0 && app->list_index < app->detected_count) {
        char rssi_buf[16];
        snprintf(rssi_buf, sizeof(rssi_buf), "RSSI: %d dBm", (int)app->detected[app->list_index].rssi_peak - 120);
        canvas_draw_str_aligned(canvas, SPECTRUM_X + SPECTRUM_WIDTH / 2, SPECTRUM_Y - 2, AlignCenter, AlignBottom, rssi_buf);
    } else {
        canvas_draw_str_aligned(canvas, SPECTRUM_X + SPECTRUM_WIDTH / 2, SPECTRUM_Y - 2, AlignCenter, AlignBottom, "SPECTRUM");
    }

    canvas_set_font(canvas, FontSecondary);
    bool is_ext = (app->device == subghz_devices_get_by_name("cc1101_ext"));
    canvas_draw_str(canvas, SPECTRUM_X + SPECTRUM_WIDTH - 18, SPECTRUM_Y + 8, is_ext ? "EXT" : "INT");

    for(uint8_t gx = 5; gx < SPECTRUM_WIDTH - 2; gx += 10) {
        for(uint8_t gy = 2; gy < SPECTRUM_HEIGHT - 2; gy += 4) {
            canvas_draw_dot(canvas, SPECTRUM_X + gx, SPECTRUM_Y + gy);
        }
    }

    uint8_t prev_x = SPECTRUM_X + 1;
    uint8_t prev_y = SPECTRUM_Y + SPECTRUM_HEIGHT - 1;

    for(uint8_t i = 0; i < SPECTRUM_WIDTH - 2; i++) {
        uint8_t val = app->spectrum[(app->spectrum_index + i) % SPECTRUM_WIDTH];
        if(app->mode == AppModeJamming) {
            val = (val / 2) + (rand() % 128); 
        }

        uint8_t h = (val * (SPECTRUM_HEIGHT - 2)) / 255;
        uint8_t curr_x = SPECTRUM_X + 1 + i;
        uint8_t curr_y = SPECTRUM_Y + SPECTRUM_HEIGHT - 1 - h;

        if(i > 0) {
            canvas_draw_line(canvas, prev_x, prev_y, curr_x, curr_y);
        } else {
            canvas_draw_dot(canvas, curr_x, curr_y);
        }

        for(uint8_t fy = curr_y + 1; fy < SPECTRUM_Y + SPECTRUM_HEIGHT - 1; fy++) {
            if((curr_x % 2 == 0) && (fy % 2 == 0)) { 
                canvas_draw_dot(canvas, curr_x, fy);
            }
        }

        if(val > 180) { 
            canvas_draw_line(canvas, curr_x - 1, curr_y - 2, curr_x + 1, curr_y - 2);
        }

        prev_x = curr_x;
        prev_y = curr_y;
    }

    int title_w = canvas_string_width(canvas, "DETECTED:");
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_rbox(canvas, 0, 0, title_w + 4, 11, 2);
    canvas_set_color(canvas, ColorWhite);
    canvas_draw_str(canvas, 2, 9, "DETECTED:");
    canvas_set_color(canvas, ColorBlack);
    uint8_t window_size = 4;
    uint8_t start_idx = 0;
    if(app->list_index >= window_size) {
        start_idx = app->list_index - window_size + 1;
    }
    for(uint8_t i = start_idx; i < start_idx + window_size && i < app->detected_count; i++) {
        uint8_t display_idx = i - start_idx;
        uint8_t y = 18 + (display_idx * 9);
        if(i == app->list_index) {
            canvas_draw_box(canvas, 0, y - 7, 62, 9);
            canvas_set_color(canvas, ColorWhite);
        } else {
            canvas_set_color(canvas, ColorBlack);
        }
        char freq_buf[14];
        snprintf(freq_buf, sizeof(freq_buf), "%lu.%03lu", 
                 app->detected[i].frequency / 1000000, 
                 (app->detected[i].frequency % 1000000) / 1000);
        canvas_draw_str(canvas, 12, y, freq_buf);
        canvas_draw_frame(canvas, 2, y - 6, 7, 7);
        if(app->detected[i].selected) {
            canvas_draw_box(canvas, 3, y - 5, 5, 5);
        }
        canvas_set_color(canvas, ColorBlack);
    }

    canvas_draw_line(canvas, 0, 54, 50, 54);
    canvas_set_font(canvas, FontSecondary);
    if(app->mode == AppModeScanning) {
        canvas_draw_str(canvas, 2, 63, "SCANNING...");
    } else if(app->mode == AppModeJamming) {
        canvas_draw_str(canvas, 2, 63, "JAMMING!");

        const char* mode_name = jamming_modes[app->jamming_mode];
        int mode_w = canvas_string_width(canvas, mode_name);

        int box_x = SPECTRUM_X + SPECTRUM_WIDTH - mode_w - 4;
        canvas_set_color(canvas, ColorBlack);
        canvas_draw_rbox(canvas, box_x, 54, mode_w + 4, 10, 2);
        canvas_set_color(canvas, ColorWhite);
        canvas_draw_str(canvas, box_x + 2, 62, mode_name);
        canvas_set_color(canvas, ColorBlack);

        if(furi_get_tick() % 500 < 250) canvas_draw_circle(canvas, box_x - 6, 59, 2);
    } else {
        canvas_draw_str(canvas, 2, 63, "IDLE");
    }

    if(app->show_manual_popup) {
        canvas_set_color(canvas, ColorWhite);
        canvas_draw_box(canvas, 10, 10, 108, 44);
        canvas_set_color(canvas, ColorBlack);
        canvas_draw_frame(canvas, 10, 10, 108, 44);

        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(canvas, 64, 16, AlignCenter, AlignTop, "MANUAL FREQ");

        char freq_str[16];
        snprintf(freq_str, sizeof(freq_str), "%03ld.%02ld", 
                 app->manual_frequency / 1000000, 
                 (app->manual_frequency % 1000000) / 10000);

        int x = 32;
        int digit_position = 0;

        canvas_set_font(canvas, FontPrimary);
        for(size_t i = 0; i < strlen(freq_str); i++) {
            char temp[2] = {freq_str[i], '\0'};
            bool is_digit = (freq_str[i] >= '0' && freq_str[i] <= '9');
            bool highlight = is_digit && (digit_position == app->manual_cursor);

            int w = canvas_string_width(canvas, temp);
            canvas_draw_str(canvas, x, 33, temp);

            if(highlight) {
                canvas_draw_line(canvas, x, 36, x + w - 1, 36);
                canvas_draw_line(canvas, x, 37, x + w - 1, 37);
            }

            x += w + 2;
            if(is_digit) digit_position++;
        }

        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str(canvas, x + 2, 33, "MHz");

        canvas_set_font(canvas, FontSecondary);
        canvas_draw_str_aligned(canvas, 64, 48, AlignCenter, AlignBottom, jamming_modes[app->jamming_mode]);
    }
}

static void jammer_update_leds(JammerApp* app) {
    notification_message(app->notifications, &sequence_reset_rgb);
    if(app->mode == AppModeSplash) {

    } else if(app->show_manual_popup) {
        if(app->manual_tx_running) {
            notification_message(app->notifications, &sequence_blink_red_100);
        } else {
            notification_message(app->notifications, &sequence_blink_magenta_100);
        }
    } else if(app->mode == AppModeJamming) {
        notification_message(app->notifications, &sequence_blink_red_100);
    } else if(app->mode == AppModeScanning) {
        notification_message(app->notifications, &sequence_blink_cyan_100);
    } else if(app->mode == AppModeIdle) {
        notification_message(app->notifications, &sequence_blink_yellow_100);
    }
}

static void jammer_input_callback(InputEvent* input_event, void* context) {
    JammerApp* app = (JammerApp*)context;

    furi_message_queue_put(app->event_queue, input_event, 0);
}

static void jammer_stop_tx(JammerApp* app) {
    if(app->tx_running) {
        app->tx_running = false;
        if(app->tx_thread) {
            furi_thread_join(app->tx_thread);
            furi_thread_free(app->tx_thread);
            app->tx_thread = NULL;
        }
    }
    if(app->device) {
        subghz_devices_idle(app->device);
    }
}

static int32_t jammer_tx_thread(void* context) {
    JammerApp* app = context;

    FuriHalSubGhzPreset preset = FuriHalSubGhzPresetOok650Async;
    switch(app->jamming_mode) {
        case JammerMode2FSKDev238Async: preset = FuriHalSubGhzPreset2FSKDev238Async; break;
        case JammerMode2FSKDev476Async: preset = FuriHalSubGhzPreset2FSKDev476Async; break;
        case JammerModeMSK99_97KbAsync: preset = FuriHalSubGhzPreset2FSKDev476Async; break; 
        case JammerModeGFSK9_99KbAsync: preset = FuriHalSubGhzPreset2FSKDev12KAsync; break; 
        default: preset = FuriHalSubGhzPresetOok650Async; break;
    }

    subghz_devices_idle(app->device);
    subghz_devices_load_preset(app->device, preset, NULL);
    subghz_devices_set_frequency(app->device, app->jamming_frequency);

    furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);

    subghz_devices_set_tx(app->device);

    uint32_t last_hop_tick = furi_get_tick();
    bool gdo0_state = false;

    while(app->tx_running) {

        if(app->hopping_enabled && (furi_get_tick() - last_hop_tick > 50)) {
            if(app->detected_count > 0) {
                uint8_t start_idx = app->hopping_index;
                bool found = false;
                do {
                    app->hopping_index = (app->hopping_index + 1) % app->detected_count;
                    if(app->detected[app->hopping_index].selected) {
                        found = true;
                        break;
                    }
                } while(app->hopping_index != start_idx);

                if(found) {
                    subghz_devices_idle(app->device);
                    furi_delay_ms(2); 
                    subghz_devices_set_frequency(
                        app->device, app->detected[app->hopping_index].frequency);
                    furi_delay_ms(2); 
                    subghz_devices_set_tx(app->device); 
                }
            }
            last_hop_tick = furi_get_tick();
        }

        switch(app->jamming_mode) {
            case JammerModeOok650Async:
            case JammerModeBruteforce:

                furi_hal_gpio_write(&gpio_cc1101_g0, true);
                furi_delay_ms(10);
                break;
            case JammerModeSquareWave:
                gdo0_state = !gdo0_state;
                furi_hal_gpio_write(&gpio_cc1101_g0, gdo0_state);
                furi_delay_us(500); 
                break;
            case JammerModeBurst:
                furi_hal_gpio_write(&gpio_cc1101_g0, true);
                furi_delay_ms(2);
                furi_hal_gpio_write(&gpio_cc1101_g0, false);
                furi_delay_ms(8);
                break;
            default: 
                gdo0_state = (rand() % 2 == 0);
                furi_hal_gpio_write(&gpio_cc1101_g0, gdo0_state);
                furi_delay_us(100 + (rand() % 400)); 
                break;
        }

        furi_thread_yield();
    }

    subghz_devices_idle(app->device);

    furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    return 0;
}

static void jammer_start_tx(JammerApp* app, uint32_t freq) {
    jammer_stop_tx(app);
    if(!app->device) return;

    subghz_devices_idle(app->device);

    app->jamming_frequency = freq;
    app->tx_running = true;
    app->tx_thread = furi_thread_alloc();
    furi_thread_set_name(app->tx_thread, "JammerTX");
    furi_thread_set_stack_size(app->tx_thread, 2048);
    furi_thread_set_context(app->tx_thread, app);
    furi_thread_set_callback(app->tx_thread, jammer_tx_thread);
    furi_thread_start(app->tx_thread);
}

JammerApp* jammer_app_alloc() {
    JammerApp* app = malloc(sizeof(JammerApp));
    app->gui = furi_record_open(RECORD_GUI);
    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, jammer_draw_callback, app);
    view_port_input_callback_set(app->view_port, jammer_input_callback, app);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    app->event_queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    app->notifications = furi_record_open(RECORD_NOTIFICATION);

    app->tx_thread = NULL;
    app->tx_running = false;
    app->jamming_mode = JammerModeOok650Async;

    app->mode = AppModeSplash;
    app->running = true;
    app->detected_count = 0;
    app->list_index = -1;
    app->show_manual_popup = false;
    app->manual_frequency = 433920000;
    app->manual_cursor = 2;
    app->manual_tx_running = false;

    memset(app->spectrum, 0, sizeof(app->spectrum));
    app->spectrum_index = 0;

    subghz_devices_init();

    Power* power = furi_record_open(RECORD_POWER);
    bool otg_was_enabled = furi_hal_power_is_otg_enabled();
    if(!otg_was_enabled) {
        power_enable_otg(power, true);
        furi_delay_ms(10); 
    }

    const SubGhzDevice* ext_device = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_EXT_NAME);
    if(ext_device && subghz_devices_is_connect(ext_device)) {
        app->device = ext_device;
        app->ext_power_on = true;
        FURI_LOG_I(TAG, "External CC1101 detected");
    } else {
        if(!otg_was_enabled) {
            power_enable_otg(power, false); 
        }
        app->device = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);
        app->ext_power_on = false;
        FURI_LOG_I(TAG, "Using internal CC1101");
    }
    furi_record_close(RECORD_POWER);

    if(!app->device) {
        return NULL;
    }

    subghz_devices_begin(app->device);
    subghz_devices_idle(app->device);

    subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
    return app;
}

void jammer_app_free(JammerApp* app) {
    if(!app) return;

    jammer_stop_tx(app);

    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    furi_record_close(RECORD_GUI);

    if(app->device) {
        subghz_devices_idle(app->device);
        subghz_devices_sleep(app->device); 
        subghz_devices_end(app->device);
    }
    subghz_devices_deinit();

    if(app->ext_power_on) {
        Power* power = furi_record_open(RECORD_POWER);
        power_enable_otg(power, false);
        furi_record_close(RECORD_POWER);
    }

    notification_message(app->notifications, &sequence_reset_rgb);
    furi_record_close(RECORD_NOTIFICATION);

    furi_message_queue_free(app->event_queue);
    free(app);
}

int32_t rf_jammer_app(void* p) {
    UNUSED(p);
    JammerApp* app = jammer_app_alloc();
    if(!app) {
        FURI_LOG_E(TAG, "Failed to allocate app or hardware");
        return -1;
    }

    app->hopping_enabled = false;

    notification_message(app->notifications, &sequence_blink_magenta_100);
    furi_delay_ms(1000);
    notification_message(app->notifications, &sequence_blink_cyan_100);
    furi_delay_ms(1000);

    app->mode = AppModeScanning;
    app->detected_count = 0;
    app->list_index = -1;
    jammer_update_leds(app);

    InputEvent event;
    uint32_t last_scan_tick = 0;
    uint8_t scan_idx = 0;

    while(app->running) {
        if(furi_message_queue_get(app->event_queue, &event, 10) == FuriStatusOk) {
            if(event.type == InputTypeRelease && app->show_manual_popup && app->manual_tx_running) {
                if(event.key == InputKeyUp || event.key == InputKeyDown) {
                    jammer_start_tx(app, app->manual_frequency);
                }
            }

            if(event.type == InputTypeShort || event.type == InputTypeLong || event.type == InputTypeRepeat) {
                if(app->show_manual_popup) {
                    if(event.key == InputKeyBack) {
                        app->show_manual_popup = false;
                        if(app->manual_tx_running) {
                            jammer_stop_tx(app);
                            app->manual_tx_running = false;
                            subghz_devices_idle(app->device);
                            subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
                        }
                        jammer_update_leds(app);
                    } else if(event.key == InputKeyOk) {
                        if(event.type == InputTypeShort) {
                            if(app->manual_tx_running) jammer_stop_tx(app);

                            app->jamming_mode = (app->jamming_mode + 1) % 14;

                            if(app->manual_tx_running) {
                                jammer_start_tx(app, app->manual_frequency);
                            }
                            jammer_update_leds(app);
                        }
                    } else if(event.key == InputKeyUp || event.key == InputKeyDown) {
                        uint32_t step = 10000;
                        if(app->manual_cursor == 0) step = 100000000;
                        else if(app->manual_cursor == 1) step = 10000000;
                        else if(app->manual_cursor == 2) step = 1000000;
                        else if(app->manual_cursor == 3) step = 100000;

                        if(event.key == InputKeyUp) app->manual_frequency += step;
                        else app->manual_frequency -= step;
                    } else if(event.key == InputKeyLeft) {
                        if(app->manual_cursor > 0) app->manual_cursor--;
                    } else if(event.key == InputKeyRight) {
                        if(app->manual_cursor < 4) app->manual_cursor++;
                    }
                } else {
                    if(event.key == InputKeyBack) {
                        if(app->mode != AppModeIdle) {
                            if(app->mode == AppModeJamming) {
                                jammer_stop_tx(app);
                                app->hopping_enabled = false;
                                subghz_devices_idle(app->device);
                                subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
                            }
                            app->mode = AppModeIdle;
                            jammer_update_leds(app);
                        }
                        else app->running = false;
                    } else if(event.key == InputKeyOk) {
                        if(event.type == InputTypeShort) {
                            if(app->mode == AppModeScanning) {
                                app->mode = AppModeIdle;
                                jammer_update_leds(app);
                                if(app->detected_count > 0) app->list_index = 0;
                            } else if(app->list_index >= 0) {
                                app->detected[app->list_index].selected = !app->detected[app->list_index].selected;
                            }
                        } else if(event.type == InputTypeLong) {
                            app->mode = AppModeScanning;
                            app->detected_count = 0;
                            app->list_index = -1;
                            subghz_devices_idle(app->device);
                            subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
                            jammer_update_leds(app);
                        }
                    } else if(event.key == InputKeyUp && app->list_index > 0) {
                        app->list_index--;
                    } else if(event.key == InputKeyDown && app->list_index < app->detected_count - 1) {
                        app->list_index++;
                    } else if(event.key == InputKeyRight) {
                        if(app->mode == AppModeJamming) {
                            app->mode = AppModeIdle;
                            jammer_stop_tx(app);
                            app->hopping_enabled = false;
                            subghz_devices_idle(app->device);
                            subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
                        } else {
                            uint8_t selected_count = 0;
                            uint32_t first_freq = 0;
                            for(uint8_t i = 0; i < app->detected_count; i++) {
                                if(app->detected[i].selected) {
                                    selected_count++;
                                    if(first_freq == 0) first_freq = app->detected[i].frequency;
                                }
                            }
                            if(selected_count > 0) {
                                app->mode = AppModeJamming;
                                app->hopping_index = 0;
                                if(selected_count == 1) {
                                    app->hopping_enabled = false;
                                } else {
                                    app->hopping_enabled = true;
                                }
                                jammer_start_tx(app, first_freq);
                                jammer_update_leds(app);
                            }
                        }
                    } else if(event.key == InputKeyLeft) {
                        if(app->mode == AppModeJamming) {
                            jammer_stop_tx(app);
                            app->hopping_enabled = false;
                            subghz_devices_idle(app->device);
                            subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
                        }
                        app->mode = AppModeIdle;

                        app->show_manual_popup = true;
                        app->manual_tx_running = true;
                        jammer_start_tx(app, app->manual_frequency);
                        jammer_update_leds(app);
                    }
                }
            }
        }

        if(app->mode == AppModeScanning) {
            if(furi_get_tick() - last_scan_tick > 150) {
                last_scan_tick = furi_get_tick();
                uint32_t coarse_freq = common_frequencies[scan_idx];

                subghz_devices_idle(app->device);
                subghz_devices_set_frequency(app->device, coarse_freq);
                subghz_devices_set_rx(app->device);
                furi_delay_ms(20);
                float coarse_rssi = subghz_devices_get_rssi(app->device);
                subghz_devices_idle(app->device);

                app->spectrum[app->spectrum_index] = (uint8_t)fmax(0, fmin(255, (coarse_rssi + 120) * 2));
                app->spectrum_index = (app->spectrum_index + 1) % SPECTRUM_WIDTH;

                if(coarse_rssi > -73.0f && app->detected_count < MAX_DETECTED_FREQUENCIES) {
                    float peak_rssi = -127.0f;
                    uint32_t peak_freq = coarse_freq;

                    for(uint32_t fine_freq = coarse_freq - 300000; fine_freq <= coarse_freq + 300000; fine_freq += 20000) {
                        subghz_devices_idle(app->device);
                        subghz_devices_set_frequency(app->device, fine_freq);
                        subghz_devices_set_rx(app->device);
                        furi_delay_ms(2); 
                        float fine_rssi = subghz_devices_get_rssi(app->device);
                        if(fine_rssi > peak_rssi) {
                            peak_rssi = fine_rssi;
                            peak_freq = fine_freq;
                        }
                        furi_thread_yield(); 
                    }
                    subghz_devices_idle(app->device);

                    if(peak_rssi > -73.0f) {
                        bool exists = false;
                        for(uint8_t i = 0; i < app->detected_count; i++) {
                            uint32_t diff = (app->detected[i].frequency > peak_freq) ? 
                                            (app->detected[i].frequency - peak_freq) : 
                                            (peak_freq - app->detected[i].frequency);
                            if(diff < 50000) { exists = true; break; } 
                        }
                        if(!exists) {
                            for(int i = MAX_DETECTED_FREQUENCIES - 1; i > 0; i--) {
                                app->detected[i] = app->detected[i-1];
                            }
                            app->detected[0].frequency = peak_freq;
                            app->detected[0].selected = false;
                            app->detected[0].rssi_peak = (uint8_t)(peak_rssi + 120);
                            if(app->detected_count < MAX_DETECTED_FREQUENCIES) app->detected_count++;
                            if(app->list_index >= 0) app->list_index = 0;

                            notification_message(app->notifications, &sequence_single_vibro);
                            notification_message(app->notifications, &sequence_blink_cyan_100);
                        }
                    }
                }
                scan_idx = (scan_idx + 1) % COMMON_FREQ_COUNT;
            }
        }

        view_port_update(app->view_port);
    }

    jammer_app_free(app);
    return 0;
}

