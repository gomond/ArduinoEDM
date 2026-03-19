#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\hx_edm_control.cpp"
#include "edm_shared.h"

bool readHxRaw(long &rawValue) {
  // Non-blocking readiness check: DOUT LOW means the chip has a sample waiting.
  // If DOUT is HIGH, return immediately rather than blocking up to setTimeout ms.
  if (digitalRead(HX_DOUT_PIN) == HIGH) {
    return false;
  }
  float weightG = scale.getWeight(1);  // single sample; chip already ready so no blocking wait
  if (isnan(weightG) || isinf(weightG)) {
    return false;
  }
  rawValue = (long)(weightG * 100.0f);  // centi-grams for integer hysteresis logic
  return true;
}

long medianOf5(long *values, uint8_t count) {
  long sorted[5] = {0, 0, 0, 0, 0};
  for (uint8_t i = 0; i < count && i < 5; i++) {
    sorted[i] = values[i];
  }

  for (uint8_t i = 1; i < count; i++) {
    long key = sorted[i];
    int8_t j = i - 1;
    while (j >= 0 && sorted[j] > key) {
      sorted[j + 1] = sorted[j];
      j--;
    }
    sorted[j + 1] = key;
  }

  if (count == 0) return 0;
  return sorted[count / 2];
}

bool refreshHxSample(bool forceRead) {
  unsigned long nowMs = millis();
  if (!forceRead && (nowMs - hxFilterState.lastReadMs < HX_READ_INTERVAL_MS)) {
    return hxFilterState.hasLastAcceptedRaw;
  }

  long raw;
  if (!readHxRaw(raw)) {
    return false;
  }
  hxFilterState.lastReadMs = nowMs;

  loadCellInstantRaw = raw;
  loadCellInstantDeltaAbs = edmLoadCellReady ? labs(raw - loadCellTare) : 0;

  if (hxFilterState.hasLastAcceptedRaw && labs(raw - hxFilterState.lastAcceptedRaw) > HX_OUTLIER_ABS_CG) {
    // Reject sudden one-shot spikes from the filtered/median path, but keep the
    // instantaneous sample available so homing jam detection can still react.
    return true;
  }

  hxFilterState.medianWindow[hxFilterState.medianIndex] = raw;
  hxFilterState.medianIndex = (hxFilterState.medianIndex + 1) % 5;
  if (hxFilterState.medianCount < 5) hxFilterState.medianCount++;

  long medianRaw = medianOf5(hxFilterState.medianWindow, hxFilterState.medianCount);
  hxFilterState.lastAcceptedRaw = medianRaw;
  hxFilterState.hasLastAcceptedRaw = true;
  loadCellRaw = medianRaw;

  if (!edmLoadCellReady) {
    loadCellTare = medianRaw;
    loadCellFiltered = (float)medianRaw;
    edmLoadCellReady = true;
  }

  loadCellRawDeltaAbs = labs(medianRaw - loadCellTare);
  loadCellFiltered = (LOADCELL_ALPHA * (float)medianRaw) + ((1.0f - LOADCELL_ALPHA) * loadCellFiltered);
  long delta = (long)loadCellFiltered - loadCellTare;
  loadCellSignedDelta = delta;
  loadCellDeltaAbs = labs(delta);
  gapSignal = edmInvertHxSignal ? -delta : delta;
  return true;
}

void updateLoadCellGapModel() {
  // refreshHxSample() is called unconditionally in loop(); data is already current.
  if (!edmLoadCellReady) return;

  // Use contact magnitude so EDM short/spark detection follows current rise regardless of signal polarity.
  long contactLevel = (loadCellInstantDeltaAbs > loadCellDeltaAbs) ? loadCellInstantDeltaAbs : loadCellDeltaAbs;

  GapState prevGapState = gapState;
  switch (gapState) {
    case GAP_OPEN:
      if (contactLevel >= gapShortEnter) gapState = GAP_SHORT;
      else if (contactLevel >= gapSparkEnter) gapState = GAP_SPARK;
      break;
    case GAP_SPARK:
      if (contactLevel >= gapShortEnter) gapState = GAP_SHORT;
      else if (contactLevel <= gapSparkExit) gapState = GAP_OPEN;
      break;
    case GAP_SHORT:
      if (contactLevel <= gapShortExit) {
        if (contactLevel >= gapSparkEnter) gapState = GAP_SPARK;
        else gapState = GAP_OPEN;
      }
      break;
  }

  // On each short-entry edge, plan a small single retract pulse to minimize ram deflection.
  if (gapState == GAP_SHORT && prevGapState != GAP_SHORT) {
    long retractTicks = (edmFeedTowardLower ? +edmRetractPulseTicks : -edmRetractPulseTicks);
    edmShortRetractTarget = encoderCount + retractTicks;
    edmShortRetractActive = true;
    edmShortPauseActive = false;
    edmShortPauseUntilMs = 0;
  }
}

