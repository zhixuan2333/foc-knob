// foc-knob: the measurement that evens the motor out. It plays a hiss with all pitches in it, as in music (single
// quiet tones get stuck in the friction), hears it with the microphone and turns the difference into a filter.
import {ask, load, save} from './helper'
import {playTest, stop} from './player'

const RATE = 20000, SIZE = 1 << 17, WINDOW = 2048  // 6.6 s
export const PITCHES = Array.from({length: 56}, (_, i) => Math.round(250 * (8800 / 250) ** (i / 55)))
const useful = (i: number) => PITCHES[i] >= 330 && PITCHES[i] <= 7500
const mean = (list: number[]) => list.reduce((a, b) => a + b, 0) / list.length
const spread = (levels: number[]) => {
	const l = levels.filter((_, i) => useful(i)), m = mean(l)
	return Math.sqrt(mean(l.map(v => (v - m) ** 2)))
}

function fft(re: Float64Array, im: Float64Array) {	// in place; the size is a power of two
	const n = re.length;
	for (let i = 1, j = 0; i < n; i++) {
		let bit = n >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) { [re[i], re[j]] = [re[j], re[i]]; [im[i], im[j]] = [im[j], im[i]]; }
	}
	for (let half = 1; half < n; half *= 2) for (let k = 0; k < half; k++) {
		const c = Math.cos(Math.PI * k / half), s = -Math.sin(Math.PI * k / half);
		for (let a = k; a < n; a += 2 * half) {
			const b = a + half, r = re[b] * c - im[b] * s, i = re[b] * s + im[b] * c;
			re[b] = re[a] - r; im[b] = im[a] - i; re[a] += r; im[a] += i;
		}
	}
}
function gainAt(gains: number[], hz: number) {
	const at = Math.max(0, Math.min(PITCHES.length - 1, Math.log(hz / PITCHES[0]) / Math.log(PITCHES[PITCHES.length - 1] / PITCHES[0]) * (PITCHES.length - 1)));
	const i = Math.min(PITCHES.length - 2, Math.floor(at));
	return gains[i] + (gains[i + 1] - gains[i]) * (at - i);
}
export function hiss(gains: number[]) {	// as loud in every octave
	const re = new Float64Array(SIZE), im = new Float64Array(SIZE);
	for (let k = Math.round(230 * SIZE / RATE); k < 9300 * SIZE / RATE; k++) {
		const hz = k * RATE / SIZE, size = 10 ** (gainAt(gains, hz) / 20) / Math.sqrt(hz), turn = 2 * Math.PI * Math.random();
		re[k] = size * Math.cos(turn); im[k] = size * Math.sin(turn);
	}
	fft(re, im);
	const rms = Math.sqrt(re.reduce((a, v) => a + v * v, 0) / SIZE);
	return Int16Array.from(re, v => 32767 * Math.max(-0.95, Math.min(0.95, 0.38 * v / rms)));
}
export function listen(x: Float32Array, sent: Int16Array) {	// for every pitch: how loud it arrives (dB), and which part of it is not noise
	const n = 2 * SIZE, a = [new Float64Array(n), new Float64Array(n)], b = [new Float64Array(n), new Float64Array(n)];
	a[0].set(sent); b[0].set(x.subarray(0, n));
	fft(a[0], a[1]); fft(b[0], b[1]);
	const re = new Float64Array(n), im = new Float64Array(n);	// where both fit best
	for (let k = 0; k < n; k++) { re[k] = a[0][k] * b[0][k] + a[1][k] * b[1][k]; im[k] = a[0][k] * b[1][k] - a[1][k] * b[0][k]; }
	fft(im, re);	// swapped: backwards
	let start = 0;
	for (let i = 0; i < 2 * RATE; i++) if (Math.abs(re[i]) > Math.abs(re[start])) start = i;
	start = Math.max(0, start - 20);
	const bins = WINDOW / 2, both = new Float64Array(bins), went = new Float64Array(bins), came = new Float64Array(bins), GROUP = 8;
	let cr = new Float64Array(bins), ci = new Float64Array(bins);
	for (let w = 0, at = 0; at + WINDOW <= SIZE; w++, at += WINDOW / 2) {
		const pr = new Float64Array(WINDOW), pi = new Float64Array(WINDOW), qr = new Float64Array(WINDOW), qi = new Float64Array(WINDOW);
		for (let i = 0; i < WINDOW; i++) {
			const h = 0.5 - 0.5 * Math.cos(2 * Math.PI * i / WINDOW);
			pr[i] = h * sent[at + i] / 32768; qr[i] = h * (x[start + at + i] || 0);
		}
		fft(pr, pi); fft(qr, qi);
		for (let k = 0; k < bins; k++) {
			cr[k] += pr[k] * qr[k] + pi[k] * qi[k]; ci[k] += pr[k] * qi[k] - pi[k] * qr[k];
			went[k] += pr[k] ** 2 + pi[k] ** 2; came[k] += qr[k] ** 2 + qi[k] ** 2;
		}
		if (w % GROUP === GROUP - 1) {	// short groups, because the clocks of motor and microphone drift apart
			for (let k = 0; k < bins; k++) both[k] += Math.hypot(cr[k], ci[k]);
			cr = new Float64Array(bins); ci = new Float64Array(bins);
		}
	}
	const width = (PITCHES[1] / PITCHES[0]) ** 0.75, levels: number[] = [], clear: number[] = [];
	for (const hz of PITCHES) {
		let power = 0, part = 0, all = 0, count = 0;
		for (let k = Math.floor(hz / width * WINDOW / RATE); k <= Math.ceil(hz * width * WINDOW / RATE) && k < bins; k++) {
			power += (both[k] / went[k]) ** 2; part += both[k] ** 2 / went[k]; all += came[k]; count++;
		}
		levels.push(10 * Math.log10(power / count + 1e-12)); clear.push(part / (all + 1e-12));
	}
	return { levels, clear, start: start / RATE };
}

