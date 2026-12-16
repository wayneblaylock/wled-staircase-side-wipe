#include "wled.h"

/*
 * Staircase Side Wipe usermod  (v2)
 *
 * For a single continuous LED run along the side of a staircase, with one presence
 * sensor (PIR / mmWave digital output) at each end.
 *
 *   Start sensor -> wipe on from the data-in end (pixel 0) towards the far end
 *   End sensor   -> wipe on from the far end towards the data-in end
 *   then hold, then fade out (or wipe off), then the strip is switched off.
 *   Both sensors are locked out for the whole sequence.
 *
 * Rendering: the usermod never changes the segment's effect, colours, speed or options.
 * WLED keeps rendering whatever is configured (static colour, any effect, palette, preset)
 * and this usermod only *masks* that output in handleOverlayDraw() (pixels ahead of the wipe
 * front are black, the fade scales everything down). When "use current colour" is off, lit
 * pixels are painted with the configured colour instead. Brightness, gamma, ABL, colour order
 * etc. are applied by WLED afterwards exactly as for any other frame.
 *
 * A sequence only starts while the strip is off. If you switch the lights on yourself
 * (UI, preset, button, HA...) the sensors are ignored until you switch them off again.
 * Switching the strip off while a sequence runs cancels it.
 */

#ifndef STAIRCASE_START_PIN
  #define STAIRCASE_START_PIN 25        // Dig-Next-2 QEXP green wire
#endif
#ifndef STAIRCASE_END_PIN
  #define STAIRCASE_END_PIN 32          // Dig-Next-2 QEXP blue wire
#endif
#ifndef STAIRCASE_POWER_ON_DELAY_MS
  #define STAIRCASE_POWER_ON_DELAY_MS 0 // wait for relays / PSU after switching the strip on
#endif

#define USERMOD_ID_STAIRCASE_SIDE_WIPE 0xBEEF

class StaircaseSideWipeUsermod : public Usermod {
  private:
    // ---- configuration (cfg.json, Usermods settings page) ----
    bool     enabled          = true;
    int8_t   pinStart         = STAIRCASE_START_PIN;
    int8_t   pinEnd           = STAIRCASE_END_PIN;
    bool     activeLow        = false;   // sensor output is LOW when presence is detected
    bool     usePull          = true;    // internal pull-down (active-high) / pull-up (active-low)
    uint16_t debounceMs       = 50;      // sensor level must be stable this long
    uint32_t wipeDurationMs   = 2500;
    uint32_t holdDurationMs   = 20000;
    uint32_t fadeOutDurationMs= 4000;
    bool     smoothFadeOn     = true;    // soft wipe edge instead of a hard one-pixel step
    bool     reverseWipeOff   = false;   // wipe off instead of fading out
    bool     offFollows       = true;    // wipe off runs in the same direction as the wipe on
    bool     instantOn        = false;   // skip the wipe, switch everything on at once
    bool     useCurrentColor  = true;    // keep the segment's colour/effect, else paint 'color'
    uint32_t configuredColor  = 0xFFFFFF;
    int8_t   segmentId        = -1;      // -1 = whole strip, else only this segment's LEDs
    uint16_t powerOnDelayMs   = STAIRCASE_POWER_ON_DELAY_MS;
    bool     offAtBoot        = true;    // switch the strip off once after boot so the sensors work

    // ---- runtime ----
    enum Phase : uint8_t { IDLE = 0, POWERUP, WIPING, HOLDING, FADING };
    Phase    phase       = IDLE;
    unsigned long phaseStart = 0;
    bool     fromStart   = true;         // direction of the current sequence
    bool     initDone    = false;
    bool     bootHandled = false;
    int8_t   allocatedPin[2] = {-1, -1}; // pins currently owned via PinManager

    struct Sensor {
      bool raw = false, stable = false;
      unsigned long changedAt = 0;
    } sensor[2];
    bool apiTrigger[2] = {false, false};

    static const char _name[];
    static const char _enabled[];
    static const char _pinStart[];
    static const char _pinEnd[];
    static const char _trigger[];

    // ---------------------------------------------------------------------------------
    static uint32_t scaleColor(uint32_t c, uint8_t s) {
      if (s == 255) return c;
      if (s == 0) return 0;
      uint32_t f  = (uint32_t)s + 1;
      uint32_t rb = ((c & 0x00FF00FFUL) * f) >> 8;
      uint32_t wg = ((c >> 8) & 0x00FF00FFUL) * f;
      return (rb & 0x00FF00FFUL) | (wg & 0xFF00FF00UL);
    }

