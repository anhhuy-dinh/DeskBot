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
}  // namespace

bool Qmi8658::Init() {
    uint8_t id = ReadReg(kWhoAmI);
    if (id != 0x05) {
        ESP_LOGE(TAG, "Unexpected WHO_AM_I 0x%02x", id);
        return false;
    }
    WriteReg(kReset, 0xB0);
    vTaskDelay(pdMS_TO_TICKS(20));
    WriteReg(kCtrl1, 0x40);              // register auto-increment, little endian
    WriteReg(kCtrl2, (1 << 4) | 0x06);   // accel ±4 g, 117.5 Hz
    WriteReg(kCtrl3, (5 << 4) | 0x06);   // gyro ±512 dps, 117.5 Hz
    WriteReg(kCtrl7, 0x03);              // enable accel + gyro
    vTaskDelay(pdMS_TO_TICKS(30));
    ok_ = true;
    ESP_LOGI(TAG, "QMI8658 ready");
    return true;
}

bool Qmi8658::Read(ImuSample& s) {
    if (!ok_) return false;
    uint8_t b[12];
    ReadRegs(kAxL, b, sizeof(b));
    s.ax = Le16(b + 0) / kAccelLsbPerG;
    s.ay = Le16(b + 2) / kAccelLsbPerG;
    s.az = Le16(b + 4) / kAccelLsbPerG;
    s.gx = Le16(b + 6) / kGyroLsbPerDps;
    s.gy = Le16(b + 8) / kGyroLsbPerDps;
    s.gz = Le16(b + 10) / kGyroLsbPerDps;
    return true;
}

void Qmi8658::Dump() {
    uint8_t ctrl[9], data[14];
    ReadRegs(0x00, ctrl, sizeof(ctrl));
    ReadRegs(0x33, data, sizeof(data));
    printf("IMU ctrl:");
    for (uint8_t v : ctrl) printf(" %02x", v);
    printf(" status0=%02x data:", ReadReg(0x2E));
    for (uint8_t v : data) printf(" %02x", v);
    printf("\n");
}

bool Pcf85063::LoadSystemTime() {
    uint8_t r[7];
    ReadRegs(0x04, r, sizeof(r));  // seconds..years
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
    WriteRegs(0x04, r, sizeof(r));
}

}  // namespace pet
