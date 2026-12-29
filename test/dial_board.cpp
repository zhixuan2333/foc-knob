// The firmware without the board: its link.h, the Detent Dial engine and the simulated motor of motor.h.
//   c++ -std=c++17 -O2 -DDD_MAX_TABLE=128 -Izephyr/src -Ithird_party/detent-dial test/dial_board.cpp \
//     third_party/detent-dial/*.cpp -o /tmp/dial_board
//   /tmp/dial_board check presets.bin   the calibration, and every feel of the page on the motor
//                                       (presets.bin: dial-ui/scripts/export-presets.ts)
//   /tmp/dial_board serve               a pretend board on a pseudo-terminal, prints its name. Lines on stdin:
//                                       turn <deg> <s>, free, press, release, quit,
//                                       lost, found (the angle sensor)
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#include <util.h>

#include <chrono>
#include <string>
#include <vector>

#include "link.h"
#include "motor.h"

struct Pretend : LinkBoard {
  dd::Engine engine;
  Motor motor = base;
  Calibration calibration = c;
  double raw = 0, seconds = 0, most = 0;
  float last = 0, vel = 0, out = 0;
  int late = 0;
  struct { float volts, angle; } sent[8] = {};
  unsigned ticks = 0;
  bool button = false, lost = false, fault = false, on = true;
  int port = -1;
  long samples = 0;
  double waiting = 0;
  std::function<void(const uint8_t *, int)> heard;
  Link link{engine, *this};

  Pretend() { setMotor(engine); last = motor.read(); }
  void tick() {  // as in main.cpp
    const float a = motor.read();
    motor.run(0.15e-3);
    const float d = wrapPi(a - last), dt = 0.5e-3f;
    last = a;
    raw += d;
    vel += (d / dt - vel) * dt / (0.002f + dt);
    out = engine.update((float)raw, vel, dt);
    if (!on && !lost && !fault) { on = true; say("Motor on"); }
    if (!on) out = 0;
    const float volts = clampf(out * VOLTS_FULL, -V_LIMIT, V_LIMIT);
    sent[++ticks % 8] = {fabsf(volts), wrapPi(pushAngle(calibration, a, volts))};
    const auto &now = sent[(ticks - late) % 8];
    motor.field(now.volts, now.angle);
    motor.run(0.35e-3);
    seconds += 0.5e-3;
    most = fmax(most, fabs(motor.w));
    waiting = fmax(0, waiting - 10);
  }
  void run(double s) { for (int i = 0; i < s * 2000; i++) tick(); }
  void send(uint8_t type, const void *payload, size_t size) override {
    uint8_t frame[dd::MAX_FRAME + 4];
    const size_t n = dd::buildFrame(type, payload, size, frame);
    if (port >= 0 && write(port, frame, n) < 0) {}
  }
  void lock() override {}
  void unlock() override {}
  bool setProfile(const dd::Profile &p) override { return engine.setProfile(p, (float)raw); }
  void calibrate() override { const char *t = "Calibrated and saved"; send(dd::MSG_LOG, t, strlen(t)); }
  void say(const char *t) { send(dd::MSG_LOG, t, strlen(t)); }
  void touched() override { fault = false; }
  void sound(const uint8_t *p, int count) override {
    samples += count;
    waiting = count ? fmin(1024, waiting + count) : 0;
    if (heard) heard(p, count);
  }
  uint32_t now() override { return (uint32_t)(seconds * 1000); }
  float velocity() override { return vel; }
  float torque() override { return out; }
  bool calibrated() override { return true; }
  uint16_t loopHz() override { return lost ? 2 : 2000; }
  bool pressed() override { return button; }
};

static void turn(Pretend &b, double angle, double seconds) {
  const double from = b.motor.th;
  double goal = from;
  b.motor.hand = [&](double th, double w) { return 0.5 * (goal - th) - 0.003 * w; };
  for (int i = 0; i < 500; i++) {
    goal = from + angle * (i + 1) / 500;
    b.run(seconds / 500);
  }
  b.motor.hand = letGo;
}

static void checkCalibration() {
  for (int dir : {1, -1}) {
    Motor m;
    m.sensorDir = dir;
    m.th = 0.7;
    Calibration found;
    float there;
    const float quality = calibrate(m, found, there);
    const float error = wrapPi(found.offset - POLE_PAIRS * dir * m.sensorOffset) / DEG;
    snprintf(name, 120, "calibration, sensor %+d: electrical error (deg)", dir);
    check(found.dir == dir && fabsf(error) < 12, name, error);
    check(quality > 0.9f, "  fit quality", quality);
    check(fabsf(fabsf(there) / DEG - 360) < 15, "  shaft travel (deg)", fabsf(there) / DEG);
  }
}

