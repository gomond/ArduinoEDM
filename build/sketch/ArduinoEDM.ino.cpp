#include <Arduino.h>
#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
#include <EEPROM.h>
#include "7semi_HX711.h"

// --- USER CONFIGURATION ---
const bool STEP_DIR_SWAP = true;
const bool ENC_DIR_SWAP = false;
const bool ENC_HAS_Z = false;  // set true only if encoder index (Z) is physically wired
const bool ALARM_ACTIVE_LOW = true;
const bool LIMIT_ACTIVE_LOW = true;

// --- EEPROM Persistence (survives reboots/reflash) ---
const uint16_t EEPROM_MAGIC = 0xABCD;
const uint16_t EEPROM_MAGIC_ADDR = 0;
const uint16_t EEPROM_JAM_THRESH_ADDR = 2;          // int16_t
const uint16_t EEPROM_SPARK_ENTER_ADDR = 4;        // int16_t
const uint16_t EEPROM_SHORT_ENTER_ADDR = 6;        // int16_t
const uint16_t EEPROM_USED = 8;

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
const unsigned long HOME_STALL_DETECT_MS = 350;  // homing-specific encoder stall window
const unsigned long HOME_STALL_ARM_DELAY_MS = 120;  // grace time before homing stall checks arm
const unsigned long HOME_TIMEOUT_MS = 45000;
const float HOME_BACKOFF_MM = 1.0;  // back off switch after homing so normal moves are unblocked
const unsigned long HOME_JAM_SAMPLE_MS = 15;  // HX711 sample cadence during homing jam checks (80 SPS hardware)
const unsigned long HOME_JAM_ARM_DELAY_MS = 350;  // wait after homing starts before checking jam threshold
const uint8_t HOME_JAM_TRIP_SAMPLES = 3;  // require consecutive over-threshold samples to fault
const float JOG_TEST_MM = 0.50;  // per-command jog distance for safe testing
const unsigned long JOG_TIMEOUT_MS = 3000;

// --- HX711 Sampling Stability ---
const unsigned long HX_READ_INTERVAL_MS = 12;  // min interval between HX reads; tuned for 80 SPS HX711 (~12.5 ms/sample)
const long HX_OUTLIER_ABS_CG = 12000;  // reject single-sample jumps larger than this (centi-g)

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
long loadCellInstantRaw = 0;
long loadCellInstantDeltaAbs = 0;
long loadCellRaw = 0;
float loadCellFiltered = 0.0f;
long loadCellRawDeltaAbs = 0;
long loadCellDeltaAbs = 0;
long loadCellSignedDelta = 0;
long gapSignal = 0;
bool edmInvertHxSignal = true;
bool edmCycleComplete = false;
long edmRetractPulseTicks = 40;
bool edmShortRetractActive = false;
long edmShortRetractTarget = 0;
unsigned long lastHxReadMs = 0;
bool hxHasLastAcceptedRaw = false;
long hxLastAcceptedRaw = 0;
long hxMedianWindow[5] = {0, 0, 0, 0, 0};
uint8_t hxMedianCount = 0;
uint8_t hxMedianIndex = 0;
bool homeJamCheckEnabled = true;
long homeJamThresholdAbs = 6000;  // centi-g abs delta from tare during homing
unsigned long homeJamStartMs = 0;
unsigned long homeJamLastSampleMs = 0;
uint8_t homeJamOverThresholdCount = 0;
long homeJamPeakDeltaAbs = 0;
bool ansiDashboardEnabled = false;
bool ansiDashboardNeedsClear = false;
GapState gapState = GAP_OPEN;

bool isLowerLimitActive();
bool isUpperLimitActive();
bool isDirectionTowardLower(bool dirCmd);
bool isDirectionBlockedByLimit(bool dirCmd);
bool readHxRaw(long &rawValue);
long medianOf5(long *values, uint8_t count);
bool refreshHxSample(bool forceRead);
bool checkHomeJamFault();
bool checkHomeEncoderStall(unsigned long stageStartMs, long &lastEncoder, unsigned long &lastEncoderMotionMs);
bool handleHomingSerialAbort();
void updateLoadCellGapModel();
void applyEdmGapControl();
const char* gapStateName();
void printEdmSettings();
void renderAnsiDashboard();
void loadConfigFromEeprom();
void saveJamThresholdToEeprom();
void factoryResetEeprom();

