#include <Arduino.h>
#include <Adafruit_GC9A01A.h>
#include <Adafruit_GFX.h>
#include <ChronosESP32.h>
#include <SPI.h>

#include <atomic>

// === RPM FEATURE ===
#ifndef RPM_SIMULATE
#define RPM_SIMULATE 1
#endif
constexpr bool kStartWithDayTheme = false;
constexpr uint8_t RPM_PIN = 3;
constexpr float PULSES_PER_REV = 1.0f;
constexpr uint16_t RPM_MAX = 9000;
constexpr uint16_t RPM_REDLINE = 6000;
constexpr uint16_t RPM_WARN = 4000;
constexpr uint32_t MIN_PULSE_GAP_US = 1500;

namespace {

uint16_t kBackground = GC9A01A_BLACK;
uint16_t kPrimary = GC9A01A_WHITE;
uint16_t kAccent = GC9A01A_CYAN;
uint16_t kMuted = GC9A01A_LIGHTGREY;
uint16_t kPanel = 0x10A3;
uint16_t kOutline = 0x31A6;
uint16_t kRpmLowColor = GC9A01A_GREEN;
uint16_t kRpmWarnColor = GC9A01A_YELLOW;
uint16_t kRpmRedlineColor = GC9A01A_RED;
constexpr int kScreenCenter = 120;
constexpr int kSafeRadius = 108;
constexpr int kSafeInset = 4;
constexpr int kTickerWidth = 184;
constexpr int kTickerHeight = 16;
constexpr int kTickerY = 154;
constexpr uint8_t kTickerFontSize = 2;
constexpr uint32_t kRpmUpdateIntervalMs = 50;
constexpr uint32_t kNavigationHysteresisMs = 700;
constexpr uint32_t kNavigationTransitionDurationMs = 180;
constexpr uint32_t kThemeTransitionDurationMs = 500;
constexpr uint32_t kStartupTransitionDurationMs = 500;
constexpr uint32_t kNavigationTransitionFrameMs = 16;
constexpr float kRpmRiseTimeMs = 140.0f;
constexpr float kRpmFallTimeMs = 240.0f;
constexpr int kArcSegmentCount = 270;
constexpr int kArcOuterRadius = 108;
constexpr int kArcInnerRadius = 103;
constexpr int kRpmDisplayStep = 25;

ChronosESP32 watch("TachoNav");
Adafruit_GC9A01A display(&SPI, TFT_DC, TFT_CS, TFT_RST);
GFXcanvas1 instructionCanvas(kTickerWidth, kTickerHeight);
std::atomic<bool> displayDirty{true};
std::atomic<bool> phoneConnected{false};
std::atomic<bool> navigationDataActive{false};
String displayedInstruction;
uint32_t instructionStartedAt = 0;
uint32_t lastTickerFrameAt = 0;
bool navigationMode = false;
bool navigationCandidate = false;
uint32_t navigationCandidateSince = 0;
bool navigationTransitionTarget = false;
bool screenTransitionActive = false;
bool screenTransitionCommitsNavigation = false;
uint32_t screenTransitionStartedAt = 0;
uint32_t screenTransitionDurationMs = 0;
uint32_t lastScreenTransitionFrameAt = 0;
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

bool dayTheme = kStartWithDayTheme;

void drawCentered(String text, int y, uint8_t size, uint16_t color,
                  int maxWidth = 220);

void applyTheme(bool useDayTheme) {
  dayTheme = useDayTheme;
  if (dayTheme) {
    kBackground = GC9A01A_WHITE;
    kPrimary = GC9A01A_BLACK;
    kAccent = 0x001F;
    kMuted = 0x528A;
    kPanel = 0xEF7D;
    kOutline = 0x7BEF;
    kRpmLowColor = 0x0445;
    kRpmWarnColor = 0xE500;
    kRpmRedlineColor = 0xC920;
  } else {
    kBackground = GC9A01A_BLACK;
    kPrimary = GC9A01A_WHITE;
    kAccent = GC9A01A_CYAN;
    kMuted = GC9A01A_LIGHTGREY;
    kPanel = 0x10A3;
    kOutline = 0x31A6;
    kRpmLowColor = GC9A01A_GREEN;
    kRpmWarnColor = GC9A01A_YELLOW;
    kRpmRedlineColor = GC9A01A_RED;
  }
}

// === RPM FEATURE ===
void IRAM_ATTR onRpmPulse() {
  const uint32_t now = micros();
  portENTER_CRITICAL_ISR(&rpmMux);
  const uint32_t gap = now - lastRpmPulseUs;
  if (lastRpmPulseUs == 0 || gap >= MIN_PULSE_GAP_US) {
    rpmPeriodUs =
        (lastRpmPulseUs == 0 || gap > 500000) ? 0 : gap;
    lastRpmPulseUs = now;
  }
  portEXIT_CRITICAL_ISR(&rpmMux);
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

  if (lastPulse == 0 || (micros() - lastPulse) > 500000 || period == 0) {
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
  const float innerRadius = dayTheme ? 101.0f : kArcInnerRadius;
  const float outerRadius = dayTheme ? 110.0f : kArcOuterRadius;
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

void drawRpmArcMarkers() {
  constexpr float kPi = 3.14159265f;
  constexpr float kArcStartDegrees = 135.0f;
  constexpr float kArcSweepDegrees = 270.0f;
  const int outerRadius = dayTheme ? 110 : kArcOuterRadius;
  const int markerLength = dayTheme ? 2 : 4;
  for (uint16_t rpm = 0; rpm <= RPM_MAX; rpm += 1000) {
    const float angle =
        (kArcStartDegrees + kArcSweepDegrees * rpm / RPM_MAX) * kPi / 180.0f;
    for (int radius = outerRadius + 1;
         radius <= outerRadius + markerLength; ++radius) {
      display.drawPixel(kScreenCenter + lroundf(radius * cosf(angle)),
                        kScreenCenter + lroundf(radius * sinf(angle)),
                        kMuted);
    }
  }
}

void updateRpmArc(float rpm) {
  const int segments = constrain(
      static_cast<int>(rpm * kArcSegmentCount / RPM_MAX), 0,
      kArcSegmentCount);
  const bool changed = lastArcSegments != segments;
  if (lastArcSegments < 0) {
    for (int i = 0; i < kArcSegmentCount; ++i) {
      drawRpmArcSegment(i, kBackground);
    }
    lastArcSegments = 0;
  }

  for (int i = lastArcSegments; i < segments; ++i) {
    const float segmentRpm =
        (i + 0.5f) * RPM_MAX / kArcSegmentCount;
    drawRpmArcSegment(i, rpmZoneColor(segmentRpm));
  }
  for (int i = lastArcSegments - 1; i >= segments; --i) {
    drawRpmArcSegment(i, kBackground);
  }
  lastArcSegments = segments;
  if (changed) {
    drawRpmArcMarkers();
  }
}

void drawRpmDisplay(float rpm) {
  const int displayRpm = constrain(
      static_cast<int>(lroundf(rpm / kRpmDisplayStep) * kRpmDisplayStep), 0,
      RPM_MAX);
  updateRpmArc(rpm);
  if (navigationMode) {
    if (displayRpm != lastDisplayedRpm) {
      display.fillRect(66, 201, 108, 16, kBackground);
      drawCentered(String(displayRpm) + " RPM", 202, 1, rpmZoneColor(rpm),
                   100);
      lastDisplayedRpm = displayRpm;
    }
  } else if (displayRpm != lastDisplayedRpm) {
    display.fillRect(24, 82, 192, 60, kBackground);
    drawCentered(String(displayRpm), 96, 5, rpmZoneColor(rpm), 190);
    drawCentered("RPM", 145, 2, kMuted);
    lastDisplayedRpm = displayRpm;
  }
}

void drawSimulationIndicator() {
#if RPM_SIMULATE
  drawCentered(navigationMode ? "SIM" : "SIMULATION",
               navigationMode ? 220 : 166, 1, kMuted);
#endif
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
  lastScreenTransitionFrameAt = nowMs - kNavigationTransitionFrameMs;
  screenTransitionCommitsNavigation = commitNavigation;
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

void drawScreenTransition(uint32_t nowMs) {
  if (!screenTransitionActive ||
      nowMs - lastScreenTransitionFrameAt <
          kNavigationTransitionFrameMs) {
    return;
  }
  lastScreenTransitionFrameAt = nowMs;

  const uint32_t elapsedMs = nowMs - screenTransitionStartedAt;
  const float progress =
      min(1.0f, static_cast<float>(elapsedMs) /
                    screenTransitionDurationMs);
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
    displayDirty.store(true);
  }
}

void textBounds(const String& text, int x, int y, uint8_t size, int16_t& x1,
                int16_t& y1, uint16_t& width, uint16_t& height) {
  display.setTextSize(size);
  display.getTextBounds(text.c_str(), x, y, &x1, &y1, &width, &height);
}

int measuredTextWidth(const String& text, uint8_t size) {
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  textBounds(text, 0, 0, size, x1, y1, width, height);
  return width;
}

int safeTextWidth(const String& text, int y, uint8_t size) {
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  textBounds(text.length() == 0 ? String("Ag") : text, 0, y, size, x1, y1,
             width, height);
  if (height == 0) {
    return 0;
  }

  const int top = y1;
  const int bottom = top + height - 1;
  const int verticalDistance =
      max(abs(top - kScreenCenter), abs(bottom - kScreenCenter));
  if (verticalDistance >= kSafeRadius) {
    return 0;
  }

  const float halfChord =
      sqrtf(kSafeRadius * kSafeRadius -
            verticalDistance * verticalDistance);
  return max(0, static_cast<int>(2 * halfChord) - kSafeInset * 2);
}

String fitText(String text, uint8_t size, int maxWidth) {
  if (measuredTextWidth(text, size) <= maxWidth) {
    return text;
  }

  const String suffix = "...";
  while (text.length() > 0 &&
         measuredTextWidth(text + suffix, size) > maxWidth) {
    text.remove(text.length() - 1);
  }
  return text.length() > 0 ? text + suffix : "";
}

void drawCentered(String text, int y, uint8_t size, uint16_t color,
                  int maxWidth) {
  const int safeWidth = safeTextWidth(text, y, size);
  text = fitText(text, size, min(maxWidth, safeWidth));
  if (text.length() == 0) {
    return;
  }

  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  textBounds(text, 0, y, size, x1, y1, width, height);
  display.setTextColor(color);
  display.setCursor(kScreenCenter - width / 2 - x1, y);
  display.print(text);
}

void drawInstructionTicker(const String& instruction, uint32_t now) {
  if (instruction != displayedInstruction) {
    displayedInstruction = instruction;
    instructionStartedAt = now;
  }

  const int textWidth = measuredTextWidth(instruction, kTickerFontSize);
  const int overflow = max(0, textWidth - kTickerWidth);
  int scrollOffset = 0;
  if (overflow > 0) {
    constexpr uint32_t kPauseMs = 900;
    constexpr uint32_t kPixelsPerSecond = 24;
    const uint32_t scrollDuration =
        (static_cast<uint32_t>(overflow) * 1000) / kPixelsPerSecond;
    const uint32_t cycleDuration = 2 * kPauseMs + scrollDuration;
    const uint32_t phase = (now - instructionStartedAt) % cycleDuration;
    if (phase > kPauseMs) {
      scrollOffset = phase < kPauseMs + scrollDuration
                         ? ((phase - kPauseMs) * kPixelsPerSecond) / 1000
                         : overflow;
    }
  }

  instructionCanvas.fillScreen(0);
  instructionCanvas.setTextSize(kTickerFontSize);
  instructionCanvas.setTextColor(1);
  const int textX = overflow == 0 ? (kTickerWidth - textWidth) / 2
                                  : -scrollOffset;
  instructionCanvas.setCursor(textX, 0);
  instructionCanvas.print(instruction);
  display.drawBitmap(kScreenCenter - kTickerWidth / 2, kTickerY,
                     instructionCanvas.getBuffer(), kTickerWidth,
                     kTickerHeight, kPrimary, kBackground);
}

String formatEta(const Navigation& navigation) {
  String eta = navigation.eta;
  eta.trim();

  String normalized = eta;
  normalized.toLowerCase();
  if (normalized.startsWith("arrive by ")) {
    eta.remove(0, 10);
  } else if (normalized.startsWith("arrive ")) {
    eta.remove(0, 7);
  } else if (normalized.startsWith("by ")) {
    eta.remove(0, 3);
  }
  eta.trim();

  if (eta.length() > 0) {
    return "BY " + eta;
  }
  if (navigation.duration.length() > 0) {
    return "IN " + navigation.duration;
  }
  return "";
}

void drawFrame() {
  display.drawCircle(kScreenCenter, kScreenCenter, 116, kOutline);
  display.drawCircle(kScreenCenter, kScreenCenter, 113, kPanel);
}

void drawStartupAnimation() {
  display.fillScreen(kBackground);
  drawFrame();
  drawCentered("TACHONAV", 103, 3, kPrimary);
  drawCentered("STARTING", 132, 1, kMuted);
  for (int segment = 0; segment < kArcSegmentCount; ++segment) {
    const float segmentRpm =
        (segment + 0.5f) * RPM_MAX / kArcSegmentCount;
    drawRpmArcSegment(segment, rpmZoneColor(segmentRpm));
    delay(2);
  }
  for (int segment = kArcSegmentCount - 1; segment >= 0; --segment) {
    drawRpmArcSegment(segment, kBackground);
    delay(2);
  }
  delay(180);
}

void transitionFromStartup() {
  beginScreenTransition(millis(), kStartupTransitionDurationMs, false);
  while (screenTransitionActive) {
    watch.loop();
    drawScreenTransition(millis());
    delay(1);
  }
}

void drawConnectionBadge(bool connected) {
  constexpr int badgeX = 56;
  constexpr int badgeY = 35;
  constexpr int badgeWidth = 128;
  constexpr int badgeHeight = 22;
  const uint16_t color = connected ? kRpmLowColor : kRpmWarnColor;
  display.fillRoundRect(badgeX, badgeY, badgeWidth, badgeHeight, 11, kPanel);
  display.fillCircle(badgeX + 13, badgeY + badgeHeight / 2, 3, color);
  drawCentered(connected ? "PHONE CONNECTED" : "PHONE DISCONNECTED",
               badgeY + 7, 1, color, badgeWidth - 26);
}

void drawNavigationScreen(const Navigation& navigation) {
  display.drawCircle(kScreenCenter, 83, 27, kOutline);
  if (navigation.hasIcon) {
    display.drawBitmap(96, 59, navigation.icon, 48, 48, kAccent);
  } else {
    display.drawLine(120, 62, 120, 92, kAccent);
    display.drawLine(120, 62, 107, 76, kAccent);
    display.drawLine(120, 62, 133, 76, kAccent);
  }

  drawCentered("DISTANCE TO TURN", 111, 1, kMuted);
  const String turnDistance =
      navigation.title.length() > 0 ? navigation.title : "--";
  drawCentered(turnDistance, 121, 2, kAccent);
  drawCentered("TO DEST " + navigation.distance, 140, 1, kMuted, 172);
  display.drawFastHLine(52, 150, 136, kOutline);
  drawInstructionTicker(navigation.directions, millis());

  const String footer = formatEta(navigation);
  constexpr int footerX = 50;
  constexpr int footerY = 177;
  constexpr int footerWidth = 140;
  constexpr int footerHeight = 23;
  display.drawRoundRect(footerX, footerY, footerWidth, footerHeight, 10,
                        kOutline);
  drawCentered(footer, footerY + 3, 2, kAccent, footerWidth - 16);
}

void renderScreen() {
  display.fillScreen(kBackground);
  drawFrame();
  const bool connected = phoneConnected.load();
  drawConnectionBadge(connected);

  Navigation& navigation = watch.getNavigation();
  lastArcSegments = -1;
  lastDisplayedRpm = -1;
  if (navigationMode) {
    drawNavigationScreen(navigation);
  } else {
    displayedInstruction = "";
  }
  drawRpmDisplay(smoothedRpm);
  drawSimulationIndicator();
}

void connectionCallback(bool connected) {
  phoneConnected.store(connected);
  displayDirty.store(true);
  Serial.println(connected ? "Chronos phone connected"
                           : "Chronos phone disconnected");
}

void configurationCallback(Config config, uint32_t first, uint32_t second) {
  if (config == CF_NAV_DATA) {
    const bool active = first != 0;
    navigationDataActive.store(active);
    Serial.println(active ? "[NAV] Chronos navigation active"
                          : "[NAV] Chronos navigation inactive");
  } else if (config == CF_NAV_ICON && first == 2 && navigationMode) {
    displayDirty.store(true);
  } else if (config == CF_RTW) {
    const bool useDayTheme = second != 0;
    if (useDayTheme != dayTheme) {
      applyTheme(useDayTheme);
      beginScreenTransition(millis(), kThemeTransitionDurationMs, false);
      displayDirty.store(true);
    }
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);

  // === RPM FEATURE ===
  pinMode(RPM_PIN, INPUT_PULLDOWN);
#if !RPM_SIMULATE
  attachInterrupt(digitalPinToInterrupt(RPM_PIN), onRpmPulse, RISING);
#endif

  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  display.begin(40000000);
  display.setRotation(0);
  applyTheme(kStartWithDayTheme);
  display.fillScreen(kBackground);

  watch.setConnectionCallback(connectionCallback);
  watch.setConfigurationCallback(configurationCallback);
  drawStartupAnimation();
  watch.begin();
  transitionFromStartup();

  Serial.print("Chronos BLE address: ");
  Serial.println(watch.getAddress());
  renderScreen();
  displayDirty.store(false);
  lastRpmUpdateAt = millis();
#if RPM_SIMULATE
  rpmSimulationStartedAt = lastRpmUpdateAt;
  Serial.println("[RPM] Simulation enabled");
#else
  Serial.println("[RPM] Hardware pulse input enabled");
#endif
}

void loop() {
  watch.loop();

  // === RPM FEATURE ===
  const uint32_t now = millis();
  Navigation& navigation = watch.getNavigation();
  updateNavigationMode(navigationDataActive.load() || navigation.active, now);
  drawScreenTransition(now);
  const bool rpmUpdated = updateRpmEstimate(now);

  if (displayDirty.exchange(false)) {
    if (!screenTransitionActive) {
      renderScreen();
    }
  } else if (rpmUpdated && !screenTransitionActive) {
    drawRpmDisplay(smoothedRpm);
  }

  if (!screenTransitionActive && navigationMode &&
      navigation.directions == displayedInstruction &&
      measuredTextWidth(navigation.directions, kTickerFontSize) >
          kTickerWidth &&
      now - lastTickerFrameAt >= 50) {
    lastTickerFrameAt = now;
    drawInstructionTicker(navigation.directions, now);
  }
}
