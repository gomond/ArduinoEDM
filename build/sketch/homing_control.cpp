#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\homing_control.cpp"
#include "edm_shared.h"

void homeAxisToIndex() {
  Serial.println(">> HOMING to LOWER end-stop...");
  isEnabled = false;
  stopPulses();
  indexPulseSeen = false;

  homeJamStartMs = millis();
  homeJamLastSampleMs = 0;
  homeJamOverThresholdCount = 0;
  homeJamPeakDeltaAbs = 0;

  // Debug: show limit state at homing start
  Serial.print(">> Limit state: LOWER=");
  Serial.print(isLowerLimitActive() ? "ACTIVE" : "inactive");
  Serial.print(", UPPER=");
  Serial.println(isUpperLimitActive() ? "ACTIVE" : "inactive");

  if (homeJamCheckEnabled) {
    // Retry up to 2 times (x20 ms) to bridge the 80 SPS conversion cadence (~12.5 ms/sample).
    bool gotBaseline = false;
    for (uint8_t attempt = 0; attempt < 2 && !gotBaseline; attempt++) {
      if (attempt > 0) delay(20);
      gotBaseline = refreshHxSample(true);
    }
    if (gotBaseline) {
      // Capture a fresh baseline each homing cycle to avoid stale tare offsets.
      loadCellTare = loadCellRaw;
      loadCellInstantDeltaAbs = 0;
      loadCellFiltered = (float)loadCellRaw;
      edmLoadCellReady = true;
      loadCellRawDeltaAbs = 0;
      loadCellDeltaAbs = 0;
      Serial.print(">> Home jam baseline set: ");
      Serial.println(loadCellTare);
    } else {
      Serial.println(">> Home jam baseline unavailable (HX711 no sample yet); monitoring continues when data arrives.");
    }
  }

  // Direction conventions here use the same 'dirUp' sense as isDirectionBlockedByLimit().
  bool dirTowardLower = STEP_DIR_SWAP;
  bool dirAwayFromLower = !dirTowardLower;

  unsigned long fastGapUs = (unsigned long)(1000000.0 / HOME_STEP_RATE);
  unsigned long slowGapUs = (unsigned long)(1000000.0 / (HOME_STEP_RATE * 0.35));

  // Stage 1: seek lower end-stop at fast speed.
  digitalWrite(DIR_PIN, dirTowardLower ? HIGH : LOW);
  unsigned long startMs = millis();
  unsigned long lastHomeStepUs = micros();
  long homeStageLastEncoder = encoderCount;
  unsigned long homeStageLastMotionMs = startMs;
  while (!systemFault && !isLowerLimitActive() && (millis() - startMs < HOME_TIMEOUT_MS)) {
    if (handleHomingSerialAbort()) {
      return;
    }
    if (checkHomeJamFault()) {
      return;
    }
    if (checkHomeEncoderStall(startMs, homeStageLastEncoder, homeStageLastMotionMs)) {
      return;
    }
    if (isAlarmActive()) {
      systemFault = true;
      stopPulses();
      Serial.println("!! Servo alarm during homing !!");
      return;
    }

    unsigned long nowUs = micros();
    if (!stepPinHigh && (nowUs - lastHomeStepUs >= fastGapUs)) {
      digitalWrite(STEP_PIN, HIGH);
      stepPinHigh = true;
      pulseStartedUs = nowUs;
      lastHomeStepUs = nowUs;
    }
    if (stepPinHigh && (nowUs - pulseStartedUs >= STEP_PULSE_US)) {
      digitalWrite(STEP_PIN, LOW);
      stepPinHigh = false;
    }
  }
  stopPulses();
  if (!isLowerLimitActive()) {
    Serial.println("!! Homing timeout: lower end-stop not reached !!");
    return;
  }

  Serial.println(">> Stage 1 complete: lower limit detected. Backing off...");

  // Stage 2: back off until the switch releases.
  digitalWrite(DIR_PIN, dirAwayFromLower ? HIGH : LOW);
  startMs = millis();
  lastHomeStepUs = micros();
  homeStageLastEncoder = encoderCount;
  homeStageLastMotionMs = startMs;
  while (!systemFault && isLowerLimitActive() && (millis() - startMs < (HOME_TIMEOUT_MS / 3))) {
    if (handleHomingSerialAbort()) {
      return;
    }
    if (checkHomeJamFault()) {
      return;
    }
    if (checkHomeEncoderStall(startMs, homeStageLastEncoder, homeStageLastMotionMs)) {
      return;
    }
    if (isAlarmActive()) {
      systemFault = true;
      stopPulses();
      Serial.println("!! Servo alarm during homing !!");
      return;
    }

    unsigned long nowUs = micros();
    if (!stepPinHigh && (nowUs - lastHomeStepUs >= fastGapUs)) {
      digitalWrite(STEP_PIN, HIGH);
      stepPinHigh = true;
      pulseStartedUs = nowUs;
      lastHomeStepUs = nowUs;
    }
    if (stepPinHigh && (nowUs - pulseStartedUs >= STEP_PULSE_US)) {
      digitalWrite(STEP_PIN, LOW);
      stepPinHigh = false;
    }
  }
  stopPulses();
  if (isLowerLimitActive()) {
    Serial.println("!! Homing failed: lower end-stop stuck active !!");
    return;
  }

  Serial.println(">> Stage 2 complete: switch released. Slow approach...");

  // Stage 3: slow approach for repeatable home edge.
  digitalWrite(DIR_PIN, dirTowardLower ? HIGH : LOW);
  startMs = millis();
  lastHomeStepUs = micros();
  homeStageLastEncoder = encoderCount;
  homeStageLastMotionMs = startMs;
  while (!systemFault && !isLowerLimitActive() && (millis() - startMs < (HOME_TIMEOUT_MS / 2))) {
    if (handleHomingSerialAbort()) {
      return;
    }
    if (checkHomeJamFault()) {
      return;
    }
    if (checkHomeEncoderStall(startMs, homeStageLastEncoder, homeStageLastMotionMs)) {
      return;
    }
    if (isAlarmActive()) {
      systemFault = true;
      stopPulses();
      Serial.println("!! Servo alarm during homing !!");
      return;
    }

    unsigned long nowUs = micros();
    if (!stepPinHigh && (nowUs - lastHomeStepUs >= slowGapUs)) {
      digitalWrite(STEP_PIN, HIGH);
      stepPinHigh = true;
      pulseStartedUs = nowUs;
      lastHomeStepUs = nowUs;
    }
    if (stepPinHigh && (nowUs - pulseStartedUs >= STEP_PULSE_US)) {
      digitalWrite(STEP_PIN, LOW);
      stepPinHigh = false;
    }
  }

  stopPulses();
  if (!isLowerLimitActive()) {
    Serial.println("!! Homing timeout: slow approach did not re-hit lower end-stop !!");
    return;
  }

  Serial.println(">> Stage 3 complete: switch re-engaged. Back off...");

  // Stage 4: back off a fixed distance so the lower switch is released after homing.
  long backoffSteps = (long)(HOME_BACKOFF_MM * STEPS_PER_MM);
  if (backoffSteps < 1) backoffSteps = 1;
  digitalWrite(DIR_PIN, dirAwayFromLower ? HIGH : LOW);
  unsigned long backoffGapUs = (unsigned long)(1000000.0 / HOME_STEP_RATE);
  unsigned long lastBackoffStepUs = micros();
  long stepped = 0;
  startMs = millis();
  homeStageLastEncoder = encoderCount;
  homeStageLastMotionMs = startMs;
  while (!systemFault && (stepped < backoffSteps) && (millis() - startMs < (HOME_TIMEOUT_MS / 4))) {
    if (handleHomingSerialAbort()) {
      return;
    }
    if (checkHomeJamFault()) {
      return;
    }
    if (checkHomeEncoderStall(startMs, homeStageLastEncoder, homeStageLastMotionMs)) {
      return;
    }
    if (isAlarmActive()) {
      systemFault = true;
      stopPulses();
      Serial.println("!! Servo alarm during homing !!");
      return;
    }

    unsigned long nowUs = micros();
    if (!stepPinHigh && (nowUs - lastBackoffStepUs >= backoffGapUs)) {
      digitalWrite(STEP_PIN, HIGH);
      stepPinHigh = true;
      pulseStartedUs = nowUs;
      lastBackoffStepUs = nowUs;
      stepped++;
    }
    if (stepPinHigh && (nowUs - pulseStartedUs >= STEP_PULSE_US)) {
      digitalWrite(STEP_PIN, LOW);
      stepPinHigh = false;
    }
  }
  stopPulses();

  Serial.println(">> Stage 4 complete: homing successful.");
  Serial.print(">> Home jam peak instant abs delta: ");
  Serial.print(homeJamPeakDeltaAbs);
  Serial.print(" (threshold ");
  Serial.print(homeJamThresholdAbs);
  Serial.println(")");
  // Absolute machine zero is defined at the final homed position after switch release/backoff.
  noInterrupts();
  encoderCount = 0;
  interrupts();
  target = 0;
  isEnabled = false;
  isHomed = true;
  Serial.println(">> Home done. Absolute zero set. Positive moves go away from home.");
}

