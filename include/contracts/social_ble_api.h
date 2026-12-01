#pragma once
#include <stdint.h>
#include "types.h"

enum class MediaCommand : uint8_t {
  PLAY_PAUSE = 0,
  NEXT_TRACK,
  PREV_TRACK,
  VOL_UP,
  VOL_DOWN
};

// Combined NimBLE server: HID Consumer Control + Custom Android GATT Notification Service
// Note: Standard BLE HID cannot receive now-playing metadata; optional track title arrives
// via the companion GATT characteristic when Android MacroDroid/bridge sends it.
class IBleHubService {
public:
  virtual ~IBleHubService() = default;
  virtual bool start() = 0;        // Fails if Wi-Fi is active (radio mutex)
  virtual void stop() = 0;
  virtual void update(uint32_t nowMs) = 0;
  virtual bool isRunning() const = 0;
  virtual bool isConnected() const = 0;
  virtual bool sendMediaCommand(MediaCommand cmd) = 0;
  virtual const char* companionTrackTitle() const = 0;
};

struct EspNowGamePacket {
  uint8_t gameId;
  uint8_t seq;
  uint8_t payload[16];
};

class IEspNowService {
public:
  virtual ~IEspNowService() = default;
  virtual bool start() = 0;
  virtual void stop() = 0;
  virtual void update(uint32_t nowMs) = 0;
  virtual bool isRunning() const = 0;
  virtual bool hasPeer() const = 0;
  virtual bool sendEmote(uint8_t emoteId) = 0;
  virtual uint8_t popReceivedEmote() = 0;
  virtual bool sendGamePacket(const EspNowGamePacket& pkt) = 0;
  virtual bool popGamePacket(EspNowGamePacket& outPkt) = 0;
};
