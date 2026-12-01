# 📱 Android Priority Notifications & BLE Setup Guide

MochiPet turns your keychain into a distraction-free **glanceable priority notifier** and **wireless media remote**. Instead of buzzing for every spam group chat, it enforces a strict **4-tier priority hierarchy** defined in [`include/contracts/net_api.h`](../include/contracts/net_api.h):

| Priority | Category | `NotifPriority` | Default State | Keychain Behavior |
|---|---|---|---|---|
| **1 (Highest)** | **Incoming Call (`CALL`)** | `URGENT (4)` | **ON** (`0x01`) | Full-screen persistent call banner + alert face until dismissed (`LONG_PRESS_R` or `CHORD_BOTH`) |
| **2** | **WhatsApp VIP (`WHATSAPP_VIP`)** | `HIGH (3)` | **ON** (`0x02`) | Instant popup **only for your VIP contacts/chats** (`wa_vip` allowlist). Other WhatsApp chats (`0x04`) are **OFF by default**! |
| **3** | **Email (`EMAIL`)** | `MEDIUM (2)` | **ON** (`0x08`) | Sender + subject preview banner (`sender[28]`, `body[96]`) |
| **4** | **General Apps (`APP`)** | `NORMAL (1)` | **ON** (`0x10`) | Short toast/banner + saved in `NOTIFICATIONS_INBOX` history |

---

## 🔀 Choose Your Connection Path

| Feature | **Path A: Instant Offline BLE (Recommended)** | **Path B: Wi-Fi Anywhere (`ntfy.sh` + Telegram)** |
|---|---|---|
| **Works without Wi-Fi / outdoors?** | ✅ Yes — direct phone-to-keychain Bluetooth | Requires Wi-Fi hotspot or home/office Wi-Fi |
| **Notification Latency** | ⚡ Instant (`< 1 s`) | Periodic Wi-Fi burst sync (power-saving poll) |
| **Native Media Remote (Play/Pause/Vol)** | ✅ Included automatically via BLE HID | ❌ Not available over Wi-Fi |
| **Remote Pet Interaction (`/poke`, `/hug`)** | ❌ Local BLE range (~10 m) | ✅ Worldwide via Telegram Bot! |
| **Battery Impact** | Low (BLE 5.0 low-energy connection) | Very Low (Wi-Fi sleeps between bursts) |

> **Pro Tip:** You can configure **both** Path A and Path B! Use **Path A (BLE)** daily in your pocket/on your desk, and let **Path B (`ntfy.sh` / Telegram)** catch remote messages whenever you trigger a Wi-Fi Burst Sync. *(Note: ESP32-C3 shares one 2.4 GHz radio, so BLE and Wi-Fi do not run at the exact same millisecond—firmware switches cleanly via the Radio Mutex.)*

---

## ⚡ Path A (Recommended): Instant Offline BLE GATT + HID Setup

### Step 1: Pair `MochiPet` Once in Android Bluetooth Settings

Pairing once sets up **both** the native **BLE HID Media Remote** and the **Custom GATT Notification Bridge**:

1. On your MochiPet keychain, open **App Launcher → Music Remote** (or **Settings → BLE Hub → Enable**).
2. The OLED displays `BLE: ADVERTISING` (`MochiPet`).
3. On your Android phone, open **Settings → Connected devices → Pair new device**.
4. Tap **`MochiPet`** and confirm **Pair** (accept *"Allow access to input device"* if prompted—this is for the Play/Pause/Next/Prev/Volume HID remote).
5. **Instant Test:** Open Spotify / YouTube Music on your phone and on MochiPet open **Music Remote**:
   - `CHORD_BOTH` (tap L+R together) → **Play / Pause**
   - `TAP_R` / `TAP_L` → **Next / Previous Track**
   - `DOUBLE_TAP_R` / `DOUBLE_TAP_L` → **Volume Up / Down**
   - *(Zero Android apps needed for media buttons!)*

---

### Step 2: Understand the MochiPet BLE GATT Protocol

MochiPet exposes a Nordic UART-style BLE GATT service alongside HID (`IBleHubService`):

| Parameter | Exact Value |
|---|---|
| **BLE Device Name** | `MochiPet` |
| **Service UUID** | `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` |
| **RX Characteristic UUID** *(Write / Write Without Response — Phone → MochiPet)* | `6E400002-B5A3-F393-E0A9-E50E24DCCA9E` |
| **Payload Encoding** | Plain UTF-8 text, pipe-delimited (`|`), max ~120 bytes recommended |

