// Blinds controller on Thread, through a Tilt Hub: the hub shows the blinds in Apple Home (and Alexa) as window
// coverings, and passes the app's sealed commands along. Bluetooth for first setup. No Wi-Fi.
//
//   One covering for all blinds by default (they move together). Setting "hksep" = 1: one covering per blind.
//   Apple Home's slider: 100 % open = slats level, 0 % = closed in the "Close" direction (cfg.closeUp).
//   Matter counts the other way round ("percent closed", in hundredths): lift 0 = open, 10000 = closed.
//
// The moves, marks, stall rules and settings live in config.h, store.h, power.h and motion.h, on ardu.h. One pass of
// the blinds task, and what Matter is told, is blinds_pass.h; this file is the chip side: the Matter node, its
// endpoints and callbacks, HomeChip, the task and the start order.
#include <esp_err.h>
#include <esp_log.h>
#include <esp_pm.h>
#include <nvs_flash.h>
#include <esp_matter.h>
#include <common_macros.h>
#include <app/server/Server.h>
#include <platform/ESP32/OpenthreadLauncher.h>
#include "ot_config.h"
#include <driver/usb_serial_jtag.h>
#include "ardu.h"
#include "store.h"
#include "lock.h"
#include "motion.h"
#include "schedules.h"
#include "update.h"
#include "sec.h"
#include "web.h"
#include "ble.h"
#include "home_code.h"
#include "home_view.h"
#include "hub_chip.h"
#include "blinds_pass.h"
#include <app/server/CommissioningWindowManager.h>

using namespace esp_matter;
using namespace esp_matter::attribute;
using namespace esp_matter::endpoint;
using namespace chip::app::Clusters;

int homesPaired() { return chip::Server::GetInstance().GetFabricTable().FabricCount(); }
void openHomeWindow()
{
    chip::DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t) {
        auto &mgr = chip::Server::GetInstance().GetCommissioningWindowManager();
        if (!mgr.IsCommissioningWindowOpen()) mgr.OpenBasicCommissioningWindow(chip::System::Clock::Seconds16(600), chip::CommissioningWindowAdvertisement::kDnssdOnly);
    }, 0);
}

uint16_t epId[PORTS];                            // the Matter endpoint of each Window covering (blinds_pass.h)
bool selfUpd = false;

static esp_err_t attr_cb(attribute::callback_type_t type, uint16_t endpoint_id, uint32_t cluster_id, uint32_t attribute_id,
                         esp_matter_attr_val_t *val, void *priv_data)
{
    if (type != PRE_UPDATE || selfUpd || cluster_id != WindowCovering::Id) return ESP_OK;
    if (attribute_id != WindowCovering::Attributes::TargetPositionLiftPercent100ths::Id) return ESP_OK;
    if (val->type == ESP_MATTER_VAL_TYPE_NULLABLE_UINT16 || val->type == ESP_MATTER_VAL_TYPE_UINT16)
        for (int e = 0; e < pass.nEp; e++) if (epId[e] == endpoint_id) homeAsk(e, val->val.u16);
    return ESP_OK;
}
static esp_err_t ident_cb(identification::callback_type_t, uint16_t, uint8_t, uint8_t, void *) { return ESP_OK; }
static void event_cb(const ChipDeviceEvent *ev, intptr_t)
{
    if (ev->Type == chip::DeviceLayer::DeviceEventType::kCommissioningComplete) ::event("added to a home");
    else if (ev->Type == chip::DeviceLayer::DeviceEventType::kFabricRemoved) ::event("removed from a home");
}

// Hand a value to Matter without waiting for it: the blinds task must never stall while a motor runs.
struct Upd { uint16_t ep; uint32_t cluster, attr; esp_matter_attr_val_t v; bool self; };
static void setAttr(int e, uint32_t cluster, uint32_t attr, esp_matter_attr_val_t v, bool self)
{
    Upd *u = new Upd{epId[e], cluster, attr, v, self};
    chip::DeviceLayer::PlatformMgr().ScheduleWork([](intptr_t a) {
        Upd *u = (Upd *)a;
        if (u->self) selfUpd = true;             // our own report, not a command from a home
        attribute::update(u->ep, u->cluster, u->attr, &u->v);
        if (u->self) selfUpd = false;
        delete u;
    }, (intptr_t)u);
}
// What blinds_pass.h tells Matter, for Window covering e.
struct EspHomeChip : HomeChip {
    void tilt(int e, int lift) override
    {
        setAttr(e, WindowCovering::Id, WindowCovering::Attributes::CurrentPositionLiftPercent100ths::Id, esp_matter_nullable_uint16(nullable<uint16_t>((uint16_t)lift)), true);
    }
    void target(int e, int lift) override
    {
        setAttr(e, WindowCovering::Id, WindowCovering::Attributes::TargetPositionLiftPercent100ths::Id, esp_matter_nullable_uint16(nullable<uint16_t>((uint16_t)lift)), true);
    }
    void moving(int e, uint8_t opBits) override
    {
        setAttr(e, WindowCovering::Id, WindowCovering::Attributes::OperationalStatus::Id, esp_matter_bitmap8(opBits), true);
    }
    void battery(int e, uint8_t halfPercents, uint8_t level) override
    {
        setAttr(e, PowerSource::Id, PowerSource::Attributes::BatPercentRemaining::Id, esp_matter_nullable_uint8(nullable<uint8_t>(halfPercents)), false);
        setAttr(e, PowerSource::Id, PowerSource::Attributes::BatChargeLevel::Id, esp_matter_enum8(level), false);
    }
};
HomeChip &homeChip() { static EspHomeChip c; return c; }