#line 158 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long mmToTicks(float mm);
#line 162 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
float ticksToMm(long ticks);
#line 166 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long softLimitMinTicks();
#line 170 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
long softLimitMaxTicks();
#line 174 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void setup();
#line 209 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void loop();
#line 290 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void processSerialCommand();
#line 862 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void runStepGenerator(double requestedRate);
#line 902 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void homeAxisToIndex();
#line 1138 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void safeJogTest(float jogMm);
#line 1210 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void checkGlobalSafety();
#line 1522 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
bool isAlarmActive();
#line 1552 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void updateIndexPulse();
#line 1566 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void stopPulses();
#line 1572 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void applySoftLimits();
#line 1577 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void printMenu();
#line 1690 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
void readEncoderA();
#line 158 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\ArduinoEDM.ino"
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
  if (ENC_HAS_Z) {
    pinMode(encZ, INPUT_PULLUP);
  }
  attachInterrupt(digitalPinToInterrupt(encA), readEncoderA, RISING);

  scale.begin();
  scale.setGain(GAIN_128);
  scale.setTimeout(20);   // 80 SPS hardware should present data within ~12.5 ms; keep timeout short
  scale.setScale(hx711ScaleFactor);

  digitalWrite(STEP_PIN, LOW);
  digitalWrite(DIR_PIN, LOW);

  lastMotionMs = millis();

  loadConfigFromEeprom();

  Serial.println("\n--- STEP/DIR SERVO READY ---");
  printMenu();
}

