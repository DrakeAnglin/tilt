// The chip's side of the Tilt Hub's Matter (hub_matter.h MatterChip): the Matter SDK's calls only. An `if` here looks
// at the SDK's own state (which event, which attribute, a call that failed), never at what a controller or a phone
// said. Every decision is in hub_matter.h, which the tests run on the Mac with a fake of this. Part of hub.cpp.
#pragma once
#include <esp_matter.h>
#include <esp_matter_providers.h>
#include <platform/CommissionableDataProvider.h>
#include <platform/ESP32/ConfigurationManagerImpl.h>
#include <platform/internal/GenericDeviceInstanceInfoProvider.h>
#include <crypto/CHIPCryptoPAL.h>
#include <setup_payload/SetupPayload.h>
#include <setup_payload/ManualSetupPayloadGenerator.h>
#include <setup_payload/QRCodeSetupPayloadGenerator.h>
#include <app/server/Server.h>
#include <app/server/CommissioningWindowManager.h>
#include "hub_matter.h"

static_assert(sizeof(HomeCode::verifier) == chip::Crypto::kSpake2p_VerifierSerialized_Length, "verifier size");
static_assert(sizeof(HomeCode::salt) == 32, "salt size");

static node_t *gNode;
static endpoint_t *aggregator;

// What Matter asks for when a home adds the hub: the hub's own code (homeCode). It cannot be changed from outside.
struct HomeCodeProvider : chip::DeviceLayer::CommissionableDataProvider {
  CHIP_ERROR GetSetupDiscriminator(uint16_t &d) override { d = homeCode.disc; return CHIP_NO_ERROR; }
  CHIP_ERROR SetSetupDiscriminator(uint16_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
  CHIP_ERROR GetSpake2pIterationCount(uint32_t &n) override { n = homeCode.iter; return CHIP_NO_ERROR; }
  CHIP_ERROR GetSpake2pSalt(chip::MutableByteSpan &b) override { return chip::CopySpanToMutableSpan(chip::ByteSpan(homeCode.salt), b); }
  CHIP_ERROR GetSpake2pVerifier(chip::MutableByteSpan &b, size_t &n) override { n = sizeof homeCode.verifier; return chip::CopySpanToMutableSpan(chip::ByteSpan(homeCode.verifier), b); }
  CHIP_ERROR GetSetupPasscode(uint32_t &p) override { p = homeCode.pin; return CHIP_NO_ERROR; }
  CHIP_ERROR SetSetupPasscode(uint32_t) override { return CHIP_ERROR_NOT_IMPLEMENTED; }
};
static HomeCodeProvider homeCodeProvider;
// The maker and product names Apple Home and Alexa show (Basic Information): Tilt's own, not the SDK's "TEST_VENDOR".
// Everything else (serial, dates, versions) as the SDK keeps it.
struct TiltInfo : chip::DeviceLayer::Internal::GenericDeviceInstanceInfoProvider<chip::DeviceLayer::Internal::ESP32Config> {
  TiltInfo() : GenericDeviceInstanceInfoProvider(chip::DeviceLayer::ConfigurationManagerImpl::GetDefaultInstance()) {}
  static CHIP_ERROR put(const char *s, char *buf, size_t n) { if (strlen(s) >= n) return CHIP_ERROR_BUFFER_TOO_SMALL; strcpy(buf, s); return CHIP_NO_ERROR; }
  CHIP_ERROR GetVendorName(char *buf, size_t n) override { return put("Tilt", buf, n); }
  CHIP_ERROR GetProductName(char *buf, size_t n) override { return put("Tilt Hub", buf, n); }
};
static TiltInfo tiltInfo;

struct EspMatterChip : MatterChip {
  static chip::CommissioningWindowManager &mgr() { return chip::Server::GetInstance().GetCommissioningWindowManager(); }
  static void setU16(uint16_t ep, uint32_t cl, uint32_t at, uint16_t v) { esp_matter_attr_val_t x = esp_matter_nullable_uint16(nullable<uint16_t>(v)); attribute::update(ep, cl, at, &x); }
  void onMatter(void (*fn)(intptr_t), intptr_t arg) override { chip::DeviceLayer::PlatformMgr().ScheduleWork(fn, arg); }
  void lock() override { chip::DeviceLayer::PlatformMgr().LockChipStack(); }
  void unlock() override { chip::DeviceLayer::PlatformMgr().UnlockChipStack(); }
  uint16_t tileMake(uint16_t resumeId, const char *name, const char *id) override {
    endpoint::bridged_node::config_t bc;
    endpoint_t *ep = resumeId ? endpoint::bridged_node::resume(gNode, &bc, ENDPOINT_FLAG_DESTROYABLE | ENDPOINT_FLAG_BRIDGE, resumeId, nullptr)
                              : endpoint::bridged_node::create(gNode, &bc, ENDPOINT_FLAG_DESTROYABLE | ENDPOINT_FLAG_BRIDGE, nullptr);
    if (!ep) return 0;
    endpoint::window_covering::config_t wc((uint8_t)WindowCovering::EndProductType::kInteriorBlind);
    wc.window_covering.type = (uint8_t)WindowCovering::Type::kTiltBlindLiftAndTilt;
    wc.window_covering.feature_flags = cluster::window_covering::feature::lift::get_id() | cluster::window_covering::feature::position_aware_lift::get_id();
    wc.window_covering.features.position_aware_lift.current_position_lift_percent_100ths = (uint16_t)0;
    wc.window_covering.features.position_aware_lift.target_position_lift_percent_100ths = (uint16_t)0;
    endpoint::window_covering::add(ep, &wc);
    endpoint::power_source::config_t ps;
    ps.power_source.status = 1;
    strlcpy(ps.power_source.description, "Battery", sizeof ps.power_source.description);
    ps.power_source.feature_flags = cluster::power_source::feature::battery::get_id();
    if (endpoint::power_source::add(ep, &ps) == ESP_OK) {
      cluster_t *pc = cluster::get(ep, PowerSource::Id);
      if (pc) cluster::power_source::attribute::create_bat_percent_remaining(pc, nullable<uint8_t>(200), nullable<uint8_t>((uint8_t)0), nullable<uint8_t>((uint8_t)200));
    }
    cluster_t *bi = cluster::get(ep, BridgedDeviceBasicInformation::Id);
    if (bi) {
      char label[33];
      strlcpy(label, name, sizeof label);
      cluster::bridged_device_basic_information::attribute::create_node_label(bi, label, strlen(label));
      char vn[] = "Tilt";
      cluster::bridged_device_basic_information::attribute::create_vendor_name(bi, vn, strlen(vn));
      char pn[] = "Tilt blind";
      cluster::bridged_device_basic_information::attribute::create_product_name(bi, pn, strlen(pn));
      char uid[24];
      strlcpy(uid, id, sizeof uid);
      cluster::bridged_device_basic_information::attribute::create_unique_id(bi, uid, strlen(uid));
    }
    endpoint::set_parent_endpoint(ep, aggregator);
    endpoint::enable(ep);
    return endpoint::get_id(ep);
  }
  void tileDrop(uint16_t ep) override { endpoint_t *e = endpoint::get(gNode, ep); if (e) endpoint::destroy(gNode, e); }
  void tileLabel(uint16_t ep, const char *label) override {
    esp_matter_attr_val_t nl = esp_matter_char_str(const_cast<char *>(label), strlen(label));
    attribute::update(ep, BridgedDeviceBasicInformation::Id, BridgedDeviceBasicInformation::Attributes::NodeLabel::Id, &nl);
  }
  void tileReachable(uint16_t ep, bool yes) override {
    esp_matter_attr_val_t r = esp_matter_bool(yes);
    attribute::update(ep, BridgedDeviceBasicInformation::Id, BridgedDeviceBasicInformation::Attributes::Reachable::Id, &r);
  }
  void tileLift(uint16_t ep, uint16_t lift) override { setU16(ep, WindowCovering::Id, WindowCovering::Attributes::CurrentPositionLiftPercent100ths::Id, lift); }
  void tileTarget(uint16_t ep, uint16_t lift) override { setU16(ep, WindowCovering::Id, WindowCovering::Attributes::TargetPositionLiftPercent100ths::Id, lift); }
  void tileMoving(uint16_t ep, uint8_t opBits) override {
    esp_matter_attr_val_t o = esp_matter_bitmap8(opBits);
    attribute::update(ep, WindowCovering::Id, WindowCovering::Attributes::OperationalStatus::Id, &o);
  }
  void tileBattery(uint16_t ep, uint8_t half, uint8_t level) override {
    esp_matter_attr_val_t bp = esp_matter_nullable_uint8(nullable<uint8_t>(half));
    attribute::update(ep, PowerSource::Id, PowerSource::Attributes::BatPercentRemaining::Id, &bp);
    esp_matter_attr_val_t bl = esp_matter_enum8(level);
    attribute::update(ep, PowerSource::Id, PowerSource::Attributes::BatChargeLevel::Id, &bl);
  }
  int homeCount() override { return chip::Server::GetInstance().GetFabricTable().FabricCount(); }
  std::vector<MatterHome> homes() override {
    std::vector<MatterHome> hs;
    for (const auto &f : chip::Server::GetInstance().GetFabricTable()) {
      chip::CharSpan l = f.GetFabricLabel();
      hs.push_back({(unsigned)f.GetFabricIndex(), (unsigned)f.GetVendorId(), (uint64_t)f.GetNodeId(), std::string(l.data(), l.size())});
    }
    return hs;
  }
  bool windowOpen() override { return mgr().IsCommissioningWindowOpen(); }
  bool beingAdded() override { return chip::Server::GetInstance().GetFailSafeContext().IsFailSafeArmed(); }
  void openWindow() override { mgr().OpenBasicCommissioningWindow(chip::System::Clock::Seconds16(900), chip::CommissioningWindowAdvertisement::kAllSupported); }
  bool openShareWindow(uint16_t disc, const uint8_t ver[97], const uint8_t salt[32]) override {
    chip::Crypto::Spake2pVerifier v;
    if (v.Deserialize(chip::ByteSpan(ver, sizeof HomeCode::verifier)) != CHIP_NO_ERROR) return false;
    chip::FabricIndex fi = chip::kUndefinedFabricIndex;
    chip::VendorId vid = chip::VendorId::Common;
    for (const auto &f : chip::Server::GetInstance().GetFabricTable()) { fi = f.GetFabricIndex(); vid = f.GetVendorId(); break; }   // "opened by": its first home
    CHIP_ERROR e = mgr().OpenEnhancedCommissioningWindow(chip::System::Clock::Seconds32(900), disc, v, 1000, chip::ByteSpan(salt, 32), fi, vid);
    if (e != CHIP_NO_ERROR) ESP_LOGE(TAG, "share window: %" CHIP_ERROR_FORMAT, e.Format());
    return e == CHIP_NO_ERROR;
  }
  void closeWindow() override { mgr().CloseCommissioningWindow(); }
  bool verifier(uint32_t iter, const uint8_t salt[32], uint32_t pin, uint8_t out[97]) override {
    chip::Crypto::Spake2pVerifier v;
    chip::MutableByteSpan o(out, sizeof HomeCode::verifier);
    return v.Generate(iter, chip::ByteSpan(salt, 32), pin) == CHIP_NO_ERROR && v.Serialize(o) == CHIP_NO_ERROR;
  }
  bool codeText(uint32_t pin, uint16_t disc, bool onNetwork, std::string &manual, std::string &qr) override {
    chip::PayloadContents p;
    p.vendorID = CONFIG_DEVICE_VENDOR_ID;
    p.productID = CONFIG_DEVICE_PRODUCT_ID;
    p.rendezvousInformation.Emplace(onNetwork ? chip::RendezvousInformationFlag::kOnNetwork : chip::RendezvousInformationFlag::kBLE);
    p.discriminator.SetLongValue(disc);
    p.setUpPINCode = pin;
    char m[chip::kManualSetupLongCodeCharLength + 1], q[chip::QRCodeBasicSetupPayloadGenerator::kMaxQRCodeBase38RepresentationLength + 1];
    chip::MutableCharSpan mspan(m), qspan(q);
    if (chip::ManualSetupPayloadGenerator(p).payloadDecimalStringRepresentation(mspan) != CHIP_NO_ERROR ||
        chip::QRCodeBasicSetupPayloadGenerator(p).payloadBase38Representation(qspan) != CHIP_NO_ERROR)
      return false;
    manual.assign(mspan.data(), mspan.size());
    qr.assign(qspan.data(), qspan.size());
    return true;
  }
  void useHomeCode() override {
    esp_matter::set_custom_commissionable_data_provider(&homeCodeProvider);
    esp_matter::set_custom_device_instance_info_provider(&tiltInfo);
  }
};
static MatterChip &matterChip() { static EspMatterChip c; return c; }

// Matter's callbacks: a Target set (an ask from Home, or the hub's own), and what happened to the hub.
static esp_err_t attr_cb(attribute::callback_type_t type, uint16_t ep, uint32_t cl, uint32_t at, esp_matter_attr_val_t *val, void *) {
  if (type == PRE_UPDATE && cl == WindowCovering::Id && at == WindowCovering::Attributes::TargetPositionLiftPercent100ths::Id) homeAsked(ep, val->val.u16);
  return ESP_OK;
}
static void event_cb(const ChipDeviceEvent *ev, intptr_t) {
  if (ev->Type == chip::DeviceLayer::DeviceEventType::kCommissioningComplete) onHomeAdded();
  if (ev->Type == chip::DeviceLayer::DeviceEventType::kFabricRemoved) onHomeRemoved();
  if (ev->Type == chip::DeviceLayer::DeviceEventType::kESPSystemEvent && ev->Platform.ESPSystemEvent.Base == IP_EVENT &&
      ev->Platform.ESPSystemEvent.Id == IP_EVENT_STA_GOT_IP) onWifiUp();
}
// The Matter node with its bridge (aggregator), before Matter starts.
static void matterNodeMake() {
  node::config_t nc;
  strlcpy(nc.root_node.basic_information.node_label, "Tilt Hub", sizeof nc.root_node.basic_information.node_label);
  gNode = node::create(&nc, attr_cb, nullptr);
  endpoint::aggregator::config_t ac;
  aggregator = endpoint::aggregator::create(gNode, &ac, ENDPOINT_FLAG_NONE, nullptr);
}
static bool matterStart() {
  esp_err_t err = esp_matter::start(event_cb);
  if (err != ESP_OK) ESP_LOGE(TAG, "Matter did not start: %d", err);
  return err == ESP_OK;
}
