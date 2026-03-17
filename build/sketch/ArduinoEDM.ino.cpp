#include <Arduino.h>
#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
#include "7semi_HX711.h"

// --- USER CONFIGURATION ---
const bool STEP_DIR_SWAP = true;
const bool ENC_DIR_SWAP = false;
const bool ALARM_ACTIVE_LOW = true;
const bool LIMIT_ACTIVE_LOW = true;

// --- Hardware Pins (UNO R4 Minima/WiFi) ---
const int STEP_PIN = 5;
const int DIR_PIN = 6;
const int ALARM_PIN = 7;
const int LOWER_LIMIT_PIN = 8;  // Optional: for additional safety limit switch input
const int UPPER_LIMIT_PIN = 9;  // Optional: for additional safety limit switch input

// Scale connection per your recommended pinout.
const int encA = 2;  // Scale A -> D2 (interrupt)
const int encB = 3;  // Scale B -> D3 (interrupt)
const int encZ = 4;  // Scale Z -> D4 (index, optional)

// --- Mechanical Specs ---
float ticksPerMm = 53.0;  // Runtime calibration value (ticks/mm)
const float STEPS_PER_MM = 400.0;  // 2000 ppr / 5 mm pitch = 400 steps/mm
const float SOFT_LIMIT_MIN_MM = 0.0;
const float SOFT_LIMIT_MAX_MM = 255.0;

// --- Pulse and Motion Limits ---
const unsigned int STEP_PULSE_US = 4;
const double MAX_STEP_RATE = 50000.0;   // steps/sec (increased 10x for recalibrated encoder)
const double MIN_STEP_RATE = 20.0;    // low crawl speed for precise final settle
const double DEFAULT_MOVE_STEP_RATE = 20000.0;  // default cruise speed when m[mm] is used without speed
const double HOME_STEP_RATE = 18000.0;  // dedicated homing speed (steps/sec) (increased 10x)
const long POSITION_DEADBAND_TICKS = 1;  // 1 encoder tick stop window for high precision
const long SPEED_RAMP_TICKS = 800;  // decelerate over final travel to reduce overshoot in speed mode

// --- Fault/Stall Checks ---
const unsigned long STALL_DETECT_MS = 1800;  // no-encoder-motion window before fault
const unsigned long STALL_ARM_DELAY_MS = 1200;  // grace time after a move command before stall checks arm
const unsigned long HOME_TIMEOUT_MS = 45000;
const float HOME_BACKOFF_MM = 1.0;  // back off switch after homing so normal moves are unblocked
const float JOG_TEST_MM = 0.50;  // per-command jog distance for safe testing
const unsigned long JOG_TIMEOUT_MS = 3000;

// --- EDM Gap Simulation (HX711 + load cell) ---
const int HX_DOUT_PIN = 10;
const int HX_SCK_PIN = 11;
float hx711ScaleFactor = 230.0f;  // raw units per gram (same meaning as your working HX711 sketch)
bool edmFeedTowardLower = true;  // true: feed toward lower end, false: feed toward upper end
long gapSparkEnter = 1200;
long gapSparkExit = 900;
long gapShortEnter = 3500;
long gapShortExit = 2500;
long gapTargetHorizonTicks = 2500;
double edmFeedRate = 800.0;   // steps/sec while "gap open"
double edmSparkRate = 120.0;   // steps/sec while in "spark" band
double edmRetractRate = 3000.0;  // steps/sec while "short/contact"
const float LOADCELL_ALPHA = 0.18f;
HX711_7semi scale(HX_DOUT_PIN, HX_SCK_PIN);

// --- Motion Variables ---
double output = 0, target = 0;

volatile long encoderCount = 0;
volatile bool indexPulseSeen = false;
volatile unsigned long indexPulseCount = 0;

bool isEnabled = false;
bool systemFault = false;
bool isHomed = false;
double commandSpeedLimit = 0.0;  // 0 = no limit; >0 = max steps/sec for current move
long lastMoveStartTicks = 0;
bool hasMoveForCalibration = false;

