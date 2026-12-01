# 🚀 MochiPet Viral Launch Kit

> **Honest Maker Rule:** Before publishing numbers like BOM cost (`~$10–$15` estimated in parts, `[UNVERIFIED — verify local AliExpress/Amazon prices]`) or battery runtime (`[UNVERIFIED — plug in Wave 3 measured numbers]`), replace bracketed placeholders with your actual measured build data. Authenticity is what makes hardware posts explode on Reddit, X, and YouTube.

---

## 🎬 30–45s Viral Demo Video Shot List (Vertical 9:16 + Horizontal 16:9)

**Goal:** Hook viewers in the first **3 seconds** with a tactile physical interaction—never start with a title card or a talking head!

| Timecode | Shot & Framing | Physical Action | On-Screen Hook / Caption | Audio / Edit Beat |
|---|---|---|---|---|
| **0:00 – 0:03** *(KILLER HOOK)* | Extreme macro close-up of MochiPet hanging on keys, warm desk lamp lighting | Pick it up (`PICKUP` → `EXCITED`) → quick **drop-catch** (`FREE_FALL` → instant `PANIC` face + sweat drops!), then **flip it upside down** (`FLIP_UPSIDE_DOWN`) → OLED auto-flips 180° with a `CURIOUS` look (`HAPPY` bounce when turned upright!). | **`I built a $12 living keychain that panics when you drop it and auto-flips upside down.`** | Snappy pop/whoosh SFX right on the drop & flip! |
| **0:03 – 0:08** | Macro top-down, fingers tapping the two invisible side capacitive pads | Tap Left pad (`TAP_L`) → pet bounces with floating `HEART`s! Tap Right pad (`TAP_R`) → snack crumbs! Shake it hard (`SHAKE_HARD`) → pet gets `DIZZY` spirals! | **`Zero buttons. 2 hidden touch pads + 6-axis motion sensor.`** | Upbeat lo-fi chiptune beat drops in |
| **0:08 – 0:14** | Split-focus: MochiPet in foreground, Android phone blurred in background | Phone rings / VIP WhatsApp from *"Mom"* arrives → MochiPet pops an instant **Priority 1 Call / VIP WhatsApp** banner (while muted group chats stay silent!). | **`Only VIP WhatsApp & calls break through. Zero spam.`** | Crisp chime on VIP popup |
| **0:14 – 0:20** | Hand holding keychain next to laptop/headphones playing Spotify | Tap L+R (`CHORD_BOTH`) → Spotify pauses! Tap R → next track + song title scrolls on the 1.3" OLED! | **`Also a pocket Bluetooth media remote.`** | Music actually pauses & resumes on beat! |
| **0:20 – 0:27** | Fast 1-second montage cuts (3–4 games) | Tilt the keychain to steer a physics game → tap pads to jump in an arcade runner → shake to play a motion micro-game! | **`16 built-in games (touch + tilt + shake).`** | Fast retro arcade jump/coin SFX cuts |
| **0:27 – 0:33** | Phone browser showing the Web Dashboard Pixel Studio next to MochiPet | Draw a quick pixel heart/logo on phone → hit Upload → it instantly appears crisp on the `128x64` OLED! | **`Draw your own sprites over Wi-Fi in seconds.`** | Satisfying upload beep |
| **0:33 – 0:38** | Two MochiPet keychains side-by-side on desk *(skip if single unit; swap to exploded hardware pan)* | Beam a heart emote from Keychain A → Keychain B over **ESP-NOW** with no router! | **`Talks keychain-to-keychain (ESP-NOW 2-player!).`** | Dual-beep ping |
| **0:38 – 0:43** | Clean exploded flat-lay of ESP32-C3 Super Mini, 1.3" SH1106 OLED, MPU6050, 2x TTP223, LiPo + 3D-printed shell | Quick slow pan over the tiny stack; clip it back onto keys | **`100% Open Source. Full wiring + code + STL in bio/link!`** | Loop cleanly back to the 0:00 pickup frame! |

