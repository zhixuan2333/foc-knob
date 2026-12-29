#pragma once
// Answers the messages of the Detent Dial protocol (dd_protocol.h). No hardware access, so that
// test/dial_board.cpp can run the same code on a computer.
#include <math.h>
#include <string.h>

#include "dd_engine.h"
#include "foc_math.h"

// Ours, next to the ones of dd_protocol.h. Other firmware ignores them.
enum : uint8_t {
  MSG_SOUND = 0x60,        // host -> device: 16 bit samples, 20000 a second, to be played by the motor. Empty = stop
  MSG_SOUND_STATE = 0x61,  // device -> host, while there is sound: u16 samples waiting, u16 times they ran out, u16 room
};
constexpr uint8_t HARDWARE_FOC_KNOB = 2;  // Info.hardware

// The engine calculates in parts of the most the motor may get.
constexpr float VOLTS_FULL = V_LIMIT;

// What was measured on the MiToot 2804 (docs/HARDWARE.md), in the engine's units.
inline void setMotor(dd::Engine &e) {
  e.setGlobal(dd::G_TORQUE_LIMIT, V_START / V_LIMIT);
  e.setGlobal(dd::G_ROTOR_INERTIA, 1.0f / (660.0f * VOLTS_FULL));
  e.setGlobal(dd::G_ROTOR_DRAG, 0.36f / VOLTS_FULL);  // 0.45 measured; what is given back must stay below it
  e.setGlobal(dd::G_ROTOR_DRAG_SPEED, 0.054f / VOLTS_FULL);  // mostly the motor braking itself
  e.setGlobal(dd::G_SUPPLY_RMS, 0.0f);    // for a knob that lives on USB power; this one has 12 V
  e.setGlobal(dd::G_BRAKE_DERATE, 0.0f);  // the same
}

// The page sends landscapes of up to 256 points, this board keeps fewer. Works in place.
inline void shrinkTable(dd::ProfileHeader &h, int8_t *table) {
  const int from = h.table_len, to = dd::MAX_TABLE;
  if (from <= to) return;
  // One period begins again after the last point; a landscape over the whole range ends with it.
  const bool span = h.flags & dd::PF_TABLE_SPAN;
  const float step = span ? (from - 1.0f) / (to - 1) : (float)from / to;
  for (int i = 0; i < to; i++) {
    const float at = i * step;
    const int k = (int)at < from - 1 ? (int)at : from - 1;
    const float here = table[k], next = table[k + 1 < from ? k + 1 : from - 1];
    table[i] = (int8_t)lroundf(here + (at - k) * (next - here));
  }
  h.table_len = to;
}
constexpr size_t PAGE_TABLE = 256;  // MAX_TABLE of the page

// What the board has to do for the link. Everything that touches the engine takes the lock itself.
struct LinkBoard {
  virtual void send(uint8_t type, const void *payload, size_t size) = 0;
  virtual void lock() = 0;
  virtual void unlock() = 0;
  virtual bool setProfile(const dd::Profile &p) = 0;  // between two control steps, it takes a while
  virtual void calibrate() = 0;
  virtual void touched() = 0;                         // somebody uses the page
  virtual void sound(const uint8_t *samples, int count) = 0;
  virtual uint32_t now() = 0;                         // ms
  virtual float velocity() = 0;
  virtual float torque() = 0;
  virtual bool calibrated() = 0;
  virtual uint16_t loopHz() = 0;
  virtual bool pressed() = 0;
};

class Link {
 public:
  Link(dd::Engine &engine, LinkBoard &board) : engine_(engine), board_(board) {}

  void feed(uint8_t byte) {
    if (reader_.feed(byte)) handle(reader_.type(), reader_.payload(), reader_.size());
  }

  void poll() {
    const bool pressed = board_.pressed();
    if (pressed != pressed_) {
      pressed_ = pressed;
      if (pressed) presses_++;
      board_.lock();
      const float amp = engine_.profile().h.press_click_amp;
      if (amp > 0) engine_.pulse(pressed ? amp : 0.4f * amp, 6);
      board_.unlock();
      board_.touched();
    }
    const uint32_t now = board_.now();
    if (hz_ > 0 && now - sent_ >= 1000u / hz_) {
      sent_ = now - sent_ > 50 ? now : sent_ + 1000u / hz_;
      sendState(now);
    }
  }

  void sendInfo() {
    dd::Info info = {};
    info.protocol_version = dd::PROTOCOL_VERSION;
    info.hardware = HARDWARE_FOC_KNOB;
    info.fw_minor = 1;
    info.flags = board_.calibrated() ? dd::SF_CALIBRATED : 0;
    info.loop_hz = board_.loopHz();
    board_.lock();
    for (uint8_t i = 0; i < dd::G_COUNT; i++) info.globals[i] = engine_.global(i);
    board_.unlock();
    board_.send(dd::MSG_INFO, &info, sizeof info);
  }

