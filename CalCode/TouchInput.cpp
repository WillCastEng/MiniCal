#include "TouchInput.h"
#include <Arduino.h>

namespace {
constexpr int TouchPin = 44;  // RXD on the Waveshare UART header.
constexpr uint32_t DebounceMs = 12;
constexpr uint32_t DoubleTapMs = 350;
// The touch IC's output starts after its own sensing delay.
constexpr uint32_t HoldMs = 750;
constexpr uint32_t LongHoldMs = 4500;
constexpr uint32_t FactoryResetMs = 30000;
QueueHandle_t gestures = nullptr;

void emit(TouchGesture gesture) {
  xQueueSend(gestures, &gesture, 0);
}

void readTouch(void*) {
  vTaskDelay(pdMS_TO_TICKS(700));
  bool raw = digitalRead(TouchPin) == HIGH;
  bool stable = raw;
  bool canDouble = false;
  bool trackingPress = false;
  bool switchedView = false;
  bool returnedHome = false;
  bool resetSent = false;
  uint32_t changed = millis();
  uint32_t pressedAt = 0;
  uint32_t releasedAt = 0;
  for (;;) {
    const uint32_t now = millis();
    const bool pressed = digitalRead(TouchPin) == HIGH;
    if (pressed != raw) {
      raw = pressed;
      changed = now;
    }
    if (raw != stable && now - changed >= DebounceMs) {
      stable = raw;
      if (stable) {
        trackingPress = true;
        switchedView = false;
        returnedHome = false;
        resetSent = false;
        pressedAt = changed;
        emit(TouchGesture::Contact);
      } else if (trackingPress && !switchedView) {
        trackingPress = false;
        const uint32_t duration = changed - pressedAt;
        if (returnedHome || duration >= HoldMs) {
          if (duration >= LongHoldMs) emit(TouchGesture::LongHold);
          else if (!returnedHome) emit(TouchGesture::Hold);
          canDouble = false;
        } else if (canDouble && pressedAt - releasedAt <= DoubleTapMs) {
          emit(TouchGesture::Double);
          canDouble = false;
        } else {
          emit(TouchGesture::Single);
          releasedAt = changed;
          canDouble = true;
        }
      } else {
        trackingPress = false;
      }
    }
    if (trackingPress && stable && raw && !returnedHome && now - pressedAt >= HoldMs) {
      returnedHome = true;
      canDouble = false;
      emit(TouchGesture::Hold);
    }
    if (trackingPress && stable && raw && !switchedView && now - pressedAt >= LongHoldMs) {
      switchedView = true;
      canDouble = false;
      emit(TouchGesture::LongHold);
    }
    if (trackingPress && stable && raw && !resetSent && now - pressedAt >= FactoryResetMs) {
      resetSent = true;
      emit(TouchGesture::FactoryReset);
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}
}  // namespace

bool beginTouchInput() {
  pinMode(TouchPin, INPUT_PULLDOWN);
  gestures = xQueueCreate(8, sizeof(TouchGesture));
  if (!gestures) return false;
  if (xTaskCreate(readTouch, "calendar-touch", 2048, nullptr, 2, nullptr) == pdPASS) return true;
  vQueueDelete(gestures);
  gestures = nullptr;
  return false;
}

bool readTouchGesture(TouchGesture& gesture) {
  return gestures && xQueueReceive(gestures, &gesture, 0) == pdTRUE;
}