unsigned long lastMotionMs = 0;
unsigned long motionCommandStartedMs = 0;
long lastEncoderForStall = 0;

bool stepPinHigh = false;
unsigned long pulseStartedUs = 0;
unsigned long lastStepUs = 0;

enum GapState {
  GAP_OPEN = 0,
  GAP_SPARK = 1,
  GAP_SHORT = 2
};

bool edmSimEnabled = false;
bool edmLoadCellReady = false;
long loadCellTare = 0;
long loadCellRaw = 0;
float loadCellFiltered = 0.0f;
long loadCellDeltaAbs = 0;
GapState gapState = GAP_OPEN;

bool isLowerLimitActive();
bool isUpperLimitActive();
bool isDirectionTowardLower(bool dirCmd);
bool isDirectionBlockedByLimit(bool dirCmd);
bool readHxRaw(long &rawValue);
void updateLoadCellGapModel();
void applyEdmGapControl();
const char* gapStateName();
void printEdmSettings();

#line 106 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long mmToTicks(float mm);
#line 110 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
float ticksToMm(long ticks);
#line 114 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long softLimitMinTicks();
#line 118 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long softLimitMaxTicks();
#line 122 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void setup();
#line 153 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void loop();
#line 226 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void processSerialCommand();
#line 543 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void runStepGenerator(double requestedRate);
#line 583 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void homeAxisToIndex();
#line 733 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void safeJogTest(float jogMm);
#line 805 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void checkGlobalSafety();
#line 920 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
bool isAlarmActive();
#line 950 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void updateIndexPulse();
#line 960 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void stopPulses();
#line 965 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void applySoftLimits();
#line 970 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void printMenu();
#line 1012 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void readEncoderA();
#line 106 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long mmToTicks(float mm) {
  return (long)(mm * ticksPerMm);
}

float ticksToMm(long ticks) {
  return (float)ticks / ticksPerMm;
}

long softLimitMinTicks() {
  return mmToTicks(SOFT_LIMIT_MIN_MM);
}

long softLimitMaxTicks() {
  return mmToTicks(SOFT_LIMIT_MAX_MM);
}

void setup() {
  Serial.begin(115200);

  pinMode(STEP_PIN, OUTPUT);
  pinMode(DIR_PIN, OUTPUT);
  pinMode(ALARM_PIN, INPUT_PULLUP);
  pinMode(LOWER_LIMIT_PIN, INPUT_PULLUP);
  pinMode(UPPER_LIMIT_PIN, INPUT_PULLUP);
  pinMode(HX_DOUT_PIN, INPUT);
  pinMode(HX_SCK_PIN, OUTPUT);
  digitalWrite(HX_SCK_PIN, LOW);

  pinMode(encA, INPUT_PULLUP);
  pinMode(encB, INPUT_PULLUP);
  pinMode(encZ, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(encA), readEncoderA, RISING);

  scale.begin();
  scale.setGain(GAIN_128);
  scale.setTimeout(1000);
  scale.setScale(hx711ScaleFactor);

  digitalWrite(STEP_PIN, LOW);
  digitalWrite(DIR_PIN, LOW);

  lastMotionMs = millis();

  Serial.println("\n--- STEP/DIR SERVO READY ---");
  printMenu();
}

