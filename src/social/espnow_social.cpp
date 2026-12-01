#include "espnow_social.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#if ENABLE_ESPNOW
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#endif

namespace {

constexpr uint8_t kBroadcastMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// 2P Game IDs matching GameRegistry's 2P-capable games (4=Pong, 12=Reaction Duel, 15=Tic-Tac-Toe)
constexpr uint8_t k2pGameIds[3] = {4, 12, 15};
constexpr uint8_t kInviteMagic0 = 0xAA;
constexpr uint8_t kInviteMagic1 = 0x55;

} // namespace

std::atomic<EspNowSocial*> EspNowSocial::s_activeInstance_{nullptr};

EspNowSocial::EspNowSocial(IEventBus* bus, INetService* net)
  : bus_(bus),
    net_(net),
    running_(false),
    rxHead_(0),
    rxTail_(0),
    emoteHead_(0),
    emoteTail_(0),
    gameHead_(0),
    gameTail_(0),
    peerAlive_(false),
    lastPeerSeenMs_(0),
    lastHeartbeatMs_(0) {
  memset(rxRing_, 0, sizeof(rxRing_));
  memset(emoteQueue_, 0, sizeof(emoteQueue_));
  memset(gameQueue_, 0, sizeof(gameQueue_));
  memset(lastPeerMac_, 0, sizeof(lastPeerMac_));
  strncpy(localName_, "Mochi", sizeof(localName_) - 1);
  localName_[sizeof(localName_) - 1] = '\0';
  peerName_[0] = '\0';
}

EspNowSocial::~EspNowSocial() {
  stop();
}

void EspNowSocial::setLocalPetName(const char* name) {
  if (!name || name[0] == '\0') {
    return;
  }
  strncpy(localName_, name, sizeof(localName_) - 1);
  localName_[sizeof(localName_) - 1] = '\0';
}

bool EspNowSocial::start() {
#if !ENABLE_ESPNOW
  return false;
#else
  if (running_.load(std::memory_order_acquire)) {
    return true;
  }

  // Enforce strict radio mutual exclusion (cannot coexist with BLE or Wi-Fi AP/Burst)
  if (!net_ || !net_->acquireRadio(RadioMode::ESPNOW_ACTIVE)) {
    return false;
  }

  rxHead_.store(0, std::memory_order_relaxed);
  rxTail_.store(0, std::memory_order_relaxed);
  emoteHead_ = 0;
  emoteTail_ = 0;
  gameHead_ = 0;
  gameTail_ = 0;
  peerAlive_ = false;
  peerName_[0] = '\0';

  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, false);

  // Cap TX power to 8.5 dBm (WIFI_MAX_TX_POWER_QDBM = 34) for ESP32-C3 Super Mini stability
  esp_wifi_set_max_tx_power(WIFI_MAX_TX_POWER_QDBM);

  if (esp_now_init() != ESP_OK) {
    WiFi.mode(WIFI_OFF);
    net_->releaseRadio(RadioMode::ESPNOW_ACTIVE);
    return false;
  }

  s_activeInstance_.store(this, std::memory_order_release);
  esp_now_register_recv_cb(&EspNowSocial::onRecvStatic);

  // Register broadcast peer FF:FF:FF:FF:FF:FF for zero-config pet discovery
  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, kBroadcastMac, 6);
  peerInfo.channel = 0;
  peerInfo.encrypt = false;
  peerInfo.ifidx = WIFI_IF_STA;

  const esp_err_t addErr = esp_now_add_peer(&peerInfo);
  if (addErr != ESP_OK && addErr != ESP_ERR_ESPNOW_EXIST) {
    esp_now_unregister_recv_cb();
    s_activeInstance_.store(nullptr, std::memory_order_release);
    esp_now_deinit();
    WiFi.mode(WIFI_OFF);
    net_->releaseRadio(RadioMode::ESPNOW_ACTIVE);
    return false;
  }

  running_.store(true, std::memory_order_release);
  lastHeartbeatMs_ = millis();
  sendHeartbeat();
  return true;
#endif
}

