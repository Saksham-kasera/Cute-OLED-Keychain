#pragma once

#include <stddef.h>
#include <stdint.h>

#include "contracts/event_bus.h"
#include "contracts/net_api.h"
#include "contracts/pet_api.h"
#include "contracts/storage_api.h"

class NotificationService : public INotificationService {
public:
  static constexpr uint8_t HISTORY_CAPACITY = 12;
  static constexpr size_t VIP_CSV_MAX_LEN = 192;
  static constexpr uint8_t DEFAULT_CATEGORY_MASK =
      NOTIF_BIT_CALL | NOTIF_BIT_WA_VIP | NOTIF_BIT_EMAIL | NOTIF_BIT_APP;
  static constexpr const char* DEFAULT_VIP_CSV = "Mom,Dad,Boss,Bestie";

  NotificationService(IEventBus* bus, IStorageService* storage, IPetService* pet);

  void init();

  // INotificationService
  bool ingest(NotifCategory cat, const char* sender, const char* body,
              bool bypassVipFilter = false) override;
  bool isWhatsAppVip(const char* chatName) const override;
  void setWhatsAppVipListCsv(const char* csv) override;
  void getWhatsAppVipListCsv(char* outBuf, size_t len) const override;
  void setCategoryMask(uint8_t mask) override;
  uint8_t categoryMask() const override;
  bool hasActivePopup() const override;
  const NotificationItem* activePopup() const override;
  void dismissActivePopup() override;
  uint8_t historyCount() const override;
  const NotificationItem* historyAt(uint8_t idx) const override;

  // Non-contract utility helpers
  uint8_t unreadCount() const;
  void markAllRead();

private:
  void handleTelegramCommand(const char* rawBody, char* outDisplayBody, size_t outLen);
  void pushHistory(const NotificationItem& item);
  void updateActivePopup(const NotificationItem& item);
  void publishNotificationEvent(const NotificationItem& item);

  static void sanitizeAsciiText(const char* src, char* dst, size_t dstLen,
                                const char* fallback);
  static bool trimCopy(const char* src, size_t srcLen, char* dst, size_t dstLen);
  static bool containsCaseInsensitive(const char* haystack, const char* needle);
  static bool startsWithCmdCaseInsensitive(const char* text, const char* cmd,
                                           const char** outArgs);

  IEventBus* bus_;
  IStorageService* storage_;
  IPetService* pet_;

  NotificationItem history_[HISTORY_CAPACITY];
  uint8_t historyHead_;
  uint8_t historyCount_;

  bool hasActivePopup_;
  NotificationItem activePopup_;

  char vipCsv_[VIP_CSV_MAX_LEN];
  uint8_t categoryMask_;
};