### Filming Pro Tips for OLED Screens
- **Zero OLED Flicker:** SH1106 OLEDs multiplex at high frequency; lock your phone camera shutter speed to **`1/60s` or `1/50s`** (or use Open Camera / Blackmagic Camera manual exposure) so dark scanlines disappear completely.
- **Contrast Pop:** Film in **dim/warm ambient light** (not harsh overhead white LEDs) so the crisp 1-bpp monochrome pixels glow like a tiny sci-fi gadget.

---

## 📣 Ready-to-Post Social Launch Copy

### 1. X / Twitter — Main Launch Post
```text
I crammed a living Tamagotchi, 16 motion-controlled mini-games, a Bluetooth Spotify remote, and a VIP-only WhatsApp notifier into a keychain powered by an ESP32-C3 Super Mini.

- Drop-catch it → it panics; shake it hard → it gets dizzy
- Flip it upside down → screen auto-flips 180° & it looks curious
- Rock it gently → it gets sleepy
- Only calls & VIP WhatsApp chats notify (no group spam)
- Built-in Wi-Fi Pixel Studio to draw your own 128x64 animations
- Keychain-to-keychain 2P games via ESP-NOW

100% open-source C++ (PlatformIO), wiring guide, Android setup & 3D shell:
[GITHUB_LINK]

[ATTACH 40s DEMO VIDEO]
```

### 2. X / Twitter — Technical Follow-Up Thread (Replies 2–5)
- **Reply 2 (Hardware Stack):** *"What's actually inside? ESP32-C3 Super Mini + 1.3" SH1106 I2C OLED (128x64) + GY-521 MPU6050 + 2x TTP223 touch pads + 800 mAh 1S LiPo + TP4056 (with R_PROG swapped to 2.4–3.0 kΩ for safe 400–500 mA charging!) + 220k/220k battery divider. Zero mechanical buttons—10 touch gestures + 14 IMU gestures."*
- **Reply 3 (Android VIP Notifications):** *"Smartwatches buzz for everything. I wanted the opposite: Priority 1 Calls, Priority 2 VIP WhatsApp chats ONLY, Priority 3 Email, Priority 4 selected Apps. Pairs once over BLE (HID media keys + custom GATT UUID via MacroDroid), plus Wi-Fi ntfy.sh & 2-way Telegram (/poke, /hug, /feed)!"*
- **Reply 4 (Engineering Nerdy Bits):** *"ESP32-C3 has one 2.4 GHz radio, so Wi-Fi + BLE + ESP-NOW can't collide. Built a strict Radio Mutex, 4-tier battery power manager (30 FPS → 15 FPS → 4s critical clock peek → 3.30V hibernate), clone-tolerant MPU6050 driver, and a zero-dependency Arduino bring-up probe so builders don't debug blind."*
- **Reply 5 (CTA):** *"Full build guide, BOM, MacroDroid recipes, and STLs are live here: [GITHUB_LINK]. What mini-game or pet species should we add next? 👇"*

---

