#include "notification_service.h"

#include <Arduino.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "contracts/nvs_keys.h"

NotificationService::NotificationService(IEventBus* bus, IStorageService* storage,
                                         IPetService* pet)
    : bus_(bus),
      storage_(storage),
      pet_(pet),
      history_{},
      historyHead_(0),
      historyCount_(0),
      hasActivePopup_(false),
      activePopup_{},
      vipCsv_{},
      categoryMask_(DEFAULT_CATEGORY_MASK) {
  snprintf(vipCsv_, sizeof(vipCsv_), "%s", DEFAULT_VIP_CSV);
}

void NotificationService::init() {
  if (!storage_) {
    return;
  }

  char buf[VIP_CSV_MAX_LEN];
  buf[0] = '\0';
  size_t len = storage_->getString(NvsNs::NOTIFY, NvsKey::WA_VIP_CSV, buf,
                                   sizeof(buf), DEFAULT_VIP_CSV);
  if (len > 0 || buf[0] != '\0') {
    snprintf(vipCsv_, sizeof(vipCsv_), "%s", buf);
  } else {
    vipCsv_[0] = '\0';
  }

  uint32_t savedMask = storage_->getU32(NvsNs::NOTIFY, NvsKey::NOTIF_MASK,
                                        DEFAULT_CATEGORY_MASK);
  categoryMask_ = static_cast<uint8_t>(savedMask & 0x1Fu);
}

bool NotificationService::isWhatsAppVip(const char* chatName) const {
  if (!chatName || chatName[0] == '\0' || vipCsv_[0] == '\0') {
    return false;
  }

  char trimmedChat[48];
  if (!trimCopy(chatName, strlen(chatName), trimmedChat, sizeof(trimmedChat))) {
    return false;
  }

  const char* p = vipCsv_;
  while (*p != '\0') {
    const char* sep = p;
    while (*sep != '\0' && *sep != ',' && *sep != ';' && *sep != '\n' && *sep != '\r') {
      ++sep;
    }

    char token[40];
    if (trimCopy(p, static_cast<size_t>(sep - p), token, sizeof(token))) {
      // Case-insensitive exact or substring match against trimmed contact name
      if (containsCaseInsensitive(trimmedChat, token)) {
        return true;
      }
    }

    if (*sep == '\0') {
      break;
    }
    p = sep + 1;
  }

  return false;
}

void NotificationService::setWhatsAppVipListCsv(const char* csv) {
  if (!csv) {
    vipCsv_[0] = '\0';
  } else {
    size_t outIdx = 0;
    for (size_t i = 0; csv[i] != '\0' && outIdx + 1 < sizeof(vipCsv_); ++i) {
      char c = csv[i];
      if (c == '\r' || c == '\n') {
        continue;
      }
      vipCsv_[outIdx++] = c;
    }
    vipCsv_[outIdx] = '\0';
  }

  if (storage_) {
    storage_->putString(NvsNs::NOTIFY, NvsKey::WA_VIP_CSV, vipCsv_);
  }
}

void NotificationService::getWhatsAppVipListCsv(char* outBuf, size_t len) const {
  if (!outBuf || len == 0) {
    return;
  }
  snprintf(outBuf, len, "%s", vipCsv_);
}

void NotificationService::setCategoryMask(uint8_t mask) {
  categoryMask_ = static_cast<uint8_t>(mask & 0x1Fu);
  if (storage_) {
    storage_->putU32(NvsNs::NOTIFY, NvsKey::NOTIF_MASK, categoryMask_);
  }
}

uint8_t NotificationService::categoryMask() const {
  return categoryMask_;
}

bool NotificationService::ingest(NotifCategory cat, const char* sender,
                                 const char* body, bool bypassVipFilter) {
  NotifPriority pri = NotifPriority::NORMAL;
  const char* fallbackSender = "Alert";
  char displayBody[sizeof(NotificationItem::body)];
  displayBody[0] = '\0';

  switch (cat) {
    case NotifCategory::CALL:
      if ((categoryMask_ & NOTIF_BIT_CALL) == 0) {
        return false;
      }
      pri = NotifPriority::URGENT;
      fallbackSender = "Incoming Call";
      if (pet_) {
        pet_->triggerExpression(PetExpression::NOTIFICATION_ALERT, 8000);
      }
      break;

    case NotifCategory::WHATSAPP: {
      fallbackSender = "WhatsApp";
      const bool isVip = bypassVipFilter || isWhatsAppVip(sender);
      if (isVip) {
        if ((categoryMask_ & NOTIF_BIT_WA_VIP) == 0) {
          return false;
        }
        pri = NotifPriority::HIGH_PRI;
        if (pet_) {
          pet_->triggerExpression(PetExpression::NOTIFICATION_ALERT, 4500);
        }
      } else if ((categoryMask_ & NOTIF_BIT_WA_OTHER) != 0) {
        pri = NotifPriority::LOW_PRI;
      } else {
        // Non-VIP WhatsApp chats are dropped silently by default
        return false;
      }
      break;
    }

    case NotifCategory::EMAIL:
      if ((categoryMask_ & NOTIF_BIT_EMAIL) == 0) {
        return false;
      }
      pri = NotifPriority::MEDIUM;
      fallbackSender = "Email";
      break;

    case NotifCategory::APP:
      if ((categoryMask_ & NOTIF_BIT_APP) == 0) {
        return false;
      }
      pri = NotifPriority::NORMAL;
      fallbackSender = "App";
      break;

    case NotifCategory::TELEGRAM_CMD:
      pri = NotifPriority::HIGH_PRI;
      fallbackSender = "Telegram";
      handleTelegramCommand(body, displayBody, sizeof(displayBody));
      break;

    case NotifCategory::SYSTEM:
      pri = NotifPriority::NORMAL;
      fallbackSender = "System";
      break;
  }

  NotificationItem item{};
  item.category = cat;
  item.priority = pri;
  item.receivedAtMs = millis();
  item.unread = true;

  sanitizeAsciiText(sender, item.sender, sizeof(item.sender), fallbackSender);
  if (cat == NotifCategory::TELEGRAM_CMD && displayBody[0] != '\0') {
    sanitizeAsciiText(displayBody, item.body, sizeof(item.body), "Command");
  } else {
    sanitizeAsciiText(body, item.body, sizeof(item.body),
                      (cat == NotifCategory::CALL) ? "Ringing..." : "");
  }

  pushHistory(item);
  updateActivePopup(item);
  publishNotificationEvent(item);
  return true;
}