void safeJogTest(float jogMm) {
  if (jogMm == 0.0f) {
    Serial.println(">> Jog ignored: distance is 0.");
    return;
  }

  long currentPos = encoderCount;
  long jogTicks = mmToTicks(jogMm);
  long requestedTarget = currentPos + jogTicks;

  if (requestedTarget < softLimitMinTicks() || requestedTarget > softLimitMaxTicks()) {
    Serial.println("!! Jog blocked by soft limits !!");
    return;
  }

  target = requestedTarget;
  lastMoveStartTicks = encoderCount;
  hasMoveForCalibration = true;
  lastEncoderForStall = encoderCount;
  lastMotionMs = millis();
  motionCommandStartedMs = lastMotionMs;
  isEnabled = true;
  Serial.print(">> Jog start: ");
  Serial.print(jogMm, 3);
  Serial.println(" mm");

  unsigned long startMs = millis();
  while (millis() - startMs < JOG_TIMEOUT_MS) {
    if (Serial.available() > 0) {
      char c = Serial.read();
      if (c == 's') {
        isEnabled = false;
        stopPulses();
        Serial.println(">> Jog aborted by STOP.");
        while (Serial.available() > 0) Serial.read();
        return;
      }
    }

    updateIndexPulse();
    checkGlobalSafety();
    if (systemFault) {
      isEnabled = false;
      stopPulses();
      Serial.println("!! Jog stopped: safety fault !!");
      return;
    }

    applySoftLimits();
    long posErr = (long)target - encoderCount;
    long absErr = labs(posErr);
    double targetRate = DEFAULT_MOVE_STEP_RATE;
    double desiredRate = targetRate;
    if (absErr < SPEED_RAMP_TICKS) {
      desiredRate = ((double)absErr / (double)SPEED_RAMP_TICKS) * targetRate;
      if (desiredRate < MIN_STEP_RATE) desiredRate = MIN_STEP_RATE;
    }
    output = (posErr >= 0) ? desiredRate : -desiredRate;
    runStepGenerator(output);

    if (labs((long)target - encoderCount) <= POSITION_DEADBAND_TICKS) {
      stopPulses();
      Serial.println(">> Jog done.");
      return;
    }
  }

  isEnabled = false;
  stopPulses();
  Serial.println("!! Jog timeout: axis did not settle !!");
}

