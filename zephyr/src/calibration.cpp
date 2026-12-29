#include "calibration.h"

#include <string.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/storage/flash_map.h>

static const struct device *const flash = DEVICE_DT_GET(DT_CHOSEN(zephyr_flash_controller));
static const off_t PLACE = PARTITION_OFFSET(calibration);

struct StoredCalibration {
  uint32_t magic;
  int32_t dir;
  float offset;
  uint32_t check;
};
static const uint32_t CAL_MAGIC = 0x464F4332;      // "FOC2"
static const uint32_t CAL_MAGIC_OLD = 0x464F4331;  // the same, but counted anticlockwise

static uint32_t checksum(const StoredCalibration &c) {
  uint32_t bits;
  memcpy(&bits, &c.offset, 4);
  return (c.magic * 31u + (uint32_t)c.dir) * 31u + bits;
}

bool loadCalibration(Calibration &out) {
  StoredCalibration c;
  if (flash_read(flash, PLACE, &c, sizeof c) != 0) return false;
  if ((c.magic != CAL_MAGIC && c.magic != CAL_MAGIC_OLD) || c.check != checksum(c) || (c.dir != 1 && c.dir != -1)) {
    return false;
  }
  out.dir = c.magic == CAL_MAGIC ? c.dir : -c.dir;
  out.offset = c.offset;
  return true;
}

// Stops the processor for up to 40 ms, so only with the output off.
bool saveCalibration(const Calibration &calibration) {
  StoredCalibration c = {CAL_MAGIC, calibration.dir, calibration.offset, 0};
  c.check = checksum(c);
  return flash_erase(flash, PLACE, PARTITION_SIZE(calibration)) == 0 && flash_write(flash, PLACE, &c, sizeof c) == 0;
}
