#pragma once

#include <Adafruit_GC9A01A.h>
#include <Adafruit_GFX.h>

#include <stdint.h>

namespace NeedleRpmUi {

struct Palette {
  uint16_t background;
  uint16_t primary;
  uint16_t muted;
  uint16_t track;
  uint16_t needle;
};

class RpmGauge {
 public:
  bool begin(Adafruit_GC9A01A& display, uint16_t maxRpm, float warnRpm,
             float redlineRpm, const Palette& palette);
  void setPalette(const Palette& palette);
  void draw(float rpm, bool waitingForPhone);
  void update(float targetRpm, bool waitingForPhone);
  void setThresholds(float warnRpm, float redlineRpm);

 private:
  void render(float needleRpm, float shownRpm, bool shiftFlashOn);
  void drawStaticDial(float needleRpm, float shownRpm, bool shiftFlashOn);
  void drawNumbers();
  void drawTicks();
  void drawRing(float rpm, bool shiftFlashOn);
  void drawArcBand(float startAngle, float endAngle, uint16_t color);
  void drawArcStroke(float radius, float startAngle, float endAngle,
                     float width, uint16_t color);
  void drawThickLine(float x0, float y0, float x1, float y1, float width0,
                     float width1, uint16_t color);
  void drawSwordNeedle(float angleDegrees, uint16_t tipFill);
  void drawPill(float rpm, bool inWarn, bool inRedline, bool shiftFlashOn);
  void drawCenteredText(const String& text, int x, int baseline,
                        const GFXfont* font, uint16_t color);
  void drawRightText(const String& text, int right, int baseline,
                     const GFXfont* font, uint16_t color);
  void pointOnDial(float radius, float angleDegrees, float& x, float& y) const;
  float rpmToAngle(float rpm) const;
  uint16_t blend565(uint16_t first, uint16_t second, float amount) const;

  Adafruit_GC9A01A* _display = nullptr;
  GFXcanvas16* _frame = nullptr;
  uint16_t _maxRpm = 9000;
  float _warnRpm = 4000.0f;
  float _redlineRpm = 6000.0f;
  float _needleRpm = 0.0f;
  float _shownRpm = 0.0f;
  float _lastRenderedNeedle = -1.0e9f;
  int _lastRenderedValue = -1;
  uint32_t _lastFrameAt = 0;
  bool _waitingForPhone = false;
  bool _lastShiftFlashOn = false;
  bool _paletteDirty = true;
  bool _clearDisplayBeforeRender = true;
  Palette _palette = {};
  uint16_t _faceColor = 0;
  uint16_t _pillColor = 0;
  uint16_t _bezelColor = 0;
  uint16_t _chinColor = 0;
  uint16_t _arcNormalColor = 0;
  uint16_t _arcLitColor = 0;
  uint16_t _warnDimColor = 0;
  uint16_t _amberColor = 0;
  uint16_t _redDimColor = 0;
  uint16_t _redColor = 0;
  uint16_t _redLowColor = 0;
  uint16_t _oliveColor = 0;
  uint16_t _inkColor = 0;
  uint16_t _subColor = 0;
};

bool draw(Adafruit_GC9A01A& display, float rpm, uint16_t maxRpm,
          float warnRpm, float redlineRpm, const Palette& palette,
          bool waitingForPhone, bool redraw);

}  // namespace NeedleRpmUi
