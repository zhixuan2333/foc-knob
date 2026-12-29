#include "driver.h"

#include <stm32_ll_bus.h>
#include <stm32_ll_gpio.h>
#include <stm32_ll_tim.h>
#include <zephyr/init.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>

#include "sound.h"

static const uint32_t EN_PIN[3] = {LL_GPIO_PIN_10, LL_GPIO_PIN_11, LL_GPIO_PIN_12};  // port C
static const uint32_t EN_PINS = LL_GPIO_PIN_10 | LL_GPIO_PIN_11 | LL_GPIO_PIN_12;
static const uint32_t PWM_PINS[3] = {LL_GPIO_PIN_8, LL_GPIO_PIN_9, LL_GPIO_PIN_10};  // port A
static const uint32_t CHANNELS[3] = {LL_TIM_CHANNEL_CH1, LL_TIM_CHANNEL_CH2, LL_TIM_CHANNEL_CH3};
static const uint32_t PERIOD = CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC / PWM_HZ;

static int32_t middle[3], swing[3];  // compare values, for the sound
static int32_t rest[3];              // what rounding left over goes into the next period: less noise
static uint32_t interrupts = 0, interruptCycles = 0, longestInterrupt = 0;

// The very first thing after reset: hold the motor outputs off.
static int holdOutputsOff() {
  LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_GPIOC);
  LL_GPIO_ResetOutputPin(GPIOC, EN_PINS);
  for (uint32_t pin : EN_PIN) LL_GPIO_SetPinMode(GPIOC, pin, LL_GPIO_MODE_OUTPUT);
  return 0;
}
SYS_INIT(holdOutputsOff, EARLY, 0);

void enableOutputs(bool on) {
  if (on) LL_GPIO_SetOutputPin(GPIOC, EN_PINS);
  else LL_GPIO_ResetOutputPin(GPIOC, EN_PINS);
}

static inline void setCompare(const int32_t *d) {
  TIM1->CCR1 = d[0];
  TIM1->CCR2 = d[1];
  TIM1->CCR3 = d[2];
}

// Runs at the start of every PWM period while there is sound. The values count from the next period.
ISR_DIRECT_DECLARE(soundIsr) {
  const uint32_t t0 = DWT->CYCCNT;
  LL_TIM_ClearFlag_UPDATE(TIM1);
  const int32_t s = soundSample();
  int32_t next[3];
  for (int i = 0; i < 3; i++) {
    const int32_t exact = swing[i] * s + rest[i];
    rest[i] = exact & 0x7fff;
    next[i] = middle[i] + (exact >> 15);
  }
  setCompare(next);
  const uint32_t took = DWT->CYCCNT - t0;
  if (took > longestInterrupt) longestInterrupt = took;
  interruptCycles += took;
  interrupts++;
  return 0;
}

InterruptTime soundInterruptTime() {
  const unsigned int key = irq_lock();
  const float perUs = CONFIG_SYS_CLOCK_HW_CYCLES_PER_SEC / 1000000.0f;
  const InterruptTime t = {interrupts ? interruptCycles / perUs / interrupts : 0.0f, longestInterrupt / perUs};
  interrupts = interruptCycles = longestInterrupt = 0;
  irq_unlock(key);
  return t;
}

void driverInit() {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;  // the cycle counter
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_TIM1);
  LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_GPIOA);
  LL_TIM_SetAutoReload(TIM1, PERIOD - 1);
  LL_TIM_EnableARRPreload(TIM1);
  for (uint32_t channel : CHANNELS) {
    LL_TIM_OC_SetMode(TIM1, channel, LL_TIM_OCMODE_PWM1);
    LL_TIM_OC_EnablePreload(TIM1, channel);
    LL_TIM_CC_EnableChannel(TIM1, channel);
  }
  LL_TIM_EnableAllOutputs(TIM1);
  writeDuty({0.5f, 0.5f, 0.5f});
  LL_TIM_GenerateEvent_UPDATE(TIM1);
  LL_TIM_ClearFlag_UPDATE(TIM1);
  for (uint32_t pin : PWM_PINS) {
    // Slow edges: six times fewer sensor errors than fast ones.
    LL_GPIO_SetPinSpeed(GPIOA, pin, LL_GPIO_SPEED_FREQ_LOW);
    LL_GPIO_SetAFPin_8_15(GPIOA, pin, LL_GPIO_AF_6);
    LL_GPIO_SetPinMode(GPIOA, pin, LL_GPIO_MODE_ALTERNATE);
  }
  IRQ_DIRECT_CONNECT(TIM1_UP_TIM16_IRQn, 0, soundIsr, 0);
  irq_enable(TIM1_UP_TIM16_IRQn);
}

void runPwm(bool on) {
  const unsigned int key = irq_lock();
  if (on) {
    LL_TIM_GenerateEvent_UPDATE(TIM1);  // start with the duties written last
    LL_TIM_ClearFlag_UPDATE(TIM1);
    LL_TIM_EnableCounter(TIM1);
  } else {
    LL_TIM_DisableIT_UPDATE(TIM1);
    LL_TIM_DisableCounter(TIM1);
  }
  irq_unlock(key);
}

static void toCompare(const Phases &d, int32_t *out) {
  const float duty[3] = {d.u, d.v, d.w};
  for (int i = 0; i < 3; i++) out[i] = (int32_t)(clampf(duty[i], 0.0f, 1.0f) * PERIOD);
}

void writeDuty(const Phases &d) {
  int32_t next[3];
  toCompare(d, next);
  const unsigned int key = irq_lock();
  LL_TIM_DisableIT_UPDATE(TIM1);
  for (int i = 0; i < 3; i++) {  // for an interrupt that is already waiting
    middle[i] = next[i];
    swing[i] = 0;
  }
  LL_TIM_DisableUpdateEvent(TIM1);  // all three channels change in the same period
  setCompare(next);
  LL_TIM_EnableUpdateEvent(TIM1);
  irq_unlock(key);
}

void writeSound(const Phases &m, const Phases &peak) {
  int32_t centre[3], top[3];
  toCompare(m, centre);
  toCompare(peak, top);
  const unsigned int key = irq_lock();
  for (int i = 0; i < 3; i++) {
    middle[i] = centre[i];
    swing[i] = top[i] - centre[i];
  }
  LL_TIM_EnableIT_UPDATE(TIM1);
  irq_unlock(key);
}