bool NotificationService::hasActivePopup() const {
  return hasActivePopup_;
}

const NotificationItem* NotificationService::activePopup() const {
  return hasActivePopup_ ? &activePopup_ : nullptr;
}

void NotificationService::dismissActivePopup() {
  if (!hasActivePopup_) {
    return;
  }

  const uint32_t dismissedTs = activePopup_.receivedAtMs;
  activePopup_.unread = false;
  hasActivePopup_ = false;

  // Mark matching entry in history as read
  for (uint8_t i = 0; i < historyCount_; ++i) {
    uint8_t slot = static_cast<uint8_t>((historyHead_ + HISTORY_CAPACITY - 1 - i) %
                                        HISTORY_CAPACITY);
    if (history_[slot].receivedAtMs == dismissedTs) {
      history_[slot].unread = false;
      break;
    }
  }
}

uint8_t NotificationService::historyCount() const {
  return historyCount_;
}

const NotificationItem* NotificationService::historyAt(uint8_t idx) const {
  if (idx >= historyCount_) {
    return nullptr;
  }
  uint8_t slot = static_cast<uint8_t>((historyHead_ + HISTORY_CAPACITY - 1 - idx) %
                                      HISTORY_CAPACITY);
  return &history_[slot];
}

uint8_t NotificationService::unreadCount() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < historyCount_; ++i) {
    const NotificationItem* item = historyAt(i);
    if (item && item->unread) {
      ++count;
    }
  }
  return count;
}

void NotificationService::markAllRead() {
  for (uint8_t i = 0; i < historyCount_; ++i) {
    uint8_t slot = static_cast<uint8_t>((historyHead_ + HISTORY_CAPACITY - 1 - i) %
                                        HISTORY_CAPACITY);
    history_[slot].unread = false;
  }
}

void NotificationService::handleTelegramCommand(const char* rawBody,
                                                char* outDisplayBody,
                                                size_t outLen) {
  if (!outDisplayBody || outLen == 0) {
    return;
  }
  outDisplayBody[0] = '\0';

  if (!rawBody || rawBody[0] == '\0') {
    snprintf(outDisplayBody, outLen, "Ping!");
    return;
  }

  const char* p = rawBody;
  while (*p != '\0' && isspace(static_cast<unsigned char>(*p))) {
    ++p;
  }

  const char* args = nullptr;
  if (startsWithCmdCaseInsensitive(p, "/poke", &args)) {
    if (pet_) {
      pet_->petTouch(false);
      pet_->triggerExpression(PetExpression::EXCITED, 4000);
    }
    snprintf(outDisplayBody, outLen, "Poke! *boop*");
  } else if (startsWithCmdCaseInsensitive(p, "/hug", &args)) {
    if (pet_) {
      pet_->petTouch(true);
      pet_->triggerExpression(PetExpression::LOVE, 5000);
    }
    snprintf(outDisplayBody, outLen, "Big hug! <3");
  } else if (startsWithCmdCaseInsensitive(p, "/feed", &args)) {
    if (pet_) {
      pet_->feed(25);
      pet_->triggerExpression(PetExpression::HAPPY, 4500);
    }
    snprintf(outDisplayBody, outLen, "Yum! Snack time!");
  } else if (startsWithCmdCaseInsensitive(p, "/say", &args)) {
    if (pet_) {
      pet_->triggerExpression(PetExpression::CURIOUS, 5000);
    }
    if (args && args[0] != '\0') {
      snprintf(outDisplayBody, outLen, "%s", args);
    } else {
      snprintf(outDisplayBody, outLen, "Hi!");
    }
  } else {
    // Plain Telegram message: display and show curious reaction
    if (pet_) {
      pet_->triggerExpression(PetExpression::CURIOUS, 4000);
    }
    snprintf(outDisplayBody, outLen, "%s", p);
  }
}