TaskHandle_t blindsTaskH = nullptr;
void pokeBlinds() { if (blindsTaskH) xTaskNotifyGive(blindsTaskH); }

void blindsTask(void *)
{
    for (;;) {
        xSemaphoreTake(mx, portMAX_DELAY);
        uint32_t wait = blindsPass();
        xSemaphoreGive(mx);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait));   // a command or a web request wakes it at once
    }
}

extern "C" void app_main()
{
    // The start order. Each module loads its own state in its xxxBegin(). Everything the secured channel needs (the
    // phones' keys, sec.h) is loaded before anything that answers from outside starts: Bluetooth and Matter
    // (esp_matter::start), then HTTP (webBegin).
    logBegin();                                  // 1. the event log's lock: event() is safe from any task from here on
    nvs_flash_init();                            // 2. flash storage and power management
#if CONFIG_PM_ENABLE
    esp_pm_config_t pm = {.max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, .min_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ, .light_sleep_enable = true};
    esp_pm_configure(&pm);
#endif
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP, 0, "blinds", &awakeLock);
    esp_pm_lock_acquire(awakeLock);              // released by blindsPass (see there)

    adcBegin();
    storeBegin();                                // 3. settings, counters (this start counted), Home layout, battery history
    lockBegin();                                 // 4. the controller lock, mx (lock.h)
    motionBegin();                               // 5. motors braked, drivers asleep; which sensors send PWM
    powerBegin();                                // 6. the first battery and input readings
    schedBegin();                                // 7. the Schedules' extra facts and place, the time zone
    scenesBegin();                               //    the Scenes
    updateBegin();                               // 8. is this firmware on trial?
    secBegin();                                  // 9. the phones' keys, this start's boot id, the plain-API switch

    node::config_t node_config;
    node_t *node = node::create(&node_config, attr_cb, ident_cb);
    ABORT_APP_ON_FAILURE(node != nullptr, ESP_LOGE(TAG, "no node"));
    // The controller's own Matter endpoints are made here, once, at a start: a later change of the Home layout (hksep),
    // or of a blind's hidden when there is one covering per blind, adds or removes endpoints only at the next start.
    // (With one covering for all, hidden takes effect at once: report() uses only movable blinds.) Nobody sees these
    // endpoints on a Tilt Hub: the hub makes Apple Home's tiles from this controller's status (sep and h in
    // hubStatusJson, hub_link.h) and remakes them at once.
    int coverings = passBegin();                 // which blinds get a Window covering (blinds_pass.h)
    for (int e = 0; e < coverings; e++) {
        window_covering::config_t wc((uint8_t)WindowCovering::EndProductType::kInteriorBlind);
        wc.window_covering.type = (uint8_t)WindowCovering::Type::kTiltBlindLiftAndTilt;
        wc.window_covering.feature_flags = cluster::window_covering::feature::lift::get_id() |
                                           cluster::window_covering::feature::position_aware_lift::get_id();
        wc.window_covering.features.position_aware_lift.current_position_lift_percent_100ths = (uint16_t)0;
        wc.window_covering.features.position_aware_lift.target_position_lift_percent_100ths = (uint16_t)0;
        endpoint_t *ep = window_covering::create(node, &wc, ENDPOINT_FLAG_NONE, NULL);
        ABORT_APP_ON_FAILURE(ep != nullptr, ESP_LOGE(TAG, "no endpoint"));
        // Battery, so Apple Home can show its level and warn when it is low.
        endpoint::power_source::config_t ps;
        ps.power_source.status = 1;
        strlcpy(ps.power_source.description, "Battery", sizeof ps.power_source.description);
        ps.power_source.feature_flags = cluster::power_source::feature::battery::get_id();
        if (endpoint::power_source::add(ep, &ps) == ESP_OK) {
            cluster_t *pc = cluster::get(ep, PowerSource::Id);
            if (pc) cluster::power_source::attribute::create_bat_percent_remaining(pc, nullable<uint8_t>(homeBatPercent(battPercent(vbatRest))), nullable<uint8_t>((uint8_t)0), nullable<uint8_t>((uint8_t)200));
        }
        epId[e] = endpoint::get_id(ep);
    }

    esp_openthread_platform_config_t config = {
        .radio_config = ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG(),
        .host_config = ESP_OPENTHREAD_DEFAULT_HOST_CONFIG(),
        .port_config = ESP_OPENTHREAD_DEFAULT_PORT_CONFIG(),
    };
    set_openthread_platform_config(&config);
    homeCodeBegin();                             // 10. this controller's own Apple Home setup code (before the radio is on)
    bleSetupBegin();                             // 11. the transports: our Bluetooth service, then Matter (its BLE too)
    esp_err_t err = esp_matter::start(event_cb);
    ABORT_APP_ON_FAILURE(err == ESP_OK, ESP_LOGE(TAG, "Matter did not start: %d", err));

    webBegin();                                  // 12. the temperature sensor
    hubBegin();                                  // 12b. the Tilt Hub link (Thread build)
    ::event("start %s (%s), battery %.2f V, input %.2f V, %d covering%s for Home", FW_VERSION, resetReason(), vbatRest, vin, coverings, coverings == 1 ? "" : "s");
    xTaskCreate(blindsTask, "blinds", 6144, NULL, 5, &blindsTaskH);   // 13. the blinds task
}
