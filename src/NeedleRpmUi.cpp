#include "NeedleRpmUi.h"

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold24pt7b.h>

#include <math.h>
#include <new>
#include <stdio.h>

namespace NeedleRpmUi {
namespace {

constexpr int kSize = 240;
constexpr int kCenterX = 120;
constexpr int kCenterY = 120;
constexpr int kFaceRadius = 119;
constexpr float kStartAngle = 138.0f;
constexpr float kSweepAngle = 194.0f;
constexpr float kRingOuterRadius = 111.0f;
constexpr float kRingInnerRadius = 103.0f;
constexpr float kNeedleBaseRadius = 58.0f;
constexpr float kNeedleShoulderRadius = 77.5f;
constexpr float kNeedleTipRadius = 109.0f;
constexpr int kPillCenterX = 106;
constexpr int kPillCenterY = 132;
constexpr int kPillRadius = 34;
constexpr int kReadoutRightX = 196;
constexpr int kReadoutRoundStep = 10;
constexpr uint32_t kFrameIntervalMs = 33;
constexpr float kNeedleTauSeconds = 0.050f;
constexpr float kReadoutTauSeconds = 0.120f;
constexpr float kRadiansPerDegree = 0.017453292f;

uint16_t color565(uint8_t red, uint8_t green, uint8_t blue) {
  return ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3);
}

RpmGauge gauge;
bool initializationAttempted = false;
bool gaugeReady = false;

}  // namespace

bool RpmGauge::begin(Adafruit_GC9A01A& display, uint16_t maxRpm,
                     float warnRpm, float redlineRpm,
                     const Palette& palette) {
  _display = &display;
  _maxRpm = maxRpm == 0 ? 1 : maxRpm;
  _warnRpm = warnRpm;
  _redlineRpm = redlineRpm;
  setPalette(palette);
  _frame = new (std::nothrow) GFXcanvas16(kSize, kSize);
  if (_frame == nullptr || _frame->getBuffer() == nullptr) {
    delete _frame;
    _frame = nullptr;
    Serial.println(
        "Needle RPM UI: unable to allocate framebuffer; using original RPM UI");
    return false;
  }
  _lastFrameAt = millis();
  render(0.0f, 0.0f, false);
  return true;
}

void RpmGauge::setPalette(const Palette& palette) {
  const bool changed = _palette.background != palette.background ||
                       _palette.primary != palette.primary ||
                       _palette.muted != palette.muted ||
                       _palette.track != palette.track ||
                       _palette.needle != palette.needle;
  if (!changed) {
    return;
  }
  _palette = palette;
  _clearDisplayBeforeRender = true;
  const bool lightMode = palette.background == GC9A01A_WHITE;
  if (lightMode) {
    _faceColor = color565(213, 214, 216);
    _pillColor = color565(220, 222, 222);
    _bezelColor = color565(57, 61, 65);
    _chinColor = color565(8, 8, 8);
    _arcNormalColor = color565(128, 130, 132);
    _arcLitColor = color565(49, 54, 58);
    _warnDimColor = color565(168, 172, 142);
    _amberColor = color565(227, 145, 0);
    _redDimColor = color565(195, 74, 74);
    _redColor = color565(220, 20, 20);
    _redLowColor = color565(168, 36, 36);
    _oliveColor = color565(74, 78, 40);
    _inkColor = color565(16, 16, 16);
    _subColor = color565(74, 78, 82);
  } else {
    _faceColor = color565(31, 34, 39);
    _pillColor = color565(39, 43, 48);
    _bezelColor = color565(85, 91, 99);
    _chinColor = color565(5, 6, 8);
    _arcNormalColor = color565(91, 101, 111);
    _arcLitColor = color565(179, 193, 205);
    _warnDimColor = color565(121, 93, 49);
    _amberColor = color565(255, 190, 25);
    _redDimColor = color565(115, 49, 54);
    _redColor = color565(255, 65, 65);
    _redLowColor = color565(145, 35, 40);
    _oliveColor = color565(150, 145, 105);
    _inkColor = color565(238, 240, 242);
    _subColor = color565(174, 181, 188);
  }
  _paletteDirty = true;
}

