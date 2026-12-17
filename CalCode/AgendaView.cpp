#include "AgendaView.h"
#include "Display.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint16_t Background = 0x0863;
constexpr uint16_t Clock = 0x1948;
constexpr uint16_t Blue = 0xA65F;
constexpr uint16_t BlueLabel = 0x7D9A;
constexpr uint16_t Orange = 0xFDD0;
constexpr uint16_t OrangeLabel = 0xF4EC;
constexpr uint16_t Purple = 0xD59F;
constexpr uint16_t PurpleLabel = 0xB45A;
constexpr uint16_t White = 0xFFFF;
constexpr uint16_t Slate = 0xAD97;
constexpr uint16_t Ink = 0x10C6;
constexpr uint16_t SelectionEdge = 0xFFFF;
constexpr int ClockX = 14;
constexpr int ClockWidth = 170;
constexpr int CardY = 16;
constexpr int CardHeight = 288;
constexpr int FirstX = 200;
constexpr int SecondX = 511;
constexpr int CardWidth = 295;
constexpr const char* Months[] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

void clockFace(const tm* local, const char* status) {
  box(ClockX, CardY, ClockWidth, CardHeight, Clock);
  if (status[0]) drawText(30, 172, status, Slate, Clock, 1);
  if (!local) {
    drawText(31, 55, "--:--", White, Clock, 3);
    return;
  }

  char value[20];
  const int hour = local->tm_hour % 12;
  snprintf(value, sizeof(value), "%d:%02d", hour ? hour : 12, local->tm_min);
  drawText(30, 50, value, White, Clock, 3);
  drawText(31, 88, local->tm_hour < 12 ? "AM" : "PM", Slate, Clock, 2);

  box(31, 218, 130, 1, Slate);
  snprintf(value, sizeof(value), "%s %d", Months[local->tm_mon], local->tm_mday);
  drawText(30, 237, value, White, Clock, 2);
  snprintf(value, sizeof(value), "%d/%d/%02d", local->tm_mon + 1, local->tm_mday,
           (local->tm_year + 1900) % 100);
  drawText(30, 268, value, Slate, Clock, 2);
}

void wrappedText(int x, int y, const char* value, size_t columns, int rows, int lineHeight,
                 int scale, uint16_t background) {
  for (int line = 0; *value && line < rows; ++line) {
    const size_t remaining = strlen(value);
    size_t length = std::min(remaining, columns);
    if (remaining > columns && line + 1 < rows && value[length] != ' ') {
      size_t space = length;
      while (space > 0 && value[space] != ' ') --space;
      if (space > 0) length = space;
    }
    char text[72]{};
    memcpy(text, value, length);
    if (remaining > columns && line + 1 == rows) memcpy(text + columns - 3, "...", 3);
    drawText(x, y + line * lineHeight, text, Ink, background, scale);
    value += length;
    while (*value == ' ') ++value;
  }
}

void duration(char* text, size_t length, int64_t minutes, bool isBreak) {
  const int hours = int(minutes / 60);
  const int remainder = int(minutes % 60);
  if (hours) {
    snprintf(text, length, "%dh %dm%s", hours, remainder, isBreak ? " break" : "");
  } else {
    snprintf(text, length, "%d%s", remainder, isBreak ? "m break" : "min");
  }
}

void eventTime(char* value, size_t size, int minutes) {
  if (minutes < 0) {
    snprintf(value, size, "All day");
    return;
  }
  const int hour = (minutes / 60) % 12;
  snprintf(value, size, "%d:%02d %s", hour ? hour : 12, minutes % 60,
           minutes < 720 ? "AM" : "PM");
}

void dateLabel(char* value, size_t size, int date, const EventSequence& sequence) {
  if (date == sequence.tomorrow) {
    snprintf(value, size, "Tomorrow");
    return;
  }
  const int month = date / 100 % 100;
  if (month < 1 || month > 12) return;
  if (date / 10000 == sequence.today / 10000) {
    snprintf(value, size, "%s %d", Months[month - 1], date % 100);
  } else {
    snprintf(value, size, "%s %d, %02d", Months[month - 1], date % 100, date / 10000 % 100);
  }
}

