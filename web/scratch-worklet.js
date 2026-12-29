// Plays a track at the speed of the knob. The place in the track follows the angle of the shaft, so it cannot
// drift, while speed changes are rounded off, so there are no clicks. Also runs outside a browser, for tests.
class Turntable {
  constructor(rate) {
    this.output = rate;          // samples a second
    this.tracks = [new Float32Array(4)];
    this.scale = 1;              // samples of the track in a second of output at normal speed
    this.length = 0;             // seconds
    this.loop = true;
    this.perDegree = 1.8 / 360;  // seconds of music
    this.at = this.goal = 0;     // seconds: what is heard, and where the shaft was at the last line
    this.pace = 0;               // the shaft's speed, 1 = normal
    this.speed = 0;              // what is heard
    this.level = 0;
    this.turned = null;
    this.stamp = this.heard = 0;
    this.lag = null;             // from the server's clock to ours, smallest seen
    this.past = [];              // the last lines: [time, degrees]
    this.steady = false;
    this.line = 0;               // steady: where an even turntable would be at the time of the last line
    this.rate = 1;               // its speed
    this.missed = this.drift = this.trim = 0;
    this.bias = 0;
    this.jump = null;
    this.fade = 1;
  }
  load(tracks, rate, loop) {
    this.tracks = tracks;
    this.scale = rate;
    this.length = tracks[0].length / rate;
    this.loop = loop;
    this.at = this.goal = this.speed = this.level = this.bias = 0;
    this.steady = false;
  }
  seek(at) { this.jump = Math.max(0, Math.min(this.length, at)); }

  // One "#" line: angle in degrees, degrees/s, time in ms. `now` = our clock in seconds.
  // The speed the board sends is too noisy to be heard, so it is taken from the angles.
  turn(turned, speed, ms, now) {
    // The board sends a line every 10 ms, but they arrive in twos. Count the time, and use the arrival only to
    // keep the count right: a line can be late, never early.
    const arrival = ms / 1000, due = this.stamp + 0.01, late = arrival - due;
    const fresh = this.turned === null || late > 0.06 || late < -0.06 || Math.abs(turned - this.turned) > 90;
    const stamp = fresh ? arrival : late < 0 ? arrival : due + 0.01 * late, dt = fresh ? 0 : stamp - this.stamp;
    const lag = now - stamp;
    this.lag = this.lag === null || lag < this.lag || lag > this.lag + 1 ? lag : this.lag + 2e-5;
    const step = this.turned === null || Math.abs(turned - this.turned) > 90 ? 0 : turned - this.turned;
    this.turned = turned;
    this.goal += step * this.perDegree;
    if (!this.loop) this.goal = Math.max(0, Math.min(this.length, this.goal));
    this.stamp = stamp;
    this.heard = now;
    if (fresh) this.past = [];
    this.past.push([stamp, turned]);
    if (this.past.length > 40) this.past.shift();
    this.pace = this.fit(4).slope * this.perDegree;

    // Turning by itself the motor wobbles by a degree or two. A real turntable is even, so near its line play at
    // one speed, and only creep after the shaft. The hand shows itself by leaving the line.
    const band = Math.min(3.5, 1.2 + 0.0115 / this.perDegree) * this.perDegree;  // 3.5 degrees at 200 degrees/s
    if (this.steady) {
      this.line += this.rate * dt;
      const off = this.goal - this.line;
      this.missed += (off - this.missed) * dt / 0.5;
      this.drift = Math.max(-0.04, Math.min(0.04, this.drift + 0.03 * off * dt));
      this.rate = 1 + this.drift + 0.3 * this.missed;
      if (fresh || Math.abs(off) > band) {
        this.steady = false;
        this.bias = this.ahead(now) - this.at;  // give it back slowly, not as a chirp
      }
    } else if (this.past.length === 40 && now - this.lag - stamp < 0.05) {
      const { slope, at, worst } = this.fit(40), rate = slope * this.perDegree;
      if (Math.abs(rate - 1) < 0.04 && worst * this.perDegree < 0.75 * band && Math.abs(this.ahead(now) - this.at) < 0.03) {
        this.steady = true;
        this.line = this.goal + (at - turned) * this.perDegree;
        this.drift = Math.sign(rate - 1) * Math.max(0, Math.abs(rate - 1) - 0.006);  // that much is only the wobble
        this.rate = 1 + this.drift;
        this.missed = this.trim = 0;
      }
    }
  }
  fit(count) {  // straight line through the last lines
    const points = this.past.slice(-count), n = points.length;
    if (n < 2) return { slope: 0, at: this.turned, worst: 0 };
    let t = 0, d = 0, tt = 0, td = 0;
    for (const p of points) { t += p[0] / n; d += p[1] / n; }
    for (const p of points) { tt += (p[0] - t) ** 2; td += (p[0] - t) * (p[1] - d); }
    const slope = td / Math.max(tt, 1e-9), worst = Math.max(...points.map(p => Math.abs(p[1] - d - slope * (p[0] - t))));
    return { slope, at: d + slope * (points[n - 1][0] - t), worst };
  }
  ahead(now) {  // where the shaft is by now
    if (now - this.heard > 0.15) return this.goal;
    return this.goal + this.pace * Math.max(0, Math.min(0.05, now - this.lag - this.stamp));
  }

