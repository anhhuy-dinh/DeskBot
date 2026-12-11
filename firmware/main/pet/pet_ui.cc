#include "pet_ui.h"

#include <esp_random.h>
#include <esp_timer.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>

#include "pet_controller.h"
#include "expressions.h"
#include "themes.h"
#include "honeycomb.h"
#include "time_zones.h"

namespace pet {
namespace {

const char* kScreenNames[] = {"eyes", "menu", "clock", "dice", "coin", "ttt", "settime", "alarmset", "alarm", "timer", "pomodoro", "countdown", "apps", "themes", "timezone"};
constexpr int kScreenCount = sizeof(kScreenNames) / sizeof(kScreenNames[0]);
constexpr int kFirstYear = 2025, kYearCount = 16;

float Rand01() { return static_cast<float>(esp_random() % 10000) / 10000.0f; }

lv_obj_t* Plain(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

// Die pip layout: TL, TR, ML, MR, BL, BR, C.
constexpr int kPipXY[7][2] = {{45, 45}, {135, 45}, {45, 90}, {135, 90}, {45, 135}, {135, 135}, {90, 90}};
// Bits 6..0 = TL, TR, ML, MR, BL, BR, C.
constexpr uint8_t kFacePips[7] = {0,
                                  0b0000001,   // 1: centre
                                  0b1000010,   // 2: TL, BR
                                  0b1000011,   // 3: TL, C, BR
                                  0b1100110,   // 4: corners
                                  0b1100111,   // 5: corners + C
                                  0b1111110};  // 6: two columns

// Buttons are styled from scratch so the default LVGL theme colours never leak through.
void StyleButton(lv_obj_t* btn, uint32_t accent, lv_opa_t opa, int radius) {
    lv_obj_remove_style_all(btn);
    lv_obj_set_style_radius(btn, radius, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(accent), 0);
    lv_obj_set_style_bg_opa(btn, opa, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn, lv_color_hex(accent), 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_border_opa(btn, LV_OPA_60, 0);
}

// A non-clickable decoration inside an icon (taps go to the icon itself).
lv_obj_t* Deco(lv_obj_t* parent, int w, int h, int x, int y, uint32_t color, int radius) {
    lv_obj_t* o = Plain(parent);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}

lv_obj_t* Ring(lv_obj_t* parent, int d, int x, int y, int width, uint32_t color) {
    lv_obj_t* o = Deco(parent, d, d, x, y, color, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, width, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(color), 0);
    return o;
}

lv_obj_t* Glyph(lv_obj_t* parent, const char* text, const lv_font_t* font, uint32_t color, int x, int y) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_align(l, LV_ALIGN_CENTER, x, y);
    return l;
}

// Round app icons, drawn from shapes (no bitmaps). `k` scales a 100 px design.
enum class AppIcon : uint8_t { Clock, Alarm, Timer, Pomodoro, Dice, Coin, TicTacToe, Settings };

struct AppEntry {
    AppIcon icon;
    Screen screen;
    uint32_t bg;
};

constexpr AppEntry kApps[] = {
    {AppIcon::Clock, Screen::Clock, 0xF2F2F7},       {AppIcon::Alarm, Screen::AlarmSet, 0xFF9F0A},
    {AppIcon::Timer, Screen::Timer, 0x30D158},       {AppIcon::Pomodoro, Screen::Pomodoro, 0xFFE3D6},
    {AppIcon::Dice, Screen::Dice, 0x0A84FF},         {AppIcon::Coin, Screen::Coin, 0xFFD60A},
    {AppIcon::TicTacToe, Screen::TicTacToe, 0xBF5AF2}, {AppIcon::Settings, Screen::Menu, 0x8E8E93},
};
constexpr int kAppCount = sizeof(kApps) / sizeof(kApps[0]);

void DrawAppIcon(lv_obj_t* icon, AppIcon kind, int d) {
    auto k = [d](int v) { return v * d / 100; };
    switch (kind) {
        case AppIcon::Clock:  // white face, hands at three o'clock
            Ring(icon, k(78), 0, 0, k(4), 0xD1D1D6);
            Deco(icon, k(7), k(32), 0, -k(14), 0x1C1C1E, k(4));   // minute hand
            Deco(icon, k(24), k(7), k(10), 0, 0x1C1C1E, k(4));    // hour hand
            Deco(icon, k(3), k(30), 0, k(12), 0xFF3B30, k(2));    // second hand
            Deco(icon, k(10), k(10), 0, 0, 0xFF3B30, LV_RADIUS_CIRCLE);
            break;
        case AppIcon::Alarm:
            Glyph(icon, LV_SYMBOL_BELL, &lv_font_montserrat_48, 0xFFFFFF, 0, 0);
            break;
        case AppIcon::Timer:  // stopwatch
            Ring(icon, k(56), 0, k(6), k(6), 0xFFFFFF);
            Deco(icon, k(14), k(9), 0, -k(28), 0xFFFFFF, k(3));
            Deco(icon, k(6), k(20), 0, -k(2), 0xFFFFFF, k(3));
            break;
        case AppIcon::Pomodoro:  // a tomato
            Deco(icon, k(60), k(54), 0, k(6), 0xFF3B30, LV_RADIUS_CIRCLE);
            Deco(icon, k(26), k(10), -k(9), -k(20), 0x34C759, LV_RADIUS_CIRCLE);
            Deco(icon, k(26), k(10), k(9), -k(20), 0x34C759, LV_RADIUS_CIRCLE);
            Deco(icon, k(6), k(14), 0, -k(26), 0x248A3D, k(3));
            Deco(icon, k(10), k(14), -k(12), -k(2), 0xFF8A80, LV_RADIUS_CIRCLE);  // shine
            break;
        case AppIcon::Dice: {
            lv_obj_t* die = Deco(icon, k(54), k(54), 0, 0, 0xFFFFFF, k(12));
            const int pip[5][2] = {{-14, -14}, {14, -14}, {0, 0}, {-14, 14}, {14, 14}};
            for (const auto& p : pip) Deco(die, k(11), k(11), k(p[0]), k(p[1]), 0x0A84FF, LV_RADIUS_CIRCLE);
            break;
        }
        case AppIcon::Coin:
            Ring(icon, k(66), 0, 0, k(5), 0xC79A00);
            Glyph(icon, "1", &lv_font_montserrat_28, 0x9A7300, 0, 0);
            break;
        case AppIcon::TicTacToe: {
            const int g = k(19);  // cell
            for (int i : {-1, 1}) {
                Deco(icon, k(5), 3 * g, i * g / 2, 0, 0xFFFFFF, k(3));
                Deco(icon, 3 * g, k(5), 0, i * g / 2, 0xFFFFFF, k(3));
            }
            Glyph(icon, "X", &lv_font_montserrat_14, 0xFFFFFF, -g, -g);
            Ring(icon, k(13), 0, 0, k(3), 0xFFFFFF);
            Glyph(icon, "X", &lv_font_montserrat_14, 0xFFFFFF, g, g);
            break;
        }
        case AppIcon::Settings:
            Glyph(icon, LV_SYMBOL_SETTINGS, &lv_font_montserrat_48, 0xFFFFFF, 0, 0);
            break;
    }
}

// A little face per theme: its eye colour, size, shape, spacing and roundness, a glint,
// its mouth, a blush in its accent colour, and its bow if it has one.
void DrawThemeIcon(lv_obj_t* icon, const EyeTheme& t, int d) {
    auto k = [d](float v) { return static_cast<int>(v * d / 100.0f); };
    int ew = k(22 * t.size * t.eye_w), eh = k(32 * t.size * t.eye_h);
    int radius = std::min(ew / 2, k(9 * t.roundness));
    int ex = k(EyeSpacingPx(t, 466.0f) * 18.0f / 98.0f);  // as on the face, scaled down
    bool mouth = t.mouth != MouthStyle::None;
    int ey = mouth ? -k(9) : -k(6);
    for (int side : {-1, 1}) {
        Deco(icon, ew, eh, side * ex, ey, t.eye, radius);
        if (t.glint) Deco(icon, std::max(2, ew / 4), std::max(2, ew / 4), side * ex - ew / 5, ey - eh / 4, 0xFFFFFF, LV_RADIUS_CIRCLE);
        lv_obj_t* blush = Deco(icon, k(14), k(7), side * k(27), k(14), t.accent, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(blush, LV_OPA_50, 0);
    }
    if (t.mouth == MouthStyle::Line) {
        Deco(icon, k(16 * t.mouth_width), std::max(2, k(t.mouth_thickness * 0.35f)), 0, k(22), t.eye, LV_RADIUS_CIRCLE);
    } else if (t.mouth == MouthStyle::Cat) {
        Glyph(icon, "w", &lv_font_montserrat_14, t.eye, 0, k(19));
    }
    if (t.Has(kAccBow)) {
        Deco(icon, k(14), k(12), k(14), -k(34), t.accent, LV_RADIUS_CIRCLE);
        Deco(icon, k(14), k(12), k(28), -k(34), t.accent, LV_RADIUS_CIRCLE);
        Deco(icon, k(7), k(7), k(21), -k(34), t.accent, LV_RADIUS_CIRCLE);
    }
}

// Slides a gallery's icons up into place, one after another.
void PopIn(lv_obj_t* page) {
    uint32_t n = lv_obj_get_child_count(page);
    for (uint32_t i = 0; i < n; ++i) {
        lv_obj_t* icon = lv_obj_get_child(page, i);
        if (lv_obj_has_flag(icon, LV_OBJ_FLAG_FLOATING)) continue;  // the back arrow
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, icon);
        lv_anim_set_values(&a, 36, 0);
        lv_anim_set_duration(&a, 260);
        lv_anim_set_delay(&a, i * 25);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, [](void* obj, int32_t v) {
            lv_obj_set_style_translate_y(static_cast<lv_obj_t*>(obj), v, 0);
        });
        lv_obj_set_style_translate_y(icon, 36, 0);
        lv_anim_start(&a);
    }
}

constexpr int kIconPitch = 116;  // centre to centre
constexpr int kIconSize = 100;

}  // namespace

const char* ScreenName(Screen s) { return kScreenNames[static_cast<int>(s)]; }

bool ScreenFromName(const std::string& name, Screen& out) {
    for (int i = 0; i < kScreenCount; ++i) {
        if (name == kScreenNames[i]) {
            out = static_cast<Screen>(i);
            return true;
        }
    }
    return false;
}

PetUi* PetUi::From(lv_event_t* e) { return static_cast<PetUi*>(lv_event_get_user_data(e)); }

void PetUi::Create(lv_obj_t* parent, int width, int height, PetController* controller) {
    parent_ = parent;
    width_ = width;
    height_ = height;
    ctl_ = controller;
    // Gestures from any page bubble up to the screen. The face has its own tracker.
    lv_obj_add_event_cb(parent_, GestureCb, LV_EVENT_GESTURE, this);
    // Drives the timer in the background (and its page when it is shown).
    timer_tick_ = lv_timer_create([](lv_timer_t* t) {
        static_cast<PetUi*>(lv_timer_get_user_data(t))->TickClocks();
    }, 200, this);
}

void PetUi::SetRingMessage(const char* text) {
    ring_text_ = text;
    if (ring_msg_) lv_label_set_text(ring_msg_, text);
}

void PetUi::GestureCb(lv_event_t* e) {
    auto ui = From(e);
    lv_indev_t* indev = lv_indev_active();
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    Screen cur = ui->current_;
    Screen to = cur;
    // The galleries slide back the way they came; an app swipes right back to the apps.
    // Settings pages ignore swipes (their sliders and rollers move sideways).
    if (cur == Screen::Apps && dir == LV_DIR_RIGHT) to = Screen::Eyes;
    else if (cur == Screen::Clock && (dir == LV_DIR_BOTTOM || dir == LV_DIR_RIGHT)) to = ui->clock_from_;
    else if (cur == Screen::Themes && dir == LV_DIR_LEFT) to = Screen::Eyes;
    else if (dir == LV_DIR_RIGHT &&
             (cur == Screen::AlarmSet || cur == Screen::Timer || cur == Screen::Pomodoro ||
              cur == Screen::Dice || cur == Screen::Coin || cur == Screen::TicTacToe))
        to = Screen::Apps;
    if (to == cur) return;
    ui->ctl_->PlaySfx(Sound::Pop);
    ui->Show(to);
    lv_indev_wait_release(indev);  // no click on whatever the swipe started on
}

void PetUi::SetAccent(uint32_t rgb) {
    accent_ = rgb;
    // Pages are rebuilt with the new colour. Timers are not children of the pages, so stop
    // them first; delete pages asynchronously because we may be inside one of their events.
    for (lv_timer_t** t : {&clock_timer_, &dice_timer_, &coin_timer_, &ttt_timer_, &ring_timer_}) {
        if (*t) {
            lv_timer_delete(*t);
            *t = nullptr;
        }
    }
    ttt_busy_ = false;
    theme_icons_.clear();
    for (lv_obj_t** page : {&apps_, &themes_, &tz_page_, &menu_, &clock_, &dice_, &coin_, &ttt_, &settime_, &alarmset_, &ring_, &timer_, &pomo_page_, &count_}) {
        if (*page) {
            lv_obj_delete_async(*page);
            *page = nullptr;
        }
    }
    if (current_ != Screen::Eyes) Show(current_);
}

lv_obj_t* PetUi::NewPage() {
    lv_obj_t* page = Plain(parent_);
    lv_obj_set_size(page, width_, height_);
    lv_obj_set_style_bg_color(page, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(page, lv_color_white(), 0);
    lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    return page;
}

lv_obj_t* PetUi::AddButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, int w, int h) {
    lv_obj_t* btn = lv_button_create(parent);
    StyleButton(btn, accent_, LV_OPA_20, h / 2);
    lv_obj_set_size(btn, w, h);
    lv_obj_t* label = lv_label_create(btn);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);
    if (cb) lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, this);
    return btn;
}