void NotificationService::pushHistory(const NotificationItem& item) {
  history_[historyHead_] = item;
  historyHead_ = static_cast<uint8_t>((historyHead_ + 1) % HISTORY_CAPACITY);
  if (historyCount_ < HISTORY_CAPACITY) {
    ++historyCount_;
  }
}

void NotificationService::updateActivePopup(const NotificationItem& item) {
  if (!hasActivePopup_) {
    activePopup_ = item;
    hasActivePopup_ = true;
    return;
  }

  // URGENT (incoming call) stays active until dismissed; only another URGENT overrides it.
  // Higher or equal priority replaces lower priority popups.
  if (static_cast<uint8_t>(item.priority) >=
      static_cast<uint8_t>(activePopup_.priority)) {
    activePopup_ = item;
    hasActivePopup_ = true;
  }
}

void NotificationService::publishNotificationEvent(const NotificationItem& item) {
  if (!bus_) {
    return;
  }

  Event ev{};
  ev.type = EventType::NOTIFICATION_RECEIVED;
  ev.timestampMs = item.receivedAtMs;
  ev.data.u8[0] = static_cast<uint8_t>(item.category);
  ev.data.u8[1] = static_cast<uint8_t>(item.priority);
  ev.data.u8[2] = hasActivePopup_ ? 1 : 0;
  ev.data.u8[3] = historyCount_;
  bus_->publish(ev);
}

void NotificationService::sanitizeAsciiText(const char* src, char* dst,
                                            size_t dstLen,
                                            const char* fallback) {
  if (!dst || dstLen == 0) {
    return;
  }

  size_t outIdx = 0;
  bool prevSpace = true;  // Strip leading whitespace

  if (src) {
    for (size_t i = 0; src[i] != '\0' && outIdx + 1 < dstLen; ++i) {
      unsigned char ch = static_cast<unsigned char>(src[i]);
      if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
        if (!prevSpace) {
          dst[outIdx++] = ' ';
          prevSpace = true;
        }
      } else if (ch >= 0x20 && ch <= 0x7E) {
        dst[outIdx++] = static_cast<char>(ch);
        prevSpace = false;
      }
      // Non-ASCII UTF-8 bytes are skipped so 5x7 monochrome OLED font stays clean
    }
  }

  while (outIdx > 0 && dst[outIdx - 1] == ' ') {
    --outIdx;
  }
  dst[outIdx] = '\0';

  if (outIdx == 0 && fallback) {
    snprintf(dst, dstLen, "%s", fallback);
  }
}

bool NotificationService::trimCopy(const char* src, size_t srcLen, char* dst,
                                   size_t dstLen) {
  if (!src || !dst || dstLen == 0) {
    return false;
  }

  size_t start = 0;
  while (start < srcLen && isspace(static_cast<unsigned char>(src[start]))) {
    ++start;
  }

  size_t end = srcLen;
  while (end > start && isspace(static_cast<unsigned char>(src[end - 1]))) {
    --end;
  }

  size_t copyLen = end - start;
  if (copyLen == 0) {
    dst[0] = '\0';
    return false;
  }

  if (copyLen >= dstLen) {
    copyLen = dstLen - 1;
  }
  memcpy(dst, src + start, copyLen);
  dst[copyLen] = '\0';
  return true;
}

bool NotificationService::containsCaseInsensitive(const char* haystack,
                                                  const char* needle) {
  if (!haystack || !needle || needle[0] == '\0') {
    return false;
  }

  const size_t needleLen = strlen(needle);
  const size_t hayLen = strlen(haystack);
  if (needleLen > hayLen) {
    return false;
  }

  for (size_t i = 0; i <= hayLen - needleLen; ++i) {
    bool match = true;
    for (size_t j = 0; j < needleLen; ++j) {
      if (tolower(static_cast<unsigned char>(haystack[i + j])) !=
          tolower(static_cast<unsigned char>(needle[j]))) {
        match = false;
        break;
      }
    }
    if (match) {
      return true;
    }
  }
  return false;
}

bool NotificationService::startsWithCmdCaseInsensitive(const char* text,
                                                       const char* cmd,
                                                       const char** outArgs) {
  if (!text || !cmd) {
    return false;
  }

  const size_t cmdLen = strlen(cmd);
  for (size_t i = 0; i < cmdLen; ++i) {
    if (text[i] == '\0' ||
        tolower(static_cast<unsigned char>(text[i])) !=
            tolower(static_cast<unsigned char>(cmd[i]))) {
      return false;
    }
  }

  const char* p = text + cmdLen;
  // Allow Telegram "@BotName" command suffix (e.g., "/poke@MochiPetBot")
  if (*p == '@') {
    while (*p != '\0' && !isspace(static_cast<unsigned char>(*p))) {
      ++p;
    }
  }

  if (*p != '\0' && !isspace(static_cast<unsigned char>(*p))) {
    return false;
  }

  while (*p != '\0' && isspace(static_cast<unsigned char>(*p))) {
    ++p;
  }

  if (outArgs) {
    *outArgs = p;
  }
  return true;
}
