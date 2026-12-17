#include "TapWake.h"
#include <Arduino.h>
#include <Wire.h>

namespace {
uint8_t address = 0;
uint32_t nextSample = 0;
uint32_t quietUntil = 0;
int32_t baseline[3]{};
unsigned samples = 0;

bool readRegisters(uint8_t reg, uint8_t* data, size_t count) {
  Wire.beginTransmission(address);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom(address, count) != count) return false;
  for (size_t i = 0; i < count; ++i) data[i] = Wire.read();
  return true;
}

bool writeRegister(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(address);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}
}

bool beginTapWake() {
  if (!Wire.begin(15, 7, 400000)) return false;
  Wire.setTimeOut(8);
  for (uint8_t candidate : {0x6a, 0x6b}) {
    address = candidate;
    uint8_t id = 0;
    if (readRegisters(0, &id, 1) && id == 0x05 &&
        writeRegister(0x08, 0) && writeRegister(0x02, 0x40) &&
        writeRegister(0x03, 0x24) && writeRegister(0x08, 1)) return true;
  }
  address = 0;
  return false;
}

bool enclosureTapped() {
  const uint32_t now = millis();
  if (!address || int32_t(now - nextSample) < 0) return false;
  nextSample = now + 8;
  uint8_t raw[6];
  if (!readRegisters(0x35, raw, sizeof(raw))) return false;
  int64_t energy = 0;
  for (int axis = 0; axis < 3; ++axis) {
    const int32_t value = int16_t(uint16_t(raw[2 * axis]) | (uint16_t(raw[2 * axis + 1]) << 8));
    if (!samples) baseline[axis] = value;
    const int32_t change = value - baseline[axis];
    energy += int64_t(change) * change;
    baseline[axis] += change / 8;
  }
  if (samples < 32) { ++samples; return false; }
  if (energy < 2500LL * 2500 || int32_t(now - quietUntil) < 0) return false;
  quietUntil = now + 600;
  return true;
}
