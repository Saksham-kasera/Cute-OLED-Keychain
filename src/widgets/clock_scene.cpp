#include "clock_scene.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kTwoPi = 6.28318530f;

void playFx(SystemContext& ctx, SoundEffect fx) {
  if (ctx.audio) {
    ctx.audio->play(fx);
  }
}
}  // namespace

// NOTE: Static standard-time offsets (DST rules are not auto-applied without a tzdb).
const ClockScene::WorldCity ClockScene::kWorldCities[ClockScene::kWorldCityCount] = {
  {"UTC", "UTC",      0,           "+0:00"},
  {"NYC", "New York", -5 * 3600,   "-5:00"},
  {"LON", "London",   0,           "+0:00"},
  {"IST", "India",    5 * 3600 + 1800, "+5:30"},
  {"TYO", "Tokyo",    9 * 3600,    "+9:00"},
};

ClockScene::ClockScene()
  : face_(Face::DIGITAL_BIG),
    worldView_(false),
    worldIdx_(0),
    alarmEditMode_(false),
    alarmRinging_(false),
    alarmHour_(7),
    alarmMin_(0),
    alarmEnabled_(false),
    animMs_(0),
    fallbackSecAccumMs_(0),
    fallbackUptimeSec_(0) {}

void ClockScene::onEnter(SystemContext& ctx) {
  alarmEditMode_ = false;
  alarmRinging_ = false;
  if (ctx.time) {
    ctx.time->getAlarm(alarmHour_, alarmMin_, alarmEnabled_);
    if (alarmHour_ > 23) alarmHour_ = 7;
    if (alarmMin_ > 59) alarmMin_ = 0;
  }
}

void ClockScene::onExit(SystemContext& ctx) {
  if (alarmEditMode_) {
    commitAlarm(ctx);
    alarmEditMode_ = false;
  }
  alarmRinging_ = false;
}

void ClockScene::commitAlarm(SystemContext& ctx) {
  if (ctx.time) {
    ctx.time->setAlarm(alarmHour_, alarmMin_, alarmEnabled_);
  }
}

