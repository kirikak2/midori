/*
 * Bluetooth controller of the board, for BLE-MIDI (docs/BLE_MIDI.md §10)
 *
 * The ESP32-S3 boards have the controller on the chip: nothing to do.
 *
 * The Tab5 and the CoreP4X with the Stamp-AddOn C6 have it on an ESP32-C6,
 * over SDIO with ESP-Hosted (esp_hosted 2.12.9). ESP-Hosted starts its
 * transport from a constructor; the first nimble_port_init() (picoruby-ble's
 * owner, on a BLE-MIDI gem's task) calls ble_transport_ll_init(), which
 * esp_hosted provides: it resets the C6 and waits for the link. The Tab5's C6
 * is powered by the IO expander (0x44 P0 = WLAN_PWR_EN), which M5GFX turns
 * on in platform_init(), before BLE-MIDI starts.
 *
 * A co-processor running ESP-Hosted 2.5.2 or later starts with its BT
 * controller off; the host has to switch it on over RPC
 * (esp_hosted_bt_controller_init / _enable) before the first HCI command,
 * or NimBLE's HCI Reset is never answered ("NimBLE host did not sync",
 * 2026-12-20 on the CoreP4X's Stamp-AddOn C6). The Tab5's factory C6 (1.4.1)
 * has it on already and does not know those RPCs. main/CMakeLists.txt wraps
 * ble_transport_ll_init (-Wl,--wrap) so this happens right after the link
 * comes up, before NimBLE talks HCI -- without touching picoruby-ble.
 *
 * board_ble_report() then only logs how that went: the C6's firmware
 * version once the BLE host is up, or a warning when it does not come up.
 */

#include "board_ble.h"

#include "sdkconfig.h"

#if CONFIG_ESP_HOSTED_ENABLE_BT_NIMBLE && CONFIG_USB_MIDI_BLE_MIDI

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_hosted_api_types.h"

/* From esp_hosted.h / esp_hosted_misc.h (those include esp_wifi.h; main
 * does not need Wi-Fi) */
int esp_hosted_get_coprocessor_fwversion(esp_hosted_coprocessor_fwver_t *ver_info);
/* esp_hosted's transport_drv.h (private): the link bring-up itself.
 * esp_hosted_connect_to_slave() wraps it but returns ESP_OK even when it
 * fails. */
esp_err_t transport_drv_reconfigure(void);
esp_err_t esp_hosted_bt_controller_init(void);
esp_err_t esp_hosted_bt_controller_enable(void);

#include "ble_midi_device.h"
#include "ble_midi_host.h"

static const char *TAG = "BOARD_BLE";

/* The co-processor's ESP-Hosted version, from the INIT exchange; 0 when
 * it could not be read */
static uint32_t s_cp_version;

#define HOSTED_VER(maj, min, pat) (((uint32_t)(maj) << 16) | ((uint32_t)(min) << 8) | (uint32_t)(pat))

static bool read_cp_version(esp_hosted_coprocessor_fwver_t *v)
{
    /* The RPC layer can lag the transport by a moment ("ESP-Hosted link not
     * yet up"): retry for up to 2 s */
    for (int i = 0; i < 20; i++) {
        if (esp_hosted_get_coprocessor_fwversion(v) == ESP_OK) return true;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

static void enable_bt_controller(void)
{
    static bool done;
    if (done) return;      /* the controller stays on across host restarts */
    done = true;

    esp_hosted_coprocessor_fwver_t v = { 0 };
    if (read_cp_version(&v)) {
        s_cp_version = HOSTED_VER(v.major1, v.minor1, v.patch1);
        ESP_LOGI(TAG, "ESP32-C6 runs ESP-Hosted %lu.%lu.%lu",
                 (unsigned long)v.major1, (unsigned long)v.minor1, (unsigned long)v.patch1);
    } else {
        ESP_LOGW(TAG, "could not read the ESP32-C6's ESP-Hosted version; enabling its BT controller anyway");
    }
    /* Before 2.5.2 the controller is on from boot and these RPCs do not exist */
    if (s_cp_version != 0 && s_cp_version < HOSTED_VER(2, 5, 2)) return;

    esp_err_t err = esp_hosted_bt_controller_init();
    if (err != ESP_OK) ESP_LOGW(TAG, "esp_hosted_bt_controller_init: %s", esp_err_to_name(err));
    err = esp_hosted_bt_controller_enable();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_hosted_bt_controller_enable: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "ESP32-C6 BT controller enabled");
    }
}

/* -Wl,--wrap=ble_transport_ll_init (main/CMakeLists.txt): NimBLE's
 * nimble_port_init() calls this. esp_hosted's own one brings the link up
 * under ESP_ERROR_CHECK, so a C6 that does not answer aborts the whole
 * firmware (2026-12-20, a reboot loop on the CoreP4X). Bring the link up
 * here first, where a failure is only logged: NimBLE then never syncs and
 * BLE-MIDI stays down, the rest keeps running. When the link is up, the real
 * one finds "Transport is already up". */
void __real_ble_transport_ll_init(void);
void __wrap_ble_transport_ll_init(void)
{
    static bool link_failed;
    if (link_failed) return;
    if (transport_drv_reconfigure() != ESP_OK) {
        link_failed = true;
        ESP_LOGE(TAG, "no SDIO link to the ESP32-C6: BLE-MIDI is off (is the module fitted and powered?)");
        return;
    }
    __real_ble_transport_ll_init();
    enable_bt_controller();
}

#define WAIT_MS 20000

static bool ble_up(void)
{
    ble_midi_device_stats_t st;
    BLE_MIDI_DEVICE_stats(&st);
    bool dev = st.state == BLE_MIDI_DEVICE_ADVERTISING || st.state == BLE_MIDI_DEVICE_LINKED
               || st.state == BLE_MIDI_DEVICE_CONNECTED;
    return dev || BLE_MIDI_HOST_is_ready();
}

static void report_task(void *arg)
{
    (void)arg;
    int waited = 0;
    while (!ble_up() && waited < WAIT_MS) {
        vTaskDelay(pdMS_TO_TICKS(200));
        waited += 200;
    }
    if (!ble_up()) {
        ESP_LOGW(TAG, "BLE did not come up through the ESP32-C6 (ESP-Hosted) in %d s: "
                 "is BLE-MIDI off, or does the C6 firmware lack the BT controller?",
                 WAIT_MS / 1000);
    } else {
        if (s_cp_version != 0) {
            ESP_LOGI(TAG, "BLE through ESP32-C6, ESP-Hosted firmware %lu.%lu.%lu",
                     (unsigned long)(s_cp_version >> 16), (unsigned long)((s_cp_version >> 8) & 0xff),
                     (unsigned long)(s_cp_version & 0xff));
        } else {
            ESP_LOGI(TAG, "BLE through ESP32-C6 (firmware version not reported)");
        }
    }
    vTaskDelete(NULL);
}

void board_ble_report(void)
{
    if (!BLE_MIDI_DEVICE_is_enabled() && !BLE_MIDI_HOST_is_enabled()) return;
    xTaskCreate(report_task, "board_ble", 3072, NULL, 2, NULL);
}

#else

void board_ble_report(void) {}

#endif
