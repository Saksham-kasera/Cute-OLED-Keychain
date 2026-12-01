#include "ble_hub.h"

#include <Arduino.h>
#include <string.h>

#if ENABLE_BLE_HUB
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <vector>
#endif

namespace {

#if ENABLE_BLE_HUB
// Standard USB HID 1.11 / BLE HOGP Consumer Control Report Map (Report ID 1).
// 1-byte bitfield input report (5 media bits + 3 constant padding bits):
//   bit 0 (0x01) = 0xCD Play/Pause
//   bit 1 (0x02) = 0xB5 Scan Next Track
//   bit 2 (0x04) = 0xB6 Scan Previous Track
//   bit 3 (0x08) = 0xE9 Volume Increment
//   bit 4 (0x10) = 0xEA Volume Decrement
// Note: BLE HID Consumer Control is output-only for media keys and cannot
// receive now-playing track metadata; track titles use the companion GATT RX
// characteristic ("TRACK|<Artist - Title>").
static const uint8_t kConsumerHidReportMap[] = {
  0x05, 0x0C,       // Usage Page (Consumer)
  0x09, 0x01,       // Usage (Consumer Control)
  0xA1, 0x01,       // Collection (Application)
  0x85, 0x01,       //   Report ID (1)
  0x15, 0x00,       //   Logical Minimum (0)
  0x25, 0x01,       //   Logical Maximum (1)
  0x75, 0x01,       //   Report Size (1)
  0x95, 0x05,       //   Report Count (5)
  0x09, 0xCD,       //   Usage (Play/Pause)
  0x09, 0xB5,       //   Usage (Scan Next Track)
  0x09, 0xB6,       //   Usage (Scan Previous Track)
  0x09, 0xE9,       //   Usage (Volume Increment)
  0x09, 0xEA,       //   Usage (Volume Decrement)
  0x81, 0x02,       //   Input (Data, Var, Abs)
  0x75, 0x03,       //   Report Size (3)
  0x95, 0x01,       //   Report Count (1)
  0x81, 0x03,       //   Input (Const, Var, Abs)
  0xC0              // End Collection
};

constexpr uint8_t kHidBitPlayPause = 0x01;
constexpr uint8_t kHidBitNextTrack = 0x02;
constexpr uint8_t kHidBitPrevTrack = 0x04;
constexpr uint8_t kHidBitVolUp     = 0x08;
constexpr uint8_t kHidBitVolDown   = 0x10;
constexpr uint16_t kAppearanceHidGeneric = 0x03C0;

class BleHubServerCallbacks final : public NimBLEServerCallbacks {
public:
  BleHub* owner = nullptr;

  void onConnect(NimBLEServer* /*pServer*/) override {
    if (owner) {
      owner->onNimBleConnect();
    }
  }

  void onDisconnect(NimBLEServer* /*pServer*/) override {
    if (owner) {
      owner->onNimBleDisconnect();
    }
  }
};

class BleHubRxCallbacks final : public NimBLECharacteristicCallbacks {
public:
  BleHub* owner = nullptr;

