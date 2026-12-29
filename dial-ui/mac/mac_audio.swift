// Takes everything this Mac plays and makes it fit for the motor. Started and compiled by mac_audio.py.
//   mac_audio <mute 0|1> <clean 0|1> <eq.json>
// Writes 16 bit samples, 20000 a second, to stdout. "c1" / "c0" on stdin = clean, or loud; when stdin
// closes it ends, and macOS gives the speakers their sound back.
import AudioToolbox
import CoreAudio
import Foundation

setbuf(stdout, nil)
let RATE = 20000
func give(up message: String) -> Never { FileHandle.standardError.write((message + "\n").data(using: .utf8)!); exit(1) }

struct Biquad {
  var b0: Float = 1, b1: Float = 0, b2: Float = 0, a1: Float = 0, a2: Float = 0
  var x1: Float = 0, x2: Float = 0, y1: Float = 0, y2: Float = 0
  enum Kind { case low, high, peak(Float) }
  init(_ kind: Kind, _ hz: Float, _ q: Float) {
    let w = 2 * Float.pi * hz / Float(RATE), c = cos(w), a = sin(w) / (2 * q)
    var a0 = 1 + a
    a1 = -2 * c; a2 = 1 - a
    switch kind {
    case .low: b0 = (1 - c) / 2; b1 = 1 - c; b2 = b0
    case .high: b0 = (1 + c) / 2; b1 = -1 - c; b2 = b0
    case .peak(let db):
      let g = pow(10, db / 40)
      b0 = 1 + a * g; b1 = -2 * c; b2 = 1 - a * g; a0 = 1 + a / g; a2 = 1 - a / g
    }
    b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0
  }
  mutating func run(_ x: Float) -> Float {
    let y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2 + 1e-20
    x2 = x1; x1 = x; y2 = y1; y1 = y
    return y
  }
}

struct Fir {
  let taps: [Float]
  var past: [Float], at = 0
  init(_ t: [Float]) { taps = t; past = [Float](repeating: 0, count: 2 * t.count) }
  mutating func push(_ x: Float) {
    at = at == 0 ? taps.count - 1 : at - 1
    past[at] = x; past[at + taps.count] = x
  }
  func value(_ taps: [Float]) -> Float {
    var sum: Float = 0
    for i in 0..<taps.count { sum += taps[i] * past[at + i] }
    return sum
  }
  func value() -> Float { value(taps) }
}

// The same steps as forMotor() in motor-audio.js, sample by sample.
struct ForMotor {
  static let FINE = 64
  var past: Fir, even: Fir
  var down: [[Float]] = []  // the filter before the rate goes down, for every 64th of a sample
  let rate: Int
  var turn = 0
  var bass = [Biquad(.low, 240, 0.541), Biquad(.low, 240, 1.307)]
  var high = [Biquad(.high, 230, 0.541), Biquad(.high, 230, 1.307)]
  var clear = Biquad(.peak(5), 2800, 0.8)
  var size: Float = 0, power: Float = 0, level: Float = 1
  var ahead = [Float](repeating: 0, count: 120), place = 0
  var clean: Bool

  init(rate: Int, clean: Bool, eq: [Float]) {
    self.rate = rate; self.clean = clean
    let half = max(24, rate / 1000)  // windowed sinc, 8.7 kHz: gone at 10 kHz
    for k in 0...ForMotor.FINE {
      let t = (-half...half).map { i -> Float in
        let at = Float(i) - Float(k) / Float(ForMotor.FINE), x = 2 * Float.pi * 8700 / Float(rate) * at, w = Float.pi * at / Float(half + 1)
        return (abs(x) < 1e-4 ? 1 : sin(x) / x) * (0.42 + 0.5 * cos(w) + 0.08 * cos(2 * w))
      }
      let sum = t.reduce(0, +)
      down.append(t.map { $0 / sum })
    }
    past = Fir(down[0]); even = Fir(eq)
  }
  mutating func run(_ x: Float) -> Int16? {
    past.push(x)
    turn += RATE
    if turn < rate { return nil }
    turn -= rate
    // the moment wanted lies this far before the newest sample, in samples
    let back = Float(turn) / Float(RATE) * Float(ForMotor.FINE), k = min(ForMotor.FINE - 1, Int(back)), part = back - Float(k)
    var v = past.value(down[k]) * (1 - part) + past.value(down[k + 1]) * part
    // The motor plays no bass. Its overtones, made here, let the ear hear it all the same.
    let low = bass[1].run(bass[0].run(v))
    size = max(abs(low), size * 0.9994)
    if size > 1e-5 { v += (clean ? 0.4 : 0.7) * size * tanh(4 * low / size + 0.8) }
    v = clear.run(high[1].run(high[0].run(v)))
    even.push(v)
    v = even.value()
    let p = v * v
    power += (p - power) * (p > power ? 0.005 : clean ? 0.00004 : 0.0002)  // up in 10 ms, down in 250 ms (clean: 1.2 s)
    let rms = sqrt(power)
    // loud: 7 to 1 towards the target. clean: 2 to 1, so that loud and soft stay different
    v *= (clean ? min(12, pow(0.28 / max(rms, 1e-5), 0.5)) : min(30, pow(0.45 / max(rms, 1e-5), 0.85))) * min(1, (rms / 0.002) * (rms / 0.002))
    let out = ahead[place]  // 6 ms later, so that the limiter sees peaks coming
    ahead[place] = v
    place = (place + 1) % ahead.count
    var top: Float = 0
    for a in ahead { top = max(top, abs(a)) }
    let want = min(1, 0.92 / max(1e-6, max(top, abs(out))))
    level += (want - level) * (want < level ? 0.037 : 0.0008)
    v = out * level
    if abs(v) > 0.8 { v = (v < 0 ? -1 : 1) * (0.8 + 0.19 * tanh((abs(v) - 0.8) / 0.19)) }
    return Int16(v * 32767)
  }
}

