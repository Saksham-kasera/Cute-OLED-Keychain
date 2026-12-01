#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/net_api.h"
#include "contracts/social_ble_api.h"

class NimBLEServer;
class NimBLEHIDDevice;
class NimBLECharacteristic;
class NimBLEService;

// Combined NimBLE-Arduino 1.4.2 Server:
//   1. BLE HID Consumer Control (Report ID 1: Play/Pause, Next, Prev, Vol+, Vol-)
//      Works natively with Android Spotify / YouTube Music / system media with zero app.
//   2. Custom Nordic-UART-style Android GATT Notification & Now-Playing Service
//      Service UUID: 6E400001-B5A3-F393-E0A9-E50E24DCCA9E
//      RX Write UUID: 6E400002-B5A3-F393-E0A9-E50E24DCCA9E
//      TX Notify UUID: 6E400003-B5A3-F393-E0A9-E50E24DCCA9E
//
// NOTE: Standard BLE HID (HOGP) is output-only for media keys and cannot receive
// now-playing track metadata from Android. Optional track titles arrive via the
// companion GATT RX characteristic using the pipe-delimited frame:
//   TRACK|<Artist - Title>
// Notification frames on the same RX characteristic:
//   CALL|<Caller>|<Status>
//   WA|<ChatName>|<Message>
//   MAIL|<Sender>|<Subject>
//   APP|<AppName>|<Text>
class BleHub : public IBleHubService {
public:
  static constexpr const char* kDeviceName      = "MochiPet";
  static constexpr const char* kGattServiceUuid = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
  static constexpr const char* kGattRxCharUuid  = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
  static constexpr const char* kGattTxCharUuid  = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

  BleHub(IEventBus* bus, INetService* net, INotificationService* notifs);
  ~BleHub() override;

  bool start() override;
  void stop() override;
  void update(uint32_t nowMs) override;
  bool isRunning() const override;
  bool isConnected() const override;
  bool sendMediaCommand(MediaCommand cmd) override;
  const char* companionTrackTitle() const override;

  // Internal hooks invoked from NimBLE host task callbacks (thread-safe)
  void onNimBleConnect();
  void onNimBleDisconnect();
  void onNimBleRxWrite(const uint8_t* data, size_t len);

private:
  static constexpr uint8_t kRxRingSlots     = 8;   // Power of 2 for SPSC mask
  static constexpr uint8_t kRxRingMask      = kRxRingSlots - 1;
  static constexpr size_t  kRxFrameMaxBytes = 144; // Fits prefix + 28B sender + 96B body + NUL
  static constexpr size_t  kTrackTitleMax   = 64;
  static constexpr uint32_t kKeyReleaseMs   = 25;

  struct RxSlot {
    char   data[kRxFrameMaxBytes];
    uint16_t len;
  };

  void drainRxRing();
  void processFrame(const char* frame, size_t len);
  void publishStateEvent(uint32_t nowMs);
  bool sendHidReportByte(uint8_t reportBits);

  IEventBus*            bus_;
  INetService*          net_;
  INotificationService* notifs_;

  NimBLEServer*         server_;
  NimBLEHIDDevice*      hid_;
  NimBLECharacteristic* hidInputChar_;
  NimBLEService*        gattService_;
  NimBLECharacteristic* rxChar_;
  NimBLECharacteristic* txChar_;

  // Thread-safe SPSC ring buffer (Producer: NimBLE host task, Consumer: main loop)
  RxSlot               rxRing_[kRxRingSlots];
  std::atomic<uint8_t> rxHead_;
  std::atomic<uint8_t> rxTail_;

  std::atomic<bool>    running_;
  std::atomic<bool>    connected_;
  std::atomic<bool>    stateDirty_;
  std::atomic<bool>    needRestartAdv_;

  // Main-loop-only state
  bool     pendingKeyRelease_;
  uint32_t keyReleaseAtMs_;
  char     trackTitle_[kTrackTitleMax];
};