void loop() {
  if (Serial.available() > 0) {
    processSerialCommand();
  }

  updateIndexPulse();
  checkGlobalSafety();

  if (edmSimEnabled) {
    updateLoadCellGapModel();
  }

  if (systemFault || !isEnabled) {
    stopPulses();
  } else {
    if (edmSimEnabled) {
      applyEdmGapControl();
    }
    applySoftLimits();
    long posErr = (long)target - encoderCount;
    double targetRate = (commandSpeedLimit > 0.0) ? commandSpeedLimit : DEFAULT_MOVE_STEP_RATE;
    long absErr = labs(posErr);
    double desiredRate = targetRate;
    if (absErr < SPEED_RAMP_TICKS) {
      desiredRate = ((double)absErr / (double)SPEED_RAMP_TICKS) * targetRate;
      if (desiredRate < MIN_STEP_RATE) desiredRate = MIN_STEP_RATE;
    }
    output = (posErr >= 0) ? desiredRate : -desiredRate;

    runStepGenerator(output);
  }

  static unsigned long lastPrint = 0;
  static unsigned long lastIndexPulseCount = 0;
  if (millis() - lastPrint > 500) {
    bool zPinHigh = (digitalRead(encZ) == HIGH);
    unsigned long pulseCountSnapshot = indexPulseCount;
    bool newIndexEdge = (pulseCountSnapshot != lastIndexPulseCount);

    Serial.print("Pos: ");
    Serial.print(ticksToMm(encoderCount), 3);
    Serial.print("mm | Target: ");
    Serial.print(ticksToMm((long)target), 3);
    Serial.print("mm | Cmd: ");
    Serial.print(output, 0);
    Serial.print(" st/s");
    Serial.print(" | Zpin: ");
    Serial.print(zPinHigh ? "HIGH" : "LOW");
    Serial.print(" | Zedge: ");
    Serial.print(newIndexEdge ? "HIT" : "-");
    Serial.print(" | Zcount: ");
    Serial.print(pulseCountSnapshot);
    Serial.print(" | LIM L:");
    Serial.print(isLowerLimitActive() ? "ON" : "off");
    Serial.print(" U:");
    Serial.print(isUpperLimitActive() ? "ON" : "off");
    Serial.print(" | Scale:");
    Serial.print(ticksPerMm, 3);
    Serial.print(" t/mm");
    if (edmSimEnabled) {
      Serial.print(" | GAP:");
      Serial.print(gapStateName());
      Serial.print(" | LC|");
      Serial.print(loadCellDeltaAbs);
    }
    if (systemFault) Serial.print(" | !! FAULT (send 'r') !!");
    else if (!isEnabled) Serial.print(" | [LOCKED]");
    Serial.println();
    lastIndexPulseCount = pulseCountSnapshot;
    lastPrint = millis();
  }
}