  void onWrite(NimBLECharacteristic* pCharacteristic) override {
    if (!owner || !pCharacteristic) {
      return;
    }
    const std::string val = pCharacteristic->getValue();
    if (!val.empty()) {
      owner->onNimBleRxWrite(reinterpret_cast<const uint8_t*>(val.data()), val.size());
    }
  }
};

// Static callback adapters (never heap-allocated; detached on stop())
BleHubServerCallbacks s_serverCbs;
BleHubRxCallbacks     s_rxCbs;
#endif // ENABLE_BLE_HUB

void copyTrimmedField(char* dst, size_t dstSize, const char* src, size_t srcLen) {
  if (!dst || dstSize == 0) {
    return;
  }
  while (srcLen > 0 && (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n')) {
    ++src;
    --srcLen;
  }
  while (srcLen > 0 &&
         (src[srcLen - 1] == '\r' || src[srcLen - 1] == '\n' || src[srcLen - 1] == ' ')) {
    --srcLen;
  }
  const size_t n = (srcLen < (dstSize - 1)) ? srcLen : (dstSize - 1);
  if (n > 0) {
    memcpy(dst, src, n);
  }
  dst[n] = '\0';
}

} // namespace

BleHub::BleHub(IEventBus* bus, INetService* net, INotificationService* notifs)
  : bus_(bus),
    net_(net),
    notifs_(notifs),
    server_(nullptr),
    hid_(nullptr),
    hidInputChar_(nullptr),
    gattService_(nullptr),
    rxChar_(nullptr),
    txChar_(nullptr),
    rxHead_(0),
    rxTail_(0),
    running_(false),
    connected_(false),
    stateDirty_(false),
    needRestartAdv_(false),
    pendingKeyRelease_(false),
    keyReleaseAtMs_(0) {
  memset(rxRing_, 0, sizeof(rxRing_));
  trackTitle_[0] = '\0';
}

BleHub::~BleHub() {
  stop();
}

bool BleHub::start() {
#if !ENABLE_BLE_HUB
  return false;
#else
  if (running_.load(std::memory_order_acquire)) {
    return true;
  }

  // Enforce strict Wi-Fi / BLE mutual exclusion via radio mutex
  if (!net_ || !net_->acquireRadio(RadioMode::BLE_ACTIVE)) {
    return false;
  }

  rxHead_.store(0, std::memory_order_relaxed);
  rxTail_.store(0, std::memory_order_relaxed);
  connected_.store(false, std::memory_order_relaxed);
  needRestartAdv_.store(false, std::memory_order_relaxed);
  pendingKeyRelease_ = false;

  if (!NimBLEDevice::getInitialized()) {
    NimBLEDevice::init(kDeviceName);
  }

  // Cap BLE TX power (+3 dBm) for ESP32-C3 Super Mini supply stability
  NimBLEDevice::setPower(ESP_PWR_LVL_P3);

  // Android HOGP (BLE HID) requires bonding/encryption; JustWorks avoids passkey UI
  NimBLEDevice::setSecurityAuth(true, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);

  server_ = NimBLEDevice::createServer();
  if (!server_) {
    NimBLEDevice::deinit(false);
    net_->releaseRadio(RadioMode::BLE_ACTIVE);
    return false;
  }

  s_serverCbs.owner = this;
  server_->setCallbacks(&s_serverCbs);

  // 1. BLE HID Consumer Control Service (Report ID 1)
  hid_ = new NimBLEHIDDevice(server_);
  hidInputChar_ = hid_->inputReport(1);
  hid_->manufacturer()->setValue(kDeviceName);
  hid_->pnp(0x02, 0xE502, 0xA111, 0x0210);
  hid_->hidInfo(0x00, 0x01);
  hid_->reportMap(const_cast<uint8_t*>(kConsumerHidReportMap), sizeof(kConsumerHidReportMap));
  hid_->setBatteryLevel(100);
  hid_->startServices();

  // 2. Custom Nordic-UART-style Android Notification & Now-Playing Service
  gattService_ = server_->createService(kGattServiceUuid);
  if (gattService_) {
    rxChar_ = gattService_->createCharacteristic(
      kGattRxCharUuid,
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
    );
    if (rxChar_) {
      s_rxCbs.owner = this;
      rxChar_->setCallbacks(&s_rxCbs);
    }

    txChar_ = gattService_->createCharacteristic(
      kGattTxCharUuid,
      NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY
    );
    if (txChar_) {
      txChar_->setValue("READY");
    }

    gattService_->start();
  }

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (adv) {
    adv->setAppearance(kAppearanceHidGeneric);
    adv->addServiceUUID(hid_->hidService()->getUUID());
    adv->addServiceUUID(kGattServiceUuid);
    adv->setScanResponse(true);
    adv->start();
  }

  running_.store(true, std::memory_order_release);
  stateDirty_.store(true, std::memory_order_release);
  return true;
#endif
}

void BleHub::stop() {
#if ENABLE_BLE_HUB
  if (!running_.load(std::memory_order_acquire)) {
    return;
  }

  running_.store(false, std::memory_order_release);
  connected_.store(false, std::memory_order_release);
  needRestartAdv_.store(false, std::memory_order_release);
  pendingKeyRelease_ = false;

  // Detach callbacks before deinit to prevent race or dangling dereference
  s_serverCbs.owner = nullptr;
  s_rxCbs.owner = nullptr;

  if (rxChar_) {
    rxChar_->setCallbacks(nullptr);
  }
  if (server_) {
    server_->setCallbacks(nullptr);
    const std::vector<uint16_t> peers = server_->getPeerDevices();
    for (uint16_t handle : peers) {
      server_->disconnect(handle);
    }
  }

  NimBLEDevice::stopAdvertising();

  // Delete NimBLEHIDDevice wrapper; NimBLEDevice::deinit(false) keeps BT controller
  // memory reclaimable for future BLE start() without requiring a reboot.
  if (hid_) {
    delete hid_;
    hid_ = nullptr;
  }

  if (NimBLEDevice::getInitialized()) {
    NimBLEDevice::deinit(false);
  }

  server_       = nullptr;
  hidInputChar_ = nullptr;
  gattService_  = nullptr;
  rxChar_       = nullptr;
  txChar_       = nullptr;

  if (net_) {
    net_->releaseRadio(RadioMode::BLE_ACTIVE);
  }

  publishStateEvent(millis());
#endif
}

void BleHub::update(uint32_t nowMs) {
  if (!running_.load(std::memory_order_acquire)) {
    return;
  }

  // Publish connect/disconnect/start events strictly on main loop
  if (stateDirty_.exchange(false, std::memory_order_acq_rel)) {
    publishStateEvent(nowMs);
  }

#if ENABLE_BLE_HUB
  if (needRestartAdv_.exchange(false, std::memory_order_acq_rel)) {
    if (running_.load(std::memory_order_acquire) &&
        !connected_.load(std::memory_order_acquire)) {
      NimBLEDevice::startAdvertising();
    }
  }
#endif

  // Non-blocking HID Consumer Control key-release completion
  if (pendingKeyRelease_ &&
      static_cast<int32_t>(nowMs - keyReleaseAtMs_) >= 0) {
    pendingKeyRelease_ = false;
    sendHidReportByte(0x00);
  }

  // Drain thread-safe SPSC ring buffer filled by NimBLE RX task
  drainRxRing();
}

bool BleHub::isRunning() const {
  return running_.load(std::memory_order_acquire);
}

bool BleHub::isConnected() const {
  return running_.load(std::memory_order_acquire) &&
         connected_.load(std::memory_order_acquire);
}

bool BleHub::sendMediaCommand(MediaCommand cmd) {
#if !ENABLE_BLE_HUB
  (void)cmd;
  return false;
#else
  if (!isConnected() || !hidInputChar_) {
    return false;
  }

  uint8_t bits = 0x00;
  switch (cmd) {
    case MediaCommand::PLAY_PAUSE: bits = kHidBitPlayPause; break;
    case MediaCommand::NEXT_TRACK: bits = kHidBitNextTrack; break;
    case MediaCommand::PREV_TRACK: bits = kHidBitPrevTrack; break;
    case MediaCommand::VOL_UP:     bits = kHidBitVolUp;     break;
    case MediaCommand::VOL_DOWN:   bits = kHidBitVolDown;   break;
    default: return false;
  }

  // Release previous key first if user taps rapidly within kKeyReleaseMs
  if (pendingKeyRelease_) {
    sendHidReportByte(0x00);
    pendingKeyRelease_ = false;
  }

  if (!sendHidReportByte(bits)) {
    return false;
  }

  // Schedule non-blocking release in update()
  pendingKeyRelease_ = true;
  keyReleaseAtMs_ = millis() + kKeyReleaseMs;
  return true;
#endif
}

const char* BleHub::companionTrackTitle() const {
  return trackTitle_;
}

void BleHub::onNimBleConnect() {
  connected_.store(true, std::memory_order_release);
  needRestartAdv_.store(false, std::memory_order_release);
  stateDirty_.store(true, std::memory_order_release);
}

void BleHub::onNimBleDisconnect() {
  connected_.store(false, std::memory_order_release);
  if (running_.load(std::memory_order_acquire)) {
    needRestartAdv_.store(true, std::memory_order_release);
  }
  stateDirty_.store(true, std::memory_order_release);
}

void BleHub::onNimBleRxWrite(const uint8_t* data, size_t len) {
  if (!data || len == 0 || !running_.load(std::memory_order_acquire)) {
    return;
  }

  // Lock-free SPSC enqueue (runs on NimBLE host task — NEVER touch UI/EventBus here)
  const uint8_t head = rxHead_.load(std::memory_order_relaxed);
  const uint8_t nextHead = static_cast<uint8_t>((head + 1U) & kRxRingMask);
  if (nextHead == rxTail_.load(std::memory_order_acquire)) {
    // Ring full: drop newest packet cleanly without blocking NimBLE task
    return;
  }

  const size_t copyLen = (len < (kRxFrameMaxBytes - 1)) ? len : (kRxFrameMaxBytes - 1);
  memcpy(rxRing_[head].data, data, copyLen);
  rxRing_[head].data[copyLen] = '\0';
  rxRing_[head].len = static_cast<uint16_t>(copyLen);

  rxHead_.store(nextHead, std::memory_order_release);
}

void BleHub::drainRxRing() {
  while (true) {
    const uint8_t tail = rxTail_.load(std::memory_order_relaxed);
    if (tail == rxHead_.load(std::memory_order_acquire)) {
      break;
    }

    char frameBuf[kRxFrameMaxBytes];
    const uint16_t frameLen = rxRing_[tail].len;
    const size_t safeLen = (frameLen < kRxFrameMaxBytes) ? frameLen : (kRxFrameMaxBytes - 1);
    memcpy(frameBuf, rxRing_[tail].data, safeLen);
    frameBuf[safeLen] = '\0';

    rxTail_.store(static_cast<uint8_t>((tail + 1U) & kRxRingMask), std::memory_order_release);
    processFrame(frameBuf, safeLen);
  }
}

void BleHub::processFrame(const char* frame, size_t len) {
  if (!frame || len == 0) {
    return;
  }

  // Expected pipe-delimited UTF-8 formats:
  //   CALL|<Caller>|<Status>
  //   WA|<ChatName>|<Message>
  //   MAIL|<Sender>|<Subject>
  //   APP|<AppName>|<Text>
  //   TRACK|<Artist - Title>
  const char* p1 = static_cast<const char*>(memchr(frame, '|', len));
  if (!p1) {
    return;
  }

  const size_t typeLen = static_cast<size_t>(p1 - frame);
  const char* rest = p1 + 1;
  const size_t restLen = len - typeLen - 1;

  char typeBuf[10];
  copyTrimmedField(typeBuf, sizeof(typeBuf), frame, typeLen);
  for (size_t i = 0; typeBuf[i] != '\0'; ++i) {
    if (typeBuf[i] >= 'a' && typeBuf[i] <= 'z') {
      typeBuf[i] = static_cast<char>(typeBuf[i] - ('a' - 'A'));
    }
  }

  // TRACK|<Artist - Title> (optional companion now-playing metadata)
  if (strcmp(typeBuf, "TRACK") == 0) {
    char parsedTitle[kTrackTitleMax];
    copyTrimmedField(parsedTitle, sizeof(parsedTitle), rest, restLen);
    if (strcmp(parsedTitle, "-") == 0) {
      parsedTitle[0] = '\0';
    }
    strncpy(trackTitle_, parsedTitle, kTrackTitleMax - 1);
    trackTitle_[kTrackTitleMax - 1] = '\0';
    publishStateEvent(millis());
    return;
  }

  NotifCategory cat = NotifCategory::APP;
  if (strcmp(typeBuf, "CALL") == 0) {
    cat = NotifCategory::CALL;
  } else if (strcmp(typeBuf, "WA") == 0) {
    cat = NotifCategory::WHATSAPP;
  } else if (strcmp(typeBuf, "MAIL") == 0) {
    cat = NotifCategory::EMAIL;
  } else if (strcmp(typeBuf, "APP") == 0) {
    cat = NotifCategory::APP;
  } else {
    return;
  }

  const char* p2 = static_cast<const char*>(memchr(rest, '|', restLen));
  char senderBuf[28];
  char bodyBuf[96];

  if (p2) {
    const size_t senderLen = static_cast<size_t>(p2 - rest);
    const char* bodyPtr = p2 + 1;
    const size_t bodyLen = restLen - senderLen - 1;
    copyTrimmedField(senderBuf, sizeof(senderBuf), rest, senderLen);
    copyTrimmedField(bodyBuf, sizeof(bodyBuf), bodyPtr, bodyLen);
  } else {
    copyTrimmedField(senderBuf, sizeof(senderBuf), rest, restLen);
    bodyBuf[0] = '\0';
  }

  if (notifs_) {
    notifs_->ingest(cat, senderBuf, bodyBuf, false);
  }
}

void BleHub::publishStateEvent(uint32_t nowMs) {
  if (!bus_) {
    return;
  }
  Event ev = {};
  ev.type = EventType::BLE_STATE_CHANGED;
  ev.timestampMs = nowMs;
  ev.data.u8[0] = isConnected() ? 1 : 0;
  ev.data.u8[1] = isRunning() ? 1 : 0;
  bus_->publish(ev);
}

bool BleHub::sendHidReportByte(uint8_t reportBits) {
#if !ENABLE_BLE_HUB
  (void)reportBits;
  return false;
#else
  if (!isConnected() || !hidInputChar_) {
    return false;
  }
  hidInputChar_->setValue(&reportBits, 1);
  hidInputChar_->notify();
  return true;
#endif
}
