#include "wled.h"

/*
 * Staircase Side Wipe Usermod
 * For continuous diagonal side-run LED strips on staircases.
 * Dual digital sensors (mmWave or PIR), configurable wipe direction,
 * lockout, timings, fade styles, and color options.
 */

class StaircaseSideWipeUsermod : public Usermod {
private:
  static const char _name[] PROGMEM;

  bool enabled = true;
  int8_t startSensorPin = 25;   // QEXT default
  int8_t endSensorPin   = 32;   // QEXT default
  uint16_t wipeDurationMs = 2500;
  uint16_t holdDurationMs = 20000;
  uint16_t fadeOutDurationMs = 4000;
  bool smoothFadeOn = true;
  bool reverseWipeOff = false;
  bool instantOn = false;
  bool useCurrentColor = true;
  uint32_t configuredColor = 0xFFFFFF; // RGB
  uint8_t paletteIndex = 0;

  // Runtime state
  enum State { IDLE, WIPING, HOLDING, FADING } state = IDLE;
  unsigned long sequenceStartTime = 0;
  unsigned long lockoutUntil = 0;
  bool wipeFromStart = true; // true = start->end, false = end->start
  bool startSensorLast = false;
  bool endSensorLast = false;

  // Color snapshot
  uint32_t activeColor = 0xFFFFFF;

  void applyColorToSegment() {
    Segment& seg = strip.getSegment(0);
    if (useCurrentColor) {
      activeColor = seg.colors[0];
    } else {
      activeColor = configuredColor;
      seg.colors[0] = activeColor;
    }
    // Force solid during animation for reliability
    seg.mode = FX_MODE_STATIC;
    seg.setOption(SEG_OPTION_ON, true);
    colorUpdated(CALL_MODE_DIRECT_CHANGE);
  }

  void setAllOff() {
    bri = 0;
    stateUpdated(CALL_MODE_DIRECT_CHANGE);
  }

  void updatePixels(float progress, bool fadingOut = false) {
    uint16_t len = strip.getLengthTotal();
    if (len == 0) return;

    uint16_t litCount = (uint16_t)(progress * len);
    if (litCount > len) litCount = len;

    for (uint16_t i = 0; i < len; i++) {
      uint16_t idx = wipeFromStart ? i : (len - 1 - i);
      uint8_t brightness = 0;

      if (fadingOut) {
        if (reverseWipeOff) {
          // Reverse wipe: turn off from the far end
          uint16_t offProgress = (uint16_t)((1.0f - progress) * len);
          brightness = (idx >= offProgress) ? 255 : 0;
        } else {
          brightness = (uint8_t)(progress * 255);
        }
      } else {
        if (i < litCount) {
          if (smoothFadeOn && i == litCount - 1 && progress < 1.0f) {
            float frac = (progress * len) - (litCount - 1);
            brightness = (uint8_t)(frac * 255);
          } else {
            brightness = 255;
          }
        }
      }

      uint32_t col = color_fade(activeColor, brightness);
      strip.setPixelColor(idx, col);
    }
    strip.show();
  }

public:
  void setup() override {
    if (startSensorPin >= 0) pinMode(startSensorPin, INPUT);
    if (endSensorPin >= 0) pinMode(endSensorPin, INPUT);
  }

  void loop() override {
    if (!enabled) return;

    unsigned long now = millis();

    // Sensor reading (active high assumed; invert if needed in future)
    bool startNow = (startSensorPin >= 0) && digitalRead(startSensorPin);
    bool endNow   = (endSensorPin >= 0)   && digitalRead(endSensorPin);

    bool startEdge = startNow && !startSensorLast;
    bool endEdge   = endNow && !endSensorLast;
    startSensorLast = startNow;
    endSensorLast = endNow;

    // Lockout check
    bool locked = (now < lockoutUntil);

    if (!locked && state == IDLE) {
      if (startEdge) {
        wipeFromStart = true;
        startSequence(now);
      } else if (endEdge) {
        wipeFromStart = false;
        startSequence(now);
      }
    }

    // State machine
    if (state != IDLE) {
      float elapsed = now - sequenceStartTime;

      if (state == WIPING) {
        float p = instantOn ? 1.0f : min(1.0f, elapsed / (float)wipeDurationMs);
        updatePixels(p);
        if (p >= 1.0f) {
          state = HOLDING;
          sequenceStartTime = now;
        }
      } else if (state == HOLDING) {
        updatePixels(1.0f);
        if (elapsed >= holdDurationMs) {
          state = FADING;
          sequenceStartTime = now;
        }
      } else if (state == FADING) {
        float p = 1.0f - min(1.0f, elapsed / (float)fadeOutDurationMs);
        updatePixels(p, true);
        if (elapsed >= fadeOutDurationMs) {
          setAllOff();
          state = IDLE;
          lockoutUntil = 0;
        }
      }
    }
  }