lv_obj_t* PetUi::AddBackButton(lv_obj_t* page, Screen target) {
    // Just an arrow: "<" on the left edge, or ">" on the right for the theme gallery
    // (it came in from the left, so the face is to the right).
    bool right = page == themes_;
    lv_obj_t* back = lv_button_create(page);
    lv_obj_remove_style_all(back);
    lv_obj_add_flag(back, LV_OBJ_FLAG_FLOATING);  // stays put on scrolling pages, out of flex
    lv_obj_set_size(back, 58, 96);
    lv_obj_align(back, right ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, right ? -6 : 6, 0);
    lv_obj_set_style_text_color(back, lv_color_white(), 0);
    lv_obj_set_style_text_opa(back, LV_OPA_80, 0);
    lv_obj_set_style_text_opa(back, LV_OPA_40, LV_STATE_PRESSED);
    lv_obj_t* arrow = lv_label_create(back);
    lv_label_set_text(arrow, right ? LV_SYMBOL_RIGHT : LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(arrow, &lv_font_montserrat_28, 0);
    lv_obj_center(arrow);
    lv_obj_set_user_data(back, reinterpret_cast<void*>(static_cast<intptr_t>(target)));
    lv_obj_add_event_cb(back, [](lv_event_t* e) {
        auto target = static_cast<Screen>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e))));
        From(e)->ctl_->PlaySfx(Sound::Pop);
        From(e)->Show(target);
    }, LV_EVENT_CLICKED, this);
    return back;
}