void RpmGauge::setThresholds(float warnRpm, float redlineRpm) {
  if (_warnRpm != warnRpm || _redlineRpm != redlineRpm) {
    _warnRpm = warnRpm;
    _redlineRpm = redlineRpm;
    _paletteDirty = true;
  }
}

void RpmGauge::pointOnDial(float radius, float angleDegrees, float& x,
                           float& y) const {
  const float angle = angleDegrees * kRadiansPerDegree;
  x = kCenterX + radius * cosf(angle);
  y = kCenterY + radius * sinf(angle);
}

float RpmGauge::rpmToAngle(float rpm) const {
  const float boundedRpm = constrain(rpm, 0.0f, static_cast<float>(_maxRpm));
  return kStartAngle + (boundedRpm / _maxRpm) * kSweepAngle;
}

uint16_t RpmGauge::blend565(uint16_t first, uint16_t second,
                            float amount) const {
  amount = constrain(amount, 0.0f, 1.0f);
  const int red0 = (first >> 11) & 0x1F;
  const int green0 = (first >> 5) & 0x3F;
  const int blue0 = first & 0x1F;
  const int red1 = (second >> 11) & 0x1F;
  const int green1 = (second >> 5) & 0x3F;
  const int blue1 = second & 0x1F;
  const int red = red0 + lroundf((red1 - red0) * amount);
  const int green = green0 + lroundf((green1 - green0) * amount);
  const int blue = blue0 + lroundf((blue1 - blue0) * amount);
  return (red << 11) | (green << 5) | blue;
}

void RpmGauge::drawThickLine(float x0, float y0, float x1, float y1,
                             float width0, float width1, uint16_t color) {
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float length = sqrtf(dx * dx + dy * dy);
  if (length < 0.1f) {
    return;
  }
  const float perpendicularX = -dy / length;
  const float perpendicularY = dx / length;
  const int steps = max(1, static_cast<int>(ceilf(max(width0, width1))));
  for (int step = -steps; step <= steps; ++step) {
    const float fraction = static_cast<float>(step) / steps;
    const float offset0 = fraction * width0 * 0.5f;
    const float offset1 = fraction * width1 * 0.5f;
    _frame->drawLine(lroundf(x0 + perpendicularX * offset0),
                     lroundf(y0 + perpendicularY * offset0),
                     lroundf(x1 + perpendicularX * offset1),
                     lroundf(y1 + perpendicularY * offset1), color);
  }
}

void RpmGauge::drawArcStroke(float radius, float startAngle, float endAngle,
                             float width, uint16_t color) {
  if (endAngle <= startAngle) {
    return;
  }
  const int segments =
      max(1, static_cast<int>(ceilf((endAngle - startAngle) / 3.0f)));
  float x0 = 0;
  float y0 = 0;
  float x1 = 0;
  float y1 = 0;
  pointOnDial(radius, startAngle, x0, y0);
  for (int i = 1; i <= segments; ++i) {
    const float angle =
        startAngle + (endAngle - startAngle) * i / segments;
    pointOnDial(radius, angle, x1, y1);
    drawThickLine(x0, y0, x1, y1, width, width, color);
    x0 = x1;
    y0 = y1;
  }
}

void RpmGauge::drawArcBand(float startAngle, float endAngle, uint16_t color) {
  if (endAngle <= startAngle) {
    return;
  }
  const float centerRadius = (kRingOuterRadius + kRingInnerRadius) * 0.5f;
  drawArcStroke(centerRadius, startAngle, endAngle,
                kRingOuterRadius - kRingInnerRadius, color);
}