    // set global brightness immediately (no WLED transition), keeps the user's transition time
    void setBriInstant(uint8_t b) {
      uint16_t t = strip.getTransition();
      strip.setTransition(0);
      bri = b;
      stateUpdated(CALL_MODE_DIRECT_CHANGE);
      strip.setTransition(t);
    }

    // physical (strip) range the wipe runs over: [first, last)
    bool getRange(unsigned &first, unsigned &last) const {
      first = 0; last = strip.getLengthTotal();
      if (segmentId >= 0) {
        if (segmentId >= (int)strip.getSegmentsNum()) return false;
        const Segment &seg = strip.getSegment(segmentId);
        if (!seg.isActive()) return false;
        first = seg.start;
        last  = min((unsigned)seg.stop, last);
      }
      return last > first;
    }

    bool readPin(int idx) const {
      int8_t p = allocatedPin[idx];
      if (p < 0) return false;
      bool v = digitalRead(p);
      return activeLow ? !v : v;
    }

    void releasePins() {
      for (int i = 0; i < 2; i++) {
        if (allocatedPin[i] >= 0) PinManager::deallocatePin(allocatedPin[i], PinOwner::UM_Unspecified);
        allocatedPin[i] = -1;
      }
    }

    void setupPins() {
      releasePins();
      const int8_t want[2] = { pinStart, pinEnd };
      for (int i = 0; i < 2; i++) {
        int8_t p = want[i];
        if (p < 0 || (i == 1 && p == want[0])) continue;
        if (!PinManager::allocatePin(p, false, PinOwner::UM_Unspecified)) {
          DEBUG_PRINTF_P(PSTR("StaircaseSideWipe: GPIO %d not available.\n"), p);
          continue;
        }
        uint8_t mode = INPUT;
        if (usePull && !PinManager::isReadOnlyPin(p)) mode = activeLow ? INPUT_PULLUP : INPUT_PULLDOWN; // GPIO34-39 have no internal pulls
        pinMode(p, mode);
        allocatedPin[i] = p;
      }
      // take the current levels as baseline: a sensor that is already active is not an edge
      unsigned long now = millis();
      for (int i = 0; i < 2; i++) { sensor[i].raw = sensor[i].stable = readPin(i); sensor[i].changedAt = now; }
    }

    // debounced rising-edge detection; returns true once per activation
    bool sensorEdge(int i, unsigned long now) {
      bool r = readPin(i);
      if (r != sensor[i].raw) { sensor[i].raw = r; sensor[i].changedAt = now; }
      if (sensor[i].stable != sensor[i].raw && now - sensor[i].changedAt >= debounceMs) {
        sensor[i].stable = sensor[i].raw;
        return sensor[i].stable;
      }
      return false;
    }

    void enterPhase(Phase p) { phase = p; phaseStart = millis(); strip.trigger(); }

    void startSequence(bool start) {
      fromStart = start;
      bool relaysWereOff = offMode;               // WLED had already powered the outputs down
      setBriInstant(briLast ? briLast : 128);     // switch on at the user's last brightness
      if (powerOnDelayMs && relaysWereOff) enterPhase(POWERUP);
      else enterPhase(instantOn ? HOLDING : WIPING);
    }

    // stop everything; switchOff: also turn the strip off (we switched it on)
    void cancelSequence(bool switchOff) {
      if (phase == IDLE) return;
      phase = IDLE;
      if (switchOff && bri) setBriInstant(0);
      strip.trigger();
    }

    void setEnabled(bool en) {
      if (en == enabled) return;
      enabled = en;
      if (!enabled) cancelSequence(true);   // restore: strip off as it was before the sequence
      else if (initDone) setupPins();       // fresh sensor baseline
      apiTrigger[0] = apiTrigger[1] = false;
    }

  public:
    void setup() override {
      setupPins();
      initDone = true;
    }