void ClockScene::onEvent(SystemContext& ctx, const Event& ev) {
  if (ev.type == EventType::ALARM_TRIGGERED) {
    alarmRinging_ = true;
    playFx(ctx, SoundEffect::ALERT_CALL);
    return;
  }

  if (ev.type != EventType::INPUT_GESTURE) {
    return;
  }

  const InputGesture g = ev.data.input.gesture;

  // Any gesture dismisses an active ringing alarm banner
  if (alarmRinging_) {
    alarmRinging_ = false;
    playFx(ctx, SoundEffect::UI_CONFIRM);
    if (ctx.scenes) {
      ctx.scenes->showToast("Alarm dismissed", 1400);
    }
    return;
  }

  // Global navigation gestures
  if (g == InputGesture::LONG_PRESS_L) {
    playFx(ctx, SoundEffect::UI_BACK);
    if (ctx.scenes) {
      ctx.scenes->switchTo(SceneId::APP_LAUNCHER);
    }
    return;
  }
  if (g == InputGesture::SWIPE_R_TO_L) {
    playFx(ctx, SoundEffect::UI_BACK);
    if (ctx.scenes) {
      ctx.scenes->switchTo(SceneId::PET_HOME);
    }
    return;
  }

  // DOUBLE_TAP_R toggles Alarm Editor from any clock view
  if (g == InputGesture::DOUBLE_TAP_R) {
    alarmEditMode_ = !alarmEditMode_;
    if (alarmEditMode_) {
      worldView_ = false;
      if (ctx.time) {
        ctx.time->getAlarm(alarmHour_, alarmMin_, alarmEnabled_);
        if (alarmHour_ > 23) alarmHour_ = 7;
        if (alarmMin_ > 59) alarmMin_ = 0;
      }
      playFx(ctx, SoundEffect::UI_CONFIRM);
    } else {
      commitAlarm(ctx);
      playFx(ctx, SoundEffect::UI_CONFIRM);
      if (ctx.scenes) {
        ctx.scenes->showToast(alarmEnabled_ ? "Alarm ON" : "Alarm OFF", 1400);
      }
    }
    return;
  }

  // Alarm Editor controls: L adjusts H, R adjusts M, CHORD toggles ON/OFF
  if (alarmEditMode_) {
    switch (g) {
      case InputGesture::TAP_L:
        alarmHour_ = static_cast<uint8_t>((alarmHour_ + 1) % 24);
        commitAlarm(ctx);
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      case InputGesture::TAP_R:
        alarmMin_ = static_cast<uint8_t>((alarmMin_ + 1) % 60);
        commitAlarm(ctx);
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      case InputGesture::DOUBLE_TAP_L:
        alarmMin_ = static_cast<uint8_t>((alarmMin_ + 5) % 60);
        commitAlarm(ctx);
        playFx(ctx, SoundEffect::UI_CLICK);
        break;
      case InputGesture::CHORD_BOTH:
        alarmEnabled_ = !alarmEnabled_;
        commitAlarm(ctx);
        playFx(ctx, SoundEffect::UI_CONFIRM);
        break;
      default:
        break;
    }
    return;
  }

  // World Clocks sub-view controls
  if (worldView_) {
    if (g == InputGesture::TAP_L) {
      worldView_ = false;
      playFx(ctx, SoundEffect::UI_BACK);
    } else if (g == InputGesture::TAP_R) {
      worldIdx_ = static_cast<uint8_t>((worldIdx_ + 1) % kWorldCityCount);
      playFx(ctx, SoundEffect::UI_CLICK);
    }
    return;
  }

  // Normal clock faces
  switch (g) {
    case InputGesture::TAP_R: {
      uint8_t next = static_cast<uint8_t>(face_) + 1;
      if (next >= static_cast<uint8_t>(Face::COUNT)) {
        next = 0;
      }
      face_ = static_cast<Face>(next);
      playFx(ctx, SoundEffect::UI_CLICK);
      break;
    }
    case InputGesture::TAP_L:
      worldView_ = true;
      playFx(ctx, SoundEffect::UI_CLICK);
      break;
    case InputGesture::DOUBLE_TAP_L:
      if (ctx.net) {
        bool started = ctx.net->requestBurstSync(false, false, true);
        playFx(ctx, started ? SoundEffect::UI_CONFIRM : SoundEffect::UI_BACK);
        if (ctx.scenes) {
          ctx.scenes->showToast(started ? "Syncing NTP..." : "Radio busy", 1500);
        }
      }
      break;
    default:
      break;
  }
}

void ClockScene::update(SystemContext& ctx, uint32_t dtMs) {
  animMs_ += dtMs;
  fallbackSecAccumMs_ += dtMs;
  while (fallbackSecAccumMs_ >= 1000) {
    fallbackSecAccumMs_ -= 1000;
    fallbackUptimeSec_++;
  }
  if (alarmRinging_ && (animMs_ % 1200) < dtMs) {
    playFx(ctx, SoundEffect::ALERT_CALL);
  }
}

void ClockScene::epochToDateTime(int64_t localEpochSec, DateTime& out) {
  int64_t days = (localEpochSec >= 0) ? (localEpochSec / 86400) : ((localEpochSec - 86399) / 86400);
  int64_t rem = localEpochSec - days * 86400;
  out.hour = static_cast<uint8_t>(rem / 3600);
  out.minute = static_cast<uint8_t>((rem % 3600) / 60);
  out.second = static_cast<uint8_t>(rem % 60);

  int64_t dow = (days + 4) % 7;
  if (dow < 0) dow += 7;
  out.dayOfWeek = static_cast<uint8_t>(dow);

  // Civil date from days since 1970-01-01 (Howard Hinnant algorithm)
  int64_t z = days + 719468;
  int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  uint32_t doe = static_cast<uint32_t>(z - era * 146097);
  uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = static_cast<int64_t>(yoe) + era * 400;
  uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  uint32_t mp = (5 * doy + 2) / 153;
  uint32_t d = doy - (153 * mp + 2) / 5 + 1;
  uint32_t m = (mp < 10) ? (mp + 3) : (mp - 9);
  if (m <= 2) y += 1;

  out.year = static_cast<int16_t>(y);
  out.month = static_cast<uint8_t>(m);
  out.day = static_cast<uint8_t>(d);
}