void RpmGauge::drawRing(float rpm, bool shiftFlashOn) {
  const float currentAngle = rpmToAngle(rpm);
  const float warnAngle = rpmToAngle(_warnRpm);
  const float redlineAngle = rpmToAngle(_redlineRpm);
  const float endAngle = rpmToAngle(_maxRpm);
  const bool inWarn = rpm >= _warnRpm && rpm < _redlineRpm;
  const bool inRedline = rpm >= _redlineRpm;

  drawArcBand(kStartAngle, warnAngle, _arcNormalColor);
  drawArcBand(warnAngle, redlineAngle,
              inWarn || inRedline ? _amberColor : _warnDimColor);
  drawArcBand(redlineAngle, endAngle,
              inRedline ? (shiftFlashOn ? _redColor : _redLowColor)
                        : _redDimColor);

  if (rpm > 20.0f) {
    drawArcBand(kStartAngle, min(currentAngle, warnAngle), _arcLitColor);
    if (rpm > _warnRpm) {
      drawArcBand(warnAngle, min(currentAngle, redlineAngle), _amberColor);
    }
    if (inRedline) {
      drawArcBand(redlineAngle, currentAngle,
                  shiftFlashOn ? _redColor : _redLowColor);
    }
  }

  float startCapX = 0.0f;
  float startCapY = 0.0f;
  float endCapX = 0.0f;
  float endCapY = 0.0f;
  const float capRadius = (kRingOuterRadius - kRingInnerRadius) * 0.5f;
  const float capCenterRadius = (kRingOuterRadius + kRingInnerRadius) * 0.5f;
  pointOnDial(capCenterRadius, kStartAngle, startCapX, startCapY);
  pointOnDial(capCenterRadius, endAngle, endCapX, endCapY);
  _frame->fillCircle(lroundf(startCapX), lroundf(startCapY),
                     lroundf(capRadius), rpm > 20.0f ? _arcLitColor
                                                     : _arcNormalColor);
  _frame->fillCircle(lroundf(endCapX), lroundf(endCapY), lroundf(capRadius),
                     inRedline && rpm >= _maxRpm
                         ? (shiftFlashOn ? _redColor : _redLowColor)
                         : _redDimColor);
}

void RpmGauge::drawCenteredText(const String& text, int x, int baseline,
                                const GFXfont* font, uint16_t color) {
  _frame->setFont(font);
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  _frame->getTextBounds(text.c_str(), 0, baseline, &x1, &y1, &width, &height);
  _frame->setTextColor(color);
  _frame->setCursor(x - width / 2 - x1, baseline);
  _frame->print(text);
  _frame->setFont();
}

void RpmGauge::drawRightText(const String& text, int right, int baseline,
                             const GFXfont* font, uint16_t color) {
  _frame->setFont(font);
  int16_t x1 = 0;
  int16_t y1 = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  _frame->getTextBounds(text.c_str(), 0, baseline, &x1, &y1, &width, &height);
  _frame->setTextColor(color);
  _frame->setCursor(right - width - x1, baseline);
  _frame->print(text);
  _frame->setFont();
}