export async function microphone() {
	return navigator.mediaDevices.getUserMedia({audio: {echoCancellation: false, noiseSuppression: false, autoGainControl: false}}).catch(() => {
		throw new Error('マイクを使えなかった。ブラウザと macOS の許可を確かめて')
	})
}
/** Calls `hear` with every `size` samples (20000 a second) of the microphone. */
export async function openEar(stream: MediaStream, size: number, hear: (samples: Float32Array) => void) {
	const context = new AudioContext({sampleRate: RATE})
	const code = `registerProcessor('ear', class extends AudioWorkletProcessor {
		constructor() { super(); this.kept = new Float32Array(${size}); this.n = 0 }
		process([[x]]) { if (x) for (const v of x) { this.kept[this.n++] = v; if (this.n === ${size}) { this.port.postMessage(this.kept.slice()); this.n = 0 } } return true } })`
	const url = URL.createObjectURL(new Blob([code], {type: 'text/javascript'}))
	await context.audioWorklet.addModule(url)
	URL.revokeObjectURL(url)
	const ear = new AudioWorkletNode(context, 'ear')
	ear.port.onmessage = e => hear(e.data)
	context.createMediaStreamSource(stream).connect(ear)
	return context
}

/** About 20 s. Returns what to tell the person. */
export async function calibrateSound(tell: (text: string) => void): Promise<string> {
	stop()
	const stream = await microphone()
	let parts: Float32Array[] = []
	const context = await openEar(stream, 128, x => parts.push(x))
	try {
		const once = async (gains: number[], text: string) => {
			const sent = hiss(gains)
			const began = performance.now()
			const clock = setInterval(() => tell(`${text} あと ${Math.max(0, Math.ceil(SIZE / RATE + 1 - (performance.now() - began) / 1000))} 秒。触らないで`), 200)
			parts = []
			try {
				await playTest(sent)
				await new Promise(r => setTimeout(r, 700)) // what is still on the board
			} finally {
				clearInterval(clock)
			}
			const x = new Float32Array(2 * SIZE)
			parts.slice(0, (2 * SIZE) / 128).forEach((p, i) => x.set(p, i * 128))
			return listen(x, sent)
		}
		const first = await once(PITCHES.map(() => 0), '測っている。')
		const levels = first.levels
		if (first.clear.filter((v, i) => useful(i) && v > 0.05).length < PITCHES.length / 2) return '音がよく聞こえなかった。部屋を静かにするか、モーターを Mac の近くに置いて'
		const smooth = levels.map((v, i) => (levels[Math.max(0, i - 1)] + 2 * v + levels[Math.min(levels.length - 1, i + 1)]) / 4)
		const middle = mean(smooth.filter((_, i) => useful(i)))
		const earlier = load<number | null>('loudness', null)
		const more = earlier === null ? '' : `大きさは前に測ったときより ${middle > earlier ? '+' : ''}${(middle - earlier).toFixed(1)} dB`
		save('loudness', middle)
		const gains = smooth.map((v, i) => Math.max(-10, Math.min(PITCHES[i] < 300 ? 3 : 10, middle - v)))
		const second = await once(gains, '直した音を確かめている。')
		const was = spread(levels), is = spread(second.levels.map((v, i) => v + gains[i]))
		if (is > was - 0.3) return `でこぼこは ±${was.toFixed(1)} dB で、直しても減らなかったので前のままにした。${more}`
		await ask('eq', PITCHES.map((hz, i) => [hz, +gains[i].toFixed(1)]))
		return `できた。音の大きさのでこぼこ ±${was.toFixed(1)} → ±${is.toFixed(1)} dB。${more}`
	} finally {
		stream.getTracks().forEach(t => t.stop())
		void context.close()
	}
}