#### Exact Wire Format (`PREFIX|SENDER|BODY`)

| Notification Type | Exact UTF-8 Payload Format | Example Payload | Priority on MochiPet |
|---|---|---|---|
| **Priority 1 — Incoming Call** | `CALL|<CallerName>|<NumberOrStatus>` | `CALL|Mom|+1-555-0192` | `URGENT` (Persistent banner) |
| **Priority 2 — WhatsApp** | `WA|<ChatOrContactName>|<MessageText>` | `WA|Sarah|Running 5 mins late!` | `HIGH` (Filtered by `wa_vip`!) |
| **Priority 3 — Email** | `MAIL|<SenderOrAccount>|<Subject>` | `MAIL|GitHub|PR #42 merged` | `MEDIUM` |
| **Priority 4 — General App** | `APP|<AppName>|<PreviewText>` | `APP|Calendar|Standup in 10m` | `NORMAL` |
| **Now-Playing Track Title** | `TRACK|<Artist - Song Title>` | `TRACK|Daft Punk - Voyager` | Updates `MUSIC_REMOTE` OLED |

> **Why `TRACK|...`?** Standard Bluetooth HID Consumer Control is strictly one-way (keychain → phone) and cannot read song names. Sending `TRACK|...` over GATT lets MochiPet scroll the live track name while you control playback!

---

### Step 3: Install & Grant Permissions to MacroDroid

