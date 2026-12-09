// Minimal QMI8658 6-axis IMU driver (accel ±4 g, gyro ±512 dps, ~118 Hz).
#pragma once

#include "i2c_device.h"
#include "motion_detector.h"

namespace pet {

class Qmi8658 : public I2cDevice {
public:
    Qmi8658(i2c_master_bus_handle_t bus, uint8_t addr) : I2cDevice(bus, addr) {}
    bool Init();
    bool Read(ImuSample& out);
    bool ok() const { return ok_; }
    void Dump();

private:
    bool ok_ = false;
};

// PCF85063 real-time clock: keeps time offline (battery-backed while the board has power).
class Pcf85063 : public I2cDevice {
public:
    Pcf85063(i2c_master_bus_handle_t bus, uint8_t addr = 0x51) : I2cDevice(bus, addr) {}
    // Copies RTC time into the system clock. Returns false if the RTC time is invalid.
    bool LoadSystemTime();
    // Saves the current system time into the RTC.
    void SaveSystemTime();
};

}  // namespace pet
