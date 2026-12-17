#pragma once

#include <stdint.h>

enum class TouchGesture : uint8_t { Contact, Single, Double, Hold, LongHold, FactoryReset };

bool beginTouchInput();
bool readTouchGesture(TouchGesture& gesture);
