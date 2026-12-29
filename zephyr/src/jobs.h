#pragma once

// The long procedures. They run in the control thread instead of the knob, and end early when
// jobStop() says so.
void calibrate();
void runTest(bool show);
void testSensor();
