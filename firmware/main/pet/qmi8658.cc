#include "qmi8658.h"

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <sys/time.h>

#include <ctime>

#define TAG "Qmi8658"

namespace pet {
namespace {
constexpr uint8_t kWhoAmI = 0x00;
constexpr uint8_t kCtrl1 = 0x02;
constexpr uint8_t kCtrl2 = 0x03;
constexpr uint8_t kCtrl3 = 0x04;
constexpr uint8_t kCtrl7 = 0x08;
constexpr uint8_t kAxL = 0x35;
constexpr uint8_t kReset = 0x60;
constexpr float kAccelLsbPerG = 8192.0f;  // ±4 g
constexpr float kGyroLsbPerDps = 64.0f;   // ±512 dps

int16_t Le16(const uint8_t* p) { return static_cast<int16_t>(p[0] | (p[1] << 8)); }
uint8_t Bcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }
int FromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
constexpr int kI2cTimeoutMs = 50;

// xiaozhi's I2cDevice helpers abort on any bus error; sensors here must fail soft instead.
bool Rd(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t* buf, size_t len) {
    return i2c_master_transmit_receive(dev, &reg, 1, buf, len, kI2cTimeoutMs) == ESP_OK;
}
bool Wr(i2c_master_dev_handle_t dev, uint8_t reg, const uint8_t* buf, size_t len) {
    uint8_t tmp[16];
    if (len + 1 > sizeof(tmp)) return false;
    tmp[0] = reg;
    for (size_t i = 0; i < len; ++i) tmp[i + 1] = buf[i];
    return i2c_master_transmit(dev, tmp, len + 1, kI2cTimeoutMs) == ESP_OK;
}
bool Wr1(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t v) { return Wr(dev, reg, &v, 1); }
}  // namespace

bool Qmi8658::Init() {
    uint8_t id = 0;
    if (!Rd(i2c_device_, kWhoAmI, &id, 1) || id != 0x05) {
        ESP_LOGE(TAG, "Unexpected WHO_AM_I 0x%02x", id);
        return false;
    }
    Wr1(i2c_device_, kReset, 0xB0);
    vTaskDelay(pdMS_TO_TICKS(20));
    bool ok = Wr1(i2c_device_, kCtrl1, 0x40) &&             // register auto-increment, little endian
              Wr1(i2c_device_, kCtrl2, (1 << 4) | 0x06) &&  // accel ±4 g, 117.5 Hz
              Wr1(i2c_device_, kCtrl3, (5 << 4) | 0x06) &&  // gyro ±512 dps, 117.5 Hz
              Wr1(i2c_device_, kCtrl7, 0x03);               // enable accel + gyro
    if (!ok) {
        ESP_LOGE(TAG, "QMI8658 config failed");
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(30));
    ok_ = true;
    ESP_LOGI(TAG, "QMI8658 ready");
    return true;
}

bool Qmi8658::Read(ImuSample& s) {
    if (!ok_) return false;
    uint8_t b[12];
    if (!Rd(i2c_device_, kAxL, b, sizeof(b))) return false;
    s.ax = Le16(b + 0) / kAccelLsbPerG;
    s.ay = Le16(b + 2) / kAccelLsbPerG;
    s.az = Le16(b + 4) / kAccelLsbPerG;
    s.gx = Le16(b + 6) / kGyroLsbPerDps;
    s.gy = Le16(b + 8) / kGyroLsbPerDps;
    s.gz = Le16(b + 10) / kGyroLsbPerDps;
    return true;
}

void Qmi8658::Dump() {
    uint8_t ctrl[9] = {}, data[14] = {}, status0 = 0;
    if (!Rd(i2c_device_, 0x00, ctrl, sizeof(ctrl)) || !Rd(i2c_device_, 0x33, data, sizeof(data)) ||
        !Rd(i2c_device_, 0x2E, &status0, 1)) {
        printf("IMU read failed\n");
        return;
    }
    printf("IMU ctrl:");
    for (uint8_t v : ctrl) printf(" %02x", v);
    printf(" status0=%02x data:", status0);
    for (uint8_t v : data) printf(" %02x", v);
    printf("\n");
}

bool Pcf85063::LoadSystemTime() {
    uint8_t r[7];
    if (!Rd(i2c_device_, 0x04, r, sizeof(r))) {  // seconds..years
        ESP_LOGW("Pcf85063", "RTC not responding");
        return false;
    }
    if (r[0] & 0x80) {             // OS flag: oscillator stopped, time invalid
        ESP_LOGW("Pcf85063", "RTC time invalid (never set)");
        return false;
    }
    struct tm t = {};
    t.tm_sec = FromBcd(r[0] & 0x7F);
    t.tm_min = FromBcd(r[1] & 0x7F);
    t.tm_hour = FromBcd(r[2] & 0x3F);
    t.tm_mday = FromBcd(r[3] & 0x3F);
    t.tm_mon = FromBcd(r[5] & 0x1F) - 1;
    t.tm_year = FromBcd(r[6]) + 100;
    time_t epoch = mktime(&t);
    struct timeval tv = {.tv_sec = epoch, .tv_usec = 0};
    settimeofday(&tv, nullptr);
    return true;
}

void Pcf85063::SaveSystemTime() {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    uint8_t r[7] = {Bcd(t.tm_sec), Bcd(t.tm_min), Bcd(t.tm_hour), Bcd(t.tm_mday),
                    static_cast<uint8_t>(t.tm_wday), Bcd(t.tm_mon + 1), Bcd(t.tm_year % 100)};
    if (!Wr(i2c_device_, 0x04, r, sizeof(r))) ESP_LOGW("Pcf85063", "RTC write failed");
}

}  // namespace pet
