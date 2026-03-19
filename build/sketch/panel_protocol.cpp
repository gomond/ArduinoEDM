#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\panel_protocol.cpp"
#include "edm_shared.h"

bool tryHandleStructuredPanelCommand(char firstChar) {
  if (firstChar != 'C') return false;
  if (Serial.available() < 3) return false;
  if (Serial.peek() != 'M') return false;

  // Consume "MD," after the already-consumed leading 'C'.
  Serial.read();  // M
  if (Serial.peek() != 'D') {
    sendPanelErrCmd("0", "?", "BAD_FORMAT", "expected CMD prefix");
    return true;
  }
  Serial.read();  // D
  if (Serial.peek() != ',') {
    sendPanelErrCmd("0", "?", "BAD_FORMAT", "expected comma after CMD");
    return true;
  }
  Serial.read();  // ,

  String payload = Serial.readStringUntil('\n');
  payload.trim();
  if (payload.length() == 0) {
    sendPanelErrCmd("0", "?", "BAD_FORMAT", "empty CMD payload");
    return true;
  }

  const uint8_t MAX_FIELDS = 8;
  String fields[MAX_FIELDS];
  uint8_t fieldCount = 0;
  int start = 0;
  while (start <= payload.length() && fieldCount < MAX_FIELDS) {
    int comma = payload.indexOf(',', start);
    if (comma < 0) {
      fields[fieldCount++] = payload.substring(start);
      break;
    }
    fields[fieldCount++] = payload.substring(start, comma);
    start = comma + 1;
  }

  if (fieldCount < 2) {
    sendPanelErrCmd("0", "?", "BAD_FORMAT", "need cmd_id and op");
    return true;
  }

  String cmdId = fields[0];
  cmdId.trim();
  if (cmdId.length() == 0) cmdId = "0";

  String op = fields[1];
  op.trim();
  op.toUpperCase();

  if (systemFault && op != "RESET") {
    sendPanelErrCmd(cmdId.c_str(), op.c_str(), "SAFETY_LOCKED", "system fault active");
    return true;
  }

  if (op == "STOP") {
    isEnabled = false;
    stopPulses();
    Serial.println("STOP");
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "HOME") {
    homeAxisToIndex();
    if (systemFault) sendPanelErrCmd(cmdId.c_str(), op.c_str(), "SAFETY_LOCKED", "home failed or faulted");
    else sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "RESET") {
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
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "SIM") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need SIM arg 0 or 1");
      return true;
    }

    int mode = fields[2].toInt();
    if (!(mode == 0 || mode == 1)) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "SIM arg must be 0 or 1");
      return true;
    }

    bool enableSim = (mode == 1);
    if (enableSim != edmSimEnabled) {
      edmSimEnabled = enableSim;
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
      }
    }

    Serial.print(">> EDM gap simulation ");
    Serial.println(edmSimEnabled ? "ENABLED (armed)" : "DISABLED");
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "MOVE") {
    if (fieldCount < 3 || fields[2].length() == 0) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need MOVE pos_mm");
      return true;
    }
    if (!isHomed) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "NOT_HOMED", "home first");
      return true;
    }

    float mm = fields[2].toFloat();
    float speedMmPerSec = 0.0f;
    if (fieldCount >= 4 && fields[3].length() > 0) {
      speedMmPerSec = fields[3].toFloat();
    }

    commandSpeedLimit = 0.0;
    if (speedMmPerSec > 0.0f) {
      commandSpeedLimit = (double)speedMmPerSec * STEPS_PER_MM;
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
    Serial.println(" mm");
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "JOG") {
    if (fieldCount < 3 || fields[2].length() == 0) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need JOG delta_mm");
      return true;
    }

    float jogMm = fields[2].toFloat();
    if (jogMm == 0.0f) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "JOG delta must be non-zero");
      return true;
    }

    long requestedTarget = encoderCount + mmToTicks(jogMm);
    if (requestedTarget < softLimitMinTicks() || requestedTarget > softLimitMaxTicks()) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "OUT_OF_RANGE", "jog blocked by soft limits");
      return true;
    }

    commandSpeedLimit = 0.0;
    if (fieldCount >= 4 && fields[3].length() > 0) {
      float speedMmPerSec = fields[3].toFloat();
      if (speedMmPerSec <= 0.0f) {
        sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "JOG speed must be > 0");
        return true;
      }
      commandSpeedLimit = (double)speedMmPerSec * STEPS_PER_MM;
      if (commandSpeedLimit > MAX_STEP_RATE) commandSpeedLimit = MAX_STEP_RATE;
    }

    target = requestedTarget;
    lastMoveStartTicks = encoderCount;
    hasMoveForCalibration = true;
    lastEncoderForStall = encoderCount;
    lastMotionMs = millis();
    motionCommandStartedMs = lastMotionMs;
    isEnabled = true;

    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "CYCLE_DONE") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need CYCLE_DONE arg 0 or 1");
      return true;
    }
    int mode = fields[2].toInt();
    if (!(mode == 0 || mode == 1)) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "CYCLE_DONE arg must be 0 or 1");
      return true;
    }
    edmCycleComplete = (mode == 1);
    edmShortRetractActive = false;
    edmShortPauseActive = false;
    edmShortPauseUntilMs = 0;
    if (edmCycleComplete) {
      target = encoderCount;
      commandSpeedLimit = 0.0;
      stopPulses();
    }
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "FEED_DIR") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need FEED_DIR arg 0 or 1");
      return true;
    }
    int mode = fields[2].toInt();
    if (!(mode == 0 || mode == 1)) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "FEED_DIR arg must be 0 or 1");
      return true;
    }
    edmFeedTowardLower = (mode == 1);
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "THRESH") {
    if (fieldCount < 6) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need THRESH se,sx,he,hx");
      return true;
    }
    long se = fields[2].toInt();
    long sx = fields[3].toInt();
    long he = fields[4].toInt();
    long hx = fields[5].toInt();
    if (se <= 0 || sx <= 0 || he <= 0 || hx <= 0) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "thresholds must be positive");
      return true;
    }
    if (!(sx < se && se < he && hx < he)) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "threshold ordering invalid");
      return true;
    }
    gapSparkEnter = se;
    gapSparkExit = sx;
    gapShortEnter = he;
    gapShortExit = hx;
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "RATES") {
    if (fieldCount < 5) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need RATES feed,spark,retract");
      return true;
    }
    float f = fields[2].toFloat();
    float s = fields[3].toFloat();
    float r = fields[4].toFloat();
    if (f <= 0.0f || s <= 0.0f || r <= 0.0f) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "rates must be positive");
      return true;
    }
    edmFeedRate = (double)f;
    edmSparkRate = (double)s;
    edmRetractRate = (double)r;
    if (edmFeedRate > MAX_STEP_RATE) edmFeedRate = MAX_STEP_RATE;
    if (edmSparkRate > MAX_STEP_RATE) edmSparkRate = MAX_STEP_RATE;
    if (edmRetractRate > MAX_STEP_RATE) edmRetractRate = MAX_STEP_RATE;
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "HORIZON") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need HORIZON ticks");
      return true;
    }
    long steps = fields[2].toInt();
    if (steps < 100 || steps > 20000) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "OUT_OF_RANGE", "horizon out of range");
      return true;
    }
    gapTargetHorizonTicks = steps;
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "RETRACT_PULSE") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need RETRACT_PULSE ticks");
      return true;
    }
    long ticks = fields[2].toInt();
    if (ticks < 1 || ticks > 5000) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "OUT_OF_RANGE", "retract pulse out of range");
      return true;
    }
    edmRetractPulseTicks = ticks;
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "RETRACT_PULSE_MM") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need RETRACT_PULSE_MM mm");
      return true;
    }

    float retractMm = fields[2].toFloat();
    long ticks = labs(mmToTicks(retractMm));
    if (ticks < 1 || ticks > 5000) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "OUT_OF_RANGE", "retract pulse mm out of range");
      return true;
    }

    edmRetractPulseTicks = ticks;
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "SHORT_PAUSE_MS") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need SHORT_PAUSE_MS ms");
      return true;
    }

    long pauseMs = fields[2].toInt();
    if (pauseMs < 0 || pauseMs > 2000) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "OUT_OF_RANGE", "short pause out of range");
      return true;
    }

    edmShortPauseMs = (unsigned long)pauseMs;
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "INVERT_HX") {
    if (fieldCount < 3) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "need INVERT_HX arg 0 or 1");
      return true;
    }
    int mode = fields[2].toInt();
    if (!(mode == 0 || mode == 1)) {
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "BAD_ARG", "INVERT_HX arg must be 0 or 1");
      return true;
    }
    edmInvertHxSignal = (mode == 1);
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "TARE") {
    scale.tare();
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
      loadCellTare = 0;
      loadCellInstantRaw = 0;
      loadCellInstantDeltaAbs = 0;
      loadCellRaw = 0;
      loadCellFiltered = 0.0f;
      loadCellRawDeltaAbs = 0;
      loadCellDeltaAbs = 0;
      edmLoadCellReady = false;
      sendPanelErrCmd(cmdId.c_str(), op.c_str(), "INVALID_STATE", "hx sample unavailable");
      return true;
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
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "GET_STATUS") {
    emitPanelStat();
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  if (op == "GET_CFG") {
    String payload;
    payload.reserve(256);
    payload += "ticksPerMm=";
    payload += String(ticksPerMm, 3);
    payload += ";stepPerMm=";
    payload += String(STEPS_PER_MM, 1);
    payload += ";feedDir=";
    payload += String(edmFeedTowardLower ? 1 : 0);
    payload += ";sparkEnter=";
    payload += String(gapSparkEnter);
    payload += ";sparkExit=";
    payload += String(gapSparkExit);
    payload += ";shortEnter=";
    payload += String(gapShortEnter);
    payload += ";shortExit=";
    payload += String(gapShortExit);
    payload += ";feedRate=";
    payload += String(edmFeedRate, 0);
    payload += ";sparkRate=";
    payload += String(edmSparkRate, 0);
    payload += ";retractRate=";
    payload += String(edmRetractRate, 0);
    payload += ";horizon=";
    payload += String(gapTargetHorizonTicks);
    payload += ";retractPulse=";
    payload += String(edmRetractPulseTicks);
    payload += ";retractPulseMm=";
    payload += String(ticksToMm(edmRetractPulseTicks), 4);
    payload += ";shortPauseMs=";
    payload += String(edmShortPauseMs);
    payload += ";invertHx=";
    payload += String(edmInvertHxSignal ? 1 : 0);
    payload += ";sim=";
    payload += String(edmSimEnabled ? 1 : 0);
    payload += ";cycleDone=";
    payload += String(edmCycleComplete ? 1 : 0);
    payload += ";hxFactor=";
    payload += String(hx711ScaleFactor, 3);
    payload += ";jamThresh=";
    payload += String(homeJamThresholdAbs);

    sendPanelRspCmd(cmdId.c_str(), op.c_str(), payload.c_str());
    sendPanelAckCmd(cmdId.c_str(), op.c_str());
    return true;
  }

  sendPanelErrCmd(cmdId.c_str(), op.c_str(), "UNKNOWN_OP", "unsupported op");
  return true;
}