void EspNowSocial::stop() {
#if ENABLE_ESPNOW
  if (!running_.load(std::memory_order_acquire)) {
    return;
  }

  running_.store(false, std::memory_order_release);

  esp_now_unregister_recv_cb();
  EspNowSocial* expected = this;
  s_activeInstance_.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);

  esp_now_deinit();
  WiFi.mode(WIFI_OFF);

  peerAlive_ = false;
  peerName_[0] = '\0';

  if (net_) {
    net_->releaseRadio(RadioMode::ESPNOW_ACTIVE);
  }
#endif
}

void EspNowSocial::update(uint32_t nowMs) {
  if (!running_.load(std::memory_order_acquire)) {
    return;
  }

  // Drain lock-free receive ring buffer on main loop
  drainRxRing(nowMs);

  // Periodic broadcast heartbeat so nearby pets discover each other automatically
  if (static_cast<uint32_t>(nowMs - lastHeartbeatMs_) >= kHeartbeatPeriodMs) {
    lastHeartbeatMs_ = nowMs;
    sendHeartbeat();
  }

  // Expire peer presence if silent beyond timeout
  if (peerAlive_ && static_cast<uint32_t>(nowMs - lastPeerSeenMs_) > kPeerTimeoutMs) {
    peerAlive_ = false;
    peerName_[0] = '\0';
  }
}

bool EspNowSocial::isRunning() const {
  return running_.load(std::memory_order_acquire);
}

bool EspNowSocial::hasPeer() const {
  return running_.load(std::memory_order_acquire) && peerAlive_;
}

bool EspNowSocial::sendEmote(uint8_t emoteId) {
  if (!running_.load(std::memory_order_acquire) || emoteId == 0) {
    return false;
  }
  WireFrame frame = {};
  frame.magic   = kFrameMagic;
  frame.version = kFrameVersion;
  frame.msgType = static_cast<uint8_t>(WireMsgType::EMOTE);
  frame.emoteId = emoteId;
  strncpy(reinterpret_cast<char*>(frame.payload), localName_, sizeof(frame.payload) - 1);
  return sendWireFrame(frame);
}

uint8_t EspNowSocial::popReceivedEmote() {
  if (emoteTail_ == emoteHead_) {
    return 0;
  }
  const uint8_t emote = emoteQueue_[emoteTail_];
  emoteTail_ = static_cast<uint8_t>((emoteTail_ + 1U) & kEmoteQueueMask);
  return emote;
}

bool EspNowSocial::sendGamePacket(const EspNowGamePacket& pkt) {
  if (!running_.load(std::memory_order_acquire)) {
    return false;
  }
  WireFrame frame = {};
  frame.magic   = kFrameMagic;
  frame.version = kFrameVersion;
  frame.msgType = static_cast<uint8_t>(WireMsgType::GAME_PKT);
  frame.gameId  = pkt.gameId;
  frame.seq     = pkt.seq;
  memcpy(frame.payload, pkt.payload, sizeof(frame.payload));
  return sendWireFrame(frame);
}

bool EspNowSocial::popGamePacket(EspNowGamePacket& outPkt) {
  if (gameTail_ == gameHead_) {
    return false;
  }
  outPkt = gameQueue_[gameTail_];
  gameTail_ = static_cast<uint8_t>((gameTail_ + 1U) & kGameQueueMask);
  return true;
}

void EspNowSocial::onRecvStatic(const uint8_t* mac, const uint8_t* data, int len) {
  EspNowSocial* self = s_activeInstance_.load(std::memory_order_acquire);
  if (!self || !mac || !data || len < static_cast<int>(sizeof(WireFrame))) {
    return;
  }

  WireFrame frame = {};
  memcpy(&frame, data, sizeof(WireFrame));
  if (frame.magic != kFrameMagic || frame.version != kFrameVersion) {
    return;
  }

  self->enqueueFromRecvCb(mac, frame);
}

void EspNowSocial::enqueueFromRecvCb(const uint8_t* mac, const WireFrame& frame) {
  if (!running_.load(std::memory_order_acquire)) {
    return;
  }
  const uint8_t head = rxHead_.load(std::memory_order_relaxed);
  const uint8_t nextHead = static_cast<uint8_t>((head + 1U) & kRxRingMask);
  if (nextHead == rxTail_.load(std::memory_order_acquire)) {
    // Ring full: drop newest packet cleanly without blocking Wi-Fi task
    return;
  }

  memcpy(rxRing_[head].mac, mac, 6);
  rxRing_[head].frame = frame;
  rxHead_.store(nextHead, std::memory_order_release);
}

