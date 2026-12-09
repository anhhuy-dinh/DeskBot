#include "pet_display.h"

#include <esp_log.h>

#include <cstring>

#include "jpg/image_to_jpeg.h"


#define TAG "PetDisplay"

namespace pet {
namespace {

// The CO5300 panel needs partial-refresh areas aligned to even coordinates.
void RounderCb(lv_event_t* e) {
    auto area = static_cast<lv_area_t*>(lv_event_get_param(e));
    area->x1 = (area->x1 >> 1) << 1;
    area->y1 = (area->y1 >> 1) << 1;
    area->x2 = ((area->x2 >> 1) << 1) + 1;
    area->y2 = ((area->y2 >> 1) << 1) + 1;
}

}  // namespace

PetDisplay::PetDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                       int width, int height)
    : SpiLcdDisplay(panel_io, panel, width, height, 0, 0, false, false, false, true) {}

void PetDisplay::SetupUI() {
    if (IsSetupUICalled()) return;
    SpiLcdDisplay::SetupUI();  // builds xiaozhi's widgets; we hide them below
    {
        DisplayLockGuard lock(this);
        lv_display_add_event_cb(display_, RounderCb, LV_EVENT_INVALIDATE_AREA, nullptr);
        screen_ = lv_screen_active();
        lv_obj_set_style_bg_color(screen_, lv_color_black(), 0);
        if (container_) lv_obj_add_flag(container_, LV_OBJ_FLAG_HIDDEN);

        eyes_.Create(screen_, width_, height_);

        toast_ = lv_label_create(screen_);
        // No explicit font: inherit the screen font, which xiaozhi swaps (and frees the
        // old one) when assets load.
        lv_obj_set_style_text_color(toast_, lv_color_white(), 0);
        lv_obj_set_style_text_align(toast_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(toast_, width_ * 7 / 10);
        lv_label_set_long_mode(toast_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_align(toast_, LV_ALIGN_BOTTOM_MID, 0, -60);
        lv_obj_add_flag(toast_, LV_OBJ_FLAG_HIDDEN);
        toast_timer_ = lv_timer_create(ToastTimerCb, 3000, this);
        lv_timer_pause(toast_timer_);
    }
    ESP_LOGI(TAG, "Pet UI ready");
    if (on_ui_ready_) on_ui_ready_();
}

bool PetDisplay::SetEmotion(const char* emotion) {
    if (emotion == nullptr || !eyes_.root()) return false;
    Expression e = ExpressionFromName(emotion);
    DisplayLockGuard lock(this);
    // "neutral" from xiaozhi means "nothing special": let the mood engine decide.
    if (e != Expression::Neutral) eyes_.React(e, 5000);
    return true;
}

void PetDisplay::SetChatMessage(const char* role, const char* content) {
    // The pet has no chat transcript; system messages show as short toasts.
    if (role && content && content[0] && std::strcmp(role, "system") == 0 && eyes_.root()) {
        ESP_LOGI(TAG, "system: %s", content);
        // Skip the boot "board/version" banner; show real messages (e.g. Wi-Fi setup hints).
        if (std::strchr(content, ' ') != nullptr) ShowNotification(content, 15000);
    }
}

void PetDisplay::ShowNotification(const std::string& notification, int duration_ms) {
    ShowNotification(notification.c_str(), duration_ms);
}

void PetDisplay::ShowNotification(const char* notification, int duration_ms) {
    if (toast_ == nullptr || notification == nullptr) return;
    DisplayLockGuard lock(this);
    lv_label_set_text(toast_, notification);
    lv_obj_remove_flag(toast_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(toast_);
    lv_timer_set_period(toast_timer_, duration_ms > 0 ? duration_ms : 3000);
    lv_timer_reset(toast_timer_);
    lv_timer_resume(toast_timer_);
}

void PetDisplay::ToastTimerCb(lv_timer_t* t) {
    auto self = static_cast<PetDisplay*>(lv_timer_get_user_data(t));
    lv_obj_add_flag(self->toast_, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(t);
}

void PetDisplay::SetRotationCw(int degrees) {
    // lv_draw_sw_rotate's "90" turns the image counter-clockwise, so a clockwise user
    // rotation maps to the opposite LVGL value. Touch points are rotated by LVGL too.
    lv_display_rotation_t r = LV_DISPLAY_ROTATION_0;
    switch (((degrees % 360) + 360) % 360) {
        case 90: r = LV_DISPLAY_ROTATION_270; break;
        case 180: r = LV_DISPLAY_ROTATION_180; break;
        case 270: r = LV_DISPLAY_ROTATION_90; break;
        default: break;
    }
    DisplayLockGuard lock(this);
    lv_display_set_rotation(display_, r);
    lv_obj_invalidate(lv_screen_active());
}

bool PetDisplay::SnapshotToJpeg(std::string& jpeg_data, int quality) {
    DisplayLockGuard lock(this);
    lv_draw_buf_t* buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
    if (buf == nullptr) return false;
    jpeg_data.clear();
    bool ok = image_to_jpeg_cb(
        static_cast<uint8_t*>(buf->data), buf->data_size, buf->header.w, buf->header.h,
        V4L2_PIX_FMT_RGB565, quality,
        [](void* arg, size_t, const void* data, size_t len) -> size_t {
            if (data && len) static_cast<std::string*>(arg)->append(static_cast<const char*>(data), len);
            return len;
        },
        &jpeg_data);
    lv_draw_buf_destroy(buf);
    return ok;
}

void PetDisplay::SetStatus(const char* status) {
    if (status) ESP_LOGD(TAG, "status: %s", status);
}

void PetDisplay::SetPowerSaveMode(bool on) {
    // Sleep is driven by the pet mood engine; nothing to do for xiaozhi's power-save hook.
    (void)on;
}

}  // namespace pet