void PetUi::Show(Screen s) {
    Screen from = current_;
    lv_obj_t* pages[] = {apps_, themes_, tz_page_, menu_, clock_, dice_, coin_, ttt_, settime_, alarmset_, ring_, timer_, pomo_page_, count_};
    for (lv_obj_t* p : pages) {
        if (p) lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
    }
    current_ = s;
    lv_obj_t* page = nullptr;
    switch (s) {
        case Screen::Eyes:
            break;
        case Screen::Apps:
            if (!apps_) BuildApps();
            PopIn(apps_);
            page = apps_;
            break;
        case Screen::Themes:
            if (!themes_) BuildThemes();
            MarkCurrentTheme();
            PopIn(themes_);
            page = themes_;
            break;
        case Screen::Menu:
            if (!menu_) BuildMenu();
            RefreshMenu();
            page = menu_;
            break;
        case Screen::TimeZone:
            if (!tz_page_) BuildTimeZone();
            lv_roller_set_selected(tz_roller_, NearestTimeZone(ctl_->settings().tz_min), LV_ANIM_OFF);
            page = tz_page_;
            break;
        case Screen::Clock:
            if (from != Screen::Clock) clock_from_ = from == Screen::Apps ? Screen::Apps : Screen::Eyes;
            if (!clock_) BuildClock();
            lv_obj_set_user_data(clock_back_, reinterpret_cast<void*>(static_cast<intptr_t>(clock_from_)));
            UpdateClock();
            page = clock_;
            break;
        case Screen::SetTime:
            if (!settime_) BuildSetTime();
            LoadSetTime();
            page = settime_;
            break;
        case Screen::AlarmSet: {
            if (!alarmset_) BuildAlarmSet();
            auto st = ctl_->settings();
            alarm_edit_on_ = st.alarm_on;
            lv_roller_set_selected(alarm_hour_, st.alarm_hour, LV_ANIM_OFF);
            lv_roller_set_selected(alarm_min_, st.alarm_minute, LV_ANIM_OFF);
            UpdateAlarmToggle();
            page = alarmset_;
            break;
        }
        case Screen::Alarm:
            if (!ring_) BuildAlarmRing();
            lv_label_set_text(ring_msg_, ring_text_);
            ring_ticks_ = 0;
            page = ring_;
            break;
        case Screen::Timer:
            if (!timer_) BuildTimer();
            page = timer_;
            break;
        case Screen::Pomodoro:
            if (!pomo_page_) BuildPomodoro();
            UpdatePomodoroPage(lv_tick_get());
            page = pomo_page_;
            break;
        case Screen::Countdown:
            if (!count_) BuildCountdown();
            UpdateCountdown(lv_tick_get());
            page = count_;
            break;
        case Screen::Dice:
            if (!dice_) BuildDice();
            page = dice_;
            break;
        case Screen::Coin:
            if (!coin_) BuildCoin();
            page = coin_;
            break;
        case Screen::TicTacToe:
            if (!ttt_) BuildTicTacToe();
            if (game_.Over() || !ttt_busy_) TttReset();
            page = ttt_;
            break;
    }
    if (page) {
        lv_obj_remove_flag(page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(page);
    }
    ctl_->OnScreenChanged(s);
}

bool PetUi::HandleShake() {
    if (current_ == Screen::Dice) {
        RollDice();
        return true;
    }
    if (current_ == Screen::Coin) {
        FlipCoin();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- galleries

namespace {

// A gallery page: icons in a honeycomb, centred on a round screen. When there are too many
// to fit (lots of SD-card themes) the page scrolls and the icons keep their full size.
lv_obj_t* LayoutGallery(lv_obj_t* page, int count, int width, int height,
                        const std::function<lv_obj_t*(int index, int d)>& make) {
    int h = HoneycombHeight(count, kIconPitch, kIconSize);
    bool scroll = h > height - 40;
    int cy = scroll ? 60 + h / 2 : height / 2;
    auto slots = HoneycombLayout(count, kIconPitch, kIconSize, scroll ? 0 : width / 2 - 8);
    if (scroll) {
        lv_obj_add_flag(page, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(page, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(page, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_pad_bottom(page, 60, 0);
    }
    for (int i = 0; i < count; ++i) {
        const auto& sl = slots[i];
        lv_obj_t* icon = make(i, sl.d);
        lv_obj_set_pos(icon, width / 2 + sl.x - sl.d / 2, cy + sl.y - sl.d / 2);
    }
    return page;
}

lv_obj_t* RoundIcon(lv_obj_t* parent, int d, uint32_t bg) {
    lv_obj_t* icon = Plain(parent);
    lv_obj_add_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(icon, d, d);
    lv_obj_set_style_radius(icon, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(icon, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_60, LV_STATE_PRESSED);  // dims while pressed
    return icon;
}

}  // namespace

void PetUi::BuildApps() {
    apps_ = NewPage();
    LayoutGallery(apps_, kAppCount, width_, height_, [this](int i, int d) {
        lv_obj_t* icon = RoundIcon(apps_, d, kApps[i].bg);
        DrawAppIcon(icon, kApps[i].icon, d);
        lv_obj_set_user_data(icon, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_add_event_cb(icon, [](lv_event_t* e) {
            auto i = reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
            From(e)->ctl_->PlaySfx(Sound::Pop);
            From(e)->Show(kApps[i].screen);
        }, LV_EVENT_CLICKED, this);
        return icon;
    });
    AddBackButton(apps_, Screen::Eyes);
}

void PetUi::BuildThemes() {
    themes_ = NewPage();
    theme_icons_.clear();
    const auto& list = ctl_->themes();
    LayoutGallery(themes_, static_cast<int>(list.size()), width_, height_, [this, &list](int i, int d) {
        const EyeTheme& t = list[i];
        lv_obj_t* icon = RoundIcon(themes_, d, t.bg != 0 ? t.bg : 0x1C1C1E);
        lv_obj_set_style_border_color(icon, lv_color_hex(t.eye), 0);
        DrawThemeIcon(icon, t, d);
        lv_obj_set_user_data(icon, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_add_event_cb(icon, [](lv_event_t* e) {
            auto ui = From(e);
            auto i = reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_current_target_obj(e)));
            const auto& themes = ui->ctl_->themes();
            if (i < 0 || i >= static_cast<intptr_t>(themes.size())) return;
            std::string name = themes[i].name;
            // Back to the face first: changing the theme rebuilds every page (async).
            ui->Show(Screen::Eyes);
            ui->ctl_->SetThemeByName(name, true);
            ui->ctl_->PlaySfx(Sound::Sparkle);
            ui->ctl_->PostExpression(Expression::Happy, 900);
        }, LV_EVENT_CLICKED, this);
        theme_icons_.push_back(icon);
        return icon;
    });
    AddBackButton(themes_, Screen::Eyes);
}

void PetUi::ThemesChanged() {
    theme_icons_.clear();
    if (themes_) {
        lv_obj_delete_async(themes_);  // we may be inside one of its events
        themes_ = nullptr;
    }
    if (current_ == Screen::Themes) Show(Screen::Themes);
}

void PetUi::MarkCurrentTheme() {
    // The theme being worn gets a white ring; the others a faint ring in their eye colour.
    std::string current = ctl_->settings().theme;
    const auto& list = ctl_->themes();
    for (size_t i = 0; i < theme_icons_.size() && i < list.size(); ++i) {
        bool on = list[i].name == current;
        lv_obj_set_style_border_width(theme_icons_[i], on ? 5 : 2, 0);
        lv_obj_set_style_border_color(theme_icons_[i], on ? lv_color_white() : lv_color_hex(list[i].eye), 0);
        lv_obj_set_style_border_opa(theme_icons_[i], on ? LV_OPA_COVER : LV_OPA_40, 0);
    }
}

// ---------------------------------------------------------------- menu

void PetUi::BuildMenu() {
    menu_ = NewPage();
    lv_obj_add_flag(menu_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(menu_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(menu_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(menu_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(menu_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(menu_, 70, 0);
    lv_obj_set_style_pad_bottom(menu_, 120, 0);
    lv_obj_set_style_pad_row(menu_, 14, 0);
    lv_obj_set_scroll_snap_y(menu_, LV_SCROLL_SNAP_CENTER);

    lv_obj_t* title = lv_label_create(menu_);
    lv_label_set_text_fmt(title, "%s settings", ctl_->settings().name.c_str());
    lv_obj_set_style_text_color(title, lv_color_hex(accent_), 0);

    auto add_slider = [this](const char* name, int value, lv_event_cb_t cb) {
        lv_obj_t* row = Plain(menu_);
        lv_obj_set_size(row, 300, 70);
        lv_obj_t* label = lv_label_create(row);
        lv_label_set_text(label, name);
        lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_t* slider = lv_slider_create(row);
        lv_obj_set_size(slider, 260, 16);
        lv_obj_align(slider, LV_ALIGN_BOTTOM_MID, 0, -6);
        lv_slider_set_range(slider, 5, 100);
        lv_slider_set_value(slider, value, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(slider, lv_color_hex(0x333333), LV_PART_MAIN);
        lv_obj_set_style_bg_color(slider, lv_color_hex(accent_), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(slider, lv_color_white(), LV_PART_KNOB);
        lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(slider, cb, LV_EVENT_RELEASED, this);
        return slider;
    };
    bright_slider_ = add_slider("Brightness", ctl_->settings().brightness, [](lv_event_t* e) {
        auto ui = From(e);
        bool done = lv_event_get_code(e) == LV_EVENT_RELEASED;
        ui->ctl_->SetBrightness(lv_slider_get_value(ui->bright_slider_), done);
    });
    volume_slider_ = add_slider("Volume", ctl_->settings().volume, [](lv_event_t* e) {
        auto ui = From(e);
        bool done = lv_event_get_code(e) == LV_EVENT_RELEASED;
        ui->ctl_->SetVolume(lv_slider_get_value(ui->volume_slider_), done);
    });
    sound_btn_label_ = lv_obj_get_child(AddButton(menu_, "Sound", [](lv_event_t* e) {
        From(e)->ctl_->ToggleSound();
    }), 0);

    rotate_btn_label_ = lv_obj_get_child(AddButton(menu_, "Rotate", [](lv_event_t* e) {
        From(e)->ctl_->CycleRotation();
    }), 0);
    mouth_btn_label_ = lv_obj_get_child(AddButton(menu_, "Mouth", [](lv_event_t* e) {
        From(e)->ctl_->ToggleMouth();
    }), 0);
    sleep_btn_label_ = lv_obj_get_child(AddButton(menu_, "Sleep", [](lv_event_t* e) {
        From(e)->ctl_->CycleSleepMinutes();
    }), 0);
    nap_btn_label_ = lv_obj_get_child(AddButton(menu_, "Wake", [](lv_event_t* e) {
        From(e)->ctl_->CycleNapMinutes();
    }), 0);
    AddButton(menu_, "Set time", [](lv_event_t* e) { From(e)->Show(Screen::SetTime); });
    tz_btn_label_ = lv_obj_get_child(AddButton(menu_, "Time zone", [](lv_event_t* e) {
        From(e)->Show(Screen::TimeZone);
    }), 0);
    AddButton(menu_, "Wi-Fi setup", [](lv_event_t* e) { From(e)->ctl_->RequestWifiConfig(); });
#if CONFIG_PET_MUSE
    muse_forget_armed_ = false;
    muse_btn_label_ = lv_obj_get_child(AddButton(menu_, "Muse", [](lv_event_t* e) {
        PetUi* ui = From(e);
        if (!ui->ctl_->MusePaired()) {
            ui->ctl_->RequestMuse(PetController::MuseRequest::Pair);
            lv_label_set_text(ui->muse_btn_label_, "Muse: open the app");
        } else if (!ui->muse_forget_armed_) {
            ui->muse_forget_armed_ = true;
            lv_label_set_text(ui->muse_btn_label_, "Tap again to forget");
        } else {
            ui->muse_forget_armed_ = false;
            ui->ctl_->RequestMuse(PetController::MuseRequest::Forget);
            lv_label_set_text(ui->muse_btn_label_, "Muse: forgotten");
        }
    }), 0);
#endif
    AddBackButton(menu_);
}

void PetUi::RefreshMenu() {
    if (!menu_) return;
    const auto& s = ctl_->settings();
    char buf[48];
    lv_label_set_text(sound_btn_label_, s.sound ? "Sound: on" : "Sound: off");
    snprintf(buf, sizeof(buf), "Rotate: %d" LV_SYMBOL_REFRESH, s.rotation);
    lv_label_set_text(rotate_btn_label_, buf);
    lv_label_set_text(mouth_btn_label_, s.mouth ? "Mouth: on" : "Mouth: off");
    snprintf(buf, sizeof(buf), "Sleep after: %d min", s.sleep_minutes);
    lv_label_set_text(sleep_btn_label_, buf);
    if (s.nap_minutes > 0) snprintf(buf, sizeof(buf), "Wake after: %d min", s.nap_minutes);
    else snprintf(buf, sizeof(buf), "Wake after: never");
    lv_label_set_text(nap_btn_label_, buf);
    snprintf(buf, sizeof(buf), "Time zone: %s", TimeZoneLabel(s.tz_min).c_str());
    lv_label_set_text(tz_btn_label_, buf);
    lv_slider_set_value(bright_slider_, s.brightness, LV_ANIM_OFF);
    lv_slider_set_value(volume_slider_, s.volume, LV_ANIM_OFF);
#if CONFIG_PET_MUSE
    if (muse_btn_label_) {
        muse_forget_armed_ = false;
        lv_label_set_text(muse_btn_label_, ctl_->MusePaired() ? "Muse: paired" : "Muse: pair");
    }
#endif
}

// ---------------------------------------------------------------- time zone

void PetUi::BuildTimeZone() {
    tz_page_ = NewPage();
    lv_obj_t* title = lv_label_create(tz_page_);
    lv_label_set_text(title, "Time zone");
    lv_obj_set_style_text_color(title, lv_color_hex(accent_), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 50);
    std::string options;
    for (int i = 0; i < TimeZoneCount(); ++i) {
        if (i) options += "\n";
        options += TimeZoneLabel(TimeZoneOffset(i)) + "  " + TimeZoneCity(i);
    }
    tz_roller_ = MakeRoller(tz_page_, options.c_str(), 300, 0, 0, false);
    lv_roller_set_visible_row_count(tz_roller_, 4);
    lv_obj_align(tz_roller_, LV_ALIGN_CENTER, 0, 4);
    lv_obj_t* save = AddButton(tz_page_, "Save", [](lv_event_t* e) {
        auto ui = From(e);
        ui->ctl_->SetTimeZone(TimeZoneOffset(static_cast<int>(lv_roller_get_selected(ui->tz_roller_))));
        ui->ctl_->PlaySfx(Sound::Happy);
        ui->Show(Screen::Clock);  // shows the new local time
    }, 150, 56);
    lv_obj_align(save, LV_ALIGN_BOTTOM_MID, 0, -40);
    AddBackButton(tz_page_, Screen::Menu);
}

// ---------------------------------------------------------------- clock

void PetUi::BuildClock() {
    clock_ = NewPage();
    lv_obj_add_flag(clock_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(clock_, [](lv_event_t* e) { From(e)->Show(Screen::Eyes); }, LV_EVENT_CLICKED, this);

    clock_time_ = lv_label_create(clock_);
    lv_obj_set_style_text_font(clock_time_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(clock_time_, lv_color_hex(accent_), 0);
    lv_obj_set_style_transform_scale(clock_time_, 512, 0);  // 2x
    lv_obj_align(clock_time_, LV_ALIGN_CENTER, 0, -30);
    lv_obj_update_layout(clock_time_);

    clock_date_ = lv_label_create(clock_);
    lv_obj_align(clock_date_, LV_ALIGN_CENTER, 0, 60);
    clock_alarm_ = lv_label_create(clock_);
    lv_obj_set_style_text_color(clock_alarm_, lv_color_hex(0x999999), 0);
    lv_obj_align(clock_alarm_, LV_ALIGN_CENTER, 0, -150);
    clock_batt_ = lv_label_create(clock_);
    lv_obj_set_style_text_font(clock_batt_, &lv_font_montserrat_28, 0);
    lv_obj_align(clock_batt_, LV_ALIGN_CENTER, 0, 120);

    clock_back_ = AddBackButton(clock_, clock_from_);

    clock_timer_ = lv_timer_create([](lv_timer_t* t) {
        static_cast<PetUi*>(lv_timer_get_user_data(t))->UpdateClock();
    }, 1000, this);
}

void PetUi::UpdateClock() {
    if (!clock_ || current_ != Screen::Clock) return;
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    char buf[48];
    if (t.tm_year < 124) {
        lv_label_set_text(clock_time_, "--:--");
        lv_label_set_text(clock_date_, "Settings > Set time");
    } else {
        strftime(buf, sizeof(buf), "%H:%M", &t);
        lv_label_set_text(clock_time_, buf);
        strftime(buf, sizeof(buf), "%a %d %b", &t);
        lv_label_set_text(clock_date_, buf);
    }
    // Keep the 2x-scaled label centred: scale around its own centre.
    lv_obj_update_layout(clock_time_);
    lv_obj_set_style_transform_pivot_x(clock_time_, lv_obj_get_width(clock_time_) / 2, 0);
    lv_obj_set_style_transform_pivot_y(clock_time_, lv_obj_get_height(clock_time_) / 2, 0);

    auto st = ctl_->settings();
    if (st.alarm_on) {
        snprintf(buf, sizeof(buf), LV_SYMBOL_BELL " %02d:%02d", st.alarm_hour, st.alarm_minute);
        lv_label_set_text(clock_alarm_, buf);
    } else {
        lv_label_set_text(clock_alarm_, "");
    }

    int level = 0;
    bool charging = false;
    if (ctl_->Battery(level, charging)) {
        snprintf(buf, sizeof(buf), "%s %d%%%s", LV_SYMBOL_BATTERY_FULL, level, charging ? " " LV_SYMBOL_CHARGE : "");
        lv_label_set_text(clock_batt_, buf);
    }
}

// ---------------------------------------------------------------- set time

lv_obj_t* PetUi::MakeRoller(lv_obj_t* parent, const char* options, int w, int x, int y, bool big) {
    lv_obj_t* r = lv_roller_create(parent);
    // Font first: the visible row count sizes the roller from the current font.
    if (big) lv_obj_set_style_text_font(r, &lv_font_montserrat_28, 0);
    lv_roller_set_options(r, options, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r, 3);
    lv_obj_set_width(r, w);
    lv_obj_set_style_bg_color(r, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(r, lv_color_hex(0x888888), 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(accent_), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(r, LV_OPA_40, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_white(), LV_PART_SELECTED);
    lv_obj_align(r, LV_ALIGN_CENTER, x, y);
    return r;
}

void PetUi::BuildSetTime() {
    settime_ = NewPage();
    lv_obj_t* title = lv_label_create(settime_);
    lv_label_set_text(title, "Set time");
    lv_obj_set_style_text_color(title, lv_color_hex(accent_), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 46);

    auto roller = [this](const char* options, int w, int x, int y, bool big) {
        return MakeRoller(settime_, options, w, x, y, big);
    };
    // Options are built once; the largest list (minutes) is 60 * 3 chars.
    std::string hours, mins, days, years;
    char b[8];
    for (int i = 0; i < 24; ++i) snprintf(b, sizeof(b), "%s%02d", i ? "\n" : "", i), hours += b;
    for (int i = 0; i < 60; ++i) snprintf(b, sizeof(b), "%s%02d", i ? "\n" : "", i), mins += b;
    for (int i = 1; i <= 31; ++i) snprintf(b, sizeof(b), "%s%d", i > 1 ? "\n" : "", i), days += b;
    for (int i = 0; i < kYearCount; ++i) snprintf(b, sizeof(b), "%s%d", i ? "\n" : "", kFirstYear + i), years += b;
    roll_hour_ = roller(hours.c_str(), 96, -58, -58, true);
    roll_min_ = roller(mins.c_str(), 96, 58, -58, true);
    lv_obj_t* colon = lv_label_create(settime_);
    lv_label_set_text(colon, ":");
    lv_obj_set_style_text_font(colon, &lv_font_montserrat_28, 0);
    lv_obj_align(colon, LV_ALIGN_CENTER, 0, -60);
    roll_day_ = roller(days.c_str(), 70, -112, 70, false);
    roll_mon_ = roller("Jan\nFeb\nMar\nApr\nMay\nJun\nJul\nAug\nSep\nOct\nNov\nDec", 84, -18, 70, false);
    roll_year_ = roller(years.c_str(), 100, 92, 70, false);

    lv_obj_t* save = AddButton(settime_, "Save", [](lv_event_t* e) { From(e)->SaveSetTime(); }, 150, 56);
    lv_obj_align(save, LV_ALIGN_BOTTOM_MID, 0, -40);
    AddBackButton(settime_, Screen::Menu);
}

void PetUi::LoadSetTime() {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year + 1900 < kFirstYear) {  // never set: start from a sensible date
        t = {};
        t.tm_year = kFirstYear + 1 - 1900;
        t.tm_mday = 1;
        t.tm_hour = 12;
    }
    int year_idx = std::max(0, std::min(kYearCount - 1, t.tm_year + 1900 - kFirstYear));
    lv_roller_set_selected(roll_hour_, t.tm_hour, LV_ANIM_OFF);
    lv_roller_set_selected(roll_min_, t.tm_min, LV_ANIM_OFF);
    lv_roller_set_selected(roll_day_, t.tm_mday - 1, LV_ANIM_OFF);
    lv_roller_set_selected(roll_mon_, t.tm_mon, LV_ANIM_OFF);
    lv_roller_set_selected(roll_year_, year_idx, LV_ANIM_OFF);
}

void PetUi::SaveSetTime() {
    int year = kFirstYear + static_cast<int>(lv_roller_get_selected(roll_year_));
    int month = static_cast<int>(lv_roller_get_selected(roll_mon_)) + 1;
    int day = static_cast<int>(lv_roller_get_selected(roll_day_)) + 1;
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    int max_day = kDays[month - 1] + (month == 2 && leap ? 1 : 0);
    day = std::min(day, max_day);
    ctl_->SetLocalTime(year, month, day, static_cast<int>(lv_roller_get_selected(roll_hour_)),
                       static_cast<int>(lv_roller_get_selected(roll_min_)));
    ctl_->PlaySfx(Sound::Happy);
    Show(Screen::Clock);
}

// ---------------------------------------------------------------- alarm

void PetUi::UpdateAlarmToggle() {
    lv_label_set_text(alarm_toggle_label_, alarm_edit_on_ ? "Alarm: on" : "Alarm: off");
}

void PetUi::BuildAlarmSet() {
    alarmset_ = NewPage();
    lv_obj_t* title = lv_label_create(alarmset_);
    lv_label_set_text(title, LV_SYMBOL_BELL " Alarm");
    lv_obj_set_style_text_color(title, lv_color_hex(accent_), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 50);
    std::string hours, mins;
    char b[8];
    for (int i = 0; i < 24; ++i) snprintf(b, sizeof(b), "%s%02d", i ? "\n" : "", i), hours += b;
    for (int i = 0; i < 60; ++i) snprintf(b, sizeof(b), "%s%02d", i ? "\n" : "", i), mins += b;
    alarm_hour_ = MakeRoller(alarmset_, hours.c_str(), 96, -58, -40, true);
    alarm_min_ = MakeRoller(alarmset_, mins.c_str(), 96, 58, -40, true);
    // Picking a time means "I want this alarm": switch it on.
    for (lv_obj_t* r : {alarm_hour_, alarm_min_}) {
        lv_obj_add_event_cb(r, [](lv_event_t* e) {
            auto ui = From(e);
            ui->alarm_edit_on_ = true;
            ui->UpdateAlarmToggle();
        }, LV_EVENT_VALUE_CHANGED, this);
    }
    lv_obj_t* colon = lv_label_create(alarmset_);
    lv_label_set_text(colon, ":");
    lv_obj_set_style_text_font(colon, &lv_font_montserrat_28, 0);
    lv_obj_align(colon, LV_ALIGN_CENTER, 0, -42);

    lv_obj_t* toggle = AddButton(alarmset_, "", [](lv_event_t* e) {
        auto ui = From(e);
        ui->alarm_edit_on_ = !ui->alarm_edit_on_;
        ui->UpdateAlarmToggle();
    }, 220, 54);
    lv_obj_align(toggle, LV_ALIGN_CENTER, 0, 78);
    alarm_toggle_label_ = lv_obj_get_child(toggle, 0);

    lv_obj_t* save = AddButton(alarmset_, "Save", [](lv_event_t* e) {
        auto ui = From(e);
        ui->ctl_->SetAlarm(ui->alarm_edit_on_, static_cast<int>(lv_roller_get_selected(ui->alarm_hour_)),
                           static_cast<int>(lv_roller_get_selected(ui->alarm_min_)));
        ui->ctl_->PlaySfx(Sound::Happy);
        ui->Show(Screen::Clock);  // the clock shows the bell and alarm time
    }, 130, 54);
    lv_obj_align(save, LV_ALIGN_BOTTOM_MID, 0, -40);
    AddBackButton(alarmset_);
}

void PetUi::BuildAlarmRing() {
    ring_ = NewPage();
    ring_time_ = lv_label_create(ring_);
    lv_obj_set_style_text_font(ring_time_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(ring_time_, lv_color_hex(accent_), 0);
    lv_obj_align(ring_time_, LV_ALIGN_CENTER, 0, -70);
    lv_obj_t* msg = lv_label_create(ring_);
    lv_label_set_text(msg, ring_text_);
    lv_obj_set_style_text_font(msg, &lv_font_montserrat_28, 0);
    lv_obj_align(msg, LV_ALIGN_CENTER, 0, -10);
    ring_msg_ = msg;
    lv_obj_t* stop = AddButton(ring_, "Stop", [](lv_event_t* e) {
        auto ui = From(e);
        ui->ctl_->StopAlarm();
        ui->Show(Screen::Eyes);
        ui->ctl_->PostExpression(Expression::Joy, 1500);
    }, 160, 64);
    lv_obj_align(stop, LV_ALIGN_CENTER, -88, 80);
    lv_obj_t* snooze = AddButton(ring_, "Snooze", [](lv_event_t* e) {
        auto ui = From(e);
        ui->ctl_->SnoozeAlarm();
        ui->Show(Screen::Eyes);
        ui->ctl_->PostExpression(Expression::Sleepy, 2000);
    }, 160, 64);
    lv_obj_align(snooze, LV_ALIGN_CENTER, 88, 80);
    // Blink the time while ringing.
    ring_timer_ = lv_timer_create([](lv_timer_t* t) {
        auto ui = static_cast<PetUi*>(lv_timer_get_user_data(t));
        if (ui->current_ != Screen::Alarm) return;
        time_t now = time(nullptr);
        struct tm lt;
        localtime_r(&now, &lt);
        char buf[8];
        strftime(buf, sizeof(buf), "%H:%M", &lt);
        lv_label_set_text(ui->ring_time_, buf);
        lv_obj_set_style_text_opa(ui->ring_time_, (++ui->ring_ticks_ % 2) ? LV_OPA_30 : LV_OPA_COVER, 0);
    }, 500, this);
}

// ---------------------------------------------------------------- timer / stopwatch

void PetUi::BuildTimer() {
    timer_ = NewPage();
    timer_title_ = lv_label_create(timer_);
    lv_obj_set_style_text_color(timer_title_, lv_color_hex(accent_), 0);
    lv_obj_align(timer_title_, LV_ALIGN_TOP_MID, 0, 60);

    timer_time_ = lv_label_create(timer_);
    lv_obj_set_style_text_font(timer_time_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(timer_time_, lv_color_white(), 0);
    lv_obj_align(timer_time_, LV_ALIGN_CENTER, 0, -62);

    auto small = [this](const char* text, int x, lv_event_cb_t cb) {
        lv_obj_t* b = AddButton(timer_, text, cb, 104, 54);
        lv_obj_align(b, LV_ALIGN_CENTER, x, 18);
    };
    small("+1 min", -110, [](lv_event_t* e) {
        auto ui = From(e);
        ui->timer_clock_.AddMs(60000, lv_tick_get());
        ui->UpdateTimer();
    });
    small("+5 min", 0, [](lv_event_t* e) {
        auto ui = From(e);
        ui->timer_clock_.AddMs(5 * 60000, lv_tick_get());
        ui->UpdateTimer();
    });
    small("Reset", 110, [](lv_event_t* e) {
        auto ui = From(e);
        ui->timer_clock_.Reset();
        if (ui->owner_ == ClockOwner::Timer) ui->owner_ = ClockOwner::None;
        ui->UpdateTimer();
    });
    lv_obj_t* start = AddButton(timer_, "Start", [](lv_event_t* e) {
        auto ui = From(e);
        uint32_t now = lv_tick_get();
        if (ui->timer_clock_.running()) {
            ui->timer_clock_.Pause(now);
        } else {
            ui->StartClock(ClockOwner::Timer);
            return;
        }
        ui->UpdateTimer();
    }, 190, 62);
    lv_obj_align(start, LV_ALIGN_CENTER, 0, 100);
    timer_start_label_ = lv_obj_get_child(start, 0);
    AddBackButton(timer_);
    UpdateTimer();
}

void PetUi::UpdateTimer() {
    uint32_t now = lv_tick_get();
    if (!timer_ || current_ != Screen::Timer) return;
    uint32_t s = (timer_clock_.ShownMs(now) + (timer_clock_.countdown() ? 999 : 0)) / 1000;
    char buf[16];
    if (s >= 3600) snprintf(buf, sizeof(buf), "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    lv_label_set_text(timer_time_, buf);
    lv_label_set_text(timer_title_, timer_clock_.countdown() ? "Timer" : "Stopwatch");
    lv_label_set_text(timer_start_label_, timer_clock_.running() ? "Pause" : "Start");
}

// ---------------------------------------------------------------- pomodoro

namespace {
constexpr int kPomoPresets[3][2] = {{30, 10}, {40, 10}, {50, 10}};
void FormatMmSs(char* buf, size_t n, uint32_t ms, bool round_up) {
    uint32_t s = (ms + (round_up ? 999 : 0)) / 1000;
    if (s >= 3600) snprintf(buf, n, "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(buf, n, "%02u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
}
}  // namespace

void PetUi::BuildPomodoro() {
    pomo_page_ = NewPage();
    lv_obj_t* title = lv_label_create(pomo_page_);
    lv_label_set_text(title, "Pomodoro");
    lv_obj_set_style_text_color(title, lv_color_hex(accent_), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 52);
    for (int i = 0; i < 3; ++i) {
        char label[8];
        snprintf(label, sizeof(label), "%d/%d", kPomoPresets[i][0], kPomoPresets[i][1]);
        lv_obj_t* b = AddButton(pomo_page_, label, [](lv_event_t* e) {
            auto ui = From(e);
            int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_target_obj(e))));
            if (ui->pomo_.running()) return;  // pause/reset first
            ui->pomo_.SetPreset(kPomoPresets[idx][0], kPomoPresets[idx][1]);
            ui->ctl_->PlaySfx(Sound::Pop);
            ui->UpdatePomodoroPage(lv_tick_get());
        }, 108, 54);
        lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_align(b, LV_ALIGN_CENTER, (i - 1) * 116, -100);
        pomo_presets_[i] = b;
    }
    pomo_time_ = lv_label_create(pomo_page_);
    lv_obj_set_style_text_font(pomo_time_, &lv_font_montserrat_48, 0);
    lv_obj_align(pomo_time_, LV_ALIGN_CENTER, 0, -18);
    pomo_phase_ = lv_label_create(pomo_page_);
    lv_obj_set_style_text_color(pomo_phase_, lv_color_hex(0xAAAAAA), 0);
    lv_obj_align(pomo_phase_, LV_ALIGN_CENTER, 0, 34);

    lv_obj_t* start = AddButton(pomo_page_, "Start", [](lv_event_t* e) {
        auto ui = From(e);
        uint32_t now = lv_tick_get();
        if (ui->pomo_.running()) {
            ui->pomo_.Pause(now);
            ui->UpdatePomodoroPage(now);
        } else {
            ui->StartClock(ClockOwner::Pomodoro);
        }
    }, 150, 60);
    lv_obj_align(start, LV_ALIGN_CENTER, -62, 105);
    pomo_start_label_ = lv_obj_get_child(start, 0);
    lv_obj_t* reset = AddButton(pomo_page_, "Reset", [](lv_event_t* e) {
        auto ui = From(e);
        ui->pomo_.Reset();
        if (ui->owner_ == ClockOwner::Pomodoro) ui->owner_ = ClockOwner::None;
        ui->UpdatePomodoroPage(lv_tick_get());
    }, 110, 60);
    lv_obj_align(reset, LV_ALIGN_CENTER, 85, 105);
    AddBackButton(pomo_page_);
}

void PetUi::UpdatePomodoroPage(uint32_t now) {
    if (!pomo_page_ || current_ != Screen::Pomodoro) return;
    char buf[32];
    FormatMmSs(buf, sizeof(buf), pomo_.RemainingMs(now), true);
    lv_label_set_text(pomo_time_, buf);
    bool focus = pomo_.phase() == Pomodoro::Phase::Focus;
    snprintf(buf, sizeof(buf), focus ? "Focus - round %d" : "Break - round %d", pomo_.round());
    lv_label_set_text(pomo_phase_, buf);
    lv_label_set_text(pomo_start_label_, pomo_.running() ? "Pause" : "Start");
    for (int i = 0; i < 3; ++i) {
        bool sel = pomo_.focus_min() == kPomoPresets[i][0] && pomo_.break_min() == kPomoPresets[i][1];
        lv_obj_set_style_bg_opa(pomo_presets_[i], sel ? LV_OPA_70 : LV_OPA_20, 0);
    }
}

// ---------------------------------------------------------------- countdown screen

void PetUi::BuildCountdown() {
    count_ = NewPage();
    count_title_ = lv_label_create(count_);
    lv_obj_set_style_text_font(count_title_, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(count_title_, lv_color_hex(accent_), 0);
    lv_obj_align(count_title_, LV_ALIGN_CENTER, 0, -110);
    count_time_ = lv_label_create(count_);
    lv_obj_set_style_text_font(count_time_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_transform_scale(count_time_, 640, 0);  // 2.5x
    lv_obj_align(count_time_, LV_ALIGN_CENTER, 0, 10);

    // Icon-only round buttons along the bottom: pause/resume and stop.
    auto icon = [this](const char* symbol, int x, lv_event_cb_t cb) {
        lv_obj_t* b = AddButton(count_, symbol, cb, 84, 84);
        lv_obj_t* label = lv_obj_get_child(b, 0);
        lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
        lv_obj_align(b, LV_ALIGN_CENTER, x, 140);
        return label;
    };
    count_pause_label_ = icon(LV_SYMBOL_PAUSE, -56, [](lv_event_t* e) { From(e)->TogglePause(); });
    icon(LV_SYMBOL_STOP, 56, [](lv_event_t* e) { From(e)->StopClock(); });
}

void PetUi::UpdateCountdown(uint32_t now) {
    if (!count_ || current_ != Screen::Countdown) return;
    char buf[32];
    bool final30 = false, running = false;
    if (owner_ == ClockOwner::Pomodoro) {
        uint32_t rem = pomo_.RemainingMs(now);
        running = pomo_.running();
        final30 = rem <= 30000;
        FormatMmSs(buf, sizeof(buf), rem, true);
        lv_label_set_text(count_time_, buf);
        char title[32];
        snprintf(title, sizeof(title), pomo_.phase() == Pomodoro::Phase::Focus ? "Focus - round %d" : "Break",
                 pomo_.round());
        lv_label_set_text(count_title_, static_cast<int32_t>(now - banner_until_ms_) < 0 ? banner_text_ : title);
    } else {
        uint32_t shown = timer_clock_.ShownMs(now);
        running = timer_clock_.running();
        final30 = timer_clock_.countdown() && shown <= 30000;
        FormatMmSs(buf, sizeof(buf), shown, timer_clock_.countdown());
        lv_label_set_text(count_time_, buf);
        lv_label_set_text(count_title_, timer_clock_.countdown() ? "Timer" : "Stopwatch");
    }
    // The final 30 s are drawn in the accent colour; a paused clock is dimmed.
    lv_obj_set_style_text_color(count_time_, final30 ? lv_color_hex(accent_) : lv_color_white(), 0);
    lv_obj_set_style_text_opa(count_time_, running ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_label_set_text(count_pause_label_, running ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_obj_update_layout(count_time_);
    lv_obj_set_style_transform_pivot_x(count_time_, lv_obj_get_width(count_time_) / 2, 0);
    lv_obj_set_style_transform_pivot_y(count_time_, lv_obj_get_height(count_time_) / 2, 0);
}

void PetUi::DebugClock(const std::string& cmd) {
    uint32_t now = lv_tick_get();
    int n = 0;
    if (sscanf(cmd.c_str(), "timer %d", &n) == 1 && n > 0) {
        timer_clock_.Reset();
        timer_clock_.AddMs(static_cast<uint32_t>(n) * 1000, now);
        StartClock(ClockOwner::Timer);
    } else if (sscanf(cmd.c_str(), "pomo %d", &n) == 1 && n >= 0 && n < 3) {
        pomo_.Reset();
        pomo_.SetPreset(kPomoPresets[n][0], kPomoPresets[n][1]);
        StartClock(ClockOwner::Pomodoro);
    } else if (cmd == "pause") {
        TogglePause();
    } else if (cmd == "stop") {
        StopClock();
    }
}

void PetUi::StartClock(ClockOwner owner) {
    uint32_t now = lv_tick_get();
    // One clock at a time on the big screen: starting one stops the other.
    if (owner == ClockOwner::Timer) {
        pomo_.Reset();
        timer_clock_.Start(now);
    } else {
        timer_clock_.Reset();
        pomo_.Start(now);
    }
    owner_ = owner;
    ctl_->PlaySfx(Sound::Pop);
    Show(Screen::Countdown);
}

void PetUi::StopClock() {
    timer_clock_.Reset();
    pomo_.Reset();
    owner_ = ClockOwner::None;
    ctl_->PlaySfx(Sound::Pop);
    Show(Screen::Eyes);
}

void PetUi::TogglePause() {
    uint32_t now = lv_tick_get();
    if (owner_ == ClockOwner::Timer) {
        if (timer_clock_.running()) timer_clock_.Pause(now);
        else timer_clock_.Start(now);
    } else if (owner_ == ClockOwner::Pomodoro) {
        if (pomo_.running()) pomo_.Pause(now);
        else pomo_.Start(now);
    }
    ctl_->PlaySfx(Sound::Pop);
    UpdateCountdown(now);
}

void PetUi::TickClocks() {
    uint32_t now = lv_tick_get();
    if (timer_clock_.CheckFinished(now)) {
        if (owner_ == ClockOwner::Timer) owner_ = ClockOwner::None;
        SetRingMessage(LV_SYMBOL_BELL "  Time's up!  " LV_SYMBOL_BELL);
        ctl_->RingNow();
    }
    if (pomo_.Update(now)) {
        bool brk = pomo_.phase() == Pomodoro::Phase::Break;
        banner_text_ = brk ? "Break time!" : "Back to focus!";
        banner_until_ms_ = now + 5000;
        ctl_->PlaySfx(Sound::Alarm);
    }
    // While a clock is on (running or paused) the big countdown replaces the face.
    if (owner_ != ClockOwner::None && current_ == Screen::Eyes) {
        Show(Screen::Countdown);
    } else if (owner_ == ClockOwner::None && current_ == Screen::Countdown) {
        Show(Screen::Eyes);
    }

    UpdateTimer();
    UpdatePomodoroPage(now);
    UpdateCountdown(now);
}

// ---------------------------------------------------------------- dice

void PetUi::BuildDice() {
    dice_ = NewPage();
    die_ = Plain(dice_);
    lv_obj_set_size(die_, 180, 180);
    lv_obj_set_style_radius(die_, 32, 0);
    lv_obj_set_style_bg_color(die_, lv_color_hex(accent_), 0);
    lv_obj_set_style_bg_opa(die_, LV_OPA_COVER, 0);
    lv_obj_align(die_, LV_ALIGN_CENTER, 0, -30);
    lv_obj_add_flag(die_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(die_, [](lv_event_t* e) { From(e)->RollDice(); }, LV_EVENT_CLICKED, this);
    for (int i = 0; i < 7; ++i) {
        pips_[i] = Plain(die_);
        lv_obj_set_size(pips_[i], 34, 34);
        lv_obj_set_style_radius(pips_[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(pips_[i], lv_color_black(), 0);
        lv_obj_set_style_bg_opa(pips_[i], LV_OPA_COVER, 0);
        lv_obj_set_pos(pips_[i], kPipXY[i][0] - 17, kPipXY[i][1] - 17);
    }
    dice_label_ = lv_label_create(dice_);
    lv_label_set_text(dice_label_, "Shake or tap to roll");
    lv_obj_align(dice_label_, LV_ALIGN_CENTER, 0, 95);
    AddBackButton(dice_);
    SetDiceFace(1 + esp_random() % 6);
}

void PetUi::SetDiceFace(int face) {
    for (int i = 0; i < 7; ++i) {
        bool on = kFacePips[face] & (1 << (6 - i));
        if (on) lv_obj_remove_flag(pips_[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(pips_[i], LV_OBJ_FLAG_HIDDEN);
    }
}

void PetUi::RollDice() {
    if (dice_timer_) return;  // already rolling
    dice_ticks_ = 0;
    lv_label_set_text(dice_label_, "Rolling...");
    ctl_->PlaySfx(Sound::Dizzy);
    dice_timer_ = lv_timer_create([](lv_timer_t* t) {
        auto ui = static_cast<PetUi*>(lv_timer_get_user_data(t));
        int face = 1 + esp_random() % 6;
        ui->SetDiceFace(face);
        lv_obj_set_style_transform_rotation(ui->die_, (ui->dice_ticks_ % 2) ? 120 : -120, 0);
        if (++ui->dice_ticks_ >= 12) {
            lv_obj_set_style_transform_rotation(ui->die_, 0, 0);
            char buf[32];
            snprintf(buf, sizeof(buf), "You rolled %d!", face);
            lv_label_set_text(ui->dice_label_, buf);
            ui->ctl_->PlaySfx(Sound::Pop);
            lv_timer_delete(t);
            ui->dice_timer_ = nullptr;
        }
    }, 70, this);
    lv_obj_set_style_transform_pivot_x(die_, 90, 0);
    lv_obj_set_style_transform_pivot_y(die_, 90, 0);
}

// ---------------------------------------------------------------- coin

void PetUi::BuildCoin() {
    coin_ = NewPage();
    coin_disc_ = Plain(coin_);
    lv_obj_set_size(coin_disc_, 200, 200);
    lv_obj_set_style_radius(coin_disc_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(coin_disc_, lv_color_hex(accent_), 0);
    lv_obj_set_style_bg_opa(coin_disc_, LV_OPA_COVER, 0);
    lv_obj_align(coin_disc_, LV_ALIGN_CENTER, 0, -30);
    lv_obj_add_flag(coin_disc_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(coin_disc_, [](lv_event_t* e) { From(e)->FlipCoin(); }, LV_EVENT_CLICKED, this);
    coin_face_ = lv_label_create(coin_disc_);
    lv_obj_set_style_text_font(coin_face_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(coin_face_, lv_color_black(), 0);
    lv_label_set_text(coin_face_, "H");
    lv_obj_center(coin_face_);
    coin_label_ = lv_label_create(coin_);
    lv_label_set_text(coin_label_, "Shake or tap to flip");
    lv_obj_align(coin_label_, LV_ALIGN_CENTER, 0, 95);
    AddBackButton(coin_);
}

void PetUi::FlipCoin() {
    if (coin_timer_) return;
    coin_ticks_ = 0;
    coin_heads_ = esp_random() & 1;
    lv_label_set_text(coin_label_, "Flipping...");
    ctl_->PlaySfx(Sound::Pop);
    coin_timer_ = lv_timer_create([](lv_timer_t* t) {
        auto ui = static_cast<PetUi*>(lv_timer_get_user_data(t));
        // Squash the disc horizontally to fake a 3D flip; swap the face at each edge-on moment.
        static const int kWidths[] = {200, 140, 60, 10, 60, 140};
        int phase = ui->coin_ticks_ % 6;
        lv_obj_set_width(ui->coin_disc_, kWidths[phase]);
        lv_obj_align(ui->coin_disc_, LV_ALIGN_CENTER, 0, -30);
        if (phase == 3) lv_label_set_text(ui->coin_face_, (ui->coin_ticks_ / 6) % 2 ? "H" : "T");
        if (++ui->coin_ticks_ >= 6 * 5) {
            lv_obj_set_width(ui->coin_disc_, 200);
            lv_obj_align(ui->coin_disc_, LV_ALIGN_CENTER, 0, -30);
            lv_label_set_text(ui->coin_face_, ui->coin_heads_ ? "H" : "T");
            lv_label_set_text(ui->coin_label_, ui->coin_heads_ ? "Heads!" : "Tails!");
            ui->ctl_->PlaySfx(Sound::Happy);
            lv_timer_delete(t);
            ui->coin_timer_ = nullptr;
        }
    }, 40, this);
}

// ---------------------------------------------------------------- tic-tac-toe

void PetUi::BuildTicTacToe() {
    ttt_ = NewPage();
    constexpr int kCell = 96, kGap = 10;
    int grid = kCell * 3 + kGap * 2;
    int x0 = (width_ - grid) / 2, y0 = (height_ - grid) / 2 - 10;
    for (int i = 0; i < 9; ++i) {
        lv_obj_t* cell = lv_button_create(ttt_);
        StyleButton(cell, accent_, LV_OPA_10, 18);
        lv_obj_set_size(cell, kCell, kCell);
        lv_obj_set_pos(cell, x0 + (i % 3) * (kCell + kGap), y0 + (i / 3) * (kCell + kGap));
        lv_obj_set_user_data(cell, reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_t* mark = lv_label_create(cell);
        lv_obj_set_style_text_font(mark, &lv_font_montserrat_48, 0);
        lv_label_set_text(mark, "");
        lv_obj_center(mark);
        lv_obj_add_event_cb(cell, [](lv_event_t* e) {
            auto ui = From(e);
            int idx = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(lv_event_get_target_obj(e))));
            if (ui->game_.Over()) {
                ui->TttReset();
                return;
            }
            if (ui->ttt_busy_ || !ui->game_.Play(idx, Cell::Player)) return;
            ui->ctl_->PlaySfx(Sound::Pop);
            ui->TttRedraw();
            ui->TttFinishIfOver();
            if (!ui->game_.Over()) {
                ui->ttt_busy_ = true;
                lv_label_set_text(ui->ttt_status_, "Hmm...");
                ui->ttt_timer_ = lv_timer_create([](lv_timer_t* t) {
                    auto u = static_cast<PetUi*>(lv_timer_get_user_data(t));
                    lv_timer_delete(t);
                    u->ttt_timer_ = nullptr;
                    u->TttBotMove();
                }, 550, ui);
            }
        }, LV_EVENT_CLICKED, this);
        ttt_cells_[i] = cell;
    }
    ttt_status_ = lv_label_create(ttt_);
    lv_obj_align(ttt_status_, LV_ALIGN_TOP_MID, 0, 34);
    AddBackButton(ttt_);
}

void PetUi::TttReset() {
    game_.Reset();
    ttt_busy_ = false;
    ttt_player_starts_ = !ttt_player_starts_;
    TttRedraw();
    if (ttt_player_starts_) {
        lv_label_set_text(ttt_status_, "Your turn (X)");
    } else {
        lv_label_set_text(ttt_status_, "I'll start!");
        TttBotMove();
    }
}

void PetUi::TttRedraw() {
    const auto& b = game_.board();
    auto line = game_.WinningLine();
    for (int i = 0; i < 9; ++i) {
        lv_obj_t* mark = lv_obj_get_child(ttt_cells_[i], 0);
        lv_label_set_text(mark, b[i] == Cell::Player ? "X" : (b[i] == Cell::Bot ? "O" : ""));
        lv_obj_set_style_text_color(mark, b[i] == Cell::Bot ? lv_color_hex(accent_) : lv_color_white(), 0);
        bool win = line[0] == i || line[1] == i || line[2] == i;
        lv_obj_set_style_bg_opa(ttt_cells_[i], win ? LV_OPA_50 : LV_OPA_10, 0);
    }
}

void PetUi::TttBotMove() {
    ttt_busy_ = false;
    if (game_.Over()) return;
    game_.Play(game_.BestBotMove(Rand01()), Cell::Bot);
    TttRedraw();
    TttFinishIfOver();
    if (!game_.Over()) lv_label_set_text(ttt_status_, "Your turn (X)");
}

void PetUi::TttFinishIfOver() {
    if (!game_.Over()) return;
    Cell w = game_.Winner();
    if (w == Cell::Bot) {
        lv_label_set_text(ttt_status_, "I win! Tap to replay");
        ctl_->OnGameResult(Stimulus::GameBotWon);
    } else if (w == Cell::Player) {
        lv_label_set_text(ttt_status_, "You win! Tap to replay");
        ctl_->OnGameResult(Stimulus::GameBotLost);
    } else {
        lv_label_set_text(ttt_status_, "Draw! Tap to replay");
        ctl_->OnGameResult(Stimulus::GameDraw);
    }
}

// ---- Muse pairing prompt -------------------------------------------------------------

namespace {
constexpr int kPairDisc = 200;  // diameter of the Confirm disc
}  // namespace

void PetUi::ShowPairPrompt(bool show, std::function<void(int64_t)> on_confirm, std::function<void()> on_dismiss) {
    if (!show) {
        if (pair_prompt_) {
            lv_obj_delete_async(pair_prompt_);  // may be called from the prompt's own event
            pair_prompt_ = nullptr;
        }
        pair_confirm_ = nullptr;
        pair_dismiss_ = nullptr;
        pair_pressed_us_ = 0;
        return;
    }
    pair_confirm_ = std::move(on_confirm);
    pair_dismiss_ = std::move(on_dismiss);
    if (pair_prompt_) return;

    // Full-screen dimmer: takes every touch so nothing reaches the screen below.
    lv_obj_t* ov = lv_obj_create(lv_layer_top());
    pair_prompt_ = ov;
    lv_obj_remove_style_all(ov);
    lv_obj_set_size(ov, width_, height_);
    lv_obj_center(ov);
    lv_obj_set_style_bg_color(ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_80, 0);
    lv_obj_add_flag(ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ov, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(ov, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ov, PairPromptCb, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(ov, PairPromptCb, LV_EVENT_CLICKED, this);
    lv_obj_add_event_cb(ov, PairPromptCb, LV_EVENT_GESTURE, this);

    lv_obj_t* title = lv_label_create(ov);
    lv_label_set_text(title, "Pair with Muse");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -kPairDisc / 2 - 40);

    // The Confirm disc: an accent ring around a soft fill. Not clickable itself, so the
    // overlay sees every tap and decides from its position.
    lv_obj_t* disc = lv_obj_create(ov);
    lv_obj_remove_style_all(disc);
    lv_obj_set_size(disc, kPairDisc, kPairDisc);
    lv_obj_center(disc);
    lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(disc, lv_color_hex(accent_), 0);
    lv_obj_set_style_bg_opa(disc, LV_OPA_30, 0);
    lv_obj_set_style_border_color(disc, lv_color_hex(accent_), 0);
    lv_obj_set_style_border_width(disc, 6, 0);
    lv_obj_remove_flag(disc, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* label = lv_label_create(disc);
    lv_label_set_text(label, "Tap to\npair");
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);

    lv_obj_t* hint = lv_label_create(ov);
    lv_label_set_text(hint, "Swipe to hide");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x9A9A9A), 0);
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, kPairDisc / 2 + 36);
}

void PetUi::ShowTalkText(const std::string& text) {
    if (!talk_bubble_) {
        // Bottom of the round screen: 320 px wide fits the circle down to ~45 px above the
        // edge; it grows upwards with the text (a caption page is 3 lines of ~20 chars).
        talk_bubble_ = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(talk_bubble_);
        lv_obj_set_size(talk_bubble_, 320, LV_SIZE_CONTENT);
        lv_obj_align(talk_bubble_, LV_ALIGN_BOTTOM_MID, 0, -52);
        lv_obj_set_style_bg_color(talk_bubble_, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(talk_bubble_, LV_OPA_80, 0);
        lv_obj_set_style_radius(talk_bubble_, 24, 0);
        lv_obj_set_style_border_width(talk_bubble_, 2, 0);
        lv_obj_set_style_border_opa(talk_bubble_, LV_OPA_70, 0);
        lv_obj_set_style_pad_hor(talk_bubble_, 16, 0);
        lv_obj_set_style_pad_ver(talk_bubble_, 10, 0);
        lv_obj_remove_flag(talk_bubble_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(talk_bubble_, LV_OBJ_FLAG_SCROLLABLE);
        talk_label_ = lv_label_create(talk_bubble_);
        lv_obj_set_width(talk_label_, lv_pct(100));
        lv_label_set_long_mode(talk_label_, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(talk_label_, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(talk_label_, lv_color_white(), 0);
        lv_obj_set_style_text_align(talk_label_, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_set_style_border_color(talk_bubble_, lv_color_hex(accent_), 0);
    lv_label_set_text(talk_label_, text.c_str());
    lv_obj_remove_flag(talk_bubble_, LV_OBJ_FLAG_HIDDEN);
}

void PetUi::HideTalkText() {
    if (talk_bubble_) lv_obj_add_flag(talk_bubble_, LV_OBJ_FLAG_HIDDEN);
}

bool PetUi::TalkTextShown() const {
    return talk_bubble_ && !lv_obj_has_flag(talk_bubble_, LV_OBJ_FLAG_HIDDEN);
}

void PetUi::PairPromptCb(lv_event_t* e) {
    auto* ui = static_cast<PetUi*>(lv_event_get_user_data(e));
    if (!ui->pair_prompt_) return;
    lv_indev_t* indev = lv_indev_active();
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        ui->pair_pressed_us_ = esp_timer_get_time();
        return;
    }
    if (lv_event_get_code(e) == LV_EVENT_GESTURE) {
        if (indev) lv_indev_wait_release(indev);
        auto dismiss = ui->pair_dismiss_;
        ui->ShowPairPrompt(false);
        if (dismiss) dismiss();
        return;
    }
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t a;
    lv_obj_get_coords(ui->pair_prompt_, &a);
    int dx = p.x - (a.x1 + a.x2) / 2;
    int dy = p.y - (a.y1 + a.y2) / 2;
    int reach = kPairDisc / 2 + std::max(ui->width_, ui->height_) / 10;
    if (dx * dx + dy * dy > reach * reach) return;  // outside the disc: nothing
    auto confirm = ui->pair_confirm_;
    if (confirm && ui->pair_pressed_us_) confirm(ui->pair_pressed_us_);
}

}  // namespace pet
