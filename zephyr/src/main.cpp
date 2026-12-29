// Haptic knob: NUCLEO-F302R8 + X-NUCLEO-IHM07M1 (L6230) + MT6701 angle sensor.
//
// Three threads, most urgent first:
//   control.cpp    reads the shaft angle 2000 times a second and pushes the motor (knob.h)
//   supervise()    supply, temperature, driver fault and idle time; turns the output off
//   protocol.cpp   the serial line (docs/PROTOCOL.md) and the blue button
#include <zephyr/fatal.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#include "board.h"
#include "control.h"
#include "driver.h"
#include "protocol.h"
#include "serial.h"
#include "timing.h"

static const uint32_t IDLE_OFF_MS = 5UL * 60UL * 1000UL;
static const uint32_t IDLE_OFF_METRONOME_MS = 60UL * 60UL * 1000UL;  // it is meant to be left alone

K_THREAD_STACK_DEFINE(supervisorStack, 768);
static struct k_thread supervisorThread;

static void supervise(void *, void *, void *) {
  for (;;) {
    bool driving;
    readSupply();
    supervisorAlive();
    {
      Locked l;
      driving = state.busy != Busy::No;
      const char *why = problem();
      if (driving && why) {
        enableOutputs(false);
        stopJob(why);
      }
      if (state.mode != Mode::Off) {
        if (why) turnOff(why);
        else {
          const bool metronome = feel().extra == Extra::Metronome && state.mode == Mode::Knob;
          if (millis() - state.lastCommand > (metronome ? IDLE_OFF_METRONOME_MS : IDLE_OFF_MS)) {
            turnOff(metronome ? "idle for an hour" : "idle for 5 minutes");
          }
        }
      }
    }
    // At full speed the supply can rise quickly.
    k_sleep(K_MSEC(driving ? 1 : 5));
  }
}

extern "C" void k_sys_fatal_error_handler(unsigned int, const struct arch_esf *) {
  enableOutputs(false);
  sys_reboot(SYS_REBOOT_COLD);
}

int main() {
  driverInit();
  serialInit();
  boardInit();
  controlInit();
  k_thread_create(&supervisorThread, supervisorStack, K_THREAD_STACK_SIZEOF(supervisorStack), supervise, nullptr,
                  nullptr, nullptr, K_PRIO_PREEMPT(3), K_FP_REGS, K_NO_WAIT);
  k_thread_priority_set(k_current_get(), K_PRIO_PREEMPT(5));
  protocolLoop();
}