void processSerialCommand() {
  char cmd = Serial.read();

  if (systemFault && cmd != 'r') {
    Serial.println("!! Command ignored: system fault active. Send 'r' to reset. !!");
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
      indexPulseSeen = false;
      indexPulseCount = 0;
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
      }
      Serial.print(">> EDM gap simulation ");
      Serial.println(edmSimEnabled ? "ENABLED" : "DISABLED");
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
        Serial.println("!! p command requires 4 positive integers: p[sparkEnter,sparkExit,shortEnter,shortExit] !!");
        break;
      }
      if (!(sx < se && se < he && hx < he)) {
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
        Serial.println("!! q command requires horizon steps in range [100..20000]: q[steps] !!");
        break;
      }
      gapTargetHorizonTicks = steps;
      Serial.print(">> Gap horizon set: ");
      Serial.print(gapTargetHorizonTicks);
      Serial.println(" ticks");
      break;
    }
    case 'x':
      printEdmSettings();
      break;
    case 't': {
      scale.tare();
      long rawNow;
      if (!readHxRaw(rawNow)) rawNow = 0;
      loadCellTare = rawNow;
      loadCellRaw = rawNow;
      loadCellFiltered = (float)rawNow;
      loadCellDeltaAbs = 0;
      edmLoadCellReady = true;
      gapState = GAP_OPEN;
      Serial.print(">> Load cell tare set: ");
      Serial.println(loadCellTare);
      break;
    }
    case 'm':
    case 'M': {
      if (!isHomed) {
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
        Serial.println("!! Calibration rejected: run m/j/k move first, then send c[actual_mm] !!");
        break;
      }
      if (actualMm <= 0.0f) {
        Serial.println("!! Calibration rejected: actual distance must be > 0 mm !!");
        break;
      }

      long measuredTicks = labs(encoderCount - lastMoveStartTicks);
      if (measuredTicks < 10) {
        Serial.println("!! Calibration rejected: move farther before calibrating !!");
        break;
      }

      float newTicksPerMm = (float)measuredTicks / actualMm;
      if (newTicksPerMm < 10.0f || newTicksPerMm > 2000.0f) {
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
      if (!readHxRaw(rawNow)) {
        Serial.println("!! HX711 not ready (DOUT high). !!");
        break;
      }
      loadCellRaw = rawNow;
      long deltaNow = rawNow - loadCellTare;
      Serial.print(">> HX711 sample (centi-g): ");
      Serial.print(loadCellRaw);
      Serial.print(" | tare: ");
      Serial.print(loadCellTare);
      Serial.print(" | abs delta: ");
      Serial.println(labs(deltaNow));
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

        long rawNow;
        if (readHxRaw(rawNow)) {
          loadCellRaw = rawNow;
          long deltaNow = rawNow - loadCellTare;
          if (millis() - lastPrintMs >= 100) {
            Serial.print("HX cg:");
            Serial.print(loadCellRaw);
            Serial.print(" tare:");
            Serial.print(loadCellTare);
            Serial.print(" abs:");
            Serial.println(labs(deltaNow));
            lastPrintMs = millis();
          }
        }
      }
      Serial.println(">> HX711 stream done.");
      break;
    }
    case 'j':
      safeJogTest(JOG_TEST_MM);
      break;
    case 'k':
      safeJogTest(-JOG_TEST_MM);
      break;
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
      break;
  }

  while (Serial.available() > 0) {
    Serial.read();
  }
}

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