bool EspNowSocial::sendWireFrame(const WireFrame& frame) {
#if !ENABLE_ESPNOW
  (void)frame;
  return false;
#else
  const esp_err_t err = esp_now_send(
    kBroadcastMac,
    reinterpret_cast<const uint8_t*>(&frame),
    sizeof(WireFrame)
  );
  return (err == ESP_OK);
#endif
}

void EspNowSocial::sendHeartbeat() {
  WireFrame frame = {};
  frame.magic   = kFrameMagic;
  frame.version = kFrameVersion;
  frame.msgType = static_cast<uint8_t>(WireMsgType::HEARTBEAT);
  strncpy(reinterpret_cast<char*>(frame.payload), localName_, sizeof(frame.payload) - 1);
  sendWireFrame(frame);
}

void EspNowSocial::drainRxRing(uint32_t nowMs) {
  while (true) {
    const uint8_t tail = rxTail_.load(std::memory_order_relaxed);
    if (tail == rxHead_.load(std::memory_order_acquire)) {
      break;
    }

    const RxSlot slot = rxRing_[tail];
    rxTail_.store(static_cast<uint8_t>((tail + 1U) & kRxRingMask), std::memory_order_release);

    // Update live peer presence
    peerAlive_ = true;
    lastPeerSeenMs_ = nowMs;
    memcpy(lastPeerMac_, slot.mac, 6);

    const WireMsgType type = static_cast<WireMsgType>(slot.frame.msgType);
    if (type == WireMsgType::HEARTBEAT) {
      memcpy(peerName_, slot.frame.payload, sizeof(peerName_) - 1);
      peerName_[sizeof(peerName_) - 1] = '\0';
    } else if (type == WireMsgType::EMOTE) {
      if (slot.frame.payload[0] != '\0') {
        memcpy(peerName_, slot.frame.payload, sizeof(peerName_) - 1);
        peerName_[sizeof(peerName_) - 1] = '\0';
      }
      const uint8_t nextHead = static_cast<uint8_t>((emoteHead_ + 1U) & kEmoteQueueMask);
      if (nextHead != emoteTail_) {
        emoteQueue_[emoteHead_] = slot.frame.emoteId;
        emoteHead_ = nextHead;
      }
      publishEspNowEvent(nowMs, slot.frame.msgType, slot.frame.emoteId, 0);
    } else if (type == WireMsgType::GAME_PKT) {
      const uint8_t nextHead = static_cast<uint8_t>((gameHead_ + 1U) & kGameQueueMask);
      if (nextHead != gameTail_) {
        EspNowGamePacket& dst = gameQueue_[gameHead_];
        dst.gameId = slot.frame.gameId;
        dst.seq    = slot.frame.seq;
        memcpy(dst.payload, slot.frame.payload, sizeof(dst.payload));
        gameHead_ = nextHead;
      }
      publishEspNowEvent(nowMs, slot.frame.msgType, slot.frame.gameId, slot.frame.seq);
    }
  }
}

void EspNowSocial::publishEspNowEvent(uint32_t nowMs, uint8_t msgType, uint8_t arg1, uint8_t arg2) {
  if (!bus_) {
    return;
  }
  Event ev = {};
  ev.type = EventType::ESPNOW_PACKET;
  ev.timestampMs = nowMs;
  ev.data.u8[0] = msgType;
  ev.data.u8[1] = arg1;
  ev.data.u8[2] = arg2;
  bus_->publish(ev);
}

// ============================================================================
// SocialEspNowScene (SceneId::SOCIAL_ESPNOW)
// ============================================================================

SocialEspNowScene::SocialEspNowScene()
  : selectedEmote_(static_cast<uint8_t>(SocialEmote::HEART)),
    selected2pGame_(0),
    inviteSeq_(0),
    radioBusy_(false),
    keepRadioOnExit_(false),
    animEmoteId_(0),
    animIncoming_(false),
    animTimerMs_(0),
    elapsedMs_(0),
    bannerTimerMs_(0) {
  bannerText_[0] = '\0';
}

