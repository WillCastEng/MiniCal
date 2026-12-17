#pragma once
#include <Arduino.h>
#include "AgendaView.h"

bool saveGoogleGrant(const String& json);
String googleTimezone();
enum class GoogleResult { Ready, Unavailable, AuthorizationRequired };
GoogleResult readGoogleAgenda(int64_t afterStart, uint32_t afterId, AgendaEvent* events,
                              size_t& count, bool& more, int32_t& offset);
