<div align="center">

# 🤖 DeskBot

**An expressive little desk pet for the Waveshare ESP32-S3 1.75" round AMOLED**

Animated eyes · moods · motion reactions · talks with Muse · mini games · alarm · timer · pomodoro

![ESP32-S3](https://img.shields.io/badge/ESP32--S3-E7352C?logo=espressif&logoColor=white)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.1-blue)
![LVGL](https://img.shields.io/badge/LVGL-9-2ea44f)
![Pet works offline](https://img.shields.io/badge/pet-works%20offline-8a2be2)
![Muse](https://img.shields.io/badge/Muse-needs%20Wi--Fi-ff70a6)
![License](https://img.shields.io/badge/license-MIT-yellow)

<img src="assets/screenshots/face-neutral.jpg" width="150"> <img src="assets/screenshots/face-laugh.jpg" width="150"> <img src="assets/screenshots/face-vortex.jpg" width="150"> <img src="assets/screenshots/face-heart-eyes.jpg" width="150">

</div>

---

## 🌐 Install in your browser

No tools, no code: open **[anhhuy-dinh.github.io/DeskBot](https://anhhuy-dinh.github.io/DeskBot/)** in Chrome or Edge on a computer, plug in the board and click **Install**. The same site sets up Wi-Fi, your Muse token and your Gemini key over USB, with step-by-step guides.

| Step | What |
|:---:|---|
| 1️⃣ | **Flash** DeskBot from the browser ([ESP Web Tools](https://github.com/esphome/esp-web-tools)) |
| 2️⃣ | **Wi-Fi**: name and password, sent over USB |
| 3️⃣ | **Muse token**: your own free SDK token from [gadgets.muse.ai](https://gadgets.muse.ai) |
| 4️⃣ | **Pair** in the Muse app: pick `MuseGadget-XXXXXX`, tap the circle on DeskBot's screen |
| 5️⃣ | **Voice** (optional): a free [Gemini API key](https://aistudio.google.com) for spoken replies |
| 6️⃣ | **Use it**: double-tap the eyes and talk |

Web Serial works in desktop Chrome, Edge and Opera only (not Safari, Firefox or phones).

🎮 No board yet? **[Try it in your browser](https://anhhuy-dinh.github.io/DeskBot/try.html)**: a simulated screen with the same faces, gestures, apps and themes.

---

## ✨ Highlights

| | |
|---|---|
| 👀 **Living face** | Shaded eyes, a mouth, blinks, glances and 27 expressions |
| 🗣️ **Talk to Muse** | Double-tap the eyes and speak; Muse's reply shows in a bubble |
| 🎙️ **Natural voice** | With a free Gemini key, DeskBot speaks the replies, and its mouth and eyes move with the voice |
| 💤 **Naps and night hours** | Gets bored, yawns and naps, wakes by itself, and sleeps through the night |
| 🫨 **Feels motion** | Shake, knock, pick up, drop, tilt or flip it, and it reacts |
| 👆 **Touch** | Tap, pet, hold and swipe gestures |
| 🔊 **Funny sounds** | Boings, giggles and slide whistles, all synthesized on the bot (no audio files) |
| ⏰ **Clock tools** | Clock, daily alarm, timer, stopwatch and pomodoro |
| 🎲 **Mini games** | Dice, coin flip and tic-tac-toe (it never loses) |
| 🎨 **Themes** | 7 built-in themes, plus your own faces with accessories: [make one in the browser](https://anhhuy-dinh.github.io/DeskBot/make.html), share it as a link |
| 📱 **Phone page** | Settings and a live screen preview at `http://deskbot.local` |
| 🔌 **Offline first** | The pet needs no Wi-Fi; Muse and the phone page do |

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
| 👆👆 **Double-tap the eyes** | 🗣️ Talk to Muse (tap to send early, or to stop the voice) |
| 🤚 **Stroke back and forth** | Petting: happy, shy, heart eyes |
| ✋ **Press and hold** | 😍 Heart eyes |
| ⬅️ **Swipe left** | 📱 All apps, as round icons: tap one to open it |
| ➡️ **Swipe right** | 🎨 All themes, as little faces: tap one to wear it |
| ⬆️ **Swipe up** | 🕒 The clock (swipe down to go back) |
| ‹ **Arrow** | Back (or swipe right inside an app) |
| 🔘 **BOOT button** | 🏠 Back to the face · hold it for Wi-Fi setup |

**Apps** (swipe left): 🕒 Clock · ⏰ Alarm · ⏱️ Timer · 🍅 Pomodoro · 🎲 Dice · 🪙 Coin · ❌⭕ Tic-tac-toe · ⚙️ Settings

<table>
<tr>
<td align="center"><img src="assets/screenshots/app-gallery.jpg" width="200"><br><sub>⬅️ swipe left: apps</sub></td>
<td align="center"><img src="assets/screenshots/theme-gallery.jpg" width="200"><br><sub>➡️ swipe right: themes</sub></td>
</tr>
</table>

| Motion | Reaction |
|:---|:---|
| 🫨 Shake | 🌀 Spinning vortex eyes |
| ✊ Knock | 😮 Surprised / 🤨 suspicious |
| 🫴 Pick up / drop | 😲 Slide whistle / 😵 x x eyes |
| 🙃 Upside down | 😱 Scared until upright |
| 💤 Left alone | 🥱 Bored → yawns → naps (screen dims) → wakes by itself; at night (22:00–07:00) it sleeps until touched |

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

Tap ⚙️ in the apps (swipe left) to open:

- 🔆 Brightness · 🔊 Volume · 🔈 Sound
- 🔄 Rotate (0 / 90 / 180 / 270°)
- 👄 Mouth on/off · 💤 Sleep after · 🌅 Wake after (nap length)
- 🕒 Set time · 🌍 Time zone (UTC offset, with a city for each)
- 📶 Wi-Fi setup · 🗣️ Muse (pair / forget)

<br clear="right">

---

## 🗣️ Muse

DeskBot talks to Meta's Muse through the [Muse gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk).

1. 🔑 **Token:** each person needs their own free SDK token (`mgst_…`) from [gadgets.muse.ai](https://gadgets.muse.ai). Personal, non-commercial use.
2. 📲 **Pair:** with a token stored, DeskBot advertises over Bluetooth as `MuseGadget-XXXXXX`. Add it in the Muse app and tap the circle on DeskBot's screen.
3. 👆👆 **Talk:** double-tap the eyes, speak, and stop. About a second of quiet sends your note (or tap to send early). The reply shows as text in a bubble.
4. 🎙️ **Voice (optional):** with a free [Google Gemini API key](https://aistudio.google.com) DeskBot speaks the reply instead. The free tier allows about 3 spoken replies a minute and a small daily amount; after that, replies are text until it resets.

Set the token, key and Wi-Fi from the [install site](https://anhhuy-dinh.github.io/DeskBot/setup.html), or with `scripts/muse_token.sh` / `scripts/gemini_key.sh` (they read `.env`, see [Quick start](#-quick-start)).

### 🔒 Privacy

- 🎤 The microphone only listens during a note. What you say is never logged.
- 🗨️ For spoken replies, only Muse's **reply text** is sent to Google, never your voice. On the free tier Google may use that text to improve its products.
- 🔑 The token and key are stored unencrypted in the bot's flash. If the bot is lost or given away, revoke the token at gadgets.muse.ai and delete the key in AI Studio.
- 🌐 The setup page sends keys only to the USB port: no third-party scripts, no storage, and its Content-Security-Policy blocks all network requests.
- 📱 The phone page (`http://deskbot.local`) has no password: anyone on your Wi-Fi can open it.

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

> 👋 Not a developer? Use the [install site](https://anhhuy-dinh.github.io/DeskBot/) instead.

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

**4️⃣ (Optional) Muse:** put your keys in `.env` (git-ignored, `chmod 600`), plug in the bot and send them:

```sh
# .env
MUSE_SDK_TOKEN=mgst_xxxxxxxx
GEMINI_API_KEY=xxxxxxxx

scripts/muse_token.sh           # stores the token, prints `muse status` (token hidden)
scripts/gemini_key.sh           # stores the key, prints `muse voice status` (key hidden)
```

Then pair in the Muse app.

<details>
<summary>📦 Flash a prebuilt image instead</summary>

```sh
esptool.py --chip esp32s3 write_flash 0x0 deskbot-<version>.bin
```
</details>

<details>
<summary>🌐 Update the install site</summary>

```sh
scripts/site_firmware.sh             # build, copy the 5 parts to site/firmware/, write manifest.json
scripts/site_firmware.sh --no-build  # use the existing firmware/build
scripts/site_firmware.sh --check     # safety check only
```

The safety check fails if anything under `site/` contains a `.env` value, an SDK token or a Google API key, or is a copy of a `backups/` image. Commit `site/` and push to `main`: [`.github/workflows/pages.yml`](.github/workflows/pages.yml) publishes it (it never builds firmware).
</details>

---

## 🎨 Custom themes

Design your own face: colours, eye shape, mouth, and accessories (bow, party hat, glasses, antenna, cat ears, crown, cheeks, freckles).

👉 **[Make a face](https://anhhuy-dinh.github.io/DeskBot/make.html)** in your browser: live preview, a share link, a gallery of faces to start from, and **Save on DeskBot** over USB (Chrome or Edge). Made one you like? Press **Submit to the gallery** on that page.

A face is one line of text, a **theme code**:

```text
v1;n=owl;e=FFD166;a=EF476F;w=110;h=110;sp=104;m=cat;mt=8;x=glasses+cheeks
```

| Key | Meaning |
|---|---|
| `n` | Name: 1 to 16 letters, digits, spaces, `_` or `-` (required) |
| `e` `a` `b` | Eye, accent and background colour, `RRGGBB` |
| `s` | Eye size, `60` to `130` (%) |
| `w` `h` | Eye width and height, `70` to `130` (%) |
| `r` | Corner roundness, `10` (boxy) to `150` (%) |
| `sp` | Space between the eyes, `70` to `130` |
| `g` `sh` | Glint and shading, `1` on or `0` off |
| `m` `mt` `mw` | Mouth `line`, `cat` or `none`; its thickness `5` to `16`; width `60` to `140` (%) |
| `x` | Accessories joined by `+`: `bow` `hat` `glasses` `antenna` `cat_ears` `crown` `cheeks` `freckles` |

Keys left out keep the default look. **Save it on DeskBot** over USB (up to 8 faces; they show up in the theme gallery):

```sh
python scripts/pet_cli.py cmd "theme add v1;n=owl;e=FFD166;x=glasses"
python scripts/pet_cli.py cmd "theme list"          # every theme, with its code
python scripts/pet_cli.py cmd "theme remove owl"
```

`theme try <code>` shows a face without saving it; `theme code` prints the code of the face being worn.

**Or on a microSD card** (FAT32), as JSON files in `/themes/`: either `{"code": "v1;n=owl;…"}` or keys:

```json
{ "name": "ocean", "eye": "#2EC4FF", "accent": "#FF70A6", "size": 1.1, "roundness": 0.8,
  "mouth": "cat", "accessories": ["bow", "glasses"] }
```

The JSON keys are `eye` (required), `accent`, `background`, `size` (`0.6`–`1.3`), `roundness` (`0.1`–`1.5`), `eye_w`, `eye_h` (`0.7`–`1.3`), `spacing` (`70`–`130`), `glint`, `shading`, `mouth`, `mouth_thickness`, `mouth_width` (`0.6`–`1.4`) and `accessories`. Examples are in [`sd-card/themes/`](sd-card/themes/).

<details>
<summary>🖼️ Adding a face to the gallery (maintainers)</summary>

Submissions arrive as issues from the [face form](.github/ISSUE_TEMPLATE/theme.yml). Check the face looks original (no copied characters or logos), then:

```sh
python3 scripts/add_theme.py --by <github-user> '<theme code>'   # writes site/themes/<name>.json and index.json
python3 scripts/add_theme.py --selftest                           # parser matches the firmware's test vectors
```

It refuses bad codes, built-in or reserved names and names already in the gallery. Commit `site/themes/` and push.
</details>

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
| `cmd "wifi <ssid> <pass>"` | Save a Wi-Fi network and reboot (`scan` lists networks). Password with spaces: `wifi "My Home" pass word` |
| `cmd "theme add <code>"` | Save a custom face and wear it (`theme list`, `theme remove <name>`, `theme try <code>`, `theme code`) |
| `cmd "mem"` | RAM, PSRAM and SD card usage |
| `cmd "muse status"` | Token (length and short hash only), pairing, chat and link state |
| `cmd "muse token <mgst_…>"` | Store the SDK token (`muse forget-token` erases it) |
| `cmd "muse pair"` | Advertise to the Muse app (`muse forget` unpairs) |
| `cmd "muse talk"` | Start a voice turn, as a double tap (`muse talk stop`, `muse talk status`) |
| `cmd "muse say <text>"` | Send a typed turn and print the reply |
| `cmd "muse voice status"` | Spoken replies: model, timings, cooldowns (never the key) |
| `cmd "muse voice key <key>"` | Store the Gemini key (`forget-key`, `on`, `off`, `name Kore`, `say <text>`) |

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
│           ├── pet_web.*             #   🌐 phone page
│           └── muse/                 #   🗣️ Muse pairing, chat, talk and Gemini voice
├── site/                             # 🌐 install site (GitHub Pages): flash, setup, guides
├── scripts/                          # 🛠️ build, flash, USB console, keys, site firmware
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
  M[🎤 Mic] --> K[🗣️ Muse talk]
  C <--> K
  K <--> X[☁️ Muse]
  K --> G[🎙️ Gemini TTS]
  G --> A
```
</details>

---

## 🙏 Credits

- 🧱 [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32): firmware base (MIT)
- 🗣️ [Meta Muse gadget SDK](https://github.com/facebookincubator/muse-gadget-sdk): Muse pairing and chat components (Apache-2.0), see [`firmware/components/MUSE_NOTICE.md`](firmware/components/MUSE_NOTICE.md)
- 🎙️ [Google Gemini API](https://ai.google.dev): text-to-speech for spoken replies (your own key)
- 🌐 [ESP Web Tools](https://github.com/esphome/esp-web-tools): browser flashing on the install site (Apache-2.0, vendored in `site/vendor/`)
- 🔤 [Manrope](https://github.com/googlefonts/manrope): the install site's font (SIL OFL 1.1, licence in `site/fonts/`)
- 🖼️ [LVGL](https://lvgl.io): graphics
- ⚙️ [ESP-IDF](https://github.com/espressif/esp-idf): SDK

All faces, sounds and UI are drawn or synthesized in code. No bitmaps or recordings. Not affiliated with Meta or Google.

## 📄 License

[MIT](LICENSE) © Anh-Huy DINH. The `firmware/` base keeps its own [MIT notice](firmware/LICENSE); the Muse SDK components keep their Apache-2.0 headers.