void SocialEspNowScene::onEnter(SystemContext& ctx) {
  radioBusy_       = false;
  keepRadioOnExit_ = false;
  animEmoteId_     = 0;
  animTimerMs_     = 0;
  bannerTimerMs_   = 0;
  bannerText_[0]   = '\0';

  if (ctx.espnow && !ctx.espnow->isRunning()) {
    if (!ctx.espnow->start()) {
      radioBusy_ = true;
      snprintf(bannerText_, sizeof(bannerText_), "Radio Busy");
      bannerTimerMs_ = 2200;
    }
  }
}

void SocialEspNowScene::onExit(SystemContext& ctx) {
  // Release ESP-NOW radio when exiting to Launcher, but keep it active when
  // jumping into a 2P game via GameHub so the multiplayer match stays linked.
  if (!keepRadioOnExit_ && ctx.espnow && ctx.espnow->isRunning()) {
    ctx.espnow->stop();
  }
}

void SocialEspNowScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;

  if (g == InputGesture::LONG_PRESS_L) {
    keepRadioOnExit_ = false;
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::UI_BACK);
    }
    if (ctx.scenes) {
      ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
    }
    return;
  }

  if (g == InputGesture::LONG_PRESS_R) {
    if (ctx.espnow) {
      if (ctx.espnow->isRunning()) {
        ctx.espnow->stop();
        radioBusy_ = false;
        snprintf(bannerText_, sizeof(bannerText_), "Link OFF");
      } else if (ctx.espnow->start()) {
        radioBusy_ = false;
        snprintf(bannerText_, sizeof(bannerText_), "Scanning...");
      } else {
        radioBusy_ = true;
        snprintf(bannerText_, sizeof(bannerText_), "Radio Busy!");
      }
      bannerTimerMs_ = 1600;
    }
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::UI_CLICK);
    }
    return;
  }

  if (g == InputGesture::TAP_L) {
    // Cycle Heart (1) -> Wave (2) -> Gift (3)
    selectedEmote_ = static_cast<uint8_t>((selectedEmote_ % kEmoteCount) + 1);
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::UI_CLICK);
    }
    return;
  }

  if (g == InputGesture::TAP_R) {
    if (ctx.espnow && !ctx.espnow->isRunning()) {
      if (!ctx.espnow->start()) {
        radioBusy_ = true;
        snprintf(bannerText_, sizeof(bannerText_), "Stop BLE/WiFi");
        bannerTimerMs_ = 1800;
        return;
      }
      radioBusy_ = false;
    }

    if (ctx.espnow && ctx.espnow->sendEmote(selectedEmote_)) {
      animEmoteId_  = selectedEmote_;
      animIncoming_ = false;
      animTimerMs_  = 1100;
      snprintf(bannerText_, sizeof(bannerText_), "Sent %s!", emoteName(selectedEmote_));
      bannerTimerMs_ = 1300;
      if (ctx.pet) {
        ctx.pet->triggerExpression(
          selectedEmote_ == static_cast<uint8_t>(SocialEmote::HEART)
            ? PetExpression::LOVE
            : PetExpression::HAPPY,
          1800
        );
      }
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::PET_HAPPY);
      }
    }
    return;
  }

  if (g == InputGesture::DOUBLE_TAP_L || g == InputGesture::SWIPE_R_TO_L) {
    selected2pGame_ = static_cast<uint8_t>((selected2pGame_ + k2pGameCount - 1) % k2pGameCount);
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::UI_CLICK);
    }
    return;
  }

  if (g == InputGesture::DOUBLE_TAP_R || g == InputGesture::SWIPE_L_TO_R) {
    selected2pGame_ = static_cast<uint8_t>((selected2pGame_ + 1) % k2pGameCount);
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::UI_CLICK);
    }
    return;
  }

  if (g == InputGesture::CHORD_BOTH) {
    if (ctx.espnow && !ctx.espnow->isRunning()) {
      if (ctx.espnow->start()) {
        radioBusy_ = false;
        snprintf(bannerText_, sizeof(bannerText_), "Link ON!");
        bannerTimerMs_ = 1400;
      } else {
        radioBusy_ = true;
        snprintf(bannerText_, sizeof(bannerText_), "Radio Busy!");
        bannerTimerMs_ = 1800;
      }
      return;
    }
    launch2pGame(ctx);
  }
}

