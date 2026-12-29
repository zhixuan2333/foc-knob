#pragma once
#include <stdint.h>
#include <zephyr/kernel.h>

void serialInit();
bool readByte(char &c, k_timeout_t timeout);
bool lostSome();             // bytes are missing before the one read last
uint32_t serialOverruns();   // how often that happened
void say(const char *format, ...);     // one line; waits for room, so never from the knob loop
bool trySay(const char *format, ...);  // one line, dropped if there is no room
// A message of the Detent Dial protocol, for zephyr/dial/. There say() sends its text as one, too.
bool sendFrame(uint8_t type, const void *payload, size_t size, bool wait);
void flushSerial();                    // waits until everything is sent


// A number as text, for say("%s", num(x, 2).text): the small printf here has no floats.
struct Num {
  char text[14];
};
Num num(float value, int decimals);