void RpmGauge::drawTicks() {
  const int halfSteps = static_cast<int>(_maxRpm / 500.0f);
  for (int tick = 0; tick <= halfSteps; ++tick) {
    const float tickRpm = tick * 500.0f;
    const float angle = rpmToAngle(tickRpm) * kRadiansPerDegree;
    const float cosine = cosf(angle);
    const float sine = sinf(angle);
    const bool major = tick % 2 == 0;
    const bool limit = tick == halfSteps;
    const bool redStart = fabsf(tickRpm - _redlineRpm) < 1.0f;
    const uint16_t tickColor =
        tickRpm >= _redlineRpm
            ? _redColor
            : tickRpm >= _warnRpm ? blend565(_inkColor, _amberColor, 0.5f)
                                  : _inkColor;

    if (major || limit) {
      if (tick > 0 && !limit) {
        drawThickLine(kCenterX + cosine * 101.0f,
                      kCenterY + sine * 101.0f,
                      kCenterX + cosine * 113.0f,
                      kCenterY + sine * 113.0f, 2.0f, 2.0f, _faceColor);
      }
      const float innerRadius = (limit || tick == 0) ? 95.0f : 97.5f;
      const float outerRadius =
          (limit || tick == 0) ? 111.0f : 104.5f;
      drawThickLine(kCenterX + cosine * innerRadius,
                    kCenterY + sine * innerRadius,
                    kCenterX + cosine * outerRadius,
                    kCenterY + sine * outerRadius,
                    limit || tick == 0 ? 1.5f : 1.15f,
                    limit || tick == 0 ? 1.5f : 1.15f, tickColor);
    } else if (redStart) {
      drawThickLine(kCenterX + cosine * 99.0f,
                    kCenterY + sine * 99.0f,
                    kCenterX + cosine * 111.5f,
                    kCenterY + sine * 111.5f, 0.85f, 0.85f, _redColor);
    } else {
      drawThickLine(kCenterX + cosine * 100.0f,
                    kCenterY + sine * 100.0f,
                    kCenterX + cosine * 103.5f,
                    kCenterY + sine * 103.5f, 0.65f, 0.65f, tickColor);
    }

    if (major && tick > 0) {
      const int value = static_cast<int>(tickRpm / 1000.0f);
      if (value > 0) {
        char number[3];
        snprintf(number, sizeof(number), "%d", value);
        const int x = kCenterX + lroundf(cosine * 83.0f);
        const int y = kCenterY + lroundf(sine * 83.0f);
        const uint16_t numberColor =
            tickRpm >= _redlineRpm
                ? _redColor
                : tickRpm >= _warnRpm
                      ? blend565(_inkColor, _amberColor, 0.5f)
                      : _inkColor;
        drawCenteredText(number, x, y + 4, &FreeSans9pt7b, numberColor);
      }
    }
  }
}

void RpmGauge::drawPill(float rpm, bool inWarn, bool inRedline,
                        bool shiftFlashOn) {
  const uint16_t border =
      inRedline ? (shiftFlashOn ? _redColor : _redLowColor)
                : inWarn ? blend565(_oliveColor, _amberColor, 0.65f)
                         : _oliveColor;
  constexpr int width = 220;
  const int left = kPillCenterX - kPillRadius;
  _frame->fillRoundRect(left, kPillCenterY - kPillRadius, width,
                        kPillRadius * 2 + 1, kPillRadius, border);
  _frame->fillRoundRect(left + 2, kPillCenterY - kPillRadius + 2, width - 2,
                        (kPillRadius - 2) * 2 + 1, kPillRadius - 2, _faceColor);
  _frame->fillRoundRect(left + 5, kPillCenterY - kPillRadius + 5, width - 5,
                        (kPillRadius - 5) * 2 + 1, kPillRadius - 5, border);
  _frame->fillRoundRect(left + 7, kPillCenterY - kPillRadius + 7, width - 7,
                        (kPillRadius - 7) * 2 + 1, kPillRadius - 7,
                        _pillColor);

  int shownRpm =
      static_cast<int>((rpm + kReadoutRoundStep * 0.5f) / kReadoutRoundStep) *
      kReadoutRoundStep;
  shownRpm = max(0, shownRpm);
  char text[8];
  snprintf(text, sizeof(text), "%d", shownRpm);
  drawRightText(text, kReadoutRightX, kPillCenterY + 9,
                &FreeSansBold24pt7b,
                inRedline && shiftFlashOn ? _redColor : _inkColor);
  drawCenteredText("RPM", kReadoutRightX + 16, kPillCenterY + 14,
                   &FreeSans9pt7b,
                   inRedline ? _redColor : inWarn ? _amberColor : _subColor);
}