void loop() {
  if (Serial.available() > 0) {
    processSerialCommand();
  }

  updateIndexPulse();
  checkGlobalSafety();

  refreshHxSample(false);  // keep HX pipeline warm regardless of EDM sim mode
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
    bool zPinHigh = ENC_HAS_Z ? (digitalRead(encZ) == HIGH) : false;
    unsigned long pulseCountSnapshot = indexPulseCount;
    bool newIndexEdge = (pulseCountSnapshot != lastIndexPulseCount);

    if (ansiDashboardEnabled) {
      renderAnsiDashboard();
    } else {
      Serial.print("Pos: ");
      Serial.print(ticksToMm(encoderCount), 3);
      Serial.print("mm | Target: ");
      Serial.print(ticksToMm((long)target), 3);
      Serial.print("mm | Cmd: ");
      Serial.print(output, 0);
      Serial.print(" st/s");
      Serial.print(" | Zpin: ");
      if (ENC_HAS_Z) Serial.print(zPinHigh ? "HIGH" : "LOW");
      else Serial.print("N/A");
      Serial.print(" | Zedge: ");
      if (ENC_HAS_Z) Serial.print(newIndexEdge ? "HIT" : "-");
      else Serial.print("N/A");
      Serial.print(" | Zcount: ");
      if (ENC_HAS_Z) Serial.print(pulseCountSnapshot);
      else Serial.print("N/A");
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
    }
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
      hxHasLastAcceptedRaw = false;
      hxLastAcceptedRaw = 0;
      hxMedianCount = 0;
      hxMedianIndex = 0;
      lastHxReadMs = 0;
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
        isEnabled = false;
        stopPulses();
      } else {
        edmCycleComplete = false;
        gapState = GAP_OPEN;
        edmShortRetractActive = false;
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
      long ticks = Serial.parseInt();
      if (ticks < 1 || ticks > 5000) {
        Serial.print(">> Short retract pulse: ");
        Serial.print(edmRetractPulseTicks);
        Serial.println(" ticks (use b[1..5000] to change)");
        break;
      }
      edmRetractPulseTicks = ticks;
      Serial.print(">> Short retract pulse set: ");
      Serial.print(edmRetractPulseTicks);
      Serial.println(" ticks");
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
      hxHasLastAcceptedRaw = false;
      hxLastAcceptedRaw = 0;
      hxMedianCount = 0;
      hxMedianIndex = 0;
      lastHxReadMs = 0;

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
      if (!refreshHxSample(true)) {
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
      unsigned long pulseGap = (unsigned long)(1000000.0 / 5000.0);  // 5000 steps/sec = 200 µs per step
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
    // Retry up to 2 times (×20 ms) to bridge the 80 SPS conversion cadence (~12.5 ms/sample).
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
  if (!forceRead && (nowMs - lastHxReadMs < HX_READ_INTERVAL_MS)) {
    return hxHasLastAcceptedRaw;
  }

  long raw;
  if (!readHxRaw(raw)) {
    return false;
  }
  lastHxReadMs = nowMs;

  loadCellInstantRaw = raw;
  loadCellInstantDeltaAbs = edmLoadCellReady ? labs(raw - loadCellTare) : 0;

  if (hxHasLastAcceptedRaw && labs(raw - hxLastAcceptedRaw) > HX_OUTLIER_ABS_CG) {
    // Reject sudden one-shot spikes from the filtered/median path, but keep the
    // instantaneous sample available so homing jam detection can still react.
    return true;
  }

  hxMedianWindow[hxMedianIndex] = raw;
  hxMedianIndex = (hxMedianIndex + 1) % 5;
  if (hxMedianCount < 5) hxMedianCount++;

  long medianRaw = medianOf5(hxMedianWindow, hxMedianCount);
  hxLastAcceptedRaw = medianRaw;
  hxHasLastAcceptedRaw = true;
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

void updateLoadCellGapModel() {
  // refreshHxSample() is called unconditionally in loop(); data is already current.
  if (!edmLoadCellReady) return;

  GapState prevGapState = gapState;
  switch (gapState) {
    case GAP_OPEN:
      if (gapSignal >= gapShortEnter) gapState = GAP_SHORT;
      else if (gapSignal >= gapSparkEnter) gapState = GAP_SPARK;
      break;
    case GAP_SPARK:
      if (gapSignal >= gapShortEnter) gapState = GAP_SHORT;
      else if (gapSignal <= gapSparkExit) gapState = GAP_OPEN;
      break;
    case GAP_SHORT:
      if (gapSignal <= gapShortExit) {
        if (gapSignal >= gapSparkEnter) gapState = GAP_SPARK;
        else gapState = GAP_OPEN;
      }
      break;
  }

  // On each short-entry edge, plan a small single retract pulse to minimize ram deflection.
  if (gapState == GAP_SHORT && prevGapState != GAP_SHORT) {
    long retractTicks = (edmFeedTowardLower ? +edmRetractPulseTicks : -edmRetractPulseTicks);
    edmShortRetractTarget = encoderCount + retractTicks;
    edmShortRetractActive = true;
  }
}

void applyEdmGapControl() {
  if (edmCycleComplete) {
    target = encoderCount;
    commandSpeedLimit = 0.0;
    edmShortRetractActive = false;
    return;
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
      if (labs(target - encoderCount) <= POSITION_DEADBAND_TICKS || gapSignal <= gapShortExit) {
        edmShortRetractActive = false;
      }
      return;
    }

    // Hold after a short retract pulse. The loop then re-approaches and keeps pulsing the surface.
    target = encoderCount;
    commandSpeedLimit = edmSparkRate;
    return;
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

void printMenu() {
  Serial.println("Commands: 'h' Home | 'm[mm]' Move to mm | 'm[mm],[mm/s]' Move at speed | 'c[actual_mm]' Calibrate scale by travel | 'C[t/mm]' Set axis scale directly | 'f[val]' Set HX711 factor | 'j' Jog +0.50mm | 'k' Jog -0.50mm | 'g' EDM sim on/off | 'o' EDM cycle complete toggle | 'b[ticks]' Short retract pulse size | 'F' Toggle invert HX signal | 'd[0|1]' Feed dir (0=UPPER,1=LOWER,toggle if blank) | 'p[se,sx,he,hx]' Thresholds | 'v[f,s,r]' Rates | 'q[steps]' Horizon | 'w[val]' Home jam threshold (w0 disable) | 'a' ANSI dashboard on/off | 't' Tare | 'u' HX711 sample | 'U' HX711 stream 5s | 'y' HX health stats | 'x' EDM status | 'i' Stepper test (50 pulses) | 'l' Limit test (10s) | 's' Stop | 'z' Zero | 'r' Reset");
}

void renderAnsiDashboard() {
  if (ansiDashboardNeedsClear) {
    Serial.print("\x1B[2J");  // clear screen
    ansiDashboardNeedsClear = false;
  }

  // Home cursor and redraw the same fixed dashboard block each refresh.
  Serial.print("\x1B[H");
  Serial.println("=== ArduinoEDM Live Status (ANSI Dashboard) ===");
  Serial.print("State      : ");
  if (systemFault) Serial.println("FAULT (send 'r')");
  else if (!isEnabled) Serial.println("LOCKED");
  else Serial.println("RUNNING");

  Serial.print("Position   : ");
  Serial.print(ticksToMm(encoderCount), 3);
  Serial.println(" mm");
  Serial.print("Target     : ");
  Serial.print(ticksToMm((long)target), 3);
  Serial.println(" mm");
  Serial.print("Command    : ");
  Serial.print(output, 0);
  Serial.println(" st/s");
  Serial.print("Scale      : ");
  Serial.print(ticksPerMm, 3);
  Serial.println(" t/mm");

  Serial.print("Z Pin      : ");
  if (ENC_HAS_Z) Serial.println((digitalRead(encZ) == HIGH) ? "HIGH" : "LOW");
  else Serial.println("N/A");
  Serial.print("Z Count    : ");
  if (ENC_HAS_Z) Serial.println(indexPulseCount);
  else Serial.println("N/A");
  Serial.print("Limit L/U  : ");
  Serial.print(isLowerLimitActive() ? "ON" : "off");
  Serial.print(" / ");
  Serial.println(isUpperLimitActive() ? "ON" : "off");

  Serial.print("EDM Sim    : ");
  Serial.println(edmSimEnabled ? "ON" : "OFF");
  Serial.print("EDM Cycle  : ");
  Serial.println(edmCycleComplete ? "COMPLETE (hold)" : "RUNNING");
  Serial.print("Gap State  : ");
  Serial.println(gapStateName());
  Serial.print("Gap Signal : ");
  Serial.println(gapSignal);
  Serial.print("HX |Delta| : ");
  Serial.println(loadCellDeltaAbs);
  Serial.print("HX Delta   : ");
  Serial.println(loadCellSignedDelta);
  Serial.print("HX Raw     : ");
  Serial.println(loadCellRaw);

  Serial.println("Commands: a=toggle dashboard, s=stop, r=reset, h=home, x=status");
  Serial.println("---------------------------------------------------------------");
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

void readEncoderA() {
  bool aState = (digitalRead(encA) == HIGH);
  bool bState = (digitalRead(encB) == HIGH);
  bool forward = (aState == bState);
  if (ENC_DIR_SWAP) forward = !forward;
  if (forward) encoderCount++;
  else encoderCount--;
}

// --- EEPROM Configuration Persistence ---

void loadConfigFromEeprom() {
  uint16_t magic = 0;
  EEPROM.get(EEPROM_MAGIC_ADDR, magic);
  
  if (magic != EEPROM_MAGIC) {
    // First boot or corrupted EEPROM; use defaults and save them
    Serial.println(">> EEPROM not initialized; using defaults.");
    factoryResetEeprom();
    return;
  }

  int16_t val16;

  // Load jam threshold
  EEPROM.get(EEPROM_JAM_THRESH_ADDR, val16);
  if (val16 > 0) {
    homeJamThresholdAbs = val16;
    Serial.print(">> Loaded jam threshold from EEPROM: ");
    Serial.print(homeJamThresholdAbs);
    Serial.println(" centi-g");
  }

  // Load spark enter threshold
  EEPROM.get(EEPROM_SPARK_ENTER_ADDR, val16);
  if (val16 > 0) {
    gapSparkEnter = val16;
    Serial.print(">> Loaded gap spark enter from EEPROM: ");
    Serial.println(gapSparkEnter);
  }

  // Load short enter threshold
  EEPROM.get(EEPROM_SHORT_ENTER_ADDR, val16);
  if (val16 > 0) {
    gapShortEnter = val16;
    Serial.print(">> Loaded gap short enter from EEPROM: ");
    Serial.println(gapShortEnter);
  }
}

void saveJamThresholdToEeprom() {
  // Save magic + threshold
  EEPROM.put(EEPROM_MAGIC_ADDR, EEPROM_MAGIC);
  EEPROM.put(EEPROM_JAM_THRESH_ADDR, (int16_t)homeJamThresholdAbs);
}

void factoryResetEeprom() {
  // Wipe EEPROM and write defaults
  EEPROM.put(EEPROM_MAGIC_ADDR, EEPROM_MAGIC);
  EEPROM.put(EEPROM_JAM_THRESH_ADDR, (int16_t)6000);
  EEPROM.put(EEPROM_SPARK_ENTER_ADDR, (int16_t)1200);
  EEPROM.put(EEPROM_SHORT_ENTER_ADDR, (int16_t)3500);
}

