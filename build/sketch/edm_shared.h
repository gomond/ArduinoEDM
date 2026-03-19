#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\edm_shared.h"
#ifndef EDM_SHARED_H
#define EDM_SHARED_H

#include <Arduino.h>
#include <EEPROM.h>
#include "7semi_HX711.h"

enum GapState {
  GAP_OPEN = 0,
  GAP_SPARK = 1,
  GAP_SHORT = 2
};

struct PanelProtocolState {
  bool enabled;
  unsigned long statIntervalMs;
  unsigned long lastStatMs;
  unsigned long heartbeatTimeoutMs;
  bool heartbeatDisableSim;
  unsigned long lastHeartbeatMs;
  bool heartbeatSeen;
  bool heartbeatTimedOut;
};

struct HxFilterState {
  unsigned long lastReadMs;
  bool hasLastAcceptedRaw;
  long lastAcceptedRaw;
  long medianWindow[5];
  uint8_t medianCount;
  uint8_t medianIndex;
};

extern const bool STEP_DIR_SWAP;
extern const bool ENC_DIR_SWAP;
extern const bool ENC_HAS_Z;
extern const bool ALARM_ACTIVE_LOW;
extern const bool LIMIT_ACTIVE_LOW;

extern const uint16_t EEPROM_MAGIC;
extern const uint16_t EEPROM_MAGIC_ADDR;
extern const uint16_t EEPROM_JAM_THRESH_ADDR;
extern const uint16_t EEPROM_SPARK_ENTER_ADDR;
extern const uint16_t EEPROM_SHORT_ENTER_ADDR;
extern const uint16_t EEPROM_USED;

extern const int STEP_PIN;
extern const int DIR_PIN;
extern const int ALARM_PIN;
extern const int LOWER_LIMIT_PIN;
extern const int UPPER_LIMIT_PIN;
extern const int encA;
extern const int encB;
extern const int encZ;

extern float ticksPerMm;
extern const float STEPS_PER_MM;
extern const float SOFT_LIMIT_MIN_MM;
extern const float SOFT_LIMIT_MAX_MM;

extern const unsigned int STEP_PULSE_US;
extern const double MAX_STEP_RATE;
extern const double MIN_STEP_RATE;
extern const double DEFAULT_MOVE_STEP_RATE;
extern const double HOME_STEP_RATE;
extern const long POSITION_DEADBAND_TICKS;
extern const long SPEED_RAMP_TICKS;

extern const unsigned long STALL_DETECT_MS;
extern const unsigned long STALL_ARM_DELAY_MS;
extern const unsigned long HOME_STALL_DETECT_MS;
extern const unsigned long HOME_STALL_ARM_DELAY_MS;
extern const unsigned long HOME_TIMEOUT_MS;
extern const float HOME_BACKOFF_MM;
extern const unsigned long HOME_JAM_SAMPLE_MS;
extern const unsigned long HOME_JAM_ARM_DELAY_MS;
extern const uint8_t HOME_JAM_TRIP_SAMPLES;
extern const float JOG_TEST_MM;
extern const unsigned long JOG_TIMEOUT_MS;

extern const unsigned long HX_READ_INTERVAL_MS;
extern const long HX_OUTLIER_ABS_CG;

extern const int HX_DOUT_PIN;
extern const int HX_SCK_PIN;
extern float hx711ScaleFactor;
extern bool edmFeedTowardLower;
extern long gapSparkEnter;
extern long gapSparkExit;
extern long gapShortEnter;
extern long gapShortExit;
extern long gapTargetHorizonTicks;
extern double edmFeedRate;
extern double edmSparkRate;
extern double edmRetractRate;
extern const float LOADCELL_ALPHA;
extern HX711_7semi scale;

extern double output;
extern double target;

extern volatile long encoderCount;
extern volatile bool indexPulseSeen;
extern volatile unsigned long indexPulseCount;

extern bool isEnabled;
extern bool systemFault;
extern bool isHomed;
extern double commandSpeedLimit;
extern long lastMoveStartTicks;
extern bool hasMoveForCalibration;

extern unsigned long lastMotionMs;
extern unsigned long motionCommandStartedMs;
extern long lastEncoderForStall;

extern bool stepPinHigh;
extern unsigned long pulseStartedUs;
extern unsigned long lastStepUs;

extern bool edmSimEnabled;
extern bool edmLoadCellReady;
extern long loadCellTare;
extern long loadCellInstantRaw;
extern long loadCellInstantDeltaAbs;
extern long loadCellRaw;
extern float loadCellFiltered;
extern long loadCellRawDeltaAbs;
extern long loadCellDeltaAbs;
extern long loadCellSignedDelta;
extern long gapSignal;
extern bool edmInvertHxSignal;
extern bool edmCycleComplete;
extern long edmRetractPulseTicks;
extern bool edmShortRetractActive;
extern long edmShortRetractTarget;
extern unsigned long edmShortPauseMs;
extern bool edmShortPauseActive;
extern unsigned long edmShortPauseUntilMs;
extern bool homeJamCheckEnabled;
extern long homeJamThresholdAbs;
extern unsigned long homeJamStartMs;
extern unsigned long homeJamLastSampleMs;
extern uint8_t homeJamOverThresholdCount;
extern long homeJamPeakDeltaAbs;
extern bool ansiDashboardEnabled;
extern bool ansiDashboardNeedsClear;
extern GapState gapState;
extern PanelProtocolState panelState;
extern HxFilterState hxFilterState;

long mmToTicks(float mm);
float ticksToMm(long ticks);
long softLimitMinTicks();
long softLimitMaxTicks();

void processSerialCommand();
void runStepGenerator(double requestedRate);
void homeAxisToIndex();
void safeJogTest(float jogMm);
void checkGlobalSafety();
bool isAlarmActive();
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
bool normalizeEdmFeedDirectionForCurrentPosition();
const char* gapStateName();
void printEdmSettings();
void printMenu();
void renderAnsiDashboard();
void readEncoderA();
void updateIndexPulse();
void stopPulses();
void applySoftLimits();

bool tryHandlePanelHeartbeat(char firstChar);
bool tryHandleStructuredPanelCommand(char firstChar);
void emitPanelStat();
void sendPanelAck(char cmd);
void sendPanelErr(char cmd, const char *code, const char *reason);
void sendPanelAckCmd(const char *cmdId, const char *op);
void sendPanelErrCmd(const char *cmdId, const char *op, const char *code, const char *reason);
void sendPanelRspCmd(const char *cmdId, const char *op, const char *payload);

void loadConfigFromEeprom();
void saveJamThresholdToEeprom();
void factoryResetEeprom();

#endif