void eventLabel(char* value, size_t size, const EventSequence& sequence, size_t position,
                int64_t now, bool showCountdown) {
  const AgendaEvent& event = *sequence.items[position];
  if (event.date != sequence.today) {
    dateLabel(value, size, event.date, sequence);
  } else if (showCountdown || position == 0) {
    duration(value, size, (event.start - now + 59) / 60, false);
  } else {
    const int64_t seconds = std::max<int64_t>(0, event.start - sequence.items[position - 1]->end);
    duration(value, size, seconds / 60, true);
  }
}

void outline(int x, int width, uint16_t color) {
  box(x - 3, CardY - 3, width + 6, 3, color);
  box(x - 3, CardY + CardHeight, width + 6, 3, color);
  box(x - 3, CardY, 3, CardHeight, color);
  box(x + width, CardY, 3, CardHeight, color);
}

void locationPanel(int x, int width, const char* location, uint16_t color) {
  if (!location[0]) return;
  box(x + 16, 234, width - 32, 51, color);
  wrappedText(x + 25, 243, location, (width - 50) / 8, 3, 13, 1, color);
}

struct Palette {
  uint16_t card;
  uint16_t panel;
};

Palette eventPalette(int date, const EventSequence& sequence) {
  if (date == sequence.today) return {Blue, BlueLabel};
  if (date == sequence.tomorrow) return {Orange, OrangeLabel};
  return {Purple, PurpleLabel};
}

void eventList(const EventSequence& sequence, size_t beginning, bool outlined) {
  constexpr int Width = SecondX + CardWidth - FirstX;
  constexpr int RowHeight = 64;
  constexpr int RowPitch = 72;
  for (size_t row = 0; row < ListRows && beginning + row < sequence.count; ++row) {
    const AgendaEvent& event = *sequence.items[beginning + row];
    const Palette palette = eventPalette(event.date, sequence);
    const int y = CardY + int(row) * RowPitch;
    if (row == 0 && outlined) {
      box(FirstX - 3, y - 3, Width + 6, RowHeight + 6, SelectionEdge);
    }
    box(FirstX, y, Width, RowHeight, palette.card);
    char label[20]{};
    if (event.date == sequence.today) {
      eventTime(label, sizeof(label), event.minutes);
    } else {
      dateLabel(label, sizeof(label), event.date, sequence);
    }
    const int scale = strlen(label) > 9 ? 1 : 2;
    drawText(FirstX + 14, y + (RowHeight - scale * 8) / 2, label, Ink, palette.card, scale);
    box(FirstX + 170, y + 10, 1, RowHeight - 20, palette.panel);
    wrappedText(FirstX + 183, y + (strlen(event.title) <= 25 ? 24 : 13),
                event.title, 25, 2, 22, 2, palette.card);
  }
}

void eventCard(int x, const EventSequence& sequence, size_t position, int64_t now,
               bool selected, bool showCountdown) {
  const AgendaEvent& event = *sequence.items[position];
  const Palette palette = eventPalette(event.date, sequence);
  const uint16_t background = palette.card;
  box(x, CardY, CardWidth, CardHeight, background);
  outline(x, CardWidth, selected ? SelectionEdge : Background);
  char label[20]{}, starts[16];
  eventLabel(label, sizeof(label), sequence, position, now, showCountdown);
  eventTime(starts, sizeof(starts), event.minutes);
  drawText(x + 18, 34, label, Ink, background, 2);
  drawText(x + 18, 65, starts, Ink, background, 3);
  wrappedText(x + 18, 110, event.title, 16, 3, 32, 2, background);
  locationPanel(x, CardWidth, event.location, palette.panel);
}