 private:
  dd::Engine &engine_;
  LinkBoard &board_;
  dd::FrameReader reader_;
  uint32_t sent_ = 0;
  uint16_t hz_ = 0;
  uint8_t presses_ = 0;
  bool pressed_ = false;

  static float number(const uint8_t *p) {
    float v;
    memcpy(&v, p, 4);
    return v;
  }
  void ack(uint8_t nonce, bool ok) {
    const dd::Ack a = {nonce, (uint8_t)(ok ? 0 : 1)};
    board_.send(dd::MSG_ACK, &a, sizeof a);
  }
  void log(const char *text) { board_.send(dd::MSG_LOG, text, strlen(text)); }

  void sendState(uint32_t now) {
    dd::State s = {};
    s.millis = now;
    board_.lock();
    s.angle = engine_.angle();
    s.raw_angle = engine_.rawAngle();
    s.velocity = engine_.resting() ? 0.0f : board_.velocity();
    s.torque = board_.torque();
    s.index = engine_.index();
    s.flags = engine_.flags() | (engine_.resting() ? dd::SF_RESTING : 0);
    s.profile_id = engine_.profile().h.profile_id;
    s.triggers = engine_.triggers();
    s.hand = engine_.hand();
    if (fabsf(engine_.profile().h.drive_speed) > FAST_SPEED) s.flags &= ~dd::SF_RUNAWAY;  // meant to be fast
    board_.unlock();
    if (board_.calibrated()) s.flags |= dd::SF_CALIBRATED;
    if (pressed_) s.flags |= dd::SF_PRESSED;
    s.press = pressed_ ? 1.0f : 0.0f;
    s.press_count = presses_;
    board_.send(dd::MSG_STATE, &s, sizeof s);
  }

  void handle(uint8_t type, const uint8_t *p, size_t size) {
    switch (type) {
      case dd::MSG_SET_PROFILE: {
        dd::ProfileHeader h;
        if (size < sizeof h) return;
        memcpy(&h, p, sizeof h);
        // The profile is used where it lies: Profile has no padding, and the reader's buffer, which nobody
        // else needs until the next frame, is longer than one.
        static_assert(alignof(dd::Profile) == 1 && sizeof(dd::Profile) + 3 <= dd::MAX_FRAME, "");
        const bool whole = h.table_len <= PAGE_TABLE && size == sizeof h + h.table_len;
        dd::Profile &profile = *reinterpret_cast<dd::Profile *>(const_cast<uint8_t *>(p));
        if (whole) shrinkTable(profile.h, profile.table);
        ack(h.nonce, whole && board_.setProfile(profile));
        break;
      }
      case dd::MSG_GET_INFO: sendInfo(); return;
      case dd::MSG_SET_STREAM:
        if (size < 2) return;
        hz_ = p[0] | p[1] << 8;
        if (hz_ > 400) hz_ = 400;
        return;
      case dd::MSG_PULSE:
        if (size < 8) return;
        board_.lock();
        engine_.pulse(number(p), number(p + 4), !(size >= 9 && p[8] == 1));
        board_.unlock();
        break;
      case dd::MSG_SET_FORCE:
        if (size < 4) return;
        board_.lock();
        engine_.setForce(number(p), size >= 8 ? number(p + 4) : 100.0f);
        board_.unlock();
        break;
      case dd::MSG_SET_TRIGGERS: {
        if (size < 1 || p[0] > dd::MAX_TRIGGERS || size < 1 + p[0] * sizeof(dd::Trigger)) return;
        static dd::Trigger list[dd::MAX_TRIGGERS];
        memcpy(list, p + 1, p[0] * sizeof(dd::Trigger));
        board_.lock();
        engine_.setTriggers(list, p[0]);
        board_.unlock();
        break;
      }
      case dd::MSG_SET_GLOBAL: {
        if (size < 6) return;
        const float v = number(p + 2);
        const bool ok = p[1] < dd::G_COUNT && isfinite(v);
        if (ok) {
          board_.lock();
          engine_.setGlobal(p[1], v);
          board_.unlock();
        }
        ack(p[0], ok);
        break;
      }
      case dd::MSG_CALIBRATE:
        if (size < 1) return;
        if (p[0] == 0) board_.calibrate();
        else log("foc-knob: only the motor calibration exists here, the rotor values are built in");
        break;
      case dd::MSG_PERSIST:
        if (size >= 1) ack(p[0], false);  // there is no flash left for it
        return;
      case MSG_SOUND: board_.sound(p, size / 2); break;
      default: return;  // LEDs and labels: this board has none
    }
    board_.touched();
  }
};
