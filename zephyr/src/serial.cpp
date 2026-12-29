#include "serial.h"

#include <math.h>
#include <stdarg.h>
#include <stm32_ll_bus.h>
#include <stm32_ll_dma.h>
#include <stm32_ll_usart.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/irq.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/ring_buffer.h>

#ifdef KNOB_DIAL
#include "dd_protocol.h"
#endif

static const struct device *const uart = DEVICE_DT_GET(DT_NODELABEL(usart2));

// Sound comes in at 40000 bytes a second, too many for an interrupt each: the DMA puts them here, round and
// round, and the protocol thread fetches them within 2 ms.
#ifdef KNOB_DIAL
static const uint32_t RECEIVED = 512;
static const uint32_t SENDING = 512;
#else
static const uint32_t RECEIVED = 1024;  // 11 ms without a pause
static const uint32_t SENDING = 1024;
#endif
static const uint32_t DMA_CHANNEL = LL_DMA_CHANNEL_6;
static volatile uint8_t received[RECEIVED];
static volatile uint32_t laps = 0;
static uint32_t fetched = 0;  // counted on and on
static bool overran = false;
static uint32_t overruns = 0;

RING_BUF_DECLARE(sending, SENDING);
K_MUTEX_DEFINE(lineLock);  // whole lines only, and it guards `line`
#ifdef KNOB_DIAL
static char line[200];
static uint8_t frame[210];
#else
static char line[260];
#endif

static void onUart(const struct device *dev, void *) {
  uart_irq_update(dev);
  if (uart_irq_tx_ready(dev) > 0) {
    uint8_t c;
    if (ring_buf_get(&sending, &c, 1) == 1) uart_fifo_fill(dev, &c, 1);
    else uart_irq_tx_disable(dev);
  }
}

static void onLap(const void *) {
  if (!LL_DMA_IsActiveFlag_TC6(DMA1)) return;
  LL_DMA_ClearFlag_TC6(DMA1);
  laps = laps + 1;
}

// bytes received since the start
static uint32_t receivedCount() {
  const unsigned int key = irq_lock();
  uint32_t left = LL_DMA_GetDataLength(DMA1, DMA_CHANNEL), full = laps;
  if (LL_DMA_IsActiveFlag_TC6(DMA1)) {  // a new lap that onLap has not counted yet
    full++;
    left = LL_DMA_GetDataLength(DMA1, DMA_CHANNEL);
  }
  irq_unlock(key);
  static uint32_t last = 0;
  uint32_t count = full * RECEIVED + (RECEIVED - left);
  if ((int32_t)(count - last) < 0) count += RECEIVED;  // the counter was round already, the flag not yet
  return last = count;
}

void serialInit() {
  uart_irq_callback_user_data_set(uart, onUart, nullptr);
  LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_DMA1);
  LL_DMA_ConfigTransfer(DMA1, DMA_CHANNEL,
                        LL_DMA_DIRECTION_PERIPH_TO_MEMORY | LL_DMA_MODE_CIRCULAR | LL_DMA_PERIPH_NOINCREMENT |
                            LL_DMA_MEMORY_INCREMENT | LL_DMA_PDATAALIGN_BYTE | LL_DMA_MDATAALIGN_BYTE |
                            LL_DMA_PRIORITY_HIGH);
  LL_DMA_ConfigAddresses(DMA1, DMA_CHANNEL, (uint32_t)&USART2->RDR, (uint32_t)received,
                         LL_DMA_DIRECTION_PERIPH_TO_MEMORY);
  LL_DMA_SetDataLength(DMA1, DMA_CHANNEL, RECEIVED);
  LL_DMA_EnableIT_TC(DMA1, DMA_CHANNEL);
  IRQ_CONNECT(DMA1_Channel6_IRQn, 3, onLap, nullptr, 0);
  irq_enable(DMA1_Channel6_IRQn);
  LL_DMA_EnableChannel(DMA1, DMA_CHANNEL);
  LL_USART_Disable(USART2);
  LL_USART_DisableOverrunDetect(USART2);
  LL_USART_EnableDMAReq_RX(USART2);
  LL_USART_Enable(USART2);
}

bool readByte(char &c, k_timeout_t timeout) {
  static uint32_t known = 0;  // up to here the bytes have come; looking it up for each byte would take too long
  if (fetched == known || fetched % 64 == 0) {
    known = receivedCount();
    if (fetched == known) {
      if (K_TIMEOUT_EQ(timeout, K_NO_WAIT)) return false;
      k_sleep(timeout);
      known = receivedCount();
      if (fetched == known) return false;
    }
    if (known - fetched > RECEIVED - 128) {  // the oldest are overwritten, or will be in a moment
      fetched = known - 1;
      overran = true;
      overruns++;
    }
  }
  c = (char)received[fetched % RECEIVED];
  fetched++;
  return true;
}

bool lostSome() {
  const bool yes = overran;
  overran = false;
  return yes;
}

uint32_t serialOverruns() { return overruns; }

#ifdef KNOB_DIAL
bool sendFrame(uint8_t type, const void *payload, size_t size, bool wait) {
  if (size + 6 > sizeof frame) return false;
  k_mutex_lock(&lineLock, K_FOREVER);
  const uint32_t length = dd::buildFrame(type, payload, size, frame);
  while (wait && ring_buf_space_get(&sending) < length) k_sleep(K_MSEC(1));
  const bool fits = ring_buf_space_get(&sending) >= length;
  if (fits) {
    ring_buf_put(&sending, frame, length);
    uart_irq_tx_enable(uart);
  }
  k_mutex_unlock(&lineLock);
  return fits;
}

static bool sendLine(const char *format, va_list args, bool wait) {
  k_mutex_lock(&lineLock, K_FOREVER);
  const int length = vsnprintk(line, sizeof line, format, args);
  const bool sent = sendFrame(dd::MSG_LOG, line, MIN(length, (int)sizeof line - 1), wait);
  k_mutex_unlock(&lineLock);
  return sent;
}
#else
static bool sendLine(const char *format, va_list args, bool wait) {
  k_mutex_lock(&lineLock, K_FOREVER);
  int length = vsnprintk(line, sizeof line - 2, format, args);
  length = MIN(length, (int)sizeof line - 3);
  line[length++] = '\r';
  line[length++] = '\n';
  while (wait && ring_buf_space_get(&sending) < (uint32_t)length) k_sleep(K_MSEC(1));
  const bool fits = ring_buf_space_get(&sending) >= (uint32_t)length;
  if (fits) {
    ring_buf_put(&sending, (const uint8_t *)line, length);
    uart_irq_tx_enable(uart);
  }
  k_mutex_unlock(&lineLock);
  return fits;
}
#endif

void say(const char *format, ...) {
  va_list args;
  va_start(args, format);
  sendLine(format, args, true);
  va_end(args);
}

bool trySay(const char *format, ...) {
  va_list args;
  va_start(args, format);
  const bool sent = sendLine(format, args, false);
  va_end(args);
  return sent;
}

void flushSerial() {
  while (!ring_buf_is_empty(&sending)) k_sleep(K_MSEC(1));
}

Num num(float value, int decimals) {
  static const int SCALE[] = {1, 10, 100, 1000};
  Num out;
  const int whole = (int)lroundf(fabsf(value) * SCALE[decimals]);
  const char *sign = value < 0.0f && whole != 0 ? "-" : "";
  if (decimals == 0) snprintk(out.text, sizeof out.text, "%s%d", sign, whole);
  else snprintk(out.text, sizeof out.text, "%s%d.%0*d", sign, whole / SCALE[decimals], decimals, whole % SCALE[decimals]);
  return out;
}