void SocialEspNowScene::launch2pGame(SystemContext& ctx) {
  if (ctx.espnow && ctx.espnow->isRunning()) {
    EspNowGamePacket invite = {};
    invite.gameId     = k2pGameIds[selected2pGame_];
    invite.seq        = ++inviteSeq_;
    invite.payload[0] = kInviteMagic0;
    invite.payload[1] = kInviteMagic1;
    invite.payload[2] = selected2pGame_;
    ctx.espnow->sendGamePacket(invite);
  }

  if (ctx.audio) {
    ctx.audio->play(SoundEffect::UI_CONFIRM);
  }

  // Publish scene switch request carrying the chosen 2P game index & 2P flag
  if (ctx.bus) {
    Event req = {};
    req.type = EventType::SCENE_SWITCH_REQUEST;
    req.timestampMs = millis();
    req.data.u8[0] = static_cast<uint8_t>(SceneId::GAME_HUB);
    req.data.u8[1] = k2pGameIds[selected2pGame_];
    req.data.u8[2] = 1; // twoPlayerMode = true
    ctx.bus->publish(req);
  }

  keepRadioOnExit_ = true;
  if (ctx.scenes) {
    char toastBuf[24];
    snprintf(toastBuf, sizeof(toastBuf), "2P: %s", game2pName(selected2pGame_));
    ctx.scenes->showToast(toastBuf, 1400);
    ctx.scenes->switchTo(SceneId::GAME_HUB);
  }
}

void SocialEspNowScene::update(SystemContext& ctx, uint32_t dtMs) {
  elapsedMs_ += dtMs;

  if (animTimerMs_ > 0) {
    animTimerMs_ = (dtMs >= animTimerMs_) ? 0 : static_cast<uint16_t>(animTimerMs_ - dtMs);
  }
  if (bannerTimerMs_ > 0) {
    bannerTimerMs_ = (dtMs >= bannerTimerMs_) ? 0 : static_cast<uint16_t>(bannerTimerMs_ - dtMs);
  }

  if (!ctx.espnow || !ctx.espnow->isRunning()) {
    return;
  }

  // Consume incoming peer emotes
  const uint8_t incomingEmote = ctx.espnow->popReceivedEmote();
  if (incomingEmote != 0) {
    animEmoteId_   = incomingEmote;
    animIncoming_  = true;
    animTimerMs_   = 1300;
    snprintf(bannerText_, sizeof(bannerText_), "Peer: %s!", emoteName(incomingEmote));
    bannerTimerMs_ = 2000;
    if (ctx.pet) {
      ctx.pet->triggerExpression(
        incomingEmote == static_cast<uint8_t>(SocialEmote::HEART)
          ? PetExpression::LOVE
          : PetExpression::EXCITED,
        2400
      );
      if (incomingEmote == static_cast<uint8_t>(SocialEmote::GIFT)) {
        ctx.pet->addCoins(1);
      }
    }
    if (ctx.audio) {
      ctx.audio->play(SoundEffect::PET_HAPPY);
    }
  }

  // Consume incoming 2P game invite while in lobby
  EspNowGamePacket pkt = {};
  if (ctx.espnow->popGamePacket(pkt)) {
    if (pkt.payload[0] == kInviteMagic0 && pkt.payload[1] == kInviteMagic1) {
      const uint8_t invitedIdx = pkt.payload[2] % k2pGameCount;
      selected2pGame_ = invitedIdx;
      snprintf(bannerText_, sizeof(bannerText_), "Invite: %s", game2pName(invitedIdx));
      bannerTimerMs_ = 2500;
      if (ctx.audio) {
        ctx.audio->play(SoundEffect::ALERT_NORMAL);
      }
    }
  }
}