static int checkPresets(const char *path) {
  FILE *f = fopen(path, "rb");
  if (!f) return 1;
  std::string all;
  for (int ch; (ch = fgetc(f)) != EOF;) all += (char)ch;
  fclose(f);
  for (size_t at = 0; at < all.size();) {
    const std::string title = all.c_str() + at;
    at += title.size() + 1;
    const std::string frame(all.c_str() + at);
    at += frame.size() + 1;
    for (int hard : {0, 1}) {  // hard: a quarter of the friction, a lighter rotor, everything one step late
      double moves = 0, fastest = 0;
      bool ok = true, runaway = false, rubs = false;
      for (float start : {0.0f, 0.12f, 0.3f}) {
        Pretend b;
        if (hard) {
          b.motor.friction = 1.5e-3;
          b.motor.J *= 0.7;
          b.late = 1;
        }
        for (size_t i = 0; i <= frame.size(); i++) b.link.feed((uint8_t)frame.c_str()[i]);
        const auto &h = b.engine.profile().h;
        rubs |= hard && h.assist > 0;  // it gives back more friction than this motor has
        ok &= h.period > 0 || h.table_len > 0 || h.nonce == 1;
        const bool drives = h.drive_speed != 0 || h.buzz_amp > 0, rolls = h.fly_engage > 0 || h.inertia > 0;
        turn(b, start + 1.2, 0.4);
        turn(b, -0.7, 0.25);
        b.run(rolls ? 6 : 2);
        double lo = 1e9, hi = -1e9;
        b.most = 0;
        for (int i = 0; i < 600; i++) {
          b.tick();
          lo = fmin(lo, b.motor.th);
          hi = fmax(hi, b.motor.th);
        }
        if (!drives) moves = fmax(moves, (hi - lo) / DEG);
        fastest = fmax(fastest, b.most);
        runaway |= b.engine.flags() & dd::SF_RUNAWAY;
      }
      snprintf(name, 120, "%s%s: let go, still moving (deg)", title.c_str(), hard ? ", hard case" : "");
      check(ok && moves < (rubs ? 1e9 : 0.5) && (hard || (!runaway && fastest < 40)), name, moves);
    }
  }
  return 0;
}

static int serve() {
  int slave;
  char path[128];
  Pretend b;
  if (openpty(&b.port, &slave, path, nullptr, nullptr)) return 1;
  struct termios t;
  tcgetattr(slave, &t);
  cfmakeraw(&t);
  tcsetattr(slave, TCSANOW, &t);
  fcntl(b.port, F_SETFL, O_NONBLOCK);
  fcntl(0, F_SETFL, O_NONBLOCK);
  printf("%s\n", path);
  fflush(stdout);
  b.heard = [](const uint8_t *p, int n) { fwrite(p, 2, n, stderr); };
  std::string typed;
  double goal = 0, target = 0, rate = 0, stated = 0;
  const auto begin = std::chrono::steady_clock::now();
  for (;;) {
    uint8_t bytes[92];  // 921600 baud
    const ssize_t n = read(b.port, bytes, sizeof bytes);
    for (ssize_t i = 0; i < n; i++) b.link.feed(bytes[i]);
    char text[200];
    const ssize_t m = read(0, text, sizeof text);
    if (m == 0) return 0;
    if (m > 0) typed.append(text, m);
    for (size_t end; (end = typed.find('\n')) != std::string::npos; typed.erase(0, end + 1)) {
      const std::string line = typed.substr(0, end);
      double angle, time;
      if (sscanf(line.c_str(), "turn %lf %lf", &angle, &time) == 2) {
        goal = b.motor.th;
        target = goal + angle * DEG;
        rate = angle * DEG / time / 1000;
        b.motor.hand = [&goal](double th, double w) { return 0.5 * (goal - th) - 0.003 * w; };
      } else if (line == "free") b.motor.hand = letGo;
      else if (line == "press") b.button = true;
      else if (line == "release") b.button = false;
      else if (line == "lost") { b.lost = b.fault = true; b.on = false; b.say("angle sensor lost"); }
      else if (line == "found") b.lost = false;
      else if (line == "quit") return 0;
    }
    if (fabs(target - goal) > fabs(rate)) goal += rate;
    b.tick();
    b.tick();
    b.link.poll();
    if (b.waiting > 0 && b.seconds - stated > 0.02) {
      stated = b.seconds;
      const uint16_t s[3] = {(uint16_t)b.waiting, 0, 1024};
      b.send(MSG_SOUND_STATE, s, sizeof s);
    }
    const double real = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    if (b.seconds > real) usleep((useconds_t)((b.seconds - real) * 1e6));
  }
}

int main(int argc, char **argv) {
  srand(1);
  setUp(1);
  if (argc > 1 && !strcmp(argv[1], "serve")) return serve();
  if (argc < 3) return 1;
  if (checkPresets(argv[2])) return 1;
  checkCalibration();
  printf("%d checks, %d failures\n", checks, failures);
  return failures != 0;
}