const char* ClockScene::dayName(uint8_t dow) {
  static const char* kDays[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  return kDays[dow % 7];
}

const char* ClockScene::monthName(uint8_t month) {
  static const char* kMonths[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
  };
  if (month < 1 || month > 12) return "JAN";
  return kMonths[month - 1];
}

void ClockScene::drawHeader(SystemContext& ctx, IRenderer& r, const TimeSnapshot& ts, int16_t hdrH) const {
  const int16_t w = r.width();
  const char* leftLabel = "CLOCK";
  if (alarmEditMode_) {
    leftLabel = "ALARM";
  } else if (worldView_) {
    leftLabel = "WORLD";
  } else if (face_ == Face::DIGITAL_BIG) {
    leftLabel = "DIGITAL";
  } else if (face_ == Face::ANALOG_FACE) {
    leftLabel = "ANALOG";
  } else {
    leftLabel = "PET CLK";
  }
  r.drawText(2, 1, leftLabel, 1, Color::ON);

  if (!ts.timeValid) {
    const char* badge = "NEED SYNC";
    const int16_t bw = static_cast<int16_t>(strlen(badge) * 6 + 4);
    const int16_t bx = w - bw - 1;
    r.fillRect(bx, 0, bw, hdrH, Color::ON);
    r.drawText(bx + 2, 1, badge, 1, Color::OFF);
  } else if (alarmEnabled_) {
    char abuf[12];
    snprintf(abuf, sizeof(abuf), "AL %02u:%02u", alarmHour_, alarmMin_);
    const int16_t aw = static_cast<int16_t>(strlen(abuf) * 6);
    r.drawText(w - aw - 2, 1, abuf, 1, Color::ON);
  } else if (ctx.power) {
    char bbuf[8];
    snprintf(bbuf, sizeof(bbuf), "%u%%", ctx.power->battery().percent);
    const int16_t bw = static_cast<int16_t>(strlen(bbuf) * 6);
    r.drawText(w - bw - 2, 1, bbuf, 1, Color::ON);
  }

  r.drawLine(0, hdrH, w - 1, hdrH, Color::ON);
}

void ClockScene::drawDigitalFace(IRenderer& r, const DateTime& dt, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  const bool colonOn = ((animMs_ / 500) % 2) == 0;

  char hmBuf[8];
  snprintf(hmBuf, sizeof(hmBuf), "%02u%c%02u", dt.hour, colonOn ? ':' : ' ', dt.minute);
  char secBuf[6];
  snprintf(secBuf, sizeof(secBuf), ":%02u", dt.second);

  const int16_t hmW = static_cast<int16_t>(strlen(hmBuf) * 12);
  const int16_t secW = static_cast<int16_t>(strlen(secBuf) * 6);
  const int16_t totalW = hmW + 2 + secW;
  const int16_t startX = (w - totalW) / 2;
  const int16_t timeY = topY + (bodyH - 28) / 2;

  r.drawText(startX, timeY, hmBuf, 2, Color::ON);
  r.drawText(startX + hmW + 2, timeY + 8, secBuf, 1, Color::ON);

  char dateBuf[24];
  snprintf(dateBuf, sizeof(dateBuf), "%s %02u %s %04d",
           dayName(dt.dayOfWeek), dt.day, monthName(dt.month), static_cast<int>(dt.year));
  r.drawTextCentered(timeY + 20, dateBuf, 1, Color::ON);
}

void ClockScene::drawAnalogFace(IRenderer& r, const DateTime& dt, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  int16_t maxDim = (bodyH < (w / 2)) ? bodyH : (w / 2);
  int16_t rad = (maxDim / 2) - 2;
  if (rad < 10) rad = 10;

  const int16_t cx = rad + 6;
  const int16_t cy = topY + bodyH / 2;

  r.drawCircle(cx, cy, rad, Color::ON);

  // 12 hour ticks
  for (int i = 0; i < 12; ++i) {
    const float ang = (static_cast<float>(i) / 12.0f) * kTwoPi - (kPi * 0.5f);
    const float ca = cosf(ang);
    const float sa = sinf(ang);
    const int16_t inner = (i % 3 == 0) ? (rad - 4) : (rad - 2);
    r.drawLine(cx + static_cast<int16_t>(ca * inner),
               cy + static_cast<int16_t>(sa * inner),
               cx + static_cast<int16_t>(ca * (rad - 1)),
               cy + static_cast<int16_t>(sa * (rad - 1)),
               Color::ON);
  }

  // Hour hand
  const float hVal = static_cast<float>(dt.hour % 12) + static_cast<float>(dt.minute) / 60.0f;
  const float hAng = (hVal / 12.0f) * kTwoPi - (kPi * 0.5f);
  const int16_t hLen = static_cast<int16_t>(rad * 0.52f);
  r.drawLine(cx, cy,
             cx + static_cast<int16_t>(cosf(hAng) * hLen),
             cy + static_cast<int16_t>(sinf(hAng) * hLen),
             Color::ON);

  // Minute hand
  const float mVal = static_cast<float>(dt.minute) + static_cast<float>(dt.second) / 60.0f;
  const float mAng = (mVal / 60.0f) * kTwoPi - (kPi * 0.5f);
  const int16_t mLen = static_cast<int16_t>(rad * 0.76f);
  r.drawLine(cx, cy,
             cx + static_cast<int16_t>(cosf(mAng) * mLen),
             cy + static_cast<int16_t>(sinf(mAng) * mLen),
             Color::ON);

  // Second hand
  const float sAng = (static_cast<float>(dt.second) / 60.0f) * kTwoPi - (kPi * 0.5f);
  const int16_t sLen = static_cast<int16_t>(rad * 0.86f);
  r.drawLine(cx, cy,
             cx + static_cast<int16_t>(cosf(sAng) * sLen),
             cy + static_cast<int16_t>(sinf(sAng) * sLen),
             Color::ON);

  r.fillCircle(cx, cy, 1, Color::ON);

  // Side digital + date readout
  const int16_t rx = cx + rad + 8;
  if (rx + 42 <= w) {
    char tBuf[12];
    snprintf(tBuf, sizeof(tBuf), "%02u:%02u:%02u", dt.hour, dt.minute, dt.second);
    r.drawText(rx, topY + 6, tBuf, 1, Color::ON);

    char dBuf[16];
    snprintf(dBuf, sizeof(dBuf), "%s %02u", dayName(dt.dayOfWeek), dt.day);
    r.drawText(rx, topY + 18, dBuf, 1, Color::ON);

    char yBuf[16];
    snprintf(yBuf, sizeof(yBuf), "%s %04d", monthName(dt.month), static_cast<int>(dt.year));
    r.drawText(rx, topY + 29, yBuf, 1, Color::ON);
  }
}

void ClockScene::drawMiniPet(IRenderer& r, int16_t cx, int16_t cy, int16_t rad,
                             PetSpecies species, PetHat hat, bool blinking, bool sleepy) const {
  // Base head silhouette by species
  switch (species) {
    case PetSpecies::CAT:
      r.drawTriangle(cx - rad + 2, cy - rad + 4, cx - rad + 1, cy - rad - 5, cx - 2, cy - rad + 2, Color::ON);
      r.drawTriangle(cx + rad - 2, cy - rad + 4, cx + rad - 1, cy - rad - 5, cx + 2, cy - rad + 2, Color::ON);
      r.drawRoundRect(cx - rad, cy - rad + 2, rad * 2, rad * 2 - 2, 5, Color::ON);
      break;
    case PetSpecies::FOX:
      r.drawTriangle(cx - rad + 1, cy - rad + 5, cx - rad - 1, cy - rad - 6, cx - 1, cy - rad + 2, Color::ON);
      r.drawTriangle(cx + rad - 1, cy - rad + 5, cx + rad + 1, cy - rad - 6, cx + 1, cy - rad + 2, Color::ON);
      r.drawRoundRect(cx - rad, cy - rad + 2, rad * 2, rad * 2 - 2, 6, Color::ON);
      break;
    case PetSpecies::BUNNY:
      r.drawRoundRect(cx - rad / 2 - 3, cy - rad - 7, 5, 10, 2, Color::ON);
      r.drawRoundRect(cx + rad / 2 - 2, cy - rad - 7, 5, 10, 2, Color::ON);
      r.drawCircle(cx, cy + 1, rad - 1, Color::ON);
      break;
    case PetSpecies::GHOST:
      r.drawRoundRect(cx - rad, cy - rad + 1, rad * 2, rad * 2 - 1, rad - 2, Color::ON);
      // Wavy bottom notches
      r.drawLine(cx - rad + 3, cy + rad, cx - rad + 6, cy + rad - 3, Color::ON);
      r.drawLine(cx + rad - 3, cy + rad, cx + rad - 6, cy + rad - 3, Color::ON);
      break;
    case PetSpecies::MOCHI_BOT:
    default:
      r.drawRoundRect(cx - rad, cy - rad + 2, rad * 2, rad * 2 - 2, 4, Color::ON);
      // Tiny antenna
      r.drawLine(cx, cy - rad + 2, cx, cy - rad - 3, Color::ON);
      r.fillCircle(cx, cy - rad - 4, 1, Color::ON);
      break;
  }

  // Optional hat
  if (hat == PetHat::CROWN) {
    const int16_t hy = cy - rad - 2;
    r.drawLine(cx - 5, hy + 2, cx - 5, hy - 2, Color::ON);
    r.drawLine(cx - 5, hy - 2, cx - 2, hy, Color::ON);
    r.drawLine(cx - 2, hy, cx, hy - 3, Color::ON);
    r.drawLine(cx, hy - 3, cx + 2, hy, Color::ON);
    r.drawLine(cx + 2, hy, cx + 5, hy - 2, Color::ON);
    r.drawLine(cx + 5, hy - 2, cx + 5, hy + 2, Color::ON);
  } else if (hat == PetHat::HALO) {
    r.drawRoundRect(cx - 6, cy - rad - 5, 12, 3, 1, Color::ON);
  } else if (hat == PetHat::BEANIE) {
    r.drawRoundRect(cx - rad + 3, cy - rad - 2, (rad - 3) * 2, 4, 2, Color::ON);
    r.fillCircle(cx, cy - rad - 3, 1, Color::ON);
  }

  // Eyes
  const int16_t ex = rad / 3 + 1;
  const int16_t ey = cy - 1;
  if (sleepy || blinking) {
    r.drawLine(cx - ex - 2, ey, cx - ex + 2, ey, Color::ON);
    r.drawLine(cx + ex - 2, ey, cx + ex + 2, ey, Color::ON);
  } else {
    r.fillCircle(cx - ex, ey, 2, Color::ON);
    r.fillCircle(cx + ex, ey, 2, Color::ON);
    r.drawPixel(cx - ex - 1, ey - 1, Color::OFF);
    r.drawPixel(cx + ex - 1, ey - 1, Color::OFF);
  }

  // Mouth
  if (sleepy) {
    r.drawCircle(cx, cy + 5, 2, Color::ON);
  } else {
    r.drawLine(cx - 3, cy + 4, cx - 1, cy + 6, Color::ON);
    r.drawLine(cx - 1, cy + 6, cx + 1, cy + 6, Color::ON);
    r.drawLine(cx + 1, cy + 6, cx + 3, cy + 4, Color::ON);
  }
}

void ClockScene::drawPetFace(SystemContext& ctx, IRenderer& r, const DateTime& dt,
                             int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  PetSpecies species = PetSpecies::MOCHI_BOT;
  PetHat hat = PetHat::NONE;
  const char* petName = "Mochi";
  if (ctx.pet) {
    species = ctx.pet->state().species;
    hat = ctx.pet->state().hat;
    if (ctx.pet->state().name[0] != '\0') {
      petName = ctx.pet->state().name;
    }
  }
  const bool isNight = (ctx.time != nullptr) && ctx.time->isNightTime();
  const bool blinking = ((animMs_ % 3200) > 3040);
  const int16_t bob = ((animMs_ / 600) % 2 == 0) ? 0 : 1;

  int16_t petRad = (bodyH / 2) - 7;
  if (petRad > 14) petRad = 14;
  if (petRad < 9) petRad = 9;
  const int16_t petCx = petRad + 8;
  const int16_t petCy = topY + bodyH / 2 + 2 + bob;

  drawMiniPet(r, petCx, petCy, petRad, species, hat, blinking, isNight);
  if (isNight) {
    const int16_t zOff = static_cast<int16_t>((animMs_ / 400) % 3);
    r.drawText(petCx + petRad - 1, petCy - petRad - zOff, "z", 1, Color::ON);
  }

  // Right side: Digital clock + date + pet name
  const int16_t rightX = petCx + petRad + 8;
  char hmBuf[8];
  snprintf(hmBuf, sizeof(hmBuf), "%02u:%02u", dt.hour, dt.minute);
  if (rightX + 60 <= w) {
    r.drawText(rightX, topY + 4, hmBuf, 2, Color::ON);
  } else {
    r.drawText(rightX, topY + 6, hmBuf, 1, Color::ON);
  }

  char subBuf[20];
  snprintf(subBuf, sizeof(subBuf), "%s %02u %s", dayName(dt.dayOfWeek), dt.day, monthName(dt.month));
  r.drawText(rightX, topY + 23, subBuf, 1, Color::ON);

  char tagBuf[20];
  snprintf(tagBuf, sizeof(tagBuf), "%s :%02u", petName, dt.second);
  r.drawText(rightX, topY + 33, tagBuf, 1, Color::ON);
}

void ClockScene::drawWorldClocks(IRenderer& r, const TimeSnapshot& ts, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  const int16_t rowH = 9;
  int16_t maxRows = bodyH / rowH;
  if (maxRows < 1) maxRows = 1;
  if (maxRows > kWorldCityCount) maxRows = kWorldCityCount;

  uint8_t startIdx = 0;
  if (worldIdx_ >= maxRows) {
    startIdx = static_cast<uint8_t>(worldIdx_ - maxRows + 1);
  }

  const int64_t utcBase = ts.timeValid ? ts.epochSec : fallbackUptimeSec_;

  for (int16_t i = 0; i < maxRows; ++i) {
    const uint8_t idx = static_cast<uint8_t>(startIdx + i);
    if (idx >= kWorldCityCount) break;

    DateTime cdt;
    epochToDateTime(utcBase + kWorldCities[idx].utcOffsetSec, cdt);

    const int16_t y = topY + i * rowH;
    const bool sel = (idx == worldIdx_);
    if (sel) {
      r.fillRect(0, y, w, rowH, Color::ON);
    }

    char line[32];
    snprintf(line, sizeof(line), "%s %02u:%02u %s",
             kWorldCities[idx].code, cdt.hour, cdt.minute, kWorldCities[idx].offsetStr);
    r.drawText(3, y + 1, line, 1, sel ? Color::OFF : Color::ON);
  }
}

void ClockScene::drawAlarmEditor(IRenderer& r, int16_t topY, int16_t bodyH) const {
  const int16_t w = r.width();
  char timeBuf[8];
  snprintf(timeBuf, sizeof(timeBuf), "%02u:%02u", alarmHour_, alarmMin_);

  const int16_t yTime = topY + (bodyH - 28) / 2;
  r.drawTextCentered(yTime, timeBuf, 2, Color::ON);

  // Status pill
  const char* st = alarmEnabled_ ? "[ ALARM ON ]" : "[ ALARM OFF ]";
  const int16_t stW = static_cast<int16_t>(strlen(st) * 6 + 4);
  const int16_t stX = (w - stW) / 2;
  if (alarmEnabled_) {
    r.fillRect(stX, yTime + 19, stW, 10, Color::ON);
    r.drawText(stX + 2, yTime + 20, st, 1, Color::OFF);
  } else {
    r.drawRect(stX, yTime + 19, stW, 10, Color::ON);
    r.drawText(stX + 2, yTime + 20, st, 1, Color::ON);
  }
}

void ClockScene::drawAlarmRinging(IRenderer& r) const {
  const int16_t w = r.width();
  const int16_t h = r.height();
  const bool flash = ((animMs_ / 300) % 2) == 0;
  r.clear(flash ? Color::ON : Color::OFF);
  const Color fg = flash ? Color::OFF : Color::ON;
  r.drawRect(2, 2, w - 4, h - 4, fg);
  r.drawTextCentered(h / 2 - 14, "ALARM!", 2, fg);
  char tBuf[12];
  snprintf(tBuf, sizeof(tBuf), "%02u:%02u", alarmHour_, alarmMin_);
  r.drawTextCentered(h / 2 + 4, tBuf, 1, fg);
  r.drawTextCentered(h - 12, "Tap to dismiss", 1, fg);
}

void ClockScene::draw(SystemContext& ctx, IRenderer& r) {
  if (alarmRinging_) {
    drawAlarmRinging(r);
    return;
  }

  r.clear(Color::OFF);
  const int16_t h = r.height();

  TimeSnapshot ts{};
  ts.epochSec = fallbackUptimeSec_;
  ts.tzOffsetSec = 0;
  ts.driftPpm = 0;
  ts.timeValid = false;

  if (ctx.time) {
    ts = ctx.time->now();
  }

  DateTime dt{};
  const int64_t localSec = ts.timeValid ? (ts.epochSec + ts.tzOffsetSec) : fallbackUptimeSec_;
  epochToDateTime(localSec, dt);

  const int16_t hdrH = 9;
  const int16_t footerH = 8;
  const int16_t topY = hdrH + 1;
  const int16_t bodyH = h - topY - footerH;

  drawHeader(ctx, r, ts, hdrH);

  if (alarmEditMode_) {
    drawAlarmEditor(r, topY, bodyH);
    r.drawTextCentered(h - footerH, "L:Hr R:Mn L+R:On", 1, Color::ON);
  } else if (worldView_) {
    drawWorldClocks(r, ts, topY, bodyH);
    r.drawTextCentered(h - footerH, "L:Back R:City 2R:Al", 1, Color::ON);
  } else {
    switch (face_) {
      case Face::DIGITAL_BIG:
        drawDigitalFace(r, dt, topY, bodyH);
        break;
      case Face::ANALOG_FACE:
        drawAnalogFace(r, dt, topY, bodyH);
        break;
      case Face::PET_CLOCK:
        drawPetFace(ctx, r, dt, topY, bodyH);
        break;
      default:
        drawDigitalFace(r, dt, topY, bodyH);
        break;
    }
    r.drawTextCentered(h - footerH, "L:Wld R:Face 2R:Alm", 1, Color::ON);
  }
}