void SocialEspNowScene::draw(SystemContext& ctx, IRenderer& r) {
  const int16_t w = r.width();
  const int16_t h = r.height();

  r.clear(Color::OFF);

  const bool running = (ctx.espnow && ctx.espnow->isRunning());
  const bool hasPeer = (ctx.espnow && ctx.espnow->hasPeer());

  // Header bar
  r.drawText(2, 1, "PET LINK", 1, Color::ON);

  const char* statusText = "OFF";
  if (radioBusy_) {
    statusText = "BUSY";
  } else if (running && hasPeer) {
    statusText = "PEER OK";
  } else if (running) {
    statusText = ((elapsedMs_ / 450U) % 2U == 0U) ? "SCAN." : "SCAN..";
  }

  const int16_t badgeW = static_cast<int16_t>(strlen(statusText) * 6 + 4);
  const int16_t badgeX = static_cast<int16_t>(w - badgeW - 2);
  if (hasPeer) {
    r.fillRoundRect(badgeX, 0, badgeW, 9, 2, Color::ON);
    r.drawText(badgeX + 2, 1, statusText, 1, Color::OFF);
  } else {
    r.drawRoundRect(badgeX, 0, badgeW, 9, 2, Color::ON);
    r.drawText(badgeX + 2, 1, statusText, 1, Color::ON);
  }
  r.drawLine(0, 10, w - 1, 10, Color::ON);

  // Center pet-to-pet stage (layout scales from r.width() & r.height())
  const int16_t stageCy = static_cast<int16_t>((h - 28) / 2 + 10);
  const int16_t leftX   = static_cast<int16_t>(w / 5);
  const int16_t rightX  = static_cast<int16_t>(w - (w / 5));
  const int8_t  bobA    = ((elapsedMs_ / 320U) % 2U == 0U) ? 0 : -1;
  const int8_t  bobB    = (((elapsedMs_ + 160U) / 320U) % 2U == 0U) ? 0 : -1;

  drawMiniPet(r, leftX, stageCy, true, (hasPeer || animTimerMs_ > 0), bobA);
  drawMiniPet(r, rightX, stageCy, hasPeer, hasPeer, hasPeer ? bobB : 0);

  // Radio waves or animated flying emote in the middle
  const int16_t midX = static_cast<int16_t>(w / 2);
  if (animTimerMs_ > 0 && animEmoteId_ != 0) {
    const float progress = 1.0f - (static_cast<float>(animTimerMs_) / 1200.0f);
    const float clamped = (progress < 0.0f) ? 0.0f : (progress > 1.0f ? 1.0f : progress);
    const int16_t startX = animIncoming_ ? static_cast<int16_t>(rightX - 10) : static_cast<int16_t>(leftX + 10);
    const int16_t endX   = animIncoming_ ? static_cast<int16_t>(leftX + 10)  : static_cast<int16_t>(rightX - 10);
    const int16_t emX    = static_cast<int16_t>(startX + (endX - startX) * clamped);
    const int16_t arcY   = static_cast<int16_t>(stageCy - 4 - static_cast<int16_t>((1.0f - (2.0f * clamped - 1.0f) * (2.0f * clamped - 1.0f)) * 5.0f));
    drawEmoteIcon(r, emX, arcY, animEmoteId_);
  } else if (running) {
    const uint8_t wavePhase = static_cast<uint8_t>((elapsedMs_ / 220U) % 3U);
    if (hasPeer) {
      // Solid linked pulse dots between the two pets
      for (int16_t dx = -12; dx <= 12; dx += 6) {
        const int16_t py = static_cast<int16_t>(stageCy + (((dx / 6 + wavePhase) % 2 == 0) ? -1 : 1));
        r.fillCircle(midX + dx, py, 1, Color::ON);
      }
    } else {
      // Expanding radar rings while scanning for a nearby pet
      const int16_t rad = static_cast<int16_t>(3 + wavePhase * 4);
      r.drawCircle(leftX + 12, stageCy, rad, Color::ON);
    }
  } else {
    r.drawTextCentered(stageCy - 4, "Link Off", 1, Color::ON);
  }

  // Transient status banner or selected 2P game line above footer
  const int16_t infoY = static_cast<int16_t>(h - 21);
  if (bannerTimerMs_ > 0 && bannerText_[0] != '\0') {
    r.drawTextCentered(infoY, bannerText_, 1, Color::ON);
  } else {
    char gameLine[28];
    snprintf(gameLine, sizeof(gameLine), "2P: <%s>", game2pName(selected2pGame_));
    r.drawTextCentered(infoY, gameLine, 1, Color::ON);
  }

  // Bottom controls strip
  const int16_t footLineY = static_cast<int16_t>(h - 11);
  r.drawLine(0, footLineY, w - 1, footLineY, Color::ON);

  char footBuf[32];
  snprintf(footBuf, sizeof(footBuf), "L:%s R:Go LR:2P", emoteName(selectedEmote_));
  r.drawText(2, footLineY + 2, footBuf, 1, Color::ON);
}

