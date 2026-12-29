#include "board.h"

#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/watchdog.h>

#include "foc_math.h"
#include "timing.h"

static const float VBUS_MIN = 8.0f;
static const float VBUS_MAX = 14.0f;
static const float TEMP_MAX = 70.0f;
static const uint32_t WATCHDOG_MS = 200;
static const uint32_t SUPERVISOR_LATE_MS = 100;

#define USER DT_PATH(zephyr_user)
static const struct adc_dt_spec VBUS = ADC_DT_SPEC_GET_BY_NAME(USER, vbus);
static const struct adc_dt_spec TEMP = ADC_DT_SPEC_GET_BY_NAME(USER, temp);
static const struct adc_dt_spec POT = ADC_DT_SPEC_GET_BY_NAME(USER, pot);
static const struct gpio_dt_spec DIAG = GPIO_DT_SPEC_GET(USER, diag_gpios);
static const struct gpio_dt_spec BUTTON = GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static const struct device *const watchdog = DEVICE_DT_GET(DT_NODELABEL(iwdg));

volatile float vbus = 0.0f;
volatile float temperature = 0.0f;
static volatile float pot = 0.0f;
static volatile uint32_t supervisorSeen = 0;

// Volts at the pin, or -1 if the conversion failed.
static float readPin(const struct adc_dt_spec &pin) {
  uint16_t raw = 0;
  struct adc_sequence sequence = {};
  adc_sequence_init_dt(&pin, &sequence);
  sequence.buffer = &raw;
  sequence.buffer_size = sizeof raw;
  if (adc_read_dt(&pin, &sequence) != 0) return -1.0f;
  return raw * 3.3f / 4095.0f;
}

void boardInit() {
  gpio_pin_configure_dt(&DIAG, GPIO_INPUT);
  gpio_pin_configure_dt(&BUTTON, GPIO_INPUT);
  adc_channel_setup_dt(&VBUS);
  adc_channel_setup_dt(&TEMP);
  adc_channel_setup_dt(&POT);
  float v = 0.0f, t = 0.0f;
  for (int i = 0; i < 8; i++) {
    v += readPin(VBUS) / 8;
    t += readPin(TEMP) / 8;
  }
  vbus = vbusFromPin(v);
  temperature = tempFromPin(t);

  struct wdt_timeout_cfg config = {};
  config.window.max = WATCHDOG_MS;
  config.flags = WDT_FLAG_RESET_SOC;
  wdt_install_timeout(watchdog, &config);
  supervisorAlive();
  wdt_setup(watchdog, WDT_OPT_PAUSE_HALTED_BY_DBG);
}

void readSupply() {
  static bool other = false;
  const float v = readPin(VBUS);
  vbus = v < 0.0f ? 0.0f : vbus + 0.3f * (vbusFromPin(v) - vbus);
  const float w = readPin(other ? POT : TEMP);
  if (other) pot = V_LIMIT * fmaxf(w, 0.0f) / 3.3f;
  else if (w >= 0.0f) temperature = temperature + 0.3f * (tempFromPin(w) - temperature);
  other = !other;
}

float potVolts() { return pot; }
bool buttonPressed() { return gpio_pin_get_dt(&BUTTON) > 0; }
bool driverOk() { return gpio_pin_get_dt(&DIAG) == 0; }

const char *problem() {
  if (vbus < VBUS_MIN) return "motor supply missing or below 8 V";
  if (vbus > VBUS_MAX) return "motor supply above 14 V";
  if (temperature > TEMP_MAX) return "driver too hot";
  if (!driverOk()) return "driver fault (DIAG low)";
  return nullptr;
}

void supervisorAlive() { supervisorSeen = millis(); }

void feedWatchdog() {
  if (millis() - supervisorSeen < SUPERVISOR_LATE_MS) wdt_feed(watchdog, 0);
}