func property<T: BitwiseCopyable>(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector, _ value: inout T) -> OSStatus {
  var address = AudioObjectPropertyAddress(mSelector: selector, mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
  var size = UInt32(MemoryLayout<T>.size)
  return AudioObjectGetPropertyData(object, &address, 0, nil, &size, &value)
}

struct Correction: Decodable { let taps: [Float] }

let arguments = CommandLine.arguments
guard arguments.count == 4, let file = FileManager.default.contents(atPath: arguments[3]),
      let taps = (try? JSONDecoder().decode(Correction.self, from: file))?.taps, !taps.isEmpty
else { give(up: "bad arguments") }

let tapped = CATapDescription(monoGlobalTapButExcludeProcesses: [])
tapped.name = "foc-knob"
tapped.isPrivate = true
tapped.muteBehavior = arguments[1] == "1" ? .mutedWhenTapped : .unmuted
var tap = AudioObjectID(0), format = AudioStreamBasicDescription(), device = AudioObjectID(0)
guard AudioHardwareCreateProcessTap(tapped, &tap) == 0, property(tap, kAudioTapPropertyFormat, &format) == 0 else { give(up: "no tap") }
let made: [String: Any] = [
  kAudioAggregateDeviceNameKey: "foc-knob", kAudioAggregateDeviceUIDKey: UUID().uuidString, kAudioAggregateDeviceIsPrivateKey: true,
  kAudioAggregateDeviceTapAutoStartKey: false,
  kAudioAggregateDeviceTapListKey: [[kAudioSubTapUIDKey: tapped.uuid.uuidString, kAudioSubTapDriftCompensationKey: true]],
]
guard AudioHardwareCreateAggregateDevice(made as CFDictionary, &device) == 0 else { give(up: "no device") }
var frames: UInt32 = 256  // 5 ms at a time
var address = AudioObjectPropertyAddress(mSelector: kAudioDevicePropertyBufferFrameSize, mScope: kAudioObjectPropertyScopeGlobal, mElement: 0)
AudioObjectSetPropertyData(device, &address, 0, nil, 4, &frames)

_ = fcntl(1, F_SETFL, fcntl(1, F_GETFL) | O_NONBLOCK)  // a server that hangs must not hold up the sound system
signal(SIGPIPE, SIG_DFL)
let queue = DispatchQueue(label: "sound", qos: .userInteractive)
var motor = ForMotor(rate: Int(format.mSampleRate), clean: arguments[2] == "1", eq: taps)
var id: AudioDeviceIOProcID?
let channels = max(1, Int(format.mChannelsPerFrame))
guard AudioDeviceCreateIOProcIDWithBlock(&id, device, queue, { _, input, _, _, _ in
  let buffer = UnsafeMutableAudioBufferListPointer(UnsafeMutablePointer(mutating: input))[0]
  guard let samples = buffer.mData?.assumingMemoryBound(to: Float.self) else { return }
  var out: [Int16] = []
  for i in stride(from: 0, to: Int(buffer.mDataByteSize) / 4, by: channels) { if let v = motor.run(samples[i]) { out.append(v) } }
  _ = write(1, out, 2 * out.count)
}) == 0, AudioDeviceStart(device, id) == 0 else { give(up: "no sound") }

while let line = readLine() {
  if line.hasPrefix("c") { queue.async { motor.clean = line == "c1" } }
}
AudioDeviceStop(device, id)
AudioDeviceDestroyIOProcID(device, id!)
AudioHardwareDestroyAggregateDevice(device)
AudioHardwareDestroyProcessTap(tap)