void SocialEspNowScene::drawMiniPet(IRenderer& r, int16_t cx, int16_t cy,
                                    bool solid, bool happy, int8_t bobY) const {
  const int16_t y = static_cast<int16_t>(cy + bobY);
  if (solid) {
    r.drawRoundRect(cx - 10, y - 8, 20, 16, 4, Color::ON);
    // Cute ears
    r.drawTriangle(cx - 8, y - 8, cx - 5, y - 12, cx - 2, y - 8, Color::ON);
    r.drawTriangle(cx + 2, y - 8, cx + 5, y - 12, cx + 8, y - 8, Color::ON);
    // Eyes
    if (happy) {
      r.drawLine(cx - 6, y - 1, cx - 4, y - 3, Color::ON);
      r.drawLine(cx - 4, y - 3, cx - 2, y - 1, Color::ON);
      r.drawLine(cx + 2, y - 1, cx + 4, y - 3, Color::ON);
      r.drawLine(cx + 4, y - 3, cx + 6, y - 1, Color::ON);
    } else {
      r.fillCircle(cx - 4, y - 2, 1, Color::ON);
      r.fillCircle(cx + 4, y - 2, 1, Color::ON);
    }
    // Smile
    r.drawLine(cx - 2, y + 3, cx + 2, y + 3, Color::ON);
  } else {
    // Dashed silhouette for undiscovered peer
    r.drawPixel(cx - 8, y - 6, Color::ON);
    r.drawPixel(cx - 4, y - 7, Color::ON);
    r.drawPixel(cx,     y - 7, Color::ON);
    r.drawPixel(cx + 4, y - 7, Color::ON);
    r.drawPixel(cx + 8, y - 6, Color::ON);
    r.drawPixel(cx - 9, y,     Color::ON);
    r.drawPixel(cx + 9, y,     Color::ON);
    r.drawPixel(cx - 8, y + 6, Color::ON);
    r.drawPixel(cx - 4, y + 7, Color::ON);
    r.drawPixel(cx,     y + 7, Color::ON);
    r.drawPixel(cx + 4, y + 7, Color::ON);
    r.drawPixel(cx + 8, y + 6, Color::ON);
    r.drawText(cx - 2, y - 3, "?", 1, Color::ON);
  }
}

void SocialEspNowScene::drawEmoteIcon(IRenderer& r, int16_t cx, int16_t cy, uint8_t emoteId) const {
  if (emoteId == static_cast<uint8_t>(SocialEmote::HEART)) {
    r.fillCircle(cx - 2, cy - 1, 2, Color::ON);
    r.fillCircle(cx + 2, cy - 1, 2, Color::ON);
    r.fillTriangle(cx - 4, cy, cx + 4, cy, cx, cy + 5, Color::ON);
  } else if (emoteId == static_cast<uint8_t>(SocialEmote::WAVE)) {
    r.drawRoundRect(cx - 8, cy - 5, 16, 10, 2, Color::ON);
    r.drawText(cx - 5, cy - 3, "HI", 1, Color::ON);
  } else {
    // Gift box with ribbon
    r.drawRect(cx - 4, cy - 3, 9, 8, Color::ON);
    r.drawLine(cx, cy - 3, cx, cy + 4, Color::ON);
    r.drawLine(cx - 4, cy, cx + 4, cy, Color::ON);
    r.drawPixel(cx - 2, cy - 4, Color::ON);
    r.drawPixel(cx + 2, cy - 4, Color::ON);
  }
}

const char* SocialEspNowScene::emoteName(uint8_t emoteId) {
  switch (static_cast<SocialEmote>(emoteId)) {
    case SocialEmote::HEART: return "Heart";
    case SocialEmote::WAVE:  return "Wave";
    case SocialEmote::GIFT:  return "Gift";
    default:                 return "Hi";
  }
}

const char* SocialEspNowScene::game2pName(uint8_t idx) {
  switch (idx % k2pGameCount) {
    case 0: return "Pong";
    case 1: return "Duel";
    case 2: return "TicTac";
    default: return "Pong";
  }
}