void eventDetail(const EventSequence& sequence, size_t position, int64_t now, bool selected) {
  const AgendaEvent& event = *sequence.items[position];
  constexpr int width = SecondX + CardWidth - FirstX;
  const Palette palette = eventPalette(event.date, sequence);
  const uint16_t background = palette.card;
  box(FirstX, CardY, width, CardHeight, background);
  outline(FirstX, width, selected ? SelectionEdge : Background);

  char label[20]{}, starts[16], ends[16], hours[48];
  eventLabel(label, sizeof(label), sequence, position, now, position == 0);
  eventTime(starts, sizeof(starts), event.minutes);
  if (event.minutes >= 0 && event.end > event.start) {
    eventTime(ends, sizeof(ends), event.endMinutes);
    snprintf(hours, sizeof(hours), "%s - %s%s", starts, ends,
             event.endDate != event.date ? " (later day)" : "");
  } else {
    snprintf(hours, sizeof(hours), "%s", starts);
  }
  drawText(FirstX + 18, 34, label, Ink, background, 2);
  drawText(FirstX + 18, 62, hours, Ink, background, 2);
  wrappedText(FirstX + 18, 99, event.title, 35, 2, 25, 2, background);
  wrappedText(FirstX + 18, 155, event.description, 70, event.location[0] ? 5 : 9, 14, 1, background);
  locationPanel(FirstX, width, event.location, palette.panel);
}
}  // namespace

EventSequence upcomingEvents(const AgendaEvent* events, size_t count, int64_t now, const tm& local,
                             bool browsing) {
  EventSequence upcoming;
  upcoming.today = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
  tm nextDay = local;
  nextDay.tm_hour = nextDay.tm_min = nextDay.tm_sec = 0;
  ++nextDay.tm_mday;
  mktime(&nextDay);
  upcoming.tomorrow = (nextDay.tm_year + 1900) * 10000 + (nextDay.tm_mon + 1) * 100 + nextDay.tm_mday;
  for (size_t index = 0; index < count; ++index) {
    const AgendaEvent& event = events[index];
    if (event.start <= now || (!browsing && event.date != upcoming.today &&
                              event.date != upcoming.tomorrow)) continue;
    upcoming.items[upcoming.count++] = &event;
  }
  return upcoming;
}

int selectedPosition(const EventSequence& sequence, AgendaSelection& selection) {
  if (!selection.id) return -1;
  for (size_t index = 0; index < sequence.count; ++index) {
    if (sequence.items[index]->id == selection.id) return int(index);
  }
  selection = AgendaSelection{};
  return -1;
}

void navigateAgenda(const EventSequence& sequence, AgendaSelection& selection, bool doubleTap) {
  if (!sequence.count) return;
  const int current = selectedPosition(sequence, selection);
  if (doubleTap) {
    if (selection.expanded) {
      selection.expanded = false;
      if (selection.transient) selection = AgendaSelection{};
    } else {
      selection.id = sequence.items[current < 0 ? 0 : current]->id;
      selection.expanded = true;
      selection.transient = current < 0;
    }
  } else {
    const size_t next = current < 0 ? 1 : size_t(current + 1);
    selection.id = sequence.items[std::min(sequence.count - 1, next)]->id;
    selection.outlined = true;
    selection.expanded = false;
    selection.transient = false;
  }
}

void drawAgenda(const tm* local, const EventSequence& sequence, const AgendaSelection& selection,
                int selected, int64_t now, const char* status, bool listView) {
  clockFace(local, status);
  if (!sequence.count) {
    box(FirstX - 3, CardY - 3, SecondX + CardWidth - FirstX + 6, CardHeight + 6, Background);
    drawText(220, 145, local ? "No upcoming events" : "Waiting for calendar", White, Background, 2);
    return;
  }
  if (selection.expanded && selected >= 0) {
    eventDetail(sequence, size_t(selected), now, selection.outlined);
    return;
  }
  if (listView) {
    eventList(sequence, selected > 0 ? size_t(selected) : 0, selection.outlined);
    return;
  }

  const size_t beginning = selected > 0 ? size_t(selected - 1) : 0;
  box(FirstX + CardWidth, CardY - 3, SecondX - FirstX - CardWidth, CardHeight + 6, Background);
  eventCard(FirstX, sequence, beginning, now, selection.outlined && int(beginning) == selected, true);
  if (beginning + 1 < sequence.count) {
    eventCard(SecondX, sequence, beginning + 1, now,
              selection.outlined && int(beginning + 1) == selected, false);
  } else {
    box(SecondX - 3, CardY - 3, CardWidth + 6, CardHeight + 6, Background);
  }
}
