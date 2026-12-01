#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "contracts/config.h"
#include "contracts/event_bus.h"
#include "contracts/net_api.h"
#include "contracts/scene.h"
#include "contracts/social_ble_api.h"

// Emote IDs exchanged between two ESP32-C3 Pocket Pets over ESP-NOW
enum class SocialEmote : uint8_t {
  NONE  = 0,
  HEART = 1,
  WAVE  = 2,
  GIFT  = 3
};

// Peer-to-peer ESP-NOW transport implementing IEspNowService.
// Strictly acquires RadioMode::ESPNOW_ACTIVE via INetService (mutual exclusion
// with Wi-Fi Burst / Dashboard AP / BLE) and drains all incoming packets from
// a lock-free SPSC ring buffer inside update(nowMs) on the main loop.
class EspNowSocial : public IEspNowService {
public:
  EspNowSocial(IEventBus* bus, INetService* net);
  ~EspNowSocial() override;

  bool start() override;
  void stop() override;
  void update(uint32_t nowMs) override;
  bool isRunning() const override;
  bool hasPeer() const override;
  bool sendEmote(uint8_t emoteId) override;
  uint8_t popReceivedEmote() override;
  bool sendGamePacket(const EspNowGamePacket& pkt) override;
  bool popGamePacket(EspNowGamePacket& outPkt) override;

  // Optional metadata for local lobby diagnostics
  const char* peerName() const { return peerName_; }
  void setLocalPetName(const char* name);

private:
  static constexpr uint16_t kFrameMagic        = 0x4D50; // "MP" (MochiPet)
  static constexpr uint8_t  kFrameVersion      = 1;
  static constexpr uint8_t  kRxRingSize        = 16; // Power of 2
  static constexpr uint8_t  kRxRingMask        = kRxRingSize - 1;
  static constexpr uint8_t  kEmoteQueueSize    = 8;  // Power of 2
  static constexpr uint8_t  kEmoteQueueMask    = kEmoteQueueSize - 1;
  static constexpr uint8_t  kGameQueueSize     = 8;  // Power of 2
  static constexpr uint8_t  kGameQueueMask     = kGameQueueSize - 1;
  static constexpr uint32_t kHeartbeatPeriodMs = 2000;
  static constexpr uint32_t kPeerTimeoutMs     = 7000;

  enum class WireMsgType : uint8_t {
    HEARTBEAT = 1,
    EMOTE     = 2,
    GAME_PKT  = 3
  };

  struct __attribute__((packed)) WireFrame {
    uint16_t magic;
    uint8_t  version;
    uint8_t  msgType;
    uint8_t  emoteId;
    uint8_t  gameId;
    uint8_t  seq;
    uint8_t  payload[16];
  };

  struct RxSlot {
    uint8_t   mac[6];
    WireFrame frame;
  };

  // Arduino Core 2.0.17 (ESP-IDF 4.4.7) ESP-NOW receive callback signature
  static void onRecvStatic(const uint8_t* mac, const uint8_t* data, int len);
  void enqueueFromRecvCb(const uint8_t* mac, const WireFrame& frame);
  bool sendWireFrame(const WireFrame& frame);
  void sendHeartbeat();
  void drainRxRing(uint32_t nowMs);
  void publishEspNowEvent(uint32_t nowMs, uint8_t msgType, uint8_t arg1, uint8_t arg2);

  static std::atomic<EspNowSocial*> s_activeInstance_;

  IEventBus*   bus_;
  INetService* net_;

  std::atomic<bool> running_;

  // Lock-free SPSC receive ring (Producer: Wi-Fi recv task, Consumer: main loop)
  RxSlot               rxRing_[kRxRingSize];
  std::atomic<uint8_t> rxHead_;
  std::atomic<uint8_t> rxTail_;

  // Main-loop consumer queues
  uint8_t          emoteQueue_[kEmoteQueueSize];
  uint8_t          emoteHead_;
  uint8_t          emoteTail_;

  EspNowGamePacket gameQueue_[kGameQueueSize];
  uint8_t          gameHead_;
  uint8_t          gameTail_;

  bool     peerAlive_;
  uint32_t lastPeerSeenMs_;
  uint32_t lastHeartbeatMs_;
  uint8_t  lastPeerMac_[6];
  char     localName_[16];
  char     peerName_[16];
};

// Live Pet-to-Pet ESP-NOW Lobby Scene (SceneId::SOCIAL_ESPNOW):
//   - Displays live peer connection & radar link animation
//   - TAP_L: cycle emote (Heart / Wave / Gift)
//   - TAP_R: send selected emote to nearby pet
//   - DOUBLE_TAP_L / DOUBLE_TAP_R / SWIPE: select 2P game (Pong / Reaction Duel / Tic-Tac-Toe)
//   - CHORD_BOTH: start radio if off, or launch 2P game invite & jump to 2P game
//   - LONG_PRESS_R: toggle ESP-NOW radio ON/OFF
//   - LONG_PRESS_L: stop ESP-NOW and return to SceneId::APP_LAUNCHER
class SocialEspNowScene : public IScene {
public:
  SocialEspNowScene();
  ~SocialEspNowScene() override = default;

  SceneId id() const override { return SceneId::SOCIAL_ESPNOW; }
  const char* title() const override { return "Pet Link"; }

  void onEnter(SystemContext& ctx) override;
  void onEvent(SystemContext& ctx, const Event& ev) override;
  void update(SystemContext& ctx, uint32_t dtMs) override;
  void draw(SystemContext& ctx, IRenderer& r) override;
  void onExit(SystemContext& ctx) override;

private:
  static constexpr uint8_t kEmoteCount  = 3; // Heart, Wave, Gift
  static constexpr uint8_t k2pGameCount = 3; // 2P Pong, Reaction Duel, Tic-Tac-Toe

  void drawMiniPet(IRenderer& r, int16_t cx, int16_t cy, bool solid, bool happy, int8_t bobY) const;
  void drawEmoteIcon(IRenderer& r, int16_t cx, int16_t cy, uint8_t emoteId) const;
  void launch2pGame(SystemContext& ctx);
  static const char* emoteName(uint8_t emoteId);
  static const char* game2pName(uint8_t idx);

  uint8_t  selectedEmote_;     // 1=Heart, 2=Wave, 3=Gift
  uint8_t  selected2pGame_;    // 0=Pong, 1=Reaction Duel, 2=Tic-Tac-Toe
  uint8_t  inviteSeq_;
  bool     radioBusy_;
  bool     keepRadioOnExit_;

  // Active floating emote animation
  uint8_t  animEmoteId_;
  bool     animIncoming_;      // false = L->R (sent), true = R->L (received)
  uint16_t animTimerMs_;
  uint32_t elapsedMs_;
  uint16_t bannerTimerMs_;
  char     bannerText_[24];
};
