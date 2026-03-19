#line 1 "C:\\Users\\gomond\\Documents\\Arduino\\ArduinoEDM\\status_ui.cpp"
#include "edm_shared.h"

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