bool tryHandlePanelHeartbeat(char firstChar) {
  if (firstChar != 'H') return false;
  if (Serial.available() < 2) return false;
  if (Serial.peek() != 'B') return false;

  Serial.read();  // B
  if (Serial.peek() != ',') {
    sendPanelErrCmd("0", "HB", "BAD_FORMAT", "expected comma after HB");
    return true;
  }
  Serial.read();  // ,

  String payload = Serial.readStringUntil('\n');
  payload.trim();
  (void)payload;  // panel timestamp currently optional/unused in firmware

  panelState.lastHeartbeatMs = millis();
  panelState.heartbeatSeen = true;
  if (panelState.heartbeatTimedOut) {
    panelState.heartbeatTimedOut = false;
    Serial.println("EVT,0,LINK_RECOVERED,INFO,panel heartbeat recovered");
  }

  sendPanelAckCmd("0", "HB");
  return true;
}

void emitPanelStat() {
  Serial.print("STAT,");
  Serial.print(millis());
  Serial.print(",");
  Serial.print(ticksToMm(encoderCount), 3);
  Serial.print(",");
  Serial.print(ticksToMm((long)target), 3);
  Serial.print(",");
  Serial.print(output, 0);
  Serial.print(",");
  Serial.print(gapStateName());
  Serial.print(",");
  Serial.print(gapSignal);
  Serial.print(",");
  Serial.print(loadCellDeltaAbs);
  Serial.print(",");
  Serial.print(isLowerLimitActive() ? 1 : 0);
  Serial.print(",");
  Serial.print(isUpperLimitActive() ? 1 : 0);
  Serial.print(",");
  Serial.print(isAlarmActive() ? 1 : 0);
  Serial.print(",");
  Serial.print((!isEnabled || systemFault) ? 1 : 0);
  Serial.print(",");
  Serial.print(systemFault ? 1 : 0);
  Serial.print(",");
  Serial.print(edmSimEnabled ? 1 : 0);
  Serial.print(",");
  Serial.println(edmCycleComplete ? 1 : 0);
}

void sendPanelAck(char cmd) {
  Serial.print("ACK,");
  Serial.print(cmd);
  Serial.println(",OK");
}

void sendPanelErr(char cmd, const char *code, const char *reason) {
  Serial.print("ERR,");
  Serial.print(cmd);
  Serial.print(",");
  Serial.print(code);
  Serial.print(",");
  Serial.println(reason);
}

void sendPanelAckCmd(const char *cmdId, const char *op) {
  Serial.print("ACK,");
  Serial.print(cmdId);
  Serial.print(",");
  Serial.print(op);
  Serial.println(",OK");
}

void sendPanelErrCmd(const char *cmdId, const char *op, const char *code, const char *reason) {
  Serial.print("ERR,");
  Serial.print(cmdId);
  Serial.print(",");
  Serial.print(op);
  Serial.print(",");
  Serial.print(code);
  Serial.print(",");
  Serial.println(reason);
}

void sendPanelRspCmd(const char *cmdId, const char *op, const char *payload) {
  Serial.print("RSP,");
  Serial.print(cmdId);
  Serial.print(",");
  Serial.print(op);
  Serial.print(",");
  Serial.println(payload);
}