1. Install **[MacroDroid](https://play.google.com/store/apps/details?id=com.arlosoft.macrodroid)** from Google Play (free tier supports up to 5 macros—exact fit for Call + WhatsApp + Email + App + Track!).
2. Grant the required Android permissions inside MacroDroid:
   - **Notification Access** *(Settings → Apps → Special app access → Notification access → MacroDroid: ON)*
   - **Phone / Call State** *(for Incoming Call triggers)*
   - **Nearby Devices / Bluetooth** *(Android 12+)*
   - **Unrestricted Battery Usage** *(prevents Android Doze from killing background forwarding)*

> **BLE GATT Write Plugin Note:** Depending on your Android version and MacroDroid build, use MacroDroid's built-in **Connectivity → Bluetooth → Write BLE Characteristic** action if available, **or** pair MacroDroid with a lightweight BLE GATT Action plugin (such as **Tasker BLE / GATT Plugin** or **nRF Connect / Automate BLE GATT Write**). Verify the GATT write once with **nRF Connect for Mobile** (free) before wiring all 5 macros: connect to `MochiPet` → expand `6E400001-...` → tap the upload arrow on `6E400002-...` → select **Text (UTF-8)** → send `WA|TestVIP|Hello from Android!`.

---

### Step 4: Configure the 5 Exact MacroDroid Macros

Create these 5 macros in MacroDroid. In every macro, add the **Constraint**: `Bluetooth Device Connected → MochiPet` so Android only writes when your keychain is nearby and in BLE mode.

#### Macro 1 — Priority 1: Incoming Call (`CALL`)
- **Name:** `MochiPet - Priority 1 Call`
- **Trigger:** `Call/SMS → Call Incoming` → Select **Any Contact** (or VIP group)
- **Action:** `BLE GATT Write`
  - **Device:** `MochiPet`
  - **Service UUID:** `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`
  - **Characteristic UUID:** `6E400002-B5A3-F393-E0A9-E50E24DCCA9E`
  - **Value (UTF-8 Text):**
    ```text
    CALL|{call_name}|{call_number}
    ```
- **Constraint:** `Bluetooth Connected → MochiPet`

#### Macro 2 — Priority 2: WhatsApp VIP Chats (`WA`)
You have **two clean ways** to restrict WhatsApp to specific VIP chats only:
- **Option 2A (Recommended — Manage VIPs on MochiPet's Web Dashboard):** Forward *all* WhatsApp notifications to MochiPet (`WA|{not_title}|{not_text}`). Because `NOTIF_BIT_WA_OTHER` is **OFF by default**, MochiPet checks `{not_title}` against its on-device **`wa_vip`** allowlist and silently drops non-VIP chats—meaning you can add/remove VIP contacts anytime from the Web Dashboard without touching MacroDroid!
- **Option 2B (Double-Filtered in MacroDroid):** Inside the MacroDroid Notification Trigger, set **Text Content → Contains (Regex/OR)** to your exact VIP chat names (e.g., `Mom|Sarah|Boss|Family Group`), saving even tiny BLE packets.

- **Name:** `MochiPet - Priority 2 WhatsApp`
- **Trigger:** `Device Events → Notification → Notification Received`
  - **Application:** `WhatsApp` (`com.whatsapp`, or `com.whatsapp.w4b` for WhatsApp Business)
  - **Text Content:** `Any` *(Option 2A)* OR `Matches` your VIP names *(Option 2B)*
  - **Ignore ongoing notifications:** ✅ Checked *(avoids WhatsApp Web / backup status spam)*
- **Action:** `BLE GATT Write` to `6E400001-...` / `6E400002-...`
  - **Value (UTF-8 Text):**
    ```text
    WA|{not_title}|{not_text}
    ```
- **Constraint:** `Bluetooth Connected → MochiPet`

> **WhatsApp Group Chat Tip:** For group chats, Android's `{not_title}` is typically formatted as `Group Name: Sender Name` (or `Group Name`). Adding `Family Group` to MochiPet's VIP list matches that chat cleanly while ignoring muted work/meme groups.

#### Macro 3 — Priority 3: Email (`MAIL`)
- **Name:** `MochiPet - Priority 3 Email`
- **Trigger:** `Device Events → Notification → Notification Received`
  - **Application:** `Gmail` (and/or `Outlook`, `K-9 Mail`, `Proton Mail`)
  - **Ignore ongoing notifications:** ✅ Checked
- **Action:** `BLE GATT Write` to `6E400001-...` / `6E400002-...`
  - **Value (UTF-8 Text):**
    ```text
    MAIL|{not_title}|{not_text}
    ```
- **Constraint:** `Bluetooth Connected → MochiPet`

#### Macro 4 — Priority 4: Selected General Apps (`APP`)
- **Name:** `MochiPet - Priority 4 Apps`
- **Trigger:** `Device Events → Notification → Notification Received`
  - **Application:** Pick only useful apps (e.g., `Google Calendar`, `Uber`, `Banking`, `Slack`, `Discord`) — *do not select System UI or WhatsApp/Gmail here so you don't duplicate alerts!*
- **Action:** `BLE GATT Write` to `6E400001-...` / `6E400002-...`
  - **Value (UTF-8 Text):**
    ```text
    APP|{not_app_name}|{not_title}: {not_text}
    ```
- **Constraint:** `Bluetooth Connected → MochiPet`

#### Macro 5 (Optional) — Now-Playing Track Title (`TRACK`)
- **Name:** `MochiPet - Now Playing Track`
- **Trigger:** `Device Events → Notification → Notification Received`
  - **Application:** `Spotify`, `YouTube Music`, `Apple Music`, or `Poweramp`
  - **Ignore ongoing notifications:** ❌ **Unchecked** *(media notifications are ongoing!)*
- **Action:** `BLE GATT Write` to `6E400001-...` / `6E400002-...`
  - **Value (UTF-8 Text):**
    ```text
    TRACK|{not_title} - {not_text}
    ```
- **Constraint:** `Bluetooth Connected → MochiPet` + `Cooldown / Prevent multiple triggers: 2 seconds`

---

## 🌐 Path B: Wi-Fi Anywhere via `ntfy.sh` & 2-Way Telegram

Use Path B when your keychain is on Wi-Fi away from your phone, or if you want friends/family to interact with your pet from anywhere in the world.

### Part 1: `ntfy.sh` Notification Relay (Zero Account Needed!)

1. Pick a **hard-to-guess secret topic name**, e.g. `mochipet-k9x4-7721` *(anyone who knows the topic URL can read/post to it, so treat it like a password!)*.
2. Open MochiPet's **Web Dashboard** → **Notifications** tab:
   - Enter your **ntfy.sh Topic** (`ntfy_top` in NVS): `mochipet-k9x4-7721`
   - Click **Save**.
3. In **MacroDroid**, replace (or add alongside) the BLE action with **Web Interactions → HTTP Request**:
   - **Method:** `POST`
   - **URL:** `https://ntfy.sh/mochipet-k9x4-7721`
   - **Content Type:** `text/plain`
   - **HTTP Headers & Body per Priority:**

| Priority | `X-Title` Header | `X-Priority` Header | `X-Tags` Header | HTTP Body |
|---|---|---|---|---|
| **1 — Call** | `{call_name}` | `5` (Urgent) | `call` | `Incoming call: {call_number}` |
| **2 — WhatsApp** | `{not_title}` | `4` (High) | `whatsapp` | `{not_text}` |
| **3 — Email** | `{not_title}` | `3` (Default) | `email` | `{not_text}` |
| **4 — App** | `{not_app_name}` | `2` (Low) | `app` | `{not_title}: {not_text}` |

4. MochiPet fetches unread `ntfy.sh` messages automatically during periodic **Wi-Fi Burst Syncs** (or on-demand via **Long Press Right** on Home / **Settings → Sync Now**) and runs them through the exact same **VIP WhatsApp allowlist** and priority queue!

---

### Part 2: 2-Way Telegram Bot (`/poke`, `/hug`, `/say`, `/feed`)

Turn your keychain into a long-distance companion that your partner, friends, or your own phone can interact with over Telegram:

1. Open Telegram and message **`@BotFather`**:
   - Send `/newbot`, choose a name (e.g. `My MochiPet`) and username (e.g. `my_mochipet_bot`).
   - Copy the **HTTP API Token** (`123456789:ABCdef...`).
2. Start a chat with your new bot and send `/start`.
3. Get your numeric **Chat ID** (message `@userinfobot` or open `https://api.telegram.org/bot<YOUR_TOKEN>/getUpdates` in a browser and read `"chat":{"id":...}`).
4. Open MochiPet's **Web Dashboard → Notifications → Telegram**:
   - Paste **Bot Token** (`tg_tok`) and **Allowed Chat ID** (`tg_chat`) and click **Save**.
5. Send commands to your bot anytime:

| Telegram Command | What Happens on MochiPet |
|---|---|
| `/poke` | Wakes/alerts pet with `EXCITED` / `CURIOUS` reaction + poke toast |
| `/hug` | Triggers `LOVE` expression + boosts pet Happiness! |
| `/feed` | Drops a snack for your pet + boosts Hunger! |
| `/say <your message>` | Displays a custom message banner from you on the OLED (`TELEGRAM_CMD`) |

---

## ✏️ Editing the WhatsApp VIP Contact List Anytime (Web Dashboard)

You never need to recompile firmware or edit MacroDroid just to add a new VIP contact:

1. On MochiPet, open **Settings → Web Dashboard** (starts `DASHBOARD_AP` or connects to your saved Wi-Fi and prints the URL/IP on the OLED, e.g., `http://192.168.4.1` or `http://mochipet.local`).
2. Open that address on your phone browser and go to the **Notifications & VIP** panel.
3. In **WhatsApp VIP Contacts (`wa_vip`)**, enter a **comma-separated list** of exact chat/contact names as they appear in WhatsApp notifications:
   ```text
   Mom, Sarah, Alex, Family Group, Boss
   ```
4. Verify your **Category Switches (`n_mask`)**:
   - ✅ **Incoming Calls (`0x01`)** — ON
   - ✅ **WhatsApp VIPs (`0x02`)** — ON
   - ❌ **Other WhatsApp Chats (`0x04`)** — **Keep OFF** so only the names above break through!
   - ✅ **Email (`0x08`)** — ON (or toggle OFF during focus sessions)
   - ✅ **General Apps (`0x10`)** — ON/OFF to taste
5. Tap **Save Settings** — changes write immediately to wear-leveled NVS (`pet_notify / wa_vip` and `n_mask`).
6. Exit Web Dashboard on MochiPet so the Radio Mutex hands the 2.4 GHz radio back to **BLE Hub** (Path A).

---

## 🩺 Quick Notification Troubleshooting

| Symptom | Most Likely Cause | Fix |
|---|---|---|
| `MochiPet` won't connect over BLE | Keychain is currently in **Web Dashboard** or **ESP-NOW** mode | Exit Web Dashboard / ESP-NOW so Radio Mutex switches back to `BLE_ACTIVE`. |
| Media buttons work, but notifications don't appear | MacroDroid lacks Notification Access, or GATT UUID has a typo | Verify Service `6E400001-...` & RX `6E400002-...` via **nRF Connect** first; check Android Notification Access. |
| WhatsApp VIP message didn't pop up | Contact name in `wa_vip` doesn't match Android's `{not_title}` spelling/emoji | Temporarily test with `nRF Connect` sending `WA|Mom|Test`, or check exact spelling of the contact in WhatsApp notifications (watch out for emojis or extra spaces). |
| Too many WhatsApp group messages popping up | `NOTIF_BIT_WA_OTHER (0x04)` was turned ON | Open Web Dashboard → disable **Other WhatsApp Chats**. |
| `ntfy.sh` works in browser, not on keychain | Wi-Fi credentials missing or TX power / signal too weak | Check Wi-Fi RSSI in Settings; remember ESP32-C3 Super Mini caps Wi-Fi at `8.5 dBm` for stability. |