void RpmGauge::drawSwordNeedle(float angleDegrees, uint16_t tipFill) {
  const float angle = angleDegrees * kRadiansPerDegree;
  const float cosine = cosf(angle);
  const float sine = sinf(angle);
  const float perpendicularX = -sine;
  const float perpendicularY = cosine;

  const uint16_t shadowColor = blend565(_faceColor, _inkColor, 0.2f);
  drawThickLine(kCenterX + cosine * 59.0f + 1.4f,
                kCenterY + sine * 59.0f + 1.9f,
                kCenterX + cosine * 78.0f + 1.4f,
                kCenterY + sine * 78.0f + 1.9f, 2.4f, 2.8f, shadowColor);
  drawThickLine(kCenterX + cosine * 78.0f + 1.4f,
                kCenterY + sine * 78.0f + 1.9f,
                kCenterX + cosine * 108.0f + 1.4f,
                kCenterY + sine * 108.0f + 1.9f, 2.7f, 0.6f, shadowColor);

  const float baseRadius = 77.5f;
  const float tipRadius = 109.0f;
  const float halfWidth = 2.75f;
  _frame->fillTriangle(
      lroundf(kCenterX + cosine * baseRadius +
              perpendicularX * (halfWidth - 0.3f)),
      lroundf(kCenterY + sine * baseRadius +
              perpendicularY * (halfWidth - 0.3f)),
      lroundf(kCenterX + cosine * baseRadius -
              perpendicularX * (halfWidth - 0.3f)),
      lroundf(kCenterY + sine * baseRadius -
              perpendicularY * (halfWidth - 0.3f)),
      lroundf(kCenterX + cosine * (tipRadius - 2.0f)),
      lroundf(kCenterY + sine * (tipRadius - 2.0f)), tipFill);

  drawThickLine(kCenterX + cosine * 58.0f, kCenterY + sine * 58.0f,
                kCenterX + cosine * 74.5f, kCenterY + sine * 74.5f, 2.1f,
                2.3f, _inkColor);
  drawThickLine(kCenterX + cosine * 73.5f, kCenterY + sine * 73.5f,
                kCenterX + cosine * baseRadius,
                kCenterY + sine * baseRadius, 2.3f, 2.95f, _inkColor);
  drawThickLine(kCenterX + cosine * baseRadius +
                    perpendicularX * halfWidth,
                kCenterY + sine * baseRadius + perpendicularY * halfWidth,
                kCenterX + cosine * tipRadius,
                kCenterY + sine * tipRadius, 1.0f, 0.5f, _inkColor);
  drawThickLine(kCenterX + cosine * baseRadius -
                    perpendicularX * halfWidth,
                kCenterY + sine * baseRadius - perpendicularY * halfWidth,
                kCenterX + cosine * tipRadius,
                kCenterY + sine * tipRadius, 1.0f, 0.5f, _inkColor);
}

void RpmGauge::drawNumbers() {
  drawTicks();
}

void RpmGauge::drawStaticDial(float needleRpm, float shownRpm,
                              bool shiftFlashOn) {
  const float boundedRpm =
      constrain(needleRpm, 0.0f, static_cast<float>(_maxRpm));
  const bool inWarn = boundedRpm >= _warnRpm && boundedRpm < _redlineRpm;
  const bool inRedline = boundedRpm >= _redlineRpm;
  const float currentAngle = rpmToAngle(boundedRpm);

  _frame->fillScreen(_faceColor);
  _frame->drawCircle(kCenterX, kCenterY, 119, _bezelColor);
  _frame->drawCircle(kCenterX, kCenterY, 118, _palette.track);

  drawRing(boundedRpm, shiftFlashOn);
  drawNumbers();
  drawPill(shownRpm, inWarn, inRedline, shiftFlashOn);
  drawSwordNeedle(currentAngle,
                  inRedline ? (shiftFlashOn ? _redColor : _redLowColor)
                            : inWarn ? _amberColor : _faceColor);
}

