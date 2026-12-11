#include "wled.h"

/*
 * Staircase Side Wipe Usermod (reliable version)
 * Drives WLED's built-in Wipe / Static effects instead of writing pixels directly.
 * Dual digital sensors, full configurability, lockout during sequence.
 */

class StaircaseSideWipeUsermod : public Usermod {
private:
  static const char _name[] PROGMEM;

  // Configurable settings
  bool enabled = true;
  int8_t startSensorPin = 25;   // QEXT default
  int8_t endSensorPin   = 32;   // QEXT default
  uint16_t wipeDurationMs = 2500;
  uint16_t holdDurationMs = 20000;
  uint16_t fadeOutDurationMs = 4000;
  bool smoothFadeOn = true;     // higher intensity = smoother wipe edge
  bool reverseWipeOff = false;
  bool instantOn = false;
  bool useCurrentColor = true;
  uint32_t configuredColor = 0xFFFFFF;

  // Runtime
  enum State { IDLE, WIPING, HOLDING, FADING } state = IDLE;
  unsigned long sequenceStart = 0;
  unsigned long lockoutUntil = 0;
  bool wipeFromStart = true;
  bool startLast = false;
  bool endLast = false;

  uint8_t speedForDuration(uint16_t durationMs) {
    // Approximate inverse of Wipe cycleTime = 750 + (255-speed)*150
    // Target cycleTime ~= durationMs
    if (durationMs < 800) durationMs = 800;
    int speed = 255 - ((int)durationMs - 750) / 150;
    if (speed < 0) speed = 0;
    if (speed > 255) speed = 255;
    return (uint8_t)speed;
  }

  void applyColor() {
    Segment& seg = strip.getSegment(0);
    if (!useCurrentColor) {
      seg.colors[0] = configuredColor;
    }
    // Secondary color black for clean wipe
    seg.colors[1] = 0;
  }

  void startWipe(bool fromStart) {
    Segment& seg = strip.getSegment(0);
    applyColor();

    bri = briLast > 0 ? briLast : 128;
    seg.setOption(SEG_OPTION_ON, true);
    seg.mode = FX_MODE_COLOR_WIPE;
    seg.speed = speedForDuration(wipeDurationMs);
    seg.intensity = smoothFadeOn ? 128 : 0;  // intensity controls edge smoothness on Wipe
    seg.setOption(1, !fromStart);            // reverse option (check2 / option 1)
    strip.resetTimebase();
    colorUpdated(CALL_MODE_DIRECT_CHANGE);

    state = instantOn ? HOLDING : WIPING;
    sequenceStart = millis();
    lockoutUntil = sequenceStart + (instantOn ? 0 : wipeDurationMs) + holdDurationMs;
  }

  void switchToHold() {
    Segment& seg = strip.getSegment(0);
    seg.mode = FX_MODE_STATIC;
    colorUpdated(CALL_MODE_DIRECT_CHANGE);
    state = HOLDING;
    sequenceStart = millis();
  }

  void startFadeOff() {
    if (reverseWipeOff) {
      Segment& seg = strip.getSegment(0);
      seg.mode = FX_MODE_COLOR_WIPE;
      seg.speed = speedForDuration(fadeOutDurationMs);
      seg.setOption(1, wipeFromStart);  // reverse direction for off
      // Timebase set so wipe starts fully lit
      strip.timebase = speedForDuration(fadeOutDurationMs) * 150 + 750 - millis();
      colorUpdated(CALL_MODE_DIRECT_CHANGE);
    } else {
      // Simple fade to off via transition
      transitionDelay = fadeOutDurationMs;
      strip.setTransition(fadeOutDurationMs);
      bri = 0;
      stateUpdated(CALL_MODE_DIRECT_CHANGE);
    }
    state = FADING;
    sequenceStart = millis();
  }

  void finishSequence() {
    bri = 0;
    stateUpdated(CALL_MODE_DIRECT_CHANGE);
    state = IDLE;
    lockoutUntil = 0;
  }

public:
  void setup() override {
    if (startSensorPin >= 0) pinMode(startSensorPin, INPUT);
    if (endSensorPin >= 0) pinMode(endSensorPin, INPUT);
  }

  void loop() override {
    if (!enabled) return;

    unsigned long now = millis();

    bool startNow = (startSensorPin >= 0) && digitalRead(startSensorPin);
    bool endNow   = (endSensorPin >= 0)   && digitalRead(endSensorPin);

    bool startEdge = startNow && !startLast;
    bool endEdge   = endNow && !endLast;
    startLast = startNow;
    endLast = endNow;

    bool locked = (now < lockoutUntil);

    if (!locked && state == IDLE) {
      if (startEdge) {
        wipeFromStart = true;
        startWipe(true);
      } else if (endEdge) {
        wipeFromStart = false;
        startWipe(false);
      }
    }

    if (state == WIPING) {
      if (now - sequenceStart >= wipeDurationMs) {
        switchToHold();
      }
    } else if (state == HOLDING) {
      if (now - sequenceStart >= holdDurationMs) {
        startFadeOff();
      }
    } else if (state == FADING) {
      if (now - sequenceStart >= fadeOutDurationMs) {
        finishSequence();
      }
    }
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

    return true;
  }

  void appendConfigData(Print& settingsScript) override {
    settingsScript.print(F("addInfo('StaircaseSideWipe:enabled',1,'Master enable. Disable for full manual control.');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:startPin',1,'GPIO for start sensor (pixel 0 / data start). Default 25');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:endPin',1,'GPIO for end sensor. Default 32');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:wipeMs',1,'Wipe on duration (ms)');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:holdMs',1,'Hold all-on duration (ms)');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:fadeOutMs',1,'Fade / reverse-wipe off duration (ms)');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:smoothFadeOn',1,'Smoother wipe edge (uses Wipe intensity)');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:reverseWipeOff',1,'Reverse wipe off instead of simple fade');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:instantOn',1,'Skip wipe, turn all on instantly');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:useCurrentColor',1,'Use current segment color (else use color below)');"));
    settingsScript.print(F("addInfo('StaircaseSideWipe:color',1,'Fixed color used when useCurrentColor is off');"));
  }

  uint16_t getId() override { return 0xBEEF; }
};

const char StaircaseSideWipeUsermod::_name[] PROGMEM = "StaircaseSideWipe";

static StaircaseSideWipeUsermod staircaseSideWipe;
REGISTER_USERMOD(staircaseSideWipe);
