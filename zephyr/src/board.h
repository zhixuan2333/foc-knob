#pragma once

// Everything measured on the board except the shaft angle.
extern volatile float vbus;         // motor supply, volts
extern volatile float temperature;  // of the driver, C

void boardInit();
void readSupply();          // call it often: supply every time, temperature and trimmer in turn
float potVolts();           // trimmer, scaled to 0..V_LIMIT
bool buttonPressed();       // the blue one
bool driverOk();            // false = overcurrent or overtemperature
const char *problem();      // why the output must stay off, or nullptr

// The watchdog resets the board, which turns the output off, if the control thread stops calling
// feedWatchdog() or the supervisor stops calling supervisorAlive().
void feedWatchdog();
void supervisorAlive();