void homeAxisToIndex() {
  Serial.println(">> HOMING to LOWER end-stop...");
  isEnabled = false;
  stopPulses();
  indexPulseSeen = false;

  // Direction conventions here use the same 'dirUp' sense as isDirectionBlockedByLimit().
  bool dirTowardLower = STEP_DIR_SWAP;
  bool dirAwayFromLower = !dirTowardLower;

  unsigned long fastGapUs = (unsigned long)(1000000.0 / HOME_STEP_RATE);
  unsigned long slowGapUs = (unsigned long)(1000000.0 / (HOME_STEP_RATE * 0.35));

  // Stage 1: seek lower end-stop at fast speed.
  digitalWrite(DIR_PIN, dirTowardLower ? HIGH : LOW);
  unsigned long startMs = millis();
  unsigned long lastHomeStepUs = micros();
  while (!systemFault && !isLowerLimitActive() && (millis() - startMs < HOME_TIMEOUT_MS)) {
    if (Serial.available() > 0 && Serial.read() == 's') {
      stopPulses();
      Serial.println(">> Homing aborted.");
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

  // Stage 2: back off until the switch releases.
  digitalWrite(DIR_PIN, dirAwayFromLower ? HIGH : LOW);
  startMs = millis();
  lastHomeStepUs = micros();
  while (!systemFault && isLowerLimitActive() && (millis() - startMs < (HOME_TIMEOUT_MS / 3))) {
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

  // Stage 3: slow approach for repeatable home edge.
  digitalWrite(DIR_PIN, dirTowardLower ? HIGH : LOW);
  startMs = millis();
  lastHomeStepUs = micros();
  while (!systemFault && !isLowerLimitActive() && (millis() - startMs < (HOME_TIMEOUT_MS / 2))) {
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

  // Stage 4: back off a fixed distance so the lower switch is released after homing.
  long backoffSteps = (long)(HOME_BACKOFF_MM * STEPS_PER_MM);
  if (backoffSteps < 1) backoffSteps = 1;
  digitalWrite(DIR_PIN, dirAwayFromLower ? HIGH : LOW);
  unsigned long backoffGapUs = (unsigned long)(1000000.0 / HOME_STEP_RATE);
  unsigned long lastBackoffStepUs = micros();
  long stepped = 0;
  startMs = millis();
  while (!systemFault && (stepped < backoffSteps) && (millis() - startMs < (HOME_TIMEOUT_MS / 4))) {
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

bool readHxRaw(long &rawValue) {
  float weightG = scale.getWeight();
  if (isnan(weightG) || isinf(weightG)) {
    return false;
  }
  rawValue = (long)(weightG * 100.0f);  // centi-grams for integer hysteresis logic
  return true;
}

void updateLoadCellGapModel() {
  long raw;
  if (!readHxRaw(raw)) {
    return;
  }
  loadCellRaw = raw;

  if (!edmLoadCellReady) {
    loadCellTare = raw;
    loadCellFiltered = (float)raw;
    edmLoadCellReady = true;
  }

  loadCellFiltered = (LOADCELL_ALPHA * (float)raw) + ((1.0f - LOADCELL_ALPHA) * loadCellFiltered);
  long delta = (long)loadCellFiltered - loadCellTare;
  loadCellDeltaAbs = labs(delta);

  switch (gapState) {
    case GAP_OPEN:
      if (loadCellDeltaAbs >= gapShortEnter) gapState = GAP_SHORT;
      else if (loadCellDeltaAbs >= gapSparkEnter) gapState = GAP_SPARK;
      break;
    case GAP_SPARK:
      if (loadCellDeltaAbs >= gapShortEnter) gapState = GAP_SHORT;
      else if (loadCellDeltaAbs <= gapSparkExit) gapState = GAP_OPEN;
      break;
    case GAP_SHORT:
      if (loadCellDeltaAbs <= gapShortExit) {
        if (loadCellDeltaAbs >= gapSparkEnter) gapState = GAP_SPARK;
        else gapState = GAP_OPEN;
      }
      break;
  }
}

void applyEdmGapControl() {
  long deltaTicks = edmFeedTowardLower ? -gapTargetHorizonTicks : gapTargetHorizonTicks;
  double stateRate = edmFeedRate;

  if (gapState == GAP_SPARK) {
    stateRate = edmSparkRate;
  } else if (gapState == GAP_SHORT) {
    deltaTicks = -deltaTicks;
    stateRate = edmRetractRate;
  }

  target = encoderCount + deltaTicks;
  commandSpeedLimit = stateRate;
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
}

void applySoftLimits() {
  if (target < softLimitMinTicks()) target = softLimitMinTicks();
  if (target > softLimitMaxTicks()) target = softLimitMaxTicks();
}

void printMenu() {
  Serial.println("Commands: 'h' Home | 'm[mm]' Move to mm | 'm[mm],[mm/s]' Move at speed | 'c[actual_mm]' Calibrate scale by travel | 'C[t/mm]' Set axis scale directly | 'f[val]' Set HX711 factor | 'j' Jog +0.50mm | 'k' Jog -0.50mm | 'g' EDM sim on/off | 'd[0|1]' Feed dir (0=UPPER,1=LOWER,toggle if blank) | 'p[se,sx,he,hx]' Thresholds | 'v[f,s,r]' Rates | 'q[steps]' Horizon | 't' Tare | 'u' HX711 sample | 'U' HX711 stream 5s | 'x' EDM status | 's' Stop | 'z' Zero | 'r' Reset");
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
  Serial.print("   load-cell abs delta: ");
  Serial.println(loadCellDeltaAbs);
  Serial.print("   load-cell sample (centi-g): ");
  Serial.println(loadCellRaw);
  Serial.print("   HX711 factor (units/g): ");
  Serial.println(hx711ScaleFactor, 3);
}

void readEncoderA() {
  bool aState = (digitalRead(encA) == HIGH);
  bool bState = (digitalRead(encB) == HIGH);
  bool forward = (aState == bState);
  if (ENC_DIR_SWAP) forward = !forward;
  if (forward) encoderCount++;
  else encoderCount--;
}