    void loop() override {
      if (!initDone) return;
      if (!bootHandled) {               // first pass after boot (boot preset / "turn on at boot" applied)
        bootHandled = true;
        if (enabled && offAtBoot && bri) setBriInstant(0);
      }
      if (!enabled) return;
      unsigned long now = millis();

      bool edgeStart = sensorEdge(0, now) || apiTrigger[0];
      bool edgeEnd   = sensorEdge(1, now) || apiTrigger[1];
      apiTrigger[0] = apiTrigger[1] = false;

      // the user (or anything else) switched the strip off, or realtime/live data took over
      if (phase != IDLE && (bri == 0 || (realtimeMode && !realtimeOverride))) { phase = IDLE; return; }

      switch (phase) {
        case IDLE:
          // only start from "off": manual use of the lights is never overridden; both
          // sensors are locked out for the whole sequence because phase != IDLE then
          if (bri == 0 && !(realtimeMode && !realtimeOverride)) {
            if (edgeStart)    startSequence(true);
            else if (edgeEnd) startSequence(false);
          }
          break;
        case POWERUP:
          if (now - phaseStart >= powerOnDelayMs) enterPhase(instantOn ? HOLDING : WIPING);
          break;
        case WIPING:
          if (now - phaseStart >= wipeDurationMs) enterPhase(HOLDING);
          break;
        case HOLDING:
          if (now - phaseStart >= holdDurationMs) enterPhase(FADING);
          break;
        case FADING:
          if (now - phaseStart >= fadeOutDurationMs) { phase = IDLE; setBriInstant(0); }
          break;
      }
    }

    // called from strip.show() after all segments were rendered and blended
    void handleOverlayDraw() override {
      if (!enabled || phase == IDLE) return;
      if (realtimeMode && !realtimeOverride) return;
      unsigned first, last;
      if (!getRange(first, last)) return;
      const unsigned len = last - first;
      const unsigned long elapsed = millis() - phaseStart;

      // per-pixel level 0..255 as a function of the distance d from the wipe origin
      // wipe front position in 1/256 pixel units, soft edge 'edge' pixels wide
      const unsigned edge = smoothFadeOn ? max(2U, len / 12U) : 1U;
      uint32_t front = 0;     // pixels with d*256 < front are (partly) lit, see level()
      bool     wipe  = false; // per-pixel mask active
      bool     invert = false;// mask is "dark behind the front" (wipe off)
      bool     originAtStart = fromStart;
      uint8_t  global = 255;  // uniform level (fade)

      switch (phase) {
        case POWERUP: global = 0; break;
        case WIPING: {
          uint32_t dur = max(1UL, (unsigned long)wipeDurationMs);
          uint32_t p = min(elapsed, (unsigned long)dur);
          front = (uint32_t)(((uint64_t)(len + edge) * 256ULL * p) / dur);
          wipe = true;
          break;
        }
        case HOLDING: break;
        case FADING: {
          uint32_t dur = max(1UL, (unsigned long)fadeOutDurationMs);
          uint32_t p = min(elapsed, (unsigned long)dur);
          if (reverseWipeOff) {
            front = (uint32_t)(((uint64_t)(len + edge) * 256ULL * p) / dur);
            wipe = true; invert = true;
            // follow: darkness starts where the person entered; retract: it starts at the far end
            originAtStart = offFollows ? fromStart : !fromStart;
          } else {
            global = 255 - (uint8_t)((255ULL * p) / dur);
          }
          break;
        }
        default: break;
      }

      for (unsigned k = 0; k < len; k++) {
        unsigned idx = originAtStart ? first + k : last - 1 - k;
        uint8_t level = global;
        if (wipe) {
          // lit fraction of pixel k: (front - k*256) / (edge*256), clamped to 0..1
          int32_t v = (int32_t)front - (int32_t)(k * 256U);
          uint32_t lit = v <= 0 ? 0 : min(255U, (uint32_t)v / edge);
          if (lit > 255) lit = 255;
          level = invert ? 255 - lit : lit;
        }
        uint32_t c = useCurrentColor ? strip.getPixelColorNoMap(idx) : configuredColor;
        strip.setPixelColor(idx, scaleColor(c, level));
      }
    }