void RpmGauge::render(float needleRpm, float shownRpm, bool shiftFlashOn) {
  if (_frame == nullptr || _display == nullptr) {
    return;
  }
  drawStaticDial(needleRpm, shownRpm, shiftFlashOn);
  if (_clearDisplayBeforeRender) {
    _display->fillScreen(_palette.background);
    _clearDisplayBeforeRender = false;
  }
  _display->drawRGBBitmap(0, 0, _frame->getBuffer(), kSize, kSize);
}

void RpmGauge::draw(float rpm, bool waitingForPhone) {
  _waitingForPhone = waitingForPhone;
  _clearDisplayBeforeRender = true;
  _needleRpm = constrain(rpm, 0.0f, static_cast<float>(_maxRpm));
  _shownRpm = _needleRpm;
  _lastRenderedNeedle = _needleRpm;
  _lastRenderedValue = static_cast<int>(
      (rpm + kReadoutRoundStep * 0.5f) / kReadoutRoundStep) *
                       kReadoutRoundStep;
  _lastFrameAt = millis();
  _lastShiftFlashOn = _needleRpm >= _redlineRpm;
  render(_needleRpm, _shownRpm, _lastShiftFlashOn);
  _paletteDirty = false;
}

void RpmGauge::update(float targetRpm, bool waitingForPhone) {
  if (_frame == nullptr) {
    return;
  }
  const uint32_t now = millis();
  if (now - _lastFrameAt < kFrameIntervalMs) {
    return;
  }
  float deltaSeconds = (now - _lastFrameAt) * 0.001f;
  deltaSeconds = min(deltaSeconds, 0.25f);
  _lastFrameAt = now;

  targetRpm = constrain(targetRpm, 0.0f, static_cast<float>(_maxRpm));
  _needleRpm += (targetRpm - _needleRpm) *
                (1.0f - expf(-deltaSeconds / kNeedleTauSeconds));
  _shownRpm += (targetRpm - _shownRpm) *
               (1.0f - expf(-deltaSeconds / kReadoutTauSeconds));

  int shownValue = static_cast<int>(
      (_shownRpm + kReadoutRoundStep * 0.5f) / kReadoutRoundStep) *
                   kReadoutRoundStep;
  const bool phoneChanged = waitingForPhone != _waitingForPhone;
  _waitingForPhone = waitingForPhone;
  const bool shiftFlashOn = ((now / 85) % 2) == 0;
  const bool inRedline = _needleRpm >= _redlineRpm;
  const bool shouldRender =
      _paletteDirty || phoneChanged || fabsf(_needleRpm - _lastRenderedNeedle) >= 3.0f ||
      shownValue != _lastRenderedValue ||
      (inRedline && shiftFlashOn != _lastShiftFlashOn);
  if (!shouldRender) {
    return;
  }
  _lastRenderedNeedle = _needleRpm;
  _lastRenderedValue = shownValue;
  _lastShiftFlashOn = shiftFlashOn;
  _paletteDirty = false;
  render(_needleRpm, _shownRpm, shiftFlashOn);
}

bool draw(Adafruit_GC9A01A& display, float rpm, uint16_t maxRpm,
          float warnRpm, float redlineRpm, const Palette& palette,
          bool waitingForPhone, bool redraw) {
  if (!initializationAttempted) {
    initializationAttempted = true;
    gaugeReady =
        gauge.begin(display, maxRpm, warnRpm, redlineRpm, palette);
  }
  if (!gaugeReady) {
    return false;
  }

  gauge.setThresholds(warnRpm, redlineRpm);
  gauge.setPalette(palette);
  if (redraw) {
    gauge.draw(rpm, waitingForPhone);
  } else {
    gauge.update(rpm, waitingForPhone);
  }
  return true;
}

}  // namespace NeedleRpmUi
