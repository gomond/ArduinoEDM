#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\serial_cli.cpp"
#include "edm_shared.h"

void processSerialCommand() {
  char cmd = Serial.read();

  if (tryHandlePanelHeartbeat(cmd)) {
    while (Serial.available() > 0) {
      Serial.read();
    }
    return;
  }

  if (tryHandleStructuredPanelCommand(cmd)) {
    while (Serial.available() > 0) {
      Serial.read();
    }
    return;
  }

  bool commandRecognized = true;
  bool commandSuccess = true;
  const char *commandErrCode = "";
  const char *commandErrReason = "";
  bool emitPanelReply = panelState.enabled;

  if (systemFault && cmd != 'r') {
    Serial.println("!! Command ignored: system fault active. Send 'r' to reset. !!");
    if (panelState.enabled) {
      sendPanelErr(cmd, "SAFETY_LOCKED", "system fault active");
    }
    while (Serial.available() > 0) {
      Serial.read();
    }
    return;
  }

  switch (cmd) {
    case 'h':
      homeAxisToIndex();
      break;
    case 's':
      isEnabled = false;
      stopPulses();
      Serial.println("STOP");
      break;
    case 'r':
      systemFault = false;
      isEnabled = false;
      isHomed = false;
      edmSimEnabled = false;
      indexPulseSeen = false;
      indexPulseCount = 0;
      edmLoadCellReady = false;
      loadCellTare = 0;
      loadCellInstantRaw = 0;
      loadCellInstantDeltaAbs = 0;
      loadCellRaw = 0;
      loadCellFiltered = 0.0f;
      loadCellRawDeltaAbs = 0;
      loadCellDeltaAbs = 0;
      loadCellSignedDelta = 0;
      gapSignal = 0;
      edmCycleComplete = false;
      edmShortRetractActive = false;
      edmShortPauseActive = false;
      edmShortPauseUntilMs = 0;
      gapState = GAP_OPEN;
      target = encoderCount;
      output = 0.0;
      commandSpeedLimit = 0.0;
      hxFilterState.hasLastAcceptedRaw = false;
      hxFilterState.lastAcceptedRaw = 0;
      hxFilterState.medianCount = 0;
      hxFilterState.medianIndex = 0;
      hxFilterState.lastReadMs = 0;
      panelState.heartbeatSeen = false;
      panelState.heartbeatTimedOut = false;
      stopPulses();
      Serial.println(">> Reset complete.");
      printMenu();
      break;
    case 'e':
      isEnabled = true;
      Serial.println(">> Software arm enabled (no physical enable pin used).");
      break;
    case 'g':
      edmSimEnabled = !edmSimEnabled;
      if (!edmSimEnabled) {
        commandSpeedLimit = 0.0;
        edmShortRetractActive = false;
        edmShortPauseActive = false;
        edmShortPauseUntilMs = 0;
        isEnabled = false;
        stopPulses();
      } else {
        edmCycleComplete = false;
        gapState = GAP_OPEN;
        edmShortRetractActive = false;
        edmShortPauseActive = false;
        edmShortPauseUntilMs = 0;
        if (normalizeEdmFeedDirectionForCurrentPosition()) {
          Serial.println(">> EDM feed direction auto-adjusted for current travel limit");
        }
        target = encoderCount;
        isEnabled = true;
        lastEncoderForStall = encoderCount;
        lastMotionMs = millis();
        motionCommandStartedMs = millis();
        if (!edmLoadCellReady) {
          Serial.println("!! WARNING: Load cell not tared. Send 't' to tare before running EDM sim, or thresholds will be unreliable. !!");
        }
      }
      Serial.print(">> EDM gap simulation ");
      Serial.println(edmSimEnabled ? "ENABLED (armed)" : "DISABLED");
      break;
    case 'o':
    case 'O':
      edmCycleComplete = !edmCycleComplete;
      edmShortRetractActive = false;
      edmShortPauseActive = false;
      edmShortPauseUntilMs = 0;
      if (edmCycleComplete) {
        target = encoderCount;
        commandSpeedLimit = 0.0;
        stopPulses();
      }
      Serial.print(">> EDM cycle completion signal: ");
      Serial.println(edmCycleComplete ? "COMPLETE (cycle hold)" : "RUN (cycle active)");
      break;
    case 'b':
    case 'B': {
      while (Serial.available() > 0 && (Serial.peek() == ' ' || Serial.peek() == '\t')) {
        Serial.read();
      }

      if (Serial.available() > 0 && (Serial.peek() == 'r' || Serial.peek() == 'R')) {
        Serial.read();
        float retractMm = Serial.parseFloat();
        long ticks = labs(mmToTicks(retractMm));
        if (ticks < 1 || ticks > 5000) {
          Serial.print(">> Short retract pulse: ");
          Serial.print(edmRetractPulseTicks);
          Serial.print(" ticks (~");
          Serial.print(ticksToMm(edmRetractPulseTicks), 4);
          Serial.println(" mm) (use b[1..5000] or br[0.0001..94.3396])");
          break;
        }

        edmRetractPulseTicks = ticks;
        Serial.print(">> Short retract pulse set: ");
        Serial.print(edmRetractPulseTicks);
        Serial.print(" ticks (~");
        Serial.print(ticksToMm(edmRetractPulseTicks), 4);
        Serial.println(" mm)");
        break;
      }

      if (Serial.available() > 0 && (Serial.peek() == 'p' || Serial.peek() == 'P')) {
        Serial.read();
        long pauseMs = Serial.parseInt();
        if (pauseMs < 0 || pauseMs > 2000) {
          Serial.print(">> Short retract pause: ");
          Serial.print(edmShortPauseMs);
          Serial.println(" ms (use bp[0..2000])");
          break;
        }

        edmShortPauseMs = (unsigned long)pauseMs;
        Serial.print(">> Short retract pause set: ");
        Serial.print(edmShortPauseMs);
        Serial.println(" ms");
        break;
      }

      long ticks = Serial.parseInt();
      if (ticks < 1 || ticks > 5000) {
        Serial.print(">> Short retract pulse: ");
        Serial.print(edmRetractPulseTicks);
        Serial.print(" ticks (~");
        Serial.print(ticksToMm(edmRetractPulseTicks), 4);
        Serial.print(" mm)");
        Serial.print(" | pause: ");
        Serial.print(edmShortPauseMs);
        Serial.println(" ms (use b[1..5000], br[mm], or bp[ms] to change)");
        break;
      }
      edmRetractPulseTicks = ticks;
      Serial.print(">> Short retract pulse set: ");
      Serial.print(edmRetractPulseTicks);
      Serial.print(" ticks (~");
      Serial.print(ticksToMm(edmRetractPulseTicks), 4);
      Serial.println(" mm)");
      break;
    }
    case 'F':
      edmInvertHxSignal = !edmInvertHxSignal;
      Serial.print(">> Invert HX signal: ");
      Serial.println(edmInvertHxSignal ? "ON" : "OFF");
      break;
    case 'd': {
      int mode = Serial.parseInt();
      if (mode == 0) edmFeedTowardLower = false;
      else if (mode == 1) edmFeedTowardLower = true;
      else edmFeedTowardLower = !edmFeedTowardLower;
      Serial.print(">> EDM feed direction: ");
      Serial.println(edmFeedTowardLower ? "toward LOWER" : "toward UPPER");
      break;
    }
    case 'p': {
      long se = Serial.parseInt();
      long sx = Serial.parseInt();
      long he = Serial.parseInt();
      long hx = Serial.parseInt();
      if (se <= 0 || sx <= 0 || he <= 0 || hx <= 0) {
        commandSuccess = false;
        commandErrCode = "BAD_ARG";
        commandErrReason = "thresholds must be positive";
        Serial.println("!! p command requires 4 positive integers: p[sparkEnter,sparkExit,shortEnter,shortExit] !!");
        break;
      }
      if (!(sx < se && se < he && hx < he)) {
        commandSuccess = false;
        commandErrCode = "BAD_ARG";
        commandErrReason = "threshold ordering invalid";
        Serial.println("!! Invalid thresholds: require sparkExit < sparkEnter < shortEnter and shortExit < shortEnter !!");
        break;
      }
      gapSparkEnter = se;
      gapSparkExit = sx;
      gapShortEnter = he;
      gapShortExit = hx;
      Serial.print(">> Gap thresholds set: spark ");
      Serial.print(gapSparkEnter);
      Serial.print("/");
      Serial.print(gapSparkExit);
      Serial.print(" short ");
      Serial.print(gapShortEnter);
      Serial.print("/");
      Serial.println(gapShortExit);
      break;
    }
    case 'v': {
      float f = Serial.parseFloat();
      float s = Serial.parseFloat();
      float r = Serial.parseFloat();
      if (f <= 0.0f || s <= 0.0f || r <= 0.0f) {
        commandSuccess = false;
        commandErrCode = "BAD_ARG";
        commandErrReason = "rates must be positive";
        Serial.println("!! v command requires 3 positive numbers: v[feedRate,sparkRate,retractRate] (steps/s) !!");
        break;
      }
      edmFeedRate = (double)f;
      edmSparkRate = (double)s;
      edmRetractRate = (double)r;
      if (edmFeedRate > MAX_STEP_RATE) edmFeedRate = MAX_STEP_RATE;
      if (edmSparkRate > MAX_STEP_RATE) edmSparkRate = MAX_STEP_RATE;
      if (edmRetractRate > MAX_STEP_RATE) edmRetractRate = MAX_STEP_RATE;
      Serial.print(">> Gap rates set (steps/s): feed ");
      Serial.print(edmFeedRate, 0);
      Serial.print(", spark ");
      Serial.print(edmSparkRate, 0);
      Serial.print(", retract ");
      Serial.println(edmRetractRate, 0);
      break;
    }
    case 'q': {
      long steps = Serial.parseInt();
      if (steps < 100 || steps > 20000) {
        commandSuccess = false;
        commandErrCode = "OUT_OF_RANGE";
        commandErrReason = "horizon out of range";
        Serial.println("!! q command requires horizon steps in range [100..20000]: q[steps] !!");
        break;
      }
      gapTargetHorizonTicks = steps;
      Serial.print(">> Gap horizon set: ");
      Serial.print(gapTargetHorizonTicks);
      Serial.println(" ticks");
      break;
    }
    case 'w': {
      while (Serial.available() > 0 && (Serial.peek() == ' ' || Serial.peek() == '\t')) {
        Serial.read();
      }

      if (Serial.available() == 0 || Serial.peek() == '\n' || Serial.peek() == '\r') {
        Serial.print(">> Homing jam check: ");
        Serial.print(homeJamCheckEnabled ? "ENABLED" : "DISABLED");
        Serial.print(" | threshold abs delta: ");
        Serial.print(homeJamThresholdAbs);
        Serial.println(" centi-g");
        break;
      }

      long threshold = Serial.parseInt();
      if (threshold <= 0) {
        homeJamCheckEnabled = false;
        Serial.println(">> Homing jam check DISABLED");
      } else {
        homeJamThresholdAbs = threshold;
        homeJamCheckEnabled = true;
        saveJamThresholdToEeprom();
        Serial.print(">> Homing jam threshold set: abs delta ");
        Serial.print(homeJamThresholdAbs);
        Serial.println(" centi-g (enabled) [saved to EEPROM]");
      }
      break;
    }
    case 'x':
      printEdmSettings();
      break;
    case 'P': {
      emitPanelReply = true;
      while (Serial.available() > 0 && (Serial.peek() == ' ' || Serial.peek() == '\t')) {
        Serial.read();
      }

      if (Serial.available() == 0 || Serial.peek() == '\n' || Serial.peek() == '\r') {
        Serial.print(">> Panel protocol mode: ");
        Serial.println(panelState.enabled ? "ON" : "OFF");
        break;
      }

      int mode = Serial.parseInt();
      if (mode == 1) {
        panelState.enabled = true;
        panelState.lastStatMs = 0;
        panelState.heartbeatSeen = false;
        panelState.heartbeatTimedOut = false;
        panelState.lastHeartbeatMs = millis();
        Serial.println(">> Panel protocol mode ENABLED (STAT + ACK/ERR)");
      } else if (mode == 0) {
        panelState.enabled = false;
        panelState.heartbeatSeen = false;
        panelState.heartbeatTimedOut = false;
        Serial.println(">> Panel protocol mode DISABLED");
      } else {
        commandSuccess = false;
        commandErrCode = "BAD_ARG";
        commandErrReason = "use P0 or P1";
        Serial.println("!! Invalid panel mode: use P0 (off) or P1 (on) !!");
      }
      break;
    }
    case 'a':
    case 'A':
      ansiDashboardEnabled = !ansiDashboardEnabled;
      ansiDashboardNeedsClear = ansiDashboardEnabled;
      if (!ansiDashboardEnabled) {
        Serial.println(">> ANSI dashboard DISABLED (classic scrolling status enabled)");
      } else {
        Serial.println(">> ANSI dashboard ENABLED (fixed headings, live values)");
      }
      break;
    case 'n':
    case 'N':
      factoryResetEeprom();
      Serial.println(">> EEPROM factory reset complete. Reboot to load defaults.");
      break;
    case 't': {
      scale.tare();
      // Clear HX filter/history so tare uses a fresh, current baseline.
      hxFilterState.hasLastAcceptedRaw = false;
      hxFilterState.lastAcceptedRaw = 0;
      hxFilterState.medianCount = 0;
      hxFilterState.medianIndex = 0;
      hxFilterState.lastReadMs = 0;

      bool gotTareSample = false;
      for (uint8_t attempt = 0; attempt < 3 && !gotTareSample; attempt++) {
        if (attempt > 0) delay(20);
        gotTareSample = refreshHxSample(true);
      }

      if (!gotTareSample) {
        commandSuccess = false;
        commandErrCode = "INVALID_STATE";
        commandErrReason = "hx sample unavailable";
        loadCellTare = 0;
        loadCellInstantRaw = 0;
        loadCellInstantDeltaAbs = 0;
        loadCellRaw = 0;
        loadCellFiltered = 0.0f;
        loadCellRawDeltaAbs = 0;
        loadCellDeltaAbs = 0;
        edmLoadCellReady = false;
        Serial.println(">> Load cell tare requested, but HX sample unavailable right now.");
        break;
      }

      loadCellTare = loadCellRaw;
      loadCellInstantDeltaAbs = 0;
      loadCellFiltered = (float)loadCellRaw;
      loadCellRawDeltaAbs = 0;
      loadCellDeltaAbs = 0;
      loadCellSignedDelta = 0;
      gapSignal = 0;
      edmShortRetractActive = false;
      edmShortPauseActive = false;
      edmShortPauseUntilMs = 0;
      edmLoadCellReady = true;
      gapState = GAP_OPEN;
      Serial.print(">> Load cell tare set: ");
      Serial.println(loadCellTare);
      break;
    }
    case 'm':
    case 'M': {
      if (!isHomed) {
        commandSuccess = false;
        commandErrCode = "NOT_HOMED";
        commandErrReason = "home first";
        Serial.println("!! Move rejected: home first with 'h' !!");
        break;
      }

      float mm = Serial.parseFloat();
      float requestedSpeedMmPerSec = 0.0f;
      float requestedMm = mm;
      commandSpeedLimit = 0.0;  // default: no speed limit

      // Check for comma and parse optional speed
      while (Serial.available() > 0) {
        char c = Serial.peek();
        if (c == ',') {
          Serial.read();  // consume comma
          requestedSpeedMmPerSec = Serial.parseFloat();
          break;
        } else if (c == '\n' || c == '\r') {
          break;
        } else {
          Serial.read();  // skip unexpected character
        }
      }

      if (requestedSpeedMmPerSec > 0.0f) {
        commandSpeedLimit = (double)requestedSpeedMmPerSec * STEPS_PER_MM;
        if (commandSpeedLimit > MAX_STEP_RATE) commandSpeedLimit = MAX_STEP_RATE;
      }

      if (mm < 0.0f) mm = 0.0f;
      float maxMm = SOFT_LIMIT_MAX_MM;
      if (mm > maxMm) mm = maxMm;
      target = mmToTicks(mm);
      lastEncoderForStall = encoderCount;
      lastMotionMs = millis();
      motionCommandStartedMs = lastMotionMs;
      lastMoveStartTicks = encoderCount;
      hasMoveForCalibration = true;
      isEnabled = true;
      Serial.print(">> Move target: ");
      Serial.print(mm, 2);
      Serial.print(" mm");
      if (commandSpeedLimit > 0.0) {
        Serial.print(" @ ");
        Serial.print((float)(commandSpeedLimit / STEPS_PER_MM), 2);
        Serial.print(" mm/s");
      }
      Serial.println();
      if (mm != requestedMm) {
        Serial.print(">> Clamped to absolute range [0..");
        Serial.print(maxMm, 2);
        Serial.println("] mm");
      }
      break;
    }
    case 'c': {
      float actualMm = Serial.parseFloat();
      if (!hasMoveForCalibration) {
        commandSuccess = false;
        commandErrCode = "INVALID_STATE";
        commandErrReason = "no prior move for calibration";
        Serial.println("!! Calibration rejected: run m/j/k move first, then send c[actual_mm] !!");
        break;
      }
      if (actualMm <= 0.0f) {
        commandSuccess = false;
        commandErrCode = "BAD_ARG";
        commandErrReason = "actual distance must be > 0";
        Serial.println("!! Calibration rejected: actual distance must be > 0 mm !!");
        break;
      }

      long measuredTicks = labs(encoderCount - lastMoveStartTicks);
      if (measuredTicks < 10) {
        commandSuccess = false;
        commandErrCode = "INVALID_STATE";
        commandErrReason = "insufficient measured travel";
        Serial.println("!! Calibration rejected: move farther before calibrating !!");
        break;
      }

      float newTicksPerMm = (float)measuredTicks / actualMm;
      if (newTicksPerMm < 10.0f || newTicksPerMm > 2000.0f) {
        commandSuccess = false;
        commandErrCode = "OUT_OF_RANGE";
        commandErrReason = "computed scale out of range";
        Serial.println("!! Calibration rejected: computed scale out of range !!");
        break;
      }

      ticksPerMm = newTicksPerMm;
      target = encoderCount;
      isEnabled = false;
      stopPulses();
      hasMoveForCalibration = false;

      Serial.print(">> Calibration updated. ticksPerMm = ");
      Serial.println(ticksPerMm, 5);
      break;
    }
    case 'C': {
      float newScale = Serial.parseFloat();
      if (newScale < 10.0f || newScale > 2000.0f) {
        commandSuccess = false;
        commandErrCode = "OUT_OF_RANGE";
        commandErrReason = "scale out of range";
        Serial.println("!! Direct scale set rejected: use C[ticks_per_mm] in range [10..2000] !!");
        break;
      }
      ticksPerMm = newScale;
      target = encoderCount;
      isEnabled = false;
      stopPulses();
      Serial.print(">> Scale set directly. ticksPerMm = ");
      Serial.println(ticksPerMm, 5);
      break;
    }
    case 'f': {
      float newFactor = Serial.parseFloat();
      if (newFactor < 1.0f || newFactor > 100000.0f) {
        commandSuccess = false;
        commandErrCode = "OUT_OF_RANGE";
        commandErrReason = "hx factor out of range";
        Serial.println("!! HX711 factor rejected: use f[units_per_gram] in range [1..100000] !!");
        break;
      }
      hx711ScaleFactor = newFactor;
      scale.setScale(hx711ScaleFactor);
      Serial.print(">> HX711 scale factor set: ");
      Serial.println(hx711ScaleFactor, 3);
      break;
    }
    case 'u': {
      long rawNow;
      if (!refreshHxSample(true)) {
        commandSuccess = false;
        commandErrCode = "INVALID_STATE";
        commandErrReason = "hx not ready";
        Serial.println("!! HX711 not ready (DOUT high). !!");
        break;
      }
      Serial.print(">> HX711 sample (centi-g): ");
      Serial.print(loadCellInstantRaw);
      Serial.print(" | tare: ");
      Serial.print(loadCellTare);
      Serial.print(" | instant abs delta: ");
      Serial.print(loadCellInstantDeltaAbs);
      Serial.print(" | median abs delta: ");
      Serial.print(loadCellRawDeltaAbs);
      Serial.print(" | filtered abs delta: ");
      Serial.println(loadCellDeltaAbs);
      break;
    }
    case 'U': {
      Serial.println(">> HX711 stream for 5s (send 's' to stop early)");
      unsigned long startMs = millis();
      unsigned long lastPrintMs = 0;
      while (millis() - startMs < 5000) {
        if (Serial.available() > 0) {
          char c = Serial.read();
          if (c == 's') {
            Serial.println(">> HX711 stream stopped.");
            break;
          }
        }

        if (refreshHxSample(true)) {
          if (millis() - lastPrintMs >= 100) {
            Serial.print("HX cg:");
            Serial.print(loadCellInstantRaw);
            Serial.print(" tare:");
            Serial.print(loadCellTare);
            Serial.print(" instAbs:");
            Serial.print(loadCellInstantDeltaAbs);
            Serial.print(" medAbs:");
            Serial.print(loadCellRawDeltaAbs);
            Serial.print(" filtAbs:");
            Serial.println(loadCellDeltaAbs);
            lastPrintMs = millis();
          }
        }
      }
      Serial.println(">> HX711 stream done.");
      break;
    }
    case 'y': {
      Serial.println(">> HX711 health sample for 2s...");
      bool haveStats = false;
      long minRaw = 0, maxRaw = 0, minAbs = 0, maxAbs = 0;
      long minInstAbs = 0, maxInstAbs = 0;
      long minRawAbs = 0, maxRawAbs = 0;
      long long sumAbs = 0;
      long long sumInstAbs = 0;
      long long sumRawAbs = 0;
      unsigned int samples = 0;
      unsigned long startMs = millis();
      while (millis() - startMs < 2000) {
        if (refreshHxSample(true)) {
          long absNow = loadCellDeltaAbs;
          long instAbsNow = loadCellInstantDeltaAbs;
          long rawAbsNow = loadCellRawDeltaAbs;
          if (!haveStats) {
            minRaw = maxRaw = loadCellInstantRaw;
            minAbs = maxAbs = absNow;
            minInstAbs = maxInstAbs = instAbsNow;
            minRawAbs = maxRawAbs = rawAbsNow;
            haveStats = true;
          } else {
            if (loadCellInstantRaw < minRaw) minRaw = loadCellInstantRaw;
            if (loadCellInstantRaw > maxRaw) maxRaw = loadCellInstantRaw;
            if (absNow < minAbs) minAbs = absNow;
            if (absNow > maxAbs) maxAbs = absNow;
            if (instAbsNow < minInstAbs) minInstAbs = instAbsNow;
            if (instAbsNow > maxInstAbs) maxInstAbs = instAbsNow;
            if (rawAbsNow < minRawAbs) minRawAbs = rawAbsNow;
            if (rawAbsNow > maxRawAbs) maxRawAbs = rawAbsNow;
          }
          sumAbs += absNow;
          sumInstAbs += instAbsNow;
          sumRawAbs += rawAbsNow;
          samples++;
        }
      }

      if (!haveStats || samples == 0) {
        commandSuccess = false;
        commandErrCode = "INVALID_STATE";
        commandErrReason = "no hx data";
        Serial.println("!! HX711 health sample failed: no valid data received !!");
        break;
      }

      Serial.print(">> HX raw min/max: ");
      Serial.print(minRaw);
      Serial.print(" / ");
      Serial.println(maxRaw);
      Serial.print(">> HX abs-delta min/max/avg: ");
      Serial.print(minAbs);
      Serial.print(" / ");
      Serial.print(maxAbs);
      Serial.print(" / ");
      Serial.println((long)(sumAbs / samples));
      Serial.print(">> HX instant-abs-delta min/max/avg: ");
      Serial.print(minInstAbs);
      Serial.print(" / ");
      Serial.print(maxInstAbs);
      Serial.print(" / ");
      Serial.println((long)(sumInstAbs / samples));
      Serial.print(">> HX raw-abs-delta min/max/avg: ");
      Serial.print(minRawAbs);
      Serial.print(" / ");
      Serial.print(maxRawAbs);
      Serial.print(" / ");
      Serial.println((long)(sumRawAbs / samples));
      Serial.print(">> Samples: ");
      Serial.println(samples);
      break;
    }
    case 'j':
      safeJogTest(JOG_TEST_MM);
      break;
    case 'k':
      safeJogTest(-JOG_TEST_MM);
      break;
    case 'i':
    case 'I': {
      // Stepper impulse test: send 50 test pulses downward to verify motor response
      Serial.println(">> Testing stepper: 50 pulses toward lower...");
      digitalWrite(DIR_PIN, STEP_DIR_SWAP ? HIGH : LOW);
      unsigned long pulseGap = (unsigned long)(1000000.0 / 5000.0);  // 5000 steps/sec = 200 us per step
      unsigned long lastPulseUs = micros();
      for (int i = 0; i < 50; i++) {
        unsigned long nowUs = micros();
        if (nowUs - lastPulseUs >= pulseGap) {
          digitalWrite(STEP_PIN, HIGH);
          delayMicroseconds(STEP_PULSE_US);
          digitalWrite(STEP_PIN, LOW);
          lastPulseUs = nowUs;
        }
      }
      Serial.print(">> Test complete. Encoder now at: ");
      Serial.print(encoderCount);
      Serial.println(" ticks. (Expected ~50 if wiring OK)");
      break;
    }
    case 'l':
    case 'L': {
      // Limit test: read raw pin states continuously for 10 seconds
      Serial.println(">> Limit test: reading pin states for 10 seconds. Press switch...");
      unsigned long endTime = millis() + 10000;
      unsigned long lastPrintMs = 0;
      while (millis() < endTime) {
        if (millis() - lastPrintMs >= 500) {
          int lowerPinState = digitalRead(LOWER_LIMIT_PIN);
          int upperPinState = digitalRead(UPPER_LIMIT_PIN);
          bool lowerActive = isLowerLimitActive();
          bool upperActive = isUpperLimitActive();
          Serial.print("  LOWER pin=");
          Serial.print(lowerPinState);
          Serial.print(" active=");
          Serial.print(lowerActive ? "YES" : "no");
          Serial.print("  |  UPPER pin=");
          Serial.print(upperPinState);
          Serial.print(" active=");
          Serial.println(upperActive ? "YES" : "no");
          lastPrintMs = millis();
        }
      }
      Serial.println(">> Limit test complete.");
      break;
    }
    case 'z':
      noInterrupts();
      encoderCount = 0;
      indexPulseSeen = false;
      indexPulseCount = 0;
      interrupts();
      target = 0;
      isHomed = true;
      Serial.println(">> Position counter zeroed.");
      break;
    default:
      commandRecognized = false;
      commandSuccess = false;
      commandErrCode = "UNKNOWN_OP";
      commandErrReason = "unknown command";
      break;
  }

  while (Serial.available() > 0) {
    Serial.read();
  }

  if (emitPanelReply || panelState.enabled) {
    if (commandRecognized && commandSuccess) {
      sendPanelAck(cmd);
    } else {
      sendPanelErr(cmd, commandErrCode, commandErrReason);
    }
  }
}

void printMenu() {
  Serial.println("Commands: 'h' Home | 'm[mm]' Move to mm | 'm[mm],[mm/s]' Move at speed | 'c[actual_mm]' Calibrate scale by travel | 'C[t/mm]' Set axis scale directly | 'f[val]' Set HX711 factor | 'j' Jog +0.50mm | 'k' Jog -0.50mm | 'g' EDM sim on/off | 'o' EDM cycle complete toggle | 'b[ticks]' or 'br[mm]' Short retract pulse size | 'bp[ms]' Short retract pause | 'F' Toggle invert HX signal | 'P0/P1' Panel protocol off/on | 'd[0|1]' Feed dir (0=UPPER,1=LOWER,toggle if blank) | 'p[se,sx,he,hx]' Thresholds | 'v[f,s,r]' Rates | 'q[steps]' Horizon | 'w[val]' Home jam threshold (w0 disable) | 'a' ANSI dashboard on/off | 't' Tare | 'u' HX711 sample | 'U' HX711 stream 5s | 'y' HX health stats | 'x' EDM status | 'i' Stepper test (50 pulses) | 'l' Limit test (10s) | 's' Stop | 'z' Zero | 'r' Reset");
}


