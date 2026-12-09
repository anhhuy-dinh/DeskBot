<div align="center">

# 🤖 DeskBot

**An expressive little desk pet for the Waveshare ESP32-S3 1.75" round AMOLED**

Animated eyes · moods · motion reactions · mini games · alarm · timer · pomodoro

![ESP32-S3](https://img.shields.io/badge/ESP32--S3-E7352C?logo=espressif&logoColor=white)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue)
![LVGL](https://img.shields.io/badge/LVGL-9-2ea44f)
![Offline](https://img.shields.io/badge/works-offline-8a2be2)
![License](https://img.shields.io/badge/license-MIT-yellow)

<img src="assets/screenshots/face-neutral.jpg" width="150"> <img src="assets/screenshots/face-laugh.jpg" width="150"> <img src="assets/screenshots/face-vortex.jpg" width="150"> <img src="assets/screenshots/face-heart-eyes.jpg" width="150">

</div>

---

## ✨ Highlights

| | |
|---|---|
| 👀 **Living face** | Shaded eyes, a mouth, blinks, glances and 27 expressions |
| 🫨 **Feels motion** | Shake, knock, pick up, drop, tilt or flip it, and it reacts |
| 👆 **Touch** | Tap, pet, hold and swipe gestures |
| 🔊 **Funny sounds** | Boings, giggles and slide whistles, all synthesized on the bot (no audio files) |
| ⏰ **Clock tools** | Clock, daily alarm, timer, stopwatch and pomodoro |
| 🎲 **Mini games** | Dice, coin flip and tic-tac-toe (it never loses) |
| 🎨 **Themes** | 6 built-in themes, plus your own from the microSD card |
| 📱 **Phone page** | Settings and a live screen preview at `http://deskbot.local` |
| 🔌 **Offline first** | Wi-Fi is optional |

---

## 🎭 Faces

<table>
<tr>
<td align="center"><img src="assets/screenshots/face-neutral.jpg" width="120"><br><sub>neutral</sub></td>
<td align="center"><img src="assets/screenshots/face-laugh.jpg" width="120"><br><sub>laugh</sub></td>
<td align="center"><img src="assets/screenshots/face-starstruck.jpg" width="120"><br><sub>starstruck</sub></td>
<td align="center"><img src="assets/screenshots/face-heart-eyes.jpg" width="120"><br><sub>heart eyes</sub></td>
</tr>
<tr>
<td align="center"><img src="assets/screenshots/face-vortex.jpg" width="120"><br><sub>vortex (shaken)</sub></td>
<td align="center"><img src="assets/screenshots/face-knocked-out.jpg" width="120"><br><sub>knocked out</sub></td>
<td align="center"><img src="assets/screenshots/face-cry.jpg" width="120"><br><sub>cry</sub></td>
<td align="center">😏 😴 🤔 😳<br><sub>+20 more</sub></td>
</tr>
</table>

---

## 👆 Controls

| Gesture | Action |
|:---|:---|
| 👉 **Tap** | A random reaction: giggle, wink, boing… |
| 🤚 **Stroke back and forth** | Petting: happy, shy, heart eyes |
| ✋ **Hold 5 s** | ⚙️ Opens the settings (a ring fills while you hold) |
| ⬅️ **Swipe left** | ▶️ Next function |
| ➡️ **Swipe right** | 🎨 Next theme |
| 🔘 **BOOT button** | 🏠 Back to the face · hold it for Wi-Fi setup |

**Functions** (swipe left): 🙂 Face → 🕒 Clock → ⏰ Alarm → ⏱️ Timer → 🍅 Pomodoro → 🎲 Dice → 🪙 Coin → ❌⭕ Tic-tac-toe

| Motion | Reaction |
|:---|:---|
| 🫨 Shake | 🌀 Spinning vortex eyes |
| ✊ Knock | 😮 Surprised / 🤨 suspicious |
| 🫴 Pick up / drop | 😲 Slide whistle / 😵 x x eyes |
| 🙃 Upside down | 😱 Scared until upright |
| 💤 Left alone | 🥱 Bored → yawns → sleeps (screen dims) |

---

## ⏰ Clock tools

<table>
<tr>
<td align="center"><img src="assets/screenshots/app-alarm.jpg" width="140"><br><sub>⏰ alarm</sub></td>
<td align="center"><img src="assets/screenshots/app-alarm-ring.jpg" width="140"><br><sub>🔔 ringing</sub></td>
<td align="center"><img src="assets/screenshots/app-timer.jpg" width="140"><br><sub>⏱️ timer</sub></td>
<td align="center"><img src="assets/screenshots/app-pomodoro.jpg" width="140"><br><sub>🍅 pomodoro</sub></td>
</tr>
</table>

- ⏰ **Alarm:** rings daily, with ⏹ Stop and 😴 Snooze (5 min).
- ⏱️ **Timer:** +1 / +5 min, then start. Start with no time set for a stopwatch.
- 🍅 **Pomodoro:** `30/10`, `40/10` or `50/10` minutes of focus/break, cycling automatically.
- 🔢 While a clock runs, a big countdown fills the screen, with ⏸ pause and ⏹ stop buttons.

---

## ⚙️ Settings

<img align="right" src="assets/screenshots/app-settings.jpg" width="150">

Hold the face for **5 s** to open:

- 🎨 Theme · 🔆 Brightness · 🔊 Volume · 🔈 Sound
- 🔄 Rotate (0 / 90 / 180 / 270°)
- 👄 Mouth on/off · 💤 Sleep after
- 🕒 Set time · ⏰ Alarm
- 📶 Wi-Fi setup

<br clear="right">

---

## 🔧 Hardware

| Part | Chip |
|---|---|
| 🧠 Board | [Waveshare ESP32-S3-Touch-AMOLED-1.75](https://www.waveshare.com/product/esp32-s3-touch-amoled-1.75.htm) (non-C) |
| 🖥️ Display | 466×466 round AMOLED · CO5300 |
| 👆 Touch | CST9217 |
| 🧭 Motion | QMI8658 6-axis IMU |
| 🕒 Clock | PCF85063 RTC |
| 🔊 Audio | ES8311 speaker / ES7210 mics |
| 🔋 Power | AXP2101 + 3.7 V LiPo |
| 💾 Storage | 16 MB flash · 8 MB PSRAM · microSD |

---

## 🚀 Quick start

**1️⃣ Install** [ESP-IDF v6.1](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/)

**2️⃣ Build and flash**

```sh
git clone https://github.com/anhhuy-dinh/DeskBot.git && cd DeskBot
. $IDF_PATH/export.sh
scripts/release.sh flash        # build → releases/deskbot-<ver>.bin → flash
```

> 💡 The port is detected automatically. Set `DESKBOT_PORT=/dev/…` to choose one.

**3️⃣ (Optional) Wi-Fi:** Settings → **Wi-Fi setup** → join the `DeskBot-XXXX` hotspot → enter your Wi-Fi.
Then open **http://deskbot.local** on a phone on the same network.

<details>
<summary>📦 Flash a prebuilt image instead</summary>

```sh
esptool.py --chip esp32s3 write_flash 0x0 deskbot-<version>.bin
```
</details>

---

## 🎨 Custom themes

Put JSON files in `/themes/` on a FAT32 microSD card:

```json
{ "name": "ocean", "eye": "#2EC4FF", "accent": "#FF70A6", "size": 1.1, "roundness": 0.8 }
```

| Key | Meaning |
|---|---|
| `eye` | Eye colour (required) |
| `accent` | Colour for love, blush and stars |
| `size` | Eye size, `0.6` to `1.3` |
| `roundness` | Corner roundness, `0.1` (boxy) to `1.5` |

Examples are in [`sd-card/themes/`](sd-card/themes/).

---

## 🛠️ Developer tools

<details>
<summary>🖥️ USB console (<code>scripts/pet_cli.py</code>)</summary>

| Command | Does |
|---|---|
| `status` | Live status as JSON |
| `snap out.jpg` | Screenshot |
| `cmd "expr vortex"` | Show an expression |
| `cmd "event shake"` | Simulate a gesture or motion event |
| `cmd "screen timer"` | Open a screen |
| `cmd "clock timer 45"` | Start a 45 s timer (`pomo 0`, `pause`, `stop`) |
| `cmd "alarm 07:30"` | Set the alarm (`alarm off`) |
| `cmd "wifi <ssid> <pass>"` | Save a Wi-Fi network (`scan` lists networks) |
| `cmd "mem"` | RAM, PSRAM and SD card usage |

</details>

<details>
<summary>🧪 Host unit tests</summary>

```sh
cmake -S firmware/test/pet_host -B /tmp/pet_host
cmake --build /tmp/pet_host && /tmp/pet_host/pet_tests
```
</details>

<details>
<summary>🗂️ Project layout</summary>

```text
DeskBot/
├── firmware/                         # ESP-IDF project (fork of xiaozhi-esp32)
│   └── main/
│       ├── boards/deskbot/…          # 🔌 board bring-up
│       └── pet/                      # 🤖 DeskBot
│           ├── core/                 #   🧪 pure logic: mood, gestures, sfx, alarm, timers
│           ├── eye_renderer.*        #   👀 procedural face
│           ├── pet_ui.*              #   📱 screens and apps
│           ├── pet_controller.*      #   🧠 sensors → mood → face
│           └── pet_web.*             #   🌐 phone page
├── scripts/                          # 🛠️ build, flash, USB console
├── sd-card/themes/                   # 🎨 sample themes
└── assets/screenshots/               # 🖼️ README images
```
</details>

<details>
<summary>🧩 How it fits together</summary>

```mermaid
flowchart LR
  T[👆 Touch] --> C
  I[🧭 IMU] --> C
  B[🔘 Button] --> C
  R[🕒 RTC] --> C
  C[🧠 Pet controller<br/>mood · gestures] --> F[👀 Eye renderer]
  C --> U[📱 Screens & apps]
  C --> S[🔊 Sound synth]
  F --> D[🖥️ AMOLED]
  U --> D
  S --> A[🔈 Speaker]
  W[🌐 Phone page] <--> C
```
</details>

---

## 🙏 Credits

- 🧱 [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32): firmware base (MIT)
- 🖼️ [LVGL](https://lvgl.io): graphics
- ⚙️ [ESP-IDF](https://github.com/espressif/esp-idf): SDK

All faces, sounds and UI are drawn or synthesized in code. No bitmaps or recordings.

## 📄 License

[MIT](LICENSE) © Anh-Huy DINH. The `firmware/` base keeps its own [MIT notice](firmware/LICENSE).
