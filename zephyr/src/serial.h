#pragma once
#include <stdint.h>
#include <zephyr/kernel.h>

void serialInit();
bool readByte(char &c, k_timeout_t timeout);
bool lostSome();             // bytes are missing before the one read last
// A message of the Detent Dial protocol. Dropped if there is no room, unless it may wait.
bool sendFrame(uint8_t type, const void *payload, size_t size, bool wait);
void say(const char *format, ...);  // text for the log of the page; waits for room, so never from the knob loop
void flushSerial();                 // waits until everything is sent

// A number as text, for say("%s", num(x, 2).text): the small printf here has no floats.
struct Num {
  char text[14];
};
Num num(float value, int decimals);