  void startSequence(unsigned long now) {
    applyColorToSegment();
    state = instantOn ? HOLDING : WIPING;
    sequenceStartTime = now;
    // Lockout covers wipe + hold (fade is after, so user can re-trigger during fade if desired)
    lockoutUntil = now + wipeDurationMs + holdDurationMs;
    if (instantOn) lockoutUntil = now + holdDurationMs;
  }

  void addToConfig(JsonObject& root) override {
    JsonObject top = root.createNestedObject(FPSTR(_name));
    top[F("enabled")] = enabled;
    top[F("startPin")] = startSensorPin;
    top[F("endPin")] = endSensorPin;
    top[F("wipeMs")] = wipeDurationMs;
    top[F("holdMs")] = holdDurationMs;
    top[F("fadeOutMs")] = fadeOutDurationMs;
    top[F("smoothFadeOn")] = smoothFadeOn;
    top[F("reverseWipeOff")] = reverseWipeOff;
    top[F("instantOn")] = instantOn;
    top[F("useCurrentColor")] = useCurrentColor;
    top[F("color")] = configuredColor;
    top[F("palette")] = paletteIndex;
  }

  bool readFromConfig(JsonObject& root) override {
    JsonObject top = root[FPSTR(_name)];
    if (top.isNull()) return false;

    enabled = top[F("enabled")] | enabled;
    startSensorPin = top[F("startPin")] | startSensorPin;
    endSensorPin = top[F("endPin")] | endSensorPin;
    wipeDurationMs = top[F("wipeMs")] | wipeDurationMs;
    holdDurationMs = top[F("holdMs")] | holdDurationMs;
    fadeOutDurationMs = top[F("fadeOutMs")] | fadeOutDurationMs;
    smoothFadeOn = top[F("smoothFadeOn")] | smoothFadeOn;
    reverseWipeOff = top[F("reverseWipeOff")] | reverseWipeOff;
    instantOn = top[F("instantOn")] | instantOn;
    useCurrentColor = top[F("useCurrentColor")] | useCurrentColor;
    configuredColor = top[F("color")] | configuredColor;
    paletteIndex = top[F("palette")] | paletteIndex;

    return true;
  }

  void appendConfigData(Print& settingsScript) override {
    settingsScript.print(F("addInfo('StaircaseSideWipe:enabled',1,'Enable or disable the entire usermod');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:startPin',1,'GPIO for start sensor (data start end). Default 25');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:endPin',1,'GPIO for end sensor. Default 32');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:wipeMs',1,'Wipe duration in milliseconds');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:holdMs',1,'Hold all-on duration in milliseconds');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:fadeOutMs',1,'Fade-out duration in milliseconds');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:smoothFadeOn',1,'Fade each new pixel in for smoother wipe');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:reverseWipeOff',1,'Reverse wipe off instead of simple fade');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:instantOn',1,'Skip wipe, turn all on instantly');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:useCurrentColor',1,'Use current segment color instead of configured color');"));
  }

  uint16_t getId() override { return 0xBEEF; } // unique ID
};

const char StaircaseSideWipeUsermod::_name[] PROGMEM = "StaircaseSideWipe";

static StaircaseSideWipeUsermod staircaseSideWipe;
REGISTER_USERMOD(staircaseSideWipe);
