#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\motion_safety.cpp"
#include "edm_shared.h"

void runStepGenerator(double requestedRate) {
  long posErr = (long)target - encoderCount;
  if (labs(posErr) <= POSITION_DEADBAND_TICKS) {
    stopPulses();
    return;
  }

  // Direction must always follow position error (target-current), not PID output sign.
  bool dirCmd = (posErr > 0);
  if (STEP_DIR_SWAP) dirCmd = !dirCmd;

  if (isDirectionBlockedByLimit(dirCmd)) {
    stopPulses();
    return;
  }

  digitalWrite(DIR_PIN, dirCmd ? HIGH : LOW);

  double speed = fabs(requestedRate);
  if (speed < MIN_STEP_RATE) speed = MIN_STEP_RATE;
  double maxAllowedSpeed = MAX_STEP_RATE;
  if (commandSpeedLimit > 0.0 && commandSpeedLimit < MAX_STEP_RATE) maxAllowedSpeed = commandSpeedLimit;
  if (speed > maxAllowedSpeed) speed = maxAllowedSpeed;

  unsigned long intervalUs = (unsigned long)(1000000.0 / speed);
  unsigned long nowUs = micros();

  if (stepPinHigh && (nowUs - pulseStartedUs >= STEP_PULSE_US)) {
    digitalWrite(STEP_PIN, LOW);
    stepPinHigh = false;
  }

  if (!stepPinHigh && (nowUs - lastStepUs >= intervalUs)) {
    digitalWrite(STEP_PIN, HIGH);
    stepPinHigh = true;
    pulseStartedUs = nowUs;
    lastStepUs = nowUs;
  }
}

void checkGlobalSafety() {
  if (isAlarmActive()) {
    if (!systemFault) {
      systemFault = true;
      isEnabled = false;
      stopPulses();
      Serial.println("!! SERVO ALARM ACTIVE !!");
    }
    return;
  }

  if (isLowerLimitActive() && isUpperLimitActive()) {
    if (!systemFault) {
      systemFault = true;
      isEnabled = false;
      stopPulses();
      Serial.println("!! LIMIT SENSOR FAULT: both end-stops active !!");
    }
    return;
  }

  long posErr = (long)target - encoderCount;
  bool dirCmd = (posErr > 0);
  if (STEP_DIR_SWAP) dirCmd = !dirCmd;
  bool blockedByLimit = isDirectionBlockedByLimit(dirCmd);
  if (blockedByLimit) {
    // Not a hard fault: hold motion and wait for a command that moves away from the active end-stop.
    lastMotionMs = millis();
    return;
  }

  long encNow = encoderCount;
  if (encNow != lastEncoderForStall) {
    lastEncoderForStall = encNow;
    lastMotionMs = millis();
  }

  bool commandingMotion = (fabs(output) > MIN_STEP_RATE);
  bool farFromTarget = (labs((long)target - encNow) > POSITION_DEADBAND_TICKS);
  if (isEnabled && commandingMotion && farFromTarget) {
    unsigned long nowMs = millis();
    if (nowMs - motionCommandStartedMs < STALL_ARM_DELAY_MS) {
      return;
    }

    if (nowMs - lastMotionMs > STALL_DETECT_MS) {
      systemFault = true;
      isEnabled = false;
      stopPulses();
      Serial.print("!! STALL DETECTED: no encoder movement for ");
      Serial.print(nowMs - lastMotionMs);
      Serial.println(" ms !!");
    }
  }
}

bool isAlarmActive() {
  int state = digitalRead(ALARM_PIN);
  if (ALARM_ACTIVE_LOW) return (state == LOW);
  return (state == HIGH);
}

bool isLowerLimitActive() {
  int state = digitalRead(LOWER_LIMIT_PIN);
  if (LIMIT_ACTIVE_LOW) return (state == LOW);
  return (state == HIGH);
}

bool isUpperLimitActive() {
  int state = digitalRead(UPPER_LIMIT_PIN);
  if (LIMIT_ACTIVE_LOW) return (state == LOW);
  return (state == HIGH);
}

bool isDirectionTowardLower(bool dirCmd) {
  // With STEP_DIR_SWAP=true, DIR=HIGH means toward lower; otherwise DIR=LOW means toward lower.
  return (dirCmd == STEP_DIR_SWAP);
}

bool isDirectionBlockedByLimit(bool dirCmd) {
  bool towardLower = isDirectionTowardLower(dirCmd);
  if (towardLower && isLowerLimitActive()) return true;
  if (!towardLower && isUpperLimitActive()) return true;
  return false;
}

void updateIndexPulse() {
  if (!ENC_HAS_Z) {
    return;
  }

  static bool lastZ = false;
  bool zNow = (digitalRead(encZ) == HIGH);
  if (zNow && !lastZ) {
    indexPulseSeen = true;
    indexPulseCount++;
  }
  lastZ = zNow;
}

void stopPulses() {
  digitalWrite(STEP_PIN, LOW);
  stepPinHigh = false;
  output = 0;
}

void applySoftLimits() {
  if (target < softLimitMinTicks()) target = softLimitMinTicks();
  if (target > softLimitMaxTicks()) target = softLimitMaxTicks();
}

void readEncoderA() {
  bool aState = (digitalRead(encA) == HIGH);
  bool bState = (digitalRead(encB) == HIGH);
  bool forward = (aState == bState);
  if (ENC_DIR_SWAP) forward = !forward;
  if (forward) encoderCount++;
  else encoderCount--;
}

