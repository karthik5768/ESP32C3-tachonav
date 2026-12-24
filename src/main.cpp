#include <Arduino.h>
#include <Adafruit_GC9A01A.h>
#include <Adafruit_GFX.h>
#include <ChronosESP32.h>
#include "NeedleRpmUi.h"
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>
#include <SPI.h>

#include <atomic>

// === RPM FEATURE ===
#ifndef RPM_SIMULATE
#define RPM_SIMULATE 0
#endif

// === UI REDESIGN ===
constexpr uint16_t kDisplayRotationDegrees = 0;
constexpr bool kStartWithDayTheme = false;
constexpr uint8_t RPM_PIN = 3;
constexpr float PULSES_PER_REV = 1.0f;
constexpr uint16_t RPM_MAX = 9000;
constexpr uint16_t RPM_REDLINE = 6000;
constexpr uint16_t RPM_WARN = 4000;
constexpr uint32_t MIN_PULSE_GAP_US = 1500;

namespace {

constexpr int kScreenWidth = 240;
constexpr int kScreenCenter = 120;
constexpr int kScreenRadius = 120;
constexpr int kTextSafeRadius = 112;
constexpr int kTextEdgeMargin = 5;

constexpr int kArcSegmentCount = 270;
constexpr int kDarkArcOuterRadius = 114;
constexpr int kDarkArcInnerRadius = 108;
constexpr int kDayArcOuterRadius = 114;
constexpr int kDayArcInnerRadius = 105;
constexpr int kRpmDisplayStep = 25;

constexpr uint8_t kSmallFontSize = 9;
constexpr int kHeaderClearTop = 16;
constexpr int kHeaderClearHeight = 41;
constexpr int kNavigationHeaderTimeBaseline = 30;
constexpr int kNavigationHeaderDistanceBaseline = 50;
constexpr int kSimBadgeY = 41;
constexpr int kStreetTop = 57;
constexpr int kStreetHeight = 20;
constexpr int kStreetBaseline = 74;
constexpr int kStreetViewportWidth = 160;
constexpr int kStreetCanvasWidth = 384;
constexpr int kStreetMarqueeGap = 32;
constexpr int kStreetMarqueeCanvasWidth =
    kStreetCanvasWidth * 2 + kStreetMarqueeGap;
constexpr int kLargeRpmValueTop = 104;
constexpr int kLargeRpmValueHeight = 54;
constexpr int kLargeRpmLabelBaseline = 173;
constexpr int kArrowSize = 76;
constexpr int kArrowLeft = (kScreenWidth - kArrowSize) / 2;
constexpr int kArrowTop = 78;
constexpr int kTurnDistanceTop = 156;
constexpr int kTurnDistanceHeight = 32;
constexpr int kTurnDistanceBaseline = 184;
constexpr int kDestinationTop = 188;
constexpr int kDestinationHeight = 21;
constexpr int kDestinationBaseline = 207;
constexpr int kPhoneDotX = 96;
constexpr int kPhoneDotY = 218;

constexpr uint32_t kRpmUpdateIntervalMs = 50;
constexpr uint32_t kNavigationHysteresisMs = 700;
constexpr uint32_t kNavigationTransitionDurationMs = 180;
constexpr uint32_t kThemeTransitionDurationMs = 500;
constexpr uint32_t kStartupTransitionDurationMs = 500;
constexpr uint32_t kTransitionFrameIntervalMs = 16;
constexpr uint32_t kConnectionToastDurationMs = 1400;
constexpr uint32_t kStartupSegmentIntervalMs = 2;
constexpr uint32_t kStreetMarqueeFrameIntervalMs = 35;
constexpr uint32_t kStreetMarqueePauseMs = 700;
constexpr float kRpmRiseTimeMs = 140.0f;
constexpr float kRpmFallTimeMs = 240.0f;

uint16_t kBackground = GC9A01A_BLACK;
uint16_t kPrimary = GC9A01A_WHITE;
uint16_t kAccent = GC9A01A_CYAN;
uint16_t kMuted = GC9A01A_LIGHTGREY;
uint16_t kPanel = 0x10A3;
uint16_t kOutline = 0x31A6;
uint16_t kArcTrackColor = 0x2104;
uint16_t kRpmLowColor = GC9A01A_GREEN;
uint16_t kRpmWarnColor = GC9A01A_YELLOW;
uint16_t kRpmRedlineColor = GC9A01A_RED;

ChronosESP32 watch("TachoNav");
Adafruit_GC9A01A display(&SPI, TFT_DC, TFT_CS, TFT_RST);
GFXcanvas1 maneuverCanvas(kArrowSize, kArrowSize);
GFXcanvas1 streetTitleCanvas(kStreetMarqueeCanvasWidth, kStreetHeight);
uint8_t streetViewportBuffer
    [(kStreetViewportWidth * kStreetHeight) / 8] = {};

std::atomic<bool> phoneConnected{false};
std::atomic<bool> navigationDataActive{false};
std::atomic<int> pendingDayTheme{-1};
std::atomic<int> pendingNeedleRpmUi{-1};

enum class ScreenState : uint8_t {
  Uninitialized,
  Disconnected,
  Rpm,
  Navigating,
  Rerouting,
  Arrived,
};

enum class Maneuver : uint8_t {
  Straight,
  Left,
  Right,
  UTurn,
};

enum class StartupPhase : uint8_t {
  SweepOut,
  SweepBack,
  Reveal,
  Complete,
};

ScreenState renderedState = ScreenState::Uninitialized;
StartupPhase startupPhase = StartupPhase::SweepOut;
uint32_t startupLastFrameAt = 0;
int startupSegment = 0;

bool dayTheme = kStartWithDayTheme;
bool useNeedleRpmUi = true;
bool navigationMode = false;
bool navigationCandidate = false;
uint32_t navigationCandidateSince = 0;
bool navigationTransitionTarget = false;
bool screenTransitionActive = false;
bool screenTransitionCommitsNavigation = false;
uint32_t screenTransitionStartedAt = 0;
uint32_t screenTransitionDurationMs = 0;
uint32_t lastScreenTransitionFrameAt = 0;
bool screenNeedsRedraw = true;

uint32_t lastRpmUpdateAt = 0;
volatile uint32_t lastRpmPulseUs = 0;
volatile uint32_t rpmPeriodUs = 0;
float smoothedRpm = 0;
int lastArcSegments = -1;
int lastDisplayedRpm = -1;
#if RPM_SIMULATE
uint32_t rpmSimulationStartedAt = 0;
#endif
portMUX_TYPE rpmMux = portMUX_INITIALIZER_UNLOCKED;

#if !RPM_SIMULATE
void IRAM_ATTR onRpmPulse() {
  const uint32_t pulseUs = micros();
  portENTER_CRITICAL_ISR(&rpmMux);
  if (lastRpmPulseUs == 0) {
    lastRpmPulseUs = pulseUs;
  } else {
    const uint32_t pulsePeriodUs = pulseUs - lastRpmPulseUs;
    if (pulsePeriodUs >= MIN_PULSE_GAP_US) {
      rpmPeriodUs = pulsePeriodUs;
      lastRpmPulseUs = pulseUs;
    }
  }
  portEXIT_CRITICAL_ISR(&rpmMux);
}
#endif

uint32_t phoneToastUntil = 0;
bool lastObservedPhoneConnected = false;
bool renderedPhoneToast = false;
bool headerInitialized = false;
String renderedHeaderStatus;
String renderedStreet;
int streetTitleWidth = 0;
int streetMarqueeOffset = 0;
int streetMarqueeCycleWidth = 0;
uint32_t streetMarqueeLastFrameAt = 0;
uint32_t streetMarqueePauseUntil = 0;
bool streetMarqueeScrolling = false;
String renderedTurnDistance;
String renderedDestinationDistance;
bool renderedArrow = false;
bool renderedArrowHasIcon = false;
uint32_t renderedArrowCrc = 0;
Maneuver renderedArrowManeuver = Maneuver::Straight;

void applyTheme(bool useDayTheme) {
  dayTheme = useDayTheme;
  lastArcSegments = -1;
  if (dayTheme) {
    kBackground = GC9A01A_WHITE;
    kPrimary = GC9A01A_BLACK;
    kAccent = 0x001F;
    kMuted = 0x528A;
    kPanel = 0xEF7D;
    kOutline = 0x7BEF;
    kArcTrackColor = 0xC618;
    kRpmLowColor = 0x0445;
    kRpmWarnColor = GC9A01A_YELLOW;
    kRpmRedlineColor = 0xC920;
  } else {
    kBackground = GC9A01A_BLACK;
    kPrimary = GC9A01A_WHITE;
    kAccent = GC9A01A_CYAN;
    kMuted = GC9A01A_LIGHTGREY;
    kPanel = 0x10A3;
    kOutline = 0x31A6;
    kArcTrackColor = 0x2104;
    kRpmLowColor = GC9A01A_GREEN;
    kRpmWarnColor = GC9A01A_YELLOW;
    kRpmRedlineColor = GC9A01A_RED;
  }
}

void getTextBoundsFor(const String& text, const GFXfont* font, int baseline,
                      int16_t& x1, int16_t& y1, uint16_t& width,
                      uint16_t& height) {
  display.setFont(font);
  display.getTextBounds(text.c_str(), 0, baseline, &x1, &y1, &width, &height);
  display.setFont();
}

int measuredTextWidth(const String& text, const GFXfont* font) {
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  getTextBoundsFor(text, font, 0, x1, y1, width, height);
  return width;
}

int availableTextWidth(const GFXfont* font, int baseline) {
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  getTextBoundsFor("Ag", font, baseline, x1, y1, width, height);
  if (height == 0) {
    return 0;
  }

  const int bottom = y1 + height - 1;
  const int verticalDistance =
      max(abs(y1 - kScreenCenter), abs(bottom - kScreenCenter));
  if (verticalDistance >= kTextSafeRadius) {
    return 0;
  }

  const float halfChord =
      sqrtf(kTextSafeRadius * kTextSafeRadius -
            verticalDistance * verticalDistance);
  return max(0, static_cast<int>(2 * halfChord) - kTextEdgeMargin * 2);
}

String toDisplayAscii(const String& input) {
  String output;
  for (size_t i = 0; i < input.length(); ++i) {
    const uint8_t character = input[i];
    if (character == 0xC2 && i + 1 < input.length() &&
        static_cast<uint8_t>(input[i + 1]) == 0xA0) {
      output += ' ';
      ++i;
      continue;
    }
    if (character == 0xE2 && i + 2 < input.length() &&
        static_cast<uint8_t>(input[i + 1]) == 0x80) {
      const uint8_t thirdByte = input[i + 2];
      if ((thirdByte >= 0x80 && thirdByte <= 0x8A) ||
          thirdByte == 0xAF) {
        output += ' ';
        i += 2;
        continue;
      }
    }
    if (character >= 0x20 && character <= 0x7E) {
      output += static_cast<char>(character);
    } else if (character >= 0x80 && (character & 0xC0) != 0x80) {
      output += '?';
    }
  }
  return output;
}

String fitTextToWidth(String text, const GFXfont* font, int maxWidth) {
  text = toDisplayAscii(text);
  if (measuredTextWidth(text, font) <= maxWidth) {
    return text;
  }

  const String suffix = "...";
  while (text.length() > 0 &&
         measuredTextWidth(text + suffix, font) > maxWidth) {
    text.remove(text.length() - 1);
  }
  return text.length() > 0 ? text + suffix : "";
}

void drawTextAt(String text, int x, int baseline, const GFXfont* font,
                uint16_t color) {
  display.setFont(font);
  display.setTextColor(color);
  display.setCursor(x, baseline);
  display.print(text);
  display.setFont();
}

void drawCenteredText(String text, int baseline, const GFXfont* font,
                      uint16_t color, int maxWidth = kScreenWidth) {
  const int safeWidth = min(maxWidth, availableTextWidth(font, baseline));
  text = fitTextToWidth(text, font, safeWidth);
  if (text.length() == 0) {
    return;
  }

  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  getTextBoundsFor(text, font, baseline, x1, y1, width, height);
  drawTextAt(text, kScreenCenter - width / 2 - x1, baseline, font, color);
}

void clearSafeRegion(int centerX, int top, int width, int height) {
  const int regionLeft = centerX - width / 2;
  const int regionRight = regionLeft + width - 1;
  for (int y = top; y < top + height; ++y) {
    const int verticalDistance = abs(y - kScreenCenter);
    if (verticalDistance >= kTextSafeRadius) {
      continue;
    }
    const int halfChord =
        static_cast<int>(sqrtf(kTextSafeRadius * kTextSafeRadius -
                               verticalDistance * verticalDistance)) -
        kTextEdgeMargin;
    const int left = max(regionLeft, kScreenCenter - halfChord);
    const int right = min(regionRight, kScreenCenter + halfChord);
    if (right >= left) {
      display.fillRect(left, y, right - left + 1, 1, kBackground);
    }
  }
}

String lowercaseAscii(String text) {
  text = toDisplayAscii(text);
  text.toLowerCase();
  return text;
}

bool isMissingValue(String value) {
  value.trim();
  String normalized = value;
  normalized.toLowerCase();
  if (normalized.length() == 0 || normalized == "-" || normalized == "--" ||
      normalized == "n/a" || normalized == "na" ||
      normalized == "unknown") {
    return true;
  }
  return value.length() == 3 &&
         static_cast<uint8_t>(value[0]) == 0xE2 &&
         static_cast<uint8_t>(value[1]) == 0x80;
}

bool containsAny(const String& text, const char* const* terms,
                 size_t termCount) {
  for (size_t i = 0; i < termCount; ++i) {
    if (text.indexOf(terms[i]) >= 0) {
      return true;
    }
  }
  return false;
}

bool isArrived(const Navigation& navigation) {
  String text = lowercaseAscii(navigation.directions + " " + navigation.title);
  constexpr const char* kArrivalTerms[] = {
      "arrived", "destination reached", "you have reached",
      "you've reached"};
  return containsAny(text, kArrivalTerms,
                     sizeof(kArrivalTerms) / sizeof(kArrivalTerms[0]));
}

bool isRerouting(const Navigation& navigation) {
  String text = lowercaseAscii(navigation.directions + " " + navigation.title);
  constexpr const char* kRerouteTerms[] = {
      "rerout", "recalculat", "off route", "off-route", "return to route"};
  return containsAny(text, kRerouteTerms,
                     sizeof(kRerouteTerms) / sizeof(kRerouteTerms[0]));
}

ScreenState determineScreenState(bool connected,
                                 const Navigation& navigation) {
  if (!connected) {
    return ScreenState::Disconnected;
  }
  if (!navigationMode) {
    return ScreenState::Rpm;
  }
  if (isArrived(navigation)) {
    return ScreenState::Arrived;
  }
  if (isRerouting(navigation)) {
    return ScreenState::Rerouting;
  }
  return ScreenState::Navigating;
}

bool parseDistanceMeters(String distance, float& meters) {
  distance = toDisplayAscii(distance);
  distance.trim();
  String normalized = distance;
  normalized.toLowerCase();
  if (normalized.length() == 0 ||
      (!isDigit(normalized[0]) && normalized[0] != '.')) {
    return false;
  }

  const bool kilometers =
      normalized.endsWith("km") || normalized.endsWith("kilometer") ||
      normalized.endsWith("kilometers") || normalized.endsWith("kilometre") ||
      normalized.endsWith("kilometres");
  const bool meterUnits =
      normalized.endsWith("m") || normalized.endsWith("meter") ||
      normalized.endsWith("meters") || normalized.endsWith("metre") ||
      normalized.endsWith("metres");
  if (!kilometers && !meterUnits) {
    return false;
  }

  const float value = distance.toFloat();
  meters = kilometers ? value * 1000.0f : value;
  return true;
}

String formatDistance(String input, const String& missingText) {
  if (isMissingValue(input)) {
    return missingText;
  }
  input = toDisplayAscii(input);
  input.trim();
  float meters = 0;
  if (!parseDistanceMeters(input, meters)) {
    return input.length() > 0 ? input : missingText;
  }
  if (meters < 1000.0f) {
    return String(static_cast<uint32_t>(lroundf(meters))) + " m";
  }
  const float kilometers = meters / 1000.0f;
  return String(kilometers, kilometers < 10.0f ? 1 : 0) + " km";
}

String formatEtaTime(const Navigation& navigation) {
  if (isMissingValue(navigation.eta)) {
    if (isMissingValue(navigation.duration)) {
      return "No time";
    }
    String duration = toDisplayAscii(navigation.duration);
    duration.trim();
    String normalizedDuration = duration;
    normalizedDuration.toLowerCase();
    if (normalizedDuration.startsWith("in ")) {
      duration.remove(0, 3);
    }
    return duration.length() > 0 ? duration : "No time";
  }
  String eta = toDisplayAscii(navigation.eta);
  eta.trim();

  String normalized = eta;
  normalized.toLowerCase();
  if (normalized.startsWith("arrive by ")) {
    eta.remove(0, 10);
  } else if (normalized.startsWith("arrive ")) {
    eta.remove(0, 7);
  } else if (normalized.startsWith("by ")) {
    eta.remove(0, 3);
  } else if (normalized.startsWith("eta:")) {
    eta.remove(0, 4);
  } else if (normalized.startsWith("eta ")) {
    eta.remove(0, 4);
  }
  eta.trim();
  return eta.length() > 0 ? eta : "No time";
}

String formatNavigationHeader(const Navigation& navigation) {
  const String time = formatEtaTime(navigation);
  const String remainingDistance =
      formatDistance(navigation.distance, "No distance");
  return time + " | " + remainingDistance;
}

int arcOuterRadius() {
  return dayTheme ? kDayArcOuterRadius : kDarkArcOuterRadius;
}

int arcInnerRadius() {
  return dayTheme ? kDayArcInnerRadius : kDarkArcInnerRadius;
}

uint16_t rpmZoneColor(float rpm) {
  if (rpm >= RPM_REDLINE) {
    return kRpmRedlineColor;
  }
  if (rpm >= RPM_WARN) {
    return kRpmWarnColor;
  }
  return kRpmLowColor;
}

void drawRpmArcSegment(int segment, uint16_t color) {
  constexpr float kPi = 3.14159265f;
  constexpr float kArcStartDegrees = 135.0f;
  constexpr float kArcSweepDegrees = 270.0f;
  const float innerRadius = arcInnerRadius();
  const float outerRadius = arcOuterRadius();
  const float start =
      (kArcStartDegrees + kArcSweepDegrees * segment / kArcSegmentCount) *
      kPi / 180.0f;
  const float end =
      (kArcStartDegrees + kArcSweepDegrees * (segment + 1) /
                              kArcSegmentCount) *
      kPi / 180.0f;
  const float xPoints[] = {innerRadius * cosf(start),
                           innerRadius * cosf(end),
                           outerRadius * cosf(start),
                           outerRadius * cosf(end)};
  const float yPoints[] = {innerRadius * sinf(start),
                           innerRadius * sinf(end),
                           outerRadius * sinf(start),
                           outerRadius * sinf(end)};
  float minX = xPoints[0];
  float maxX = xPoints[0];
  float minY = yPoints[0];
  float maxY = yPoints[0];
  for (int i = 1; i < 4; ++i) {
    minX = min(minX, xPoints[i]);
    maxX = max(maxX, xPoints[i]);
    minY = min(minY, yPoints[i]);
    maxY = max(maxY, yPoints[i]);
  }

  const int left = kScreenCenter + floorf(minX) - 1;
  const int right = kScreenCenter + ceilf(maxX) + 1;
  const int top = kScreenCenter + floorf(minY) - 1;
  const int bottom = kScreenCenter + ceilf(maxY) + 1;
  const float innerRadiusSquared = (innerRadius - 0.5f) * (innerRadius - 0.5f);
  const float outerRadiusSquared = (outerRadius + 0.5f) * (outerRadius + 0.5f);
  const float innerEdgeSquared =
      (innerRadius + 1.0f) * (innerRadius + 1.0f);
  const float outerEdgeSquared =
      (outerRadius - 1.0f) * (outerRadius - 1.0f);

  for (int y = top; y <= bottom; ++y) {
    for (int x = left; x <= right; ++x) {
      const int dx = x - kScreenCenter;
      const int dy = y - kScreenCenter;
      const float radiusSquared = dx * dx + dy * dy;
      if (radiusSquared < innerRadiusSquared ||
          radiusSquared > outerRadiusSquared) {
        continue;
      }

      float angle = atan2f(dy, dx) * 180.0f / kPi;
      if (angle < kArcStartDegrees) {
        angle += 360.0f;
      }
      const int pixelSegment =
          static_cast<int>((angle - kArcStartDegrees) * kArcSegmentCount /
                           kArcSweepDegrees);
      if (pixelSegment == segment) {
        const bool yellowEdge =
            dayTheme && color == kRpmWarnColor &&
            (radiusSquared < innerEdgeSquared ||
             radiusSquared > outerEdgeSquared);
        display.drawPixel(x, y, yellowEdge ? 0x7BE0 : color);
      }
    }
  }
}

void updateRpmArc(float rpm) {
  const int segments = constrain(
      static_cast<int>(rpm * kArcSegmentCount / RPM_MAX), 0,
      kArcSegmentCount);

  if (lastArcSegments < 0) {
    for (int i = 0; i < kArcSegmentCount; ++i) {
      drawRpmArcSegment(i, kArcTrackColor);
    }
    lastArcSegments = 0;
  }

  for (int i = lastArcSegments; i < segments; ++i) {
    const float segmentRpm =
        (i + 0.5f) * RPM_MAX / kArcSegmentCount;
    drawRpmArcSegment(i, rpmZoneColor(segmentRpm));
  }
  for (int i = lastArcSegments - 1; i >= segments; --i) {
    drawRpmArcSegment(i, kArcTrackColor);
  }
  lastArcSegments = segments;
}

float measureRpm(uint32_t nowMs) {
#if RPM_SIMULATE
  constexpr uint32_t kSweepHalfPeriodMs = 4000;
  const uint32_t phase =
      (nowMs - rpmSimulationStartedAt) % (2 * kSweepHalfPeriodMs);
  const uint32_t position =
      phase <= kSweepHalfPeriodMs ? phase : 2 * kSweepHalfPeriodMs - phase;
  return static_cast<float>(position) * RPM_MAX / kSweepHalfPeriodMs;
#else
  uint32_t period;
  uint32_t lastPulse;
  portENTER_CRITICAL(&rpmMux);
  period = rpmPeriodUs;
  lastPulse = lastRpmPulseUs;
  portEXIT_CRITICAL(&rpmMux);

  if (lastPulse == 0 || (micros() - lastPulse) > 1000000 || period == 0) {
    return 0;
  }
  return 60000000.0f / (period * PULSES_PER_REV);
#endif
}

bool updateRpmEstimate(uint32_t nowMs) {
  const uint32_t elapsedMs = nowMs - lastRpmUpdateAt;
  if (elapsedMs < kRpmUpdateIntervalMs) {
    return false;
  }
  lastRpmUpdateAt = nowMs;

  const float measured = min(measureRpm(nowMs), static_cast<float>(RPM_MAX));
  if (smoothedRpm == 0 && measured == 0) {
    return true;
  }
  const float timeConstantMs =
      measured < smoothedRpm ? kRpmFallTimeMs : kRpmRiseTimeMs;
  const float alpha =
      1.0f - expf(-static_cast<float>(elapsedMs) / timeConstantMs);
  smoothedRpm += alpha * (measured - smoothedRpm);
  if (measured == 0 && smoothedRpm < 20.0f) {
    smoothedRpm = 0;
  }
  return true;
}

int roundedDisplayRpm(float rpm) {
  return constrain(
      static_cast<int>(lroundf(rpm / kRpmDisplayStep) * kRpmDisplayStep), 0,
      RPM_MAX);
}

void drawLargeRpm(float rpm) {
  const int displayRpm = roundedDisplayRpm(rpm);
  if (displayRpm == lastDisplayedRpm) {
    return;
  }
  clearSafeRegion(kScreenCenter, kLargeRpmValueTop, 160,
                  kLargeRpmValueHeight);
  drawCenteredText(String(displayRpm), 145, &FreeSansBold24pt7b,
                   rpmZoneColor(rpm), 200);
  lastDisplayedRpm = displayRpm;
}

void drawLargeRpmLabel() {
  drawCenteredText("RPM", kLargeRpmLabelBaseline, &FreeSansBold12pt7b,
                   kMuted, 150);
}

void drawSimulationBadge(bool navigationHeader) {
#if RPM_SIMULATE
  const int badgeWidth = navigationHeader ? 44 : 54;
  constexpr int kBadgeHeight = 16;
  const int x = navigationHeader ? 44 : kScreenCenter - badgeWidth / 2;
  display.fillRoundRect(x, kSimBadgeY, badgeWidth, kBadgeHeight, 7, kPanel);
  if (navigationHeader) {
    int16_t x1 = 0;
    int16_t y1 = 0;
    uint16_t textWidth = 0;
    uint16_t textHeight = 0;
    getTextBoundsFor("SIM", &FreeSansBold9pt7b, kSimBadgeY + 12, x1, y1,
                     textWidth, textHeight);
    drawTextAt("SIM", x + (badgeWidth - textWidth) / 2 - x1,
               kSimBadgeY + 12, &FreeSansBold9pt7b, kAccent);
  } else {
    drawCenteredText("SIM", kSimBadgeY + 12, &FreeSansBold9pt7b, kAccent,
                     badgeWidth - 8);
  }
#endif
}

bool connectionToastActive(uint32_t nowMs) {
  return phoneToastUntil != 0 &&
         static_cast<int32_t>(phoneToastUntil - nowMs) > 0;
}

void drawHeader(const Navigation& navigation, ScreenState state,
                uint32_t nowMs) {
  const bool toastActive = connectionToastActive(nowMs);
  const bool navigationHeader = state == ScreenState::Navigating ||
                                state == ScreenState::Rerouting;
  if (navigationHeader) {
    clearSafeRegion(kScreenCenter, kHeaderClearTop, 160, kHeaderClearHeight);
  }
  if (toastActive) {
    constexpr int kToastWidth = 94;
    constexpr int kToastHeight = 18;
    const int x = kScreenCenter - kToastWidth / 2;
    constexpr int y = 22;
    display.fillRoundRect(x, y, kToastWidth, kToastHeight, 8, kPanel);
    const bool connected = phoneConnected.load();
    drawCenteredText(connected ? "PHONE OK" : "PHONE LOST", y + 13,
                     &FreeSansBold9pt7b, kPrimary, kToastWidth - 8);
  } else if (navigationHeader) {
    drawCenteredText(formatEtaTime(navigation),
                     kNavigationHeaderTimeBaseline, &FreeSansBold9pt7b,
                     kPrimary, 180);
    drawCenteredText(formatDistance(navigation.distance, "No distance"),
                     kNavigationHeaderDistanceBaseline, &FreeSansBold9pt7b,
                     kPrimary, 160);
  }
  if (navigationHeader) {
    drawSimulationBadge(true);
  }
  renderedHeaderStatus =
      (state == ScreenState::Navigating || state == ScreenState::Rerouting)
          ? formatNavigationHeader(navigation)
          : "";
  renderedPhoneToast = toastActive;
  headerInitialized = true;
}

void drawPhoneDot() {
  clearSafeRegion(kPhoneDotX, kPhoneDotY - 6, 12, 12);
  const uint16_t color = phoneConnected.load()
                             ? kRpmLowColor
                             : (dayTheme ? GC9A01A_RED : 0x8410);
  display.fillCircle(kPhoneDotX, kPhoneDotY, 4, color);
}

String formatStreetName(const Navigation& navigation) {
  if (isMissingValue(navigation.directions)) {
    return "Waiting for street guidance";
  }
  String street = toDisplayAscii(navigation.directions);
  street.trim();
  return street.length() > 0 ? street : "Waiting for street guidance";
}

void drawStreetMarqueeFrame() {
  for (size_t i = 0; i < sizeof(streetViewportBuffer); ++i) {
    streetViewportBuffer[i] = 0;
  }

  for (int y = 0; y < kStreetHeight; ++y) {
    for (int x = 0; x < kStreetViewportWidth; ++x) {
      const int sourceX = streetMarqueeOffset + x;
      if (sourceX < kStreetMarqueeCanvasWidth &&
          streetTitleCanvas.getPixel(sourceX, y)) {
        const size_t byteIndex =
            y * (kStreetViewportWidth / 8) + x / 8;
        streetViewportBuffer[byteIndex] |= 0x80 >> (x % 8);
      }
    }
  }

  display.drawBitmap((kScreenWidth - kStreetViewportWidth) / 2, kStreetTop,
                     streetViewportBuffer, kStreetViewportWidth, kStreetHeight,
                     kPrimary, kBackground);
}

void prepareStreetTitle(const String& street, uint32_t nowMs) {
  const GFXfont* const font = &FreeSansBold12pt7b;
  const String canvasText =
      fitTextToWidth(street, font, kStreetCanvasWidth - 4);
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t textWidth = 0;
  uint16_t textHeight = 0;
  getTextBoundsFor(canvasText, font, kStreetBaseline - kStreetTop, x1, y1,
                   textWidth, textHeight);
  streetTitleWidth = textWidth + 4;

  streetTitleCanvas.fillScreen(0);
  streetTitleCanvas.setFont(font);
  streetTitleCanvas.setTextColor(1);
  streetTitleCanvas.setTextWrap(false);
  streetTitleCanvas.setCursor(2 - x1, kStreetBaseline - kStreetTop);
  streetTitleCanvas.print(canvasText);
  if (textWidth + 4 > kStreetViewportWidth) {
    streetTitleCanvas.setCursor(
        streetTitleWidth + kStreetMarqueeGap + 2 - x1,
        kStreetBaseline - kStreetTop);
    streetTitleCanvas.print(canvasText);
  }
  streetTitleCanvas.setFont();

  streetMarqueeOffset = 0;
  streetMarqueeCycleWidth = streetTitleWidth + kStreetMarqueeGap;
  streetMarqueeLastFrameAt = nowMs;
  streetMarqueePauseUntil = nowMs + kStreetMarqueePauseMs;
  streetMarqueeScrolling = streetTitleWidth > kStreetViewportWidth;
}

void drawStreetName(const Navigation& navigation, uint32_t nowMs) {
  const String street = formatStreetName(navigation);
  if (street != renderedStreet) {
    clearSafeRegion(kScreenCenter, kStreetTop, kStreetViewportWidth,
                    kStreetHeight);
    renderedStreet = street;
    prepareStreetTitle(street, nowMs);
    if (streetMarqueeScrolling) {
      drawStreetMarqueeFrame();
    } else {
      drawCenteredText(street, kStreetBaseline, &FreeSansBold12pt7b, kPrimary,
                       kStreetViewportWidth);
    }
    return;
  }

  if (!streetMarqueeScrolling ||
      static_cast<int32_t>(nowMs - streetMarqueePauseUntil) < 0 ||
      nowMs - streetMarqueeLastFrameAt < kStreetMarqueeFrameIntervalMs) {
    return;
  }
  streetMarqueeLastFrameAt = nowMs;
  ++streetMarqueeOffset;
  if (streetMarqueeOffset >= streetMarqueeCycleWidth) {
    streetMarqueeOffset = 0;
    streetMarqueePauseUntil = nowMs + kStreetMarqueePauseMs;
  }
  drawStreetMarqueeFrame();
}

String formatTurnDistance(const Navigation& navigation) {
  String title = toDisplayAscii(navigation.title);
  title.trim();

  float meters = 0.0f;
  if (parseDistanceMeters(title, meters) && meters < 0.5f) {
    return "Now";
  }

  bool numericZero = title.length() > 0;
  bool hasDigit = false;
  bool hasDecimalPoint = false;
  for (size_t i = 0; i < title.length(); ++i) {
    const char character = title[i];
    if (isDigit(character)) {
      hasDigit = true;
    } else if (character == '.' && !hasDecimalPoint) {
      hasDecimalPoint = true;
    } else {
      numericZero = false;
      break;
    }
  }
  if (numericZero && hasDigit && title.toFloat() == 0.0f) {
    return "Now";
  }

  return formatDistance(title, "Turn distance unavailable");
}

String formatDestinationDistance(const Navigation& navigation) {
  const String distance =
      formatDistance(navigation.distance, "No distance");
  if (distance == "No distance") {
    return distance;
  }
  return "DEST " + distance;
}

void drawTurnDistance(const Navigation& navigation) {
  const String distance = formatTurnDistance(navigation);
  if (distance == renderedTurnDistance) {
    return;
  }
  clearSafeRegion(kScreenCenter, kTurnDistanceTop, 160,
                  kTurnDistanceHeight);
  const bool isRawTitle =
      distance == toDisplayAscii(navigation.title) &&
      distance != "Turn distance unavailable";
  const bool unavailable = distance == "Turn distance unavailable";
  drawCenteredText(distance, kTurnDistanceBaseline,
                   unavailable ? &FreeSansBold12pt7b
                               : isRawTitle ? &FreeSansBold18pt7b
                                            : &FreeSansBold24pt7b,
                   kAccent, 160);
  renderedTurnDistance = distance;
}

void drawDestinationDistance(const Navigation& navigation) {
  const String distance = formatDestinationDistance(navigation);
  if (distance == renderedDestinationDistance) {
    return;
  }
  clearSafeRegion(kScreenCenter, kDestinationTop, 150, kDestinationHeight);
  drawCenteredText(distance, kDestinationBaseline, &FreeSansBold12pt7b,
                   kMuted, 150);
  renderedDestinationDistance = distance;
}

bool maneuverFromText(const String& directions, Maneuver& maneuver) {
  const String text = lowercaseAscii(directions);
  if (text.indexOf("u-turn") >= 0 || text.indexOf("uturn") >= 0) {
    maneuver = Maneuver::UTurn;
    return true;
  }

  struct ManeuverPhrase {
    const char* text;
    Maneuver maneuver;
  };
  constexpr ManeuverPhrase kManeuverPhrases[] = {
      {"slight left", Maneuver::Left}, {"slight right", Maneuver::Right},
      {"sharp left", Maneuver::Left},  {"sharp right", Maneuver::Right},
      {"bear left", Maneuver::Left},   {"bear right", Maneuver::Right},
      {"keep left", Maneuver::Left},   {"keep right", Maneuver::Right},
      {"stay left", Maneuver::Left},   {"stay right", Maneuver::Right},
      {"turn left", Maneuver::Left},   {"turn right", Maneuver::Right},
      {"left turn", Maneuver::Left},   {"right turn", Maneuver::Right},
      {"merge left", Maneuver::Left},  {"merge right", Maneuver::Right},
      {"exit left", Maneuver::Left},   {"exit right", Maneuver::Right},
      {"take left", Maneuver::Left},   {"take right", Maneuver::Right}};

  int earliestMatch = -1;
  for (const ManeuverPhrase& phrase : kManeuverPhrases) {
    const int match = text.indexOf(phrase.text);
    if (match >= 0 && (earliestMatch < 0 || match < earliestMatch)) {
      earliestMatch = match;
      maneuver = phrase.maneuver;
    }
  }
  if (earliestMatch >= 0) {
    return true;
  }

  String trimmedText = text;
  trimmedText.trim();
  if (trimmedText == "left" || trimmedText.startsWith("left ") ||
      trimmedText.startsWith("left,") || trimmedText.startsWith("left:")) {
    maneuver = Maneuver::Left;
    return true;
  }
  if (trimmedText == "right" || trimmedText.startsWith("right ") ||
      trimmedText.startsWith("right,") || trimmedText.startsWith("right:")) {
    maneuver = Maneuver::Right;
    return true;
  }
  return false;
}

void drawVectorArrow(Maneuver maneuver) {
  display.fillRect(kArrowLeft, kArrowTop, kArrowSize, kArrowSize, kBackground);
  switch (maneuver) {
    case Maneuver::Left:
      display.fillTriangle(82, 116, 113, 84, 113, 148, kAccent);
      display.fillRect(108, 109, 50, 14, kAccent);
      break;
    case Maneuver::Right:
      display.fillTriangle(158, 116, 127, 84, 127, 148, kAccent);
      display.fillRect(82, 109, 50, 14, kAccent);
      break;
    case Maneuver::UTurn:
      display.fillRect(111, 106, 14, 43, kAccent);
      display.fillRect(94, 94, 31, 14, kAccent);
      display.fillRect(94, 94, 14, 26, kAccent);
      display.fillTriangle(101, 78, 82, 101, 120, 101, kAccent);
      break;
    case Maneuver::Straight:
    default:
      display.fillTriangle(120, 78, 84, 115, 156, 115, kAccent);
      display.fillRect(112, 108, 16, 46, kAccent);
      break;
  }
}

void drawScaledNavigationIcon(const Navigation& navigation) {
  maneuverCanvas.fillScreen(0);
  for (int y = 0; y < kArrowSize; ++y) {
    const int sourceY = y * 48 / kArrowSize;
    for (int x = 0; x < kArrowSize; ++x) {
      const int sourceX = x * 48 / kArrowSize;
      const int sourceByte = sourceY * 6 + sourceX / 8;
      const uint8_t sourceMask = 0x80 >> (sourceX % 8);
      if ((navigation.icon[sourceByte] & sourceMask) != 0) {
        maneuverCanvas.drawPixel(x, y, 1);
      }
    }
  }
  display.drawBitmap(kArrowLeft, kArrowTop, maneuverCanvas.getBuffer(),
                     kArrowSize, kArrowSize, kAccent, kBackground);
}

void updateTurnArrow(const Navigation& navigation, bool force = false) {
  Maneuver maneuver = Maneuver::Straight;
  const bool textHasManeuver =
      maneuverFromText(navigation.directions, maneuver);
  const bool useIcon = navigation.hasIcon && !textHasManeuver;
  const bool changed =
      !renderedArrow || renderedArrowHasIcon != useIcon ||
      (useIcon
           ? renderedArrowCrc != navigation.iconCRC
           : renderedArrowManeuver != maneuver);
  if (!force && !changed) {
    return;
  }

  if (useIcon) {
    drawScaledNavigationIcon(navigation);
  } else {
    drawVectorArrow(maneuver);
  }
  renderedArrow = true;
  renderedArrowHasIcon = useIcon;
  renderedArrowCrc = navigation.iconCRC;
  renderedArrowManeuver = maneuver;
}

void drawNavigationContent(const Navigation& navigation, bool force,
                           uint32_t nowMs) {
  if (force) {
    renderedStreet = "";
    renderedTurnDistance = "";
    renderedDestinationDistance = "";
    renderedArrow = false;
  }
  drawStreetName(navigation, nowMs);
  updateTurnArrow(navigation, force);
  drawTurnDistance(navigation);
  drawDestinationDistance(navigation);
}

void drawWaitingForPhone() {
  drawCenteredText("vrroommm", 79, &FreeSansBold12pt7b, kPrimary,
                   210);
}

void drawRpmState() {
  drawLargeRpm(smoothedRpm);
}

void drawReroutingState(const Navigation& navigation) {
  display.drawTriangle(120, 82, 78, 151, 162, 151, kRpmWarnColor);
  display.fillTriangle(120, 96, 93, 143, 147, 143, kBackground);
  drawCenteredText("!", 133, &FreeSansBold24pt7b, kRpmWarnColor, 60);
  drawCenteredText("REROUTING", 174, &FreeSansBold18pt7b, kRpmWarnColor,
                   190);
  const String detail = toDisplayAscii(navigation.directions);
  if (!isMissingValue(navigation.directions)) {
    drawCenteredText(detail, 196, &FreeSansBold12pt7b, kPrimary, 190);
  }
}

void drawArrivedState() {
  drawCenteredText("ARRIVED", 137, &FreeSansBold24pt7b, kRpmLowColor, 200);
  drawCenteredText("Destination reached", 163, &FreeSansBold12pt7b, kPrimary,
                   205);
}

bool drawNeedleRpmUi(bool waitingForPhone, bool redraw) {
  const NeedleRpmUi::Palette palette = {
      kBackground, kPrimary, kMuted, kArcTrackColor, GC9A01A_RED};
  return NeedleRpmUi::draw(display, smoothedRpm, RPM_MAX, RPM_WARN,
                           RPM_REDLINE, palette, waitingForPhone, redraw);
}

void renderScreenState(ScreenState state, const Navigation& navigation,
                       uint32_t nowMs) {
  if ((state == ScreenState::Rpm || state == ScreenState::Disconnected) &&
      useNeedleRpmUi) {
    if (drawNeedleRpmUi(state == ScreenState::Disconnected, true)) {
      renderedState = state;
      screenNeedsRedraw = false;
      return;
    }
  }

  display.fillScreen(kBackground);
  lastArcSegments = -1;
  lastDisplayedRpm = -1;
  updateRpmArc(smoothedRpm);
  drawHeader(navigation, state, nowMs);
  drawPhoneDot();

  switch (state) {
    case ScreenState::Disconnected:
      drawWaitingForPhone();
      drawLargeRpm(smoothedRpm);
      drawLargeRpmLabel();
      break;
    case ScreenState::Rpm:
      drawLargeRpm(smoothedRpm);
      drawLargeRpmLabel();
      break;
    case ScreenState::Navigating:
      drawNavigationContent(navigation, true, nowMs);
      break;
    case ScreenState::Rerouting:
      drawReroutingState(navigation);
      break;
    case ScreenState::Arrived:
      drawArrivedState();
      break;
    case ScreenState::Uninitialized:
      break;
  }
  renderedState = state;
  screenNeedsRedraw = false;
}

void beginScreenTransition(uint32_t nowMs, uint32_t durationMs,
                           bool commitNavigation) {
  if (screenTransitionActive) {
    screenTransitionDurationMs =
        max(screenTransitionDurationMs, durationMs);
    screenTransitionCommitsNavigation |= commitNavigation;
    return;
  }
  screenTransitionActive = true;
  screenTransitionStartedAt = nowMs;
  screenTransitionDurationMs = durationMs;
  lastScreenTransitionFrameAt = nowMs - kTransitionFrameIntervalMs;
  screenTransitionCommitsNavigation = commitNavigation;
}

void drawScreenTransition(uint32_t nowMs) {
  if (!screenTransitionActive ||
      nowMs - lastScreenTransitionFrameAt < kTransitionFrameIntervalMs) {
    return;
  }
  lastScreenTransitionFrameAt = nowMs;
  const uint32_t elapsedMs = nowMs - screenTransitionStartedAt;
  const float progress =
      min(1.0f, static_cast<float>(elapsedMs) / screenTransitionDurationMs);
  const float easedProgress = progress * progress * (3.0f - 2.0f * progress);
  constexpr int kCoverRadius = 172;
  display.fillCircle(kScreenCenter, kScreenCenter,
                     lroundf(kCoverRadius * easedProgress), kBackground);
  if (elapsedMs >= screenTransitionDurationMs) {
    if (screenTransitionCommitsNavigation) {
      navigationMode = navigationTransitionTarget;
    }
    screenTransitionActive = false;
    screenTransitionCommitsNavigation = false;
    screenNeedsRedraw = true;
  }
}

void updateNavigationMode(bool requestedMode, uint32_t nowMs) {
  if (screenTransitionActive) {
    return;
  }
  if (requestedMode == navigationMode) {
    navigationCandidate = requestedMode;
    return;
  }
  if (requestedMode != navigationCandidate) {
    navigationCandidate = requestedMode;
    navigationCandidateSince = nowMs;
    return;
  }
  if (nowMs - navigationCandidateSince >= kNavigationHysteresisMs) {
    navigationTransitionTarget = requestedMode;
    beginScreenTransition(nowMs, kNavigationTransitionDurationMs, true);
  }
}

void drawStartupSplash(uint32_t nowMs) {
  display.fillScreen(kBackground);
  drawCenteredText("TACHONAV", 119, &FreeSansBold18pt7b, kPrimary, 205);
  drawCenteredText("STARTING", 146, &FreeSansBold9pt7b, kMuted, 180);
  startupPhase = StartupPhase::SweepOut;
  startupSegment = 0;
  startupLastFrameAt = nowMs - kStartupSegmentIntervalMs;
}

void updateStartupAnimation(uint32_t nowMs) {
  if (startupPhase == StartupPhase::SweepOut ||
      startupPhase == StartupPhase::SweepBack) {
    if (nowMs - startupLastFrameAt < kStartupSegmentIntervalMs) {
      return;
    }
    startupLastFrameAt = nowMs;
    const int segment = startupPhase == StartupPhase::SweepOut
                            ? startupSegment
                            : kArcSegmentCount - 1 - startupSegment;
    if (startupPhase == StartupPhase::SweepOut) {
      const float segmentRpm =
          (segment + 0.5f) * RPM_MAX / kArcSegmentCount;
      drawRpmArcSegment(segment, rpmZoneColor(segmentRpm));
    } else {
      drawRpmArcSegment(segment, kBackground);
    }
    ++startupSegment;
    if (startupSegment >= kArcSegmentCount) {
      if (startupPhase == StartupPhase::SweepOut) {
        startupPhase = StartupPhase::SweepBack;
        startupSegment = 0;
      } else {
        startupPhase = StartupPhase::Reveal;
        beginScreenTransition(nowMs, kStartupTransitionDurationMs, false);
      }
    }
  } else if (startupPhase == StartupPhase::Reveal) {
    drawScreenTransition(nowMs);
    if (!screenTransitionActive) {
      startupPhase = StartupPhase::Complete;
#if RPM_SIMULATE
      rpmSimulationStartedAt = nowMs;
#endif
      lastRpmUpdateAt = nowMs;
      smoothedRpm = 0;
      screenNeedsRedraw = true;
    }
  }
}

void connectionCallback(bool connected) {
  phoneConnected.store(connected);
}

void configurationCallback(Config config, uint32_t first, uint32_t second) {
  if (config == CF_NAV_DATA) {
    navigationDataActive.store(first != 0);
  } else if (config == CF_RTW) {
    pendingDayTheme.store(second != 0 ? 1 : 0);
  } else if (config == CF_HR24) {
    pendingNeedleRpmUi.store(second != 0 ? 1 : 0);
  }
}

void applyPendingRpmUi() {
  const int requestedUi = pendingNeedleRpmUi.exchange(-1);
  if (requestedUi < 0) {
    return;
  }

  const bool nextUseNeedleUi = requestedUi != 0;
  if (nextUseNeedleUi != useNeedleRpmUi) {
    useNeedleRpmUi = nextUseNeedleUi;
    if (renderedState == ScreenState::Rpm ||
        renderedState == ScreenState::Disconnected) {
      screenNeedsRedraw = true;
    }
  }
}

void applyPendingTheme(uint32_t nowMs) {
  const int requestedTheme = pendingDayTheme.exchange(-1);
  if (requestedTheme < 0 || (requestedTheme != 0) == dayTheme) {
    return;
  }

  applyTheme(requestedTheme != 0);
  if (startupPhase == StartupPhase::Complete ||
      startupPhase == StartupPhase::Reveal) {
    beginScreenTransition(nowMs, kThemeTransitionDurationMs, false);
  } else {
    drawStartupSplash(nowMs);
  }
  screenNeedsRedraw = true;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(RPM_PIN, INPUT_PULLDOWN);
#if !RPM_SIMULATE
  attachInterrupt(digitalPinToInterrupt(RPM_PIN), onRpmPulse, RISING);
#endif

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  display.begin(40000000);
  display.setRotation(kDisplayRotationDegrees / 90);
  applyTheme(kStartWithDayTheme);
  drawStartupSplash(millis());

  watch.setConnectionCallback(connectionCallback);
  watch.setConfigurationCallback(configurationCallback);
  watch.set24Hour(true);
  watch.begin();
}

void loop() {
  watch.loop();
  const uint32_t now = millis();
  applyPendingTheme(now);
  applyPendingRpmUi();

  const bool connected = phoneConnected.load();
  if (connected != lastObservedPhoneConnected) {
    lastObservedPhoneConnected = connected;
    phoneToastUntil = now + kConnectionToastDurationMs;
  }

  if (startupPhase != StartupPhase::Complete) {
    updateRpmEstimate(now);
    updateStartupAnimation(now);
    return;
  }

  Navigation& navigation = watch.getNavigation();
  const bool requestedNavigation =
      connected &&
      (navigationDataActive.load() || navigation.active);
  updateNavigationMode(requestedNavigation, now);
  drawScreenTransition(now);
  const bool rpmUpdated = updateRpmEstimate(now);
  if (screenTransitionActive) {
    return;
  }

  const ScreenState state = determineScreenState(connected, navigation);
  const bool toastActive = connectionToastActive(now);
  if (renderedPhoneToast && !toastActive) {
    screenNeedsRedraw = true;
  }
  if (screenNeedsRedraw || state != renderedState) {
    renderScreenState(state, navigation, now);
    return;
  }

  if (rpmUpdated) {
    const bool needleUiActive =
        useNeedleRpmUi &&
        (state == ScreenState::Rpm || state == ScreenState::Disconnected) &&
        drawNeedleRpmUi(state == ScreenState::Disconnected, false);
    if (!needleUiActive) {
      updateRpmArc(smoothedRpm);
      if (state == ScreenState::Disconnected || state == ScreenState::Rpm) {
        drawLargeRpm(smoothedRpm);
      }
    }
  }

  if (state == ScreenState::Navigating) {
    drawNavigationContent(navigation, false, now);
  }

  const String headerStatus =
      (state == ScreenState::Navigating || state == ScreenState::Rerouting)
          ? formatNavigationHeader(navigation)
          : "";
  if (!headerInitialized || headerStatus != renderedHeaderStatus ||
      toastActive != renderedPhoneToast) {
    drawHeader(navigation, state, now);
  }
}