void applyEdmGapControl() {
  static bool hxStaleWarned = false;

  if (!edmLoadCellReady || !hxFilterState.hasLastAcceptedRaw || (millis() - hxFilterState.lastReadMs > 250)) {
    target = encoderCount;
    commandSpeedLimit = 0.0;
    edmShortRetractActive = false;
    edmShortPauseActive = false;
    if (!hxStaleWarned) {
      Serial.println("!! EDM sim hold: HX711 data not ready/stale (tare or check HX wiring) !!");
      hxStaleWarned = true;
    }
    return;
  }
  hxStaleWarned = false;

  if (edmCycleComplete) {
    target = encoderCount;
    commandSpeedLimit = 0.0;
    edmShortRetractActive = false;
    edmShortPauseActive = false;
    return;
  }

  if (edmShortPauseActive) {
    if ((long)(millis() - edmShortPauseUntilMs) < 0) {
      target = encoderCount;
      commandSpeedLimit = 0.0;
      return;
    }
    edmShortPauseActive = false;
  }

  bool flippedDirection = normalizeEdmFeedDirectionForCurrentPosition();
  if (flippedDirection) {
    Serial.println(">> EDM feed direction auto-flipped away from travel limit");
  }

  long deltaTicks = edmFeedTowardLower ? -gapTargetHorizonTicks : gapTargetHorizonTicks;
  double stateRate = edmFeedRate;

  if (gapState == GAP_SPARK) {
    stateRate = edmSparkRate;
  } else if (gapState == GAP_SHORT) {
    stateRate = edmRetractRate;
    if (edmShortRetractActive) {
      target = edmShortRetractTarget;
      commandSpeedLimit = stateRate;
      long contactLevel = (loadCellInstantDeltaAbs > loadCellDeltaAbs) ? loadCellInstantDeltaAbs : loadCellDeltaAbs;
      if (labs(target - encoderCount) <= POSITION_DEADBAND_TICKS || contactLevel <= gapShortExit) {
        edmShortRetractActive = false;
        if (edmShortPauseMs > 0) {
          edmShortPauseUntilMs = millis() + edmShortPauseMs;
          edmShortPauseActive = true;
        }
      }
      return;
    }

    // Hold while the contact remains short; when the gap reopens, feed resumes automatically.
    target = encoderCount;
    commandSpeedLimit = 0.0;
    return;
  }

  target = encoderCount + deltaTicks;
  commandSpeedLimit = stateRate;
}

bool normalizeEdmFeedDirectionForCurrentPosition() {
  long minTicks = softLimitMinTicks();
  long maxTicks = softLimitMaxTicks();
  bool atLowerBoundary = isLowerLimitActive() || (encoderCount <= (minTicks + POSITION_DEADBAND_TICKS));
  bool atUpperBoundary = isUpperLimitActive() || (encoderCount >= (maxTicks - POSITION_DEADBAND_TICKS));

  if (edmFeedTowardLower && atLowerBoundary) {
    edmFeedTowardLower = false;
    return true;
  }

  if (!edmFeedTowardLower && atUpperBoundary) {
    edmFeedTowardLower = true;
    return true;
  }

  return false;
}

const char* gapStateName() {
  if (gapState == GAP_OPEN) return "OPEN";
  if (gapState == GAP_SPARK) return "SPARK";
  return "SHORT";
}

void printEdmSettings() {
  Serial.println(">> EDM simulation status");
  Serial.print("   enabled: ");
  Serial.println(edmSimEnabled ? "yes" : "no");
  Serial.print("   feed direction: ");
  Serial.println(edmFeedTowardLower ? "toward LOWER" : "toward UPPER");
  Serial.print("   thresholds (se,sx,he,hx): ");
  Serial.print(gapSparkEnter);
  Serial.print(", ");
  Serial.print(gapSparkExit);
  Serial.print(", ");
  Serial.print(gapShortEnter);
  Serial.print(", ");
  Serial.println(gapShortExit);
  Serial.print("   rates (feed,spark,retract) st/s: ");
  Serial.print(edmFeedRate, 0);
  Serial.print(", ");
  Serial.print(edmSparkRate, 0);
  Serial.print(", ");
  Serial.println(edmRetractRate, 0);
  Serial.print("   horizon ticks: ");
  Serial.println(gapTargetHorizonTicks);
  Serial.print("   current gap: ");
  Serial.println(gapStateName());
  Serial.print("   gap signal (signed, processed): ");
  Serial.println(gapSignal);
  Serial.print("   HX signed delta (centi-g): ");
  Serial.println(loadCellSignedDelta);
  Serial.print("   invert HX signal: ");
  Serial.println(edmInvertHxSignal ? "yes" : "no");
  Serial.print("   cycle complete: ");
  Serial.println(edmCycleComplete ? "yes" : "no");
  Serial.print("   short retract pulse ticks: ");
  Serial.println(edmRetractPulseTicks);
  Serial.print("   short retract pulse mm: ");
  Serial.println(ticksToMm(edmRetractPulseTicks), 4);
  Serial.print("   short pause after retract (ms): ");
  Serial.println(edmShortPauseMs);
  Serial.print("   load-cell abs delta: ");
  Serial.println(loadCellDeltaAbs);
  Serial.print("   load-cell sample (centi-g): ");
  Serial.println(loadCellRaw);
  Serial.print("   HX711 factor (units/g): ");
  Serial.println(hx711ScaleFactor, 3);
  Serial.print("   home jam check: ");
  Serial.println(homeJamCheckEnabled ? "enabled" : "disabled");
  Serial.print("   home jam threshold abs delta (centi-g): ");
  Serial.println(homeJamThresholdAbs);
}