  sample(track, at) {  // cubic, `at` in samples
    const n = track.length, i = Math.floor(at), f = at - i;
    const read = this.loop ? k => track[((k % n) + n) % n] : k => track[k < 0 ? 0 : k >= n ? n - 1 : k];
    const a = read(i - 1), b = read(i), c = read(i + 1), d = read(i + 2);
    return b + 0.5 * f * (c - a + f * (2 * a - 5 * b + 4 * c - d + f * (3 * (b - c) + d - a)));
  }

  // Fills the output channels with the next samples; `now` = time of the first one.
  render(out, now) {
    const frames = out[0].length, dt = 1 / this.output, lost = now - this.heard > 0.15;
    if (lost) this.steady = false;
    this.bias *= Math.exp(-frames * dt / 0.8);
    const off = (this.steady ? this.line + this.rate * (now - this.lag - this.stamp) : this.ahead(now)) - this.bias - this.at;
    if (this.steady) this.trim += (Math.max(-0.002, Math.min(0.002, off * 0.3)) - this.trim) * frames * dt / 0.3;
    const limit = (v, most) => Math.max(-most, Math.min(most, v));
    const wanted = lost ? 0 : this.steady ? this.rate + this.trim : this.pace + limit(off * 20, 2);
    const ease = 1 - Math.exp(-dt / (this.steady ? 0.03 : 0.008)), soft = 1 - Math.exp(-dt / 0.003);
    const TAPS = 8;
    for (let i = 0; i < frames; i++) {
      this.speed += (wanted - this.speed) * ease;
      let next = this.at + this.speed * dt;
      if (!this.loop && (next < 0 || next > this.length)) { next = Math.max(0, Math.min(this.length, next)); this.speed = 0; }
      if (this.jump !== null) {
        this.fade = Math.max(0, this.fade - dt / 0.005);
        if (this.fade === 0) {
          this.line += this.jump - this.goal;
          next = this.at = this.goal = this.jump;
          this.jump = null;
          this.bias = 0;
        }
      } else if (this.fade < 1) this.fade = Math.min(1, this.fade + dt / 0.005);
      // a needle that stands still makes no sound
      this.level += (Math.min(1, Math.abs(this.speed) / 0.06) - this.level) * soft;
      const fast = Math.max(0, Math.min(1, (Math.abs(this.speed) - 1.3) / 0.5));  // average, or it would hiss
      for (let c = 0; c < out.length; c++) {
        const track = this.tracks[Math.min(c, this.tracks.length - 1)];
        let v = 0;
        if (this.length) {
          if (fast < 1) v = (1 - fast) * this.sample(track, next * this.scale);
          if (fast > 0) {
            let sum = 0;
            for (let k = 0; k < TAPS; k++) sum += this.sample(track, (this.at + (next - this.at) * (k + 1) / TAPS) * this.scale);
            v += fast * sum / TAPS;
          }
        }
        out[c][i] = v * this.level * this.fade;
      }
      this.at = next;
    }
    if (this.loop && this.length && (this.at >= this.length || this.at < 0)) {  // both numbers stay small
      const rounds = Math.floor(this.at / this.length) * this.length;
      this.at -= rounds;
      this.goal -= rounds;
      this.line -= rounds;
    }
  }
}

if (typeof registerProcessor === 'function') {
  registerProcessor('turntable', class extends AudioWorkletProcessor {
    constructor() {
      super();
      this.table = new Turntable(sampleRate);
      this.blocks = 0;
      this.port.onmessage = ({ data }) => {
        const t = this.table;
        if (data.turn) t.turn(...data.turn, currentTime);
        else if (data.tracks) t.load(data.tracks, data.rate, data.loop);
        else if ('seek' in data) t.seek(data.seek);
        else if ('loop' in data) t.loop = data.loop;
        else if ('perTurn' in data) { t.perDegree = data.perTurn / 360; t.steady = false; }
      };
    }
    process(inputs, [out]) {
      this.table.render(out, currentTime);
      if (++this.blocks % 12 === 0) this.port.postMessage([this.table.at, this.table.speed, this.table.level]);
      return true;
    }
  });
}