### 3. Reddit — `r/esp32` / `r/electronics` / `r/arduino`
- **Title:** `I built an open-source ESP32-C3 Pocket Pet Keychain — 16 tilt/touch games, 20 reactive IMU expressions, BLE media remote, VIP-only WhatsApp alerts & built-in Web Pixel Studio`
- **Post Body:**
```markdown
Hey everyone! Over the past few weeks I designed and coded **MochiPet**, an open-source pocket pet + utility keychain built around an **ESP32-C3 Super Mini**.

**Why I built it:**
I wanted a tiny desk/keychain companion that actually feels alive when you pick it up—and solves my biggest smartwatch annoyance (notification spam) by only surfacing **Incoming Calls** and **specific VIP WhatsApp contacts**.

**Hardware (Contract v1.0.0):**
- **MCU:** ESP32-C3 Super Mini (4 MB flash, Wi-Fi TX capped at 8.5 dBm for Super Mini RF stability)
- **Display:** 1.3" SH1106 128x64 monochrome I2C OLED (`SDA=GPIO6`, `SCL=GPIO7`, `0x3C`, `col_offset=2`)
- **IMU:** MPU6050 / GY-521 (`0x68`, clone-tolerant `WHO_AM_I`, `INT=GPIO4` RTC wake)
- **Inputs:** 2x TTP223 capacitive pads (`GPIO1`, `GPIO3` RTC wake) supporting 10 gestures (tap, double-tap, chord, swipe L↔R, pocket lock)
- **Power:** Confirmed **800 mAh 1S LiPo** + 6-pad protected TP4056 (`DW01A`) with `R_PROG` swapped to **`2.4 kΩ` (500 mA)** or **`3.0 kΩ` (400 mA, 0.5C)** *(use `4.7–10 kΩ` only if swapping to a smaller 200–300 mAh cell)* + slide switch (`SW1`, OFF during USB flashing) + `220k/220k` + `100nF` divider on `GPIO0` (`<= 2.10V @ 4.2V`) + GY-521 power LED removed

**Software Highlights (PlatformIO / C++17 / NimBLE / LittleFS):**
- **Living Pet:** 20 expressions, 5 species, 6 hats, reacts to 14 IMU gestures (free-fall = panic, hard shake/spin = dizzy, flip upside down = 180° screen auto-flip + curious, gentle rock = sleepy)
- **16 Mini-Games:** Mix of 2-touch, tilt physics, shake action, and ESP-NOW 2-player games with NVS high scores
- **Android Notifications + BLE Media Remote:** Single BLE pairing gives native Play/Pause/Next/Prev/Vol (HID Consumer Control) + custom GATT bridge (`6E400001-...`) for MacroDroid + optional Wi-Fi `ntfy.sh` & 2-way Telegram (`/poke`, `/hug`, `/say`, `/feed`)
- **On-Device Web Dashboard:** Hosted right from LittleFS — includes a `128x64` Pixel Studio (upload up to 8 custom sprites/animations) and live WhatsApp VIP allowlist editor
- **Hardware Bring-Up Probe:** Included a zero-dependency `bringup_probe.ino` so you can verify flash size, I2C, SH1106 border offset, MPU6050 clones, touch pads, and battery ADC before flashing full firmware

**Measured Stats:** `[Insert Wave 3 verified Flash %, RAM %, and active/sleep current draw]`

**Repo, wiring guide, Android MacroDroid setup & enclosure STLs:** [GITHUB_LINK]

Happy to answer any questions about the NimBLE HID+GATT combo, radio mutex, or SH1106/MPU6050 quirks!
```

---

### 4. YouTube Shorts / Instagram Reels / TikTok
- **Caption:**
  > I built a living ESP32-C3 keychain that panics when dropped, gets dizzy when shaken, auto-flips its screen upside down, and gets sleepy when rocked—plays 16 tilt & touch games, controls Spotify over Bluetooth, and only buzzes for VIP WhatsApp & calls. 🐾⚡
  >
  > Full open-source code, wiring diagram, Android setup & 3D-printable shell linked in bio!
  >
  > `#esp32 #electronics #diy #tamagotchi #maker #arduino #3dprinting #cyberdeck #oled #embedded`

---

## 🖼️ 4 High-CTR Thumbnail Concepts

1. **"The Mid-Air Panic" (Highest Emotional Hook):**
   - Tight macro shot of MochiPet caught mid-drop (`FREE_FALL`) between thumb and forefinger; glowing bright `PANIC` face + sweat drops fill 40% of the frame; dark moody desk blur behind it *(alt variant: shaken `DIZZY` spirals or upside-down auto-flipped `CURIOUS` face)*.
   - Bold 3-word yellow/white overlay: **`DON'T DROP IT!`**