    // ---- Info page ----
    void addToJsonInfo(JsonObject& root) override {
      JsonObject user = root["u"];
      if (user.isNull()) user = root.createNestedObject("u");

      JsonArray infoArr = user.createNestedArray(FPSTR(_name));
      String uiDomString = F("<button class=\"btn btn-xs\" onclick=\"requestJson({");
      uiDomString += FPSTR(_name);
      uiDomString += F(":{");
      uiDomString += FPSTR(_enabled);
      uiDomString += enabled ? F(":false}});\">") : F(":true}});\">");
      uiDomString += F("<i class=\"icons");
      uiDomString += enabled ? F(" on") : F(" off");
      uiDomString += F("\">&#xe08f;</i></button>");
      infoArr.add(uiDomString);

      if (enabled) {
        static const char* const phaseName[] = { "idle", "powering up", "wiping on", "holding", "switching off" };
        infoArr = user.createNestedArray(F("Staircase state"));
        String s = phaseName[phase];
        if (phase == IDLE && bri) s = F("lights on manually (sensors ignored)");
        infoArr.add(s);
        infoArr = user.createNestedArray(F("Staircase sensors"));
        String ss = F("start ");
        ss += allocatedPin[0] < 0 ? F("n/a") : (sensor[0].stable ? F("ON") : F("off"));
        ss += F(", end ");
        ss += allocatedPin[1] < 0 ? F("n/a") : (sensor[1].stable ? F("ON") : F("off"));
        infoArr.add(ss);
      }
    }

    // ---- JSON state API ----
    void addToJsonState(JsonObject& root) override {
      if (!initDone) return;
      JsonObject um = root[FPSTR(_name)];
      if (um.isNull()) um = root.createNestedObject(FPSTR(_name));
      um["on"]          = enabled;   // same convention as audioreactive ("enabled" is the command key)
      um[F("phase")]    = (uint8_t)phase;
      um[F("start")]    = sensor[0].stable;
      um[F("end")]      = sensor[1].stable;
    }

    // {"StaircaseSideWipe":{"enabled":false}}  - toggle (not persisted, like audioreactive)
    // {"StaircaseSideWipe":{"trigger":"start"|"end"}} - simulate a sensor
    void readFromJsonState(JsonObject& root) override {
      if (!initDone) return;  // prevent crash on boot applyPreset()
      JsonObject um = root[FPSTR(_name)];
      if (um.isNull()) return;
      if (um[FPSTR(_enabled)].is<bool>()) setEnabled(um[FPSTR(_enabled)].as<bool>());
      if (!enabled) return;
      const char* t = um[FPSTR(_trigger)] | "";
      if (!strcmp_P(t, PSTR("start"))) apiTrigger[0] = true;
      else if (!strcmp_P(t, PSTR("end"))) apiTrigger[1] = true;
    }

    // ---- configuration ----
    void addToConfig(JsonObject& root) override {
      JsonObject top = root.createNestedObject(FPSTR(_name));
      top[FPSTR(_enabled)]        = enabled;
      top[FPSTR(_pinStart)]       = pinStart;
      top[FPSTR(_pinEnd)]         = pinEnd;
      top[F("activeLow")]         = activeLow;
      top[F("pull")]              = usePull;
      top[F("debounceMs")]        = debounceMs;
      top[F("wipeMs")]            = wipeDurationMs;
      top[F("holdMs")]            = holdDurationMs;
      top[F("fadeOutMs")]         = fadeOutDurationMs;
      top[F("smoothFadeOn")]      = smoothFadeOn;
      top[F("reverseWipeOff")]    = reverseWipeOff;
      top[F("offFollows")]        = offFollows;
      top[F("instantOn")]         = instantOn;
      top[F("useCurrentColor")]   = useCurrentColor;
      top[F("color")]             = configuredColor;
      top[F("segment")]           = segmentId;
      top[F("powerOnDelayMs")]    = powerOnDelayMs;
      top[F("offAtBoot")]         = offAtBoot;
    }

