#pragma once

#include <stddef.h>
#include <stdint.h>
#include <time.h>

constexpr size_t MaxEvents = 24;
constexpr size_t ListRows = 4;

struct AgendaEvent {
  int64_t start;
  int64_t end;
  int date;
  int minutes;
  int endMinutes;
  int endDate;
  uint32_t id;
  char title[73];
  char location[85];
  char description[241];
};

struct EventSequence {
  const AgendaEvent* items[MaxEvents]{};
  size_t count = 0;
  int today = 0;
  int tomorrow = 0;
};

struct AgendaSelection {
  uint32_t id = 0;
  bool outlined = false;
  bool expanded = false;
  bool transient = false;
};

EventSequence upcomingEvents(const AgendaEvent* events, size_t count, int64_t now, const tm& local,
                             bool browsing);
int selectedPosition(const EventSequence& sequence, AgendaSelection& selection);
void navigateAgenda(const EventSequence& sequence, AgendaSelection& selection, bool doubleTap);
void drawAgenda(const tm* local, const EventSequence& sequence, const AgendaSelection& selection,
                int selected, int64_t now, const char* status, bool listView);