2. **"Exploded Mini-Tech Stack" (Best for Maker/Engineering YouTube):**
   - Crisp overhead flat-lay: completed glowing MochiPet on the right, tiny raw parts (ESP32-C3 Super Mini, 1.3" OLED, MPU6050, coin for scale) neatly aligned on the left with clean white pointer arrows.
   - Bold overlay: **`$12 SMART KEYCHAIN`** *(verify exact BOM price first!)*
3. **"Split-Screen Game + Pet" (Best for Retro/Gaming Audience):**
   - Left half: cute MochiPet wearing the Crown hat; Right half: live tilt-controlled mini-game action on the crisp OLED.
   - Bold overlay: **`16 GAMES. 0 BUTTONS.`**
4. **"VIP Notification Flex" (Best for Tech/EDC Audience):**
   - Keychain sitting next to a smartphone; phone screen is muted/face-down while the tiny keychain OLED clearly shows a crisp **`VIP: Mom — Call`** icon + tiny pet peeking from the corner.
   - Bold overlay: **`NO MORE SPAM.`**

---

## 💡 10 Community Hack & Customization Ideas

Encourage builders and contributors to fork, remix, and share their builds:

1. **🔊 v2 Piezo Buzzer Chiptune Upgrade (`GPIO10`):** Solder a tiny 5 mm passive piezo buzzer to `GPIO10`, flip `ENABLE_BUZZER` to `1` in `config.h`, and implement `IAudioSink` — all 14 `SoundEffect` triggers (`PET_HAPPY`, `GAME_JUMP`, `ALERT_CALL`, etc.) are already wired throughout the firmware!
2. **🎨 Custom Pixel Studio Packs:** Use the built-in Web Dashboard Pixel Studio to design seasonal sprite packs (retro anime eyes, cyber-skull, pixel cat GIFs, QR code contact card) and share `.bin` 1-bpp animation packs (`[frames][delayLo][delayHi][0][1024B...]`).
3. **🏠 Home Assistant MQTT Desk Monitor:** Enable the compiled-in `ENABLE_MQTT_HA` client (`mqtt_h` in NVS) to make your pet celebrate when your 3D print finishes, warn when the front door opens, or show live solar/power draw!
4. **🕹️ Custom Game Boy / Pager / Tamagotchi 3D Shells:** Remix the `enclosure/` CAD files into a translucent resin Game Boy Pocket, 90s translucent purple pager, or MagSafe phone-back clip (remember to keep TTP223 pads near thin non-metallic walls!).
5. **👥 Office / Classroom ESP-NOW Tournaments:** Flash 2+ keychains and run instant zero-Wi-Fi 2-player tournaments or secret desk-to-desk emote passing over `SOCIAL_ESPNOW`.
6. **📽️ Pocket BLE Presentation Clicker:** Map `TAP_R` / `TAP_L` in a custom BLE HID keyboard mode to Right/Left Arrow keys so your keychain doubles as a stealth slide deck clicker at meetups.
7. **🍅 Pomodoro + Habit Streak Desk Buddy:** Pair the `UTILITY_WIDGETS` timer with `FOCUS` pet expression so your pet studies with you for 25 minutes and throws a celebration when your streak increments.
8. **🐾 Community Species & Hat PRs:** Add new `PetSpecies` (Axolotl, Shiba, Dragon, Robot Owl) and `PetHat` pixel art sprites in `src/pet/` — easy, fun first pull requests for artists!
9. **📱 Advanced MacroDroid Automations:** Beyond Calls/WhatsApp/Email, pipe Uber arrival ETAs, package delivery alerts, or GitHub CI build failures straight to `APP|CI|Build Passed!` over BLE GATT or `ntfy.sh`.
10. **🏷️ NFC Tap-to-Dashboard Sticker:** Stick a `$0.20` NTAG215 sticker inside the keychain backplate encoded with your MochiPet Web Dashboard URL (`http://192.168.4.1`) or Wi-Fi AP QR payload for 1-tap phone access!