    bool readFromConfig(JsonObject& root) override {
      JsonObject top = root[FPSTR(_name)];
      if (top.isNull()) return false;   // no config yet: defaults are used and saved

      const int8_t oldStart = pinStart, oldEnd = pinEnd;
      const bool oldLow = activeLow, oldPull = usePull;

      bool en = top[FPSTR(_enabled)] | enabled;
      // v1 used "startPin"/"endPin" (no lowercase "pin" -> no GPIO dropdown on the settings page)
      pinStart = top[FPSTR(_pinStart)] | (top[F("startPin")] | (int)pinStart);
      pinEnd   = top[FPSTR(_pinEnd)]   | (top[F("endPin")]   | (int)pinEnd);
      if (pinStart < -1) pinStart = -1;
      if (pinEnd   < -1) pinEnd   = -1;
      activeLow         = top[F("activeLow")]       | activeLow;
      usePull           = top[F("pull")]            | usePull;
      debounceMs        = min(2000, max(0, top[F("debounceMs")] | (int)debounceMs));
      wipeDurationMs    = min(60000UL,   max(100UL, top[F("wipeMs")]    | (unsigned long)wipeDurationMs));
      holdDurationMs    = min(3600000UL,            top[F("holdMs")]    | (unsigned long)holdDurationMs);
      fadeOutDurationMs = min(60000UL,   max(1UL,   top[F("fadeOutMs")] | (unsigned long)fadeOutDurationMs));
      smoothFadeOn      = top[F("smoothFadeOn")]    | smoothFadeOn;
      reverseWipeOff    = top[F("reverseWipeOff")]  | reverseWipeOff;
      offFollows        = top[F("offFollows")]      | offFollows;
      instantOn         = top[F("instantOn")]       | instantOn;
      useCurrentColor   = top[F("useCurrentColor")] | useCurrentColor;
      configuredColor   = (top[F("color")] | configuredColor) & 0xFFFFFFFFUL;
      segmentId         = min(31, max(-1, top[F("segment")] | (int)segmentId));
      powerOnDelayMs    = min(10000, max(0, top[F("powerOnDelayMs")] | (int)powerOnDelayMs));
      offAtBoot         = top[F("offAtBoot")]       | offAtBoot;

      if (initDone) {
        // settings page save: apply pin / input changes at runtime, honour enable changes
        if (oldStart != pinStart || oldEnd != pinEnd || oldLow != activeLow || oldPull != usePull) setupPins();
        setEnabled(en);
      } else {
        enabled = en;
      }
      return !top[F("offAtBoot")].isNull();   // newest key: false makes WLED write the new keys
    }

    void appendConfigData(Print& s) override {
      s.print(F("addInfo('StaircaseSideWipe:enabled',1,'off = full manual control (also on the Info page)');"));
      s.print(F("addInfo('StaircaseSideWipe:pinStart',1,'sensor at the data-in (pixel 0) end');"));
      s.print(F("addInfo('StaircaseSideWipe:pinEnd',1,'sensor at the far end');"));
      s.print(F("addInfo('StaircaseSideWipe:activeLow',1,'sensor output LOW = presence');"));
      s.print(F("addInfo('StaircaseSideWipe:pull',1,'internal pull-down (pull-up if active low)');"));
      s.print(F("addInfo('StaircaseSideWipe:debounceMs',1,'ms');"));
      s.print(F("addInfo('StaircaseSideWipe:wipeMs',1,'ms, wipe on');"));
      s.print(F("addInfo('StaircaseSideWipe:holdMs',1,'ms, fully on');"));
      s.print(F("addInfo('StaircaseSideWipe:fadeOutMs',1,'ms, fade / wipe off');"));
      s.print(F("addInfo('StaircaseSideWipe:smoothFadeOn',1,'soft wipe edge');"));
      s.print(F("addInfo('StaircaseSideWipe:reverseWipeOff',1,'wipe off instead of fading');"));
      s.print(F("addInfo('StaircaseSideWipe:offFollows',1,'wipe off in walking direction (off = back toward the sensor that triggered)');"));
      s.print(F("addInfo('StaircaseSideWipe:instantOn',1,'skip the wipe on');"));
      s.print(F("addInfo('StaircaseSideWipe:useCurrentColor',1,'keep segment colour/effect');"));
      s.print(F("addInfo('StaircaseSideWipe:color',1,'decimal RGB, used when the above is off (16777215 = white)');"));
      s.print(F("addInfo('StaircaseSideWipe:segment',1,'-1 = whole strip');"));
      s.print(F("addInfo('StaircaseSideWipe:powerOnDelayMs',1,'ms dark wait for relays/PSU before the wipe starts');"));
      s.print(F("addInfo('StaircaseSideWipe:offAtBoot',1,'switch LEDs off after boot so the sensors are armed');"));
    }

    uint16_t getId() override { return USERMOD_ID_STAIRCASE_SIDE_WIPE; }
};

const char StaircaseSideWipeUsermod::_name[]     PROGMEM = "StaircaseSideWipe";
const char StaircaseSideWipeUsermod::_enabled[]  PROGMEM = "enabled";
const char StaircaseSideWipeUsermod::_pinStart[] PROGMEM = "pinStart";
const char StaircaseSideWipeUsermod::_pinEnd[]   PROGMEM = "pinEnd";
const char StaircaseSideWipeUsermod::_trigger[]  PROGMEM = "trigger";

static StaircaseSideWipeUsermod staircaseSideWipe;
REGISTER_USERMOD(staircaseSideWipe);