bool checkHomeJamFault() {
  if (!homeJamCheckEnabled) {
    return false;
  }

  unsigned long nowMs = millis();
  if (nowMs - homeJamStartMs < HOME_JAM_ARM_DELAY_MS) {
    return false;
  }

  if (nowMs - homeJamLastSampleMs < HOME_JAM_SAMPLE_MS) {
    return false;
  }
  homeJamLastSampleMs = nowMs;

  if (!refreshHxSample(false)) {
    return false;
  }

  long jamDeltaAbs = loadCellInstantDeltaAbs;
  if (jamDeltaAbs > homeJamPeakDeltaAbs) {
    homeJamPeakDeltaAbs = jamDeltaAbs;
  }

  if (jamDeltaAbs >= homeJamThresholdAbs) {
    if (homeJamOverThresholdCount < 255) {
      homeJamOverThresholdCount++;
    }
  } else {
    homeJamOverThresholdCount = 0;
  }

  if (homeJamOverThresholdCount >= HOME_JAM_TRIP_SAMPLES) {
    systemFault = true;
    isEnabled = false;
    stopPulses();
    Serial.print("!! HOME JAM: HX711 instant abs delta ");
    Serial.print(jamDeltaAbs);
    Serial.print(" >= threshold ");
    Serial.print(homeJamThresholdAbs);
    Serial.print(" (for ");
    Serial.print(homeJamOverThresholdCount);
    Serial.print(" samples, peak ");
    Serial.print(homeJamPeakDeltaAbs);
    Serial.print(")");
    Serial.println(" !!");
    return true;
  }

  return false;
}

bool checkHomeEncoderStall(unsigned long stageStartMs, long &lastEncoder, unsigned long &lastEncoderMotionMs) {
  long encNow = encoderCount;
  unsigned long nowMs = millis();

  if (encNow != lastEncoder) {
    lastEncoder = encNow;
    lastEncoderMotionMs = nowMs;
    return false;
  }

  if (nowMs - stageStartMs < HOME_STALL_ARM_DELAY_MS) {
    return false;
  }

  if (nowMs - lastEncoderMotionMs > HOME_STALL_DETECT_MS) {
    systemFault = true;
    isEnabled = false;
    stopPulses();
    Serial.print("!! HOME STALL: no encoder movement for ");
    Serial.print(nowMs - lastEncoderMotionMs);
    Serial.println(" ms !!");
    return true;
  }

  return false;
}

bool handleHomingSerialAbort() {
  if (Serial.available() <= 0) {
    return false;
  }

  char c = Serial.read();
  if (c == 's' || c == 'S') {
    stopPulses();
    isEnabled = false;
    Serial.println(">> Homing aborted by STOP.");
    while (Serial.available() > 0) {
      Serial.read();
    }
    return true;
  }

  if (c == 'r' || c == 'R') {
    systemFault = false;
    isEnabled = false;
    isHomed = false;
    indexPulseSeen = false;
    indexPulseCount = 0;
    target = encoderCount;
    stopPulses();
    Serial.println(">> Reset complete (from homing).\n>> Homing cancelled.");
    while (Serial.available() > 0) {
      Serial.read();
    }
    return true;
  }

  return false;
}

