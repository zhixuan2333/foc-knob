// foc-knob: two spectrograms on one clock: what was sent to the motor, and what the microphone hears of it. The place
// where both fit best gives the delay; how much better it fits than any other place says whether it is real.
const RATE = 20000, SIZE = 1024, HOP = 400, WIDTH = 300, LOW = 200;	// 20 ms a column, 6 s wide
export const FIRST = Math.round(LOW / RATE * SIZE), ROWS = SIZE / 2 - FIRST, BANDS = 32, LAGS = 60;
const cosine = Float32Array.from({ length: SIZE / 2 }, (_, i) => Math.cos(2 * Math.PI * i / SIZE));
const sine = Float32Array.from({ length: SIZE / 2 }, (_, i) => Math.sin(2 * Math.PI * i / SIZE));
const hann = Float32Array.from({ length: SIZE }, (_, i) => 0.5 - 0.5 * Math.cos(2 * Math.PI * i / SIZE));
const re = new Float32Array(SIZE), im = new Float32Array(SIZE);
function transform(x: Float32Array) {	// dB from LOW up
	for (let i = 0; i < SIZE; i++) {
		let j = 0;
		for (let b = 1, k = i; b < SIZE; b <<= 1, k >>= 1) j = j << 1 | k & 1;
		re[j] = x[i] * hann[i]; im[j] = 0;
	}
	for (let half = 1; half < SIZE; half *= 2) {
		const step = SIZE / 2 / half;
		for (let from = 0; from < SIZE; from += 2 * half) for (let k = 0; k < half; k++) {
			const a = from + k, b = a + half, c = cosine[k * step], s = -sine[k * step];
			const r = re[b] * c - im[b] * s, i = re[b] * s + im[b] * c;
			re[b] = re[a] - r; im[b] = im[a] - i; re[a] += r; im[a] += i;
		}
	}
	return Float32Array.from({ length: ROWS }, (_, k) => 10 * Math.log10(re[FIRST + k] ** 2 + im[FIRST + k] ** 2 + 1e-7));
}
function inBands(column: Float32Array) {
	const sums = new Float32Array(BANDS), counts = new Float32Array(BANDS);
	for (let k = 0; k < ROWS; k++) {
		const b = Math.min(BANDS - 1, Math.floor(Math.log((FIRST + k) / FIRST) / Math.log(SIZE / 2 / FIRST) * BANDS));
		sums[b] += column[k]; counts[b]++;
	}
	return sums.map((v, b) => counts[b] ? v / counts[b] : 0);
}
export {HOP, WIDTH}
export const HEIGHT = ROWS

class Track {
	past = new Float32Array(SIZE)
	columns: Float32Array[] = []
	bands: Float32Array[] = []
	top = -20
	push(samples: Float32Array) {
		this.past.copyWithin(0, HOP)
		this.past.set(samples, SIZE - HOP)
		const column = transform(this.past)
		this.columns.push(column)
		this.bands.push(inBands(column))
		if (this.columns.length > WIDTH + LAGS) {
			this.columns.shift()
			this.bands.shift()
		}
		this.top = Math.max(this.top - 0.05, Math.max(...column), -20)
	}
	/** In the colors of the canvas. `late`: columns, how far this track is ahead of the other. */
	draw(canvas: HTMLCanvasElement, late: number) {
		const context = canvas.getContext('2d')!
		const style = getComputedStyle(canvas)
		const rgb = (color: string) => {
			context.fillStyle = color
			context.fillRect(0, 0, 1, 1)
			return context.getImageData(0, 0, 1, 1).data
		}
		const back = rgb(style.backgroundColor)
		const ink = rgb(style.color)
		const image = context.createImageData(WIDTH, ROWS)
		const end = this.columns.length - late
		for (let x = 0; x < WIDTH; x++) {
			const column = this.columns[end - WIDTH + x]
			for (let y = 0; y < ROWS; y++) {
				const part = column ? Math.max(0, Math.min(1, 1 + (column[ROWS - 1 - y] - this.top) / 50)) ** 1.6 : 0
				const at = 4 * (y * WIDTH + x)
				for (let c = 0; c < 3; c++) image.data[at + c] = back[c] + (ink[c] - back[c]) * part
				image.data[at + 3] = 255
			}
		}
		context.putImageData(image, 0, 0)
	}
}

export class Comparison {
	sent = new Track()
	heard = new Track()
	late = 0
	verdict = ''
	listening = false
	dirty = false
	private waiting: number[] = []
	private flowing = false
	private checked = 0

	start() {
		this.sent = new Track()
		this.heard = new Track()
		this.waiting = []
		this.late = 0
		this.listening = true
		this.verdict = '聞いている…'
	}
	end() {
		this.listening = false
		this.late = 0
		this.verdict = ''
	}
	/** On its way to the board. */
	give(samples: Int16Array) {
		for (const v of samples) this.waiting.push(v / 32768)
		if (this.waiting.length > 10000) this.waiting.splice(0, this.waiting.length - 3000)
		if (!this.listening)
			while (this.waiting.length >= HOP) {
				this.sent.push(Float32Array.from(this.waiting.splice(0, HOP)))
				this.dirty = true
			}
	}
	/** HOP samples of the microphone, whose clock moves both pictures. */
	hear(samples: Float32Array) {
		if (this.waiting.length >= 2000) this.flowing = true // some in hand, because they come in lumps
		if (this.waiting.length < HOP) this.flowing = false
		this.sent.push(this.flowing ? Float32Array.from(this.waiting.splice(0, HOP)) : new Float32Array(HOP))
		this.heard.push(samples)
		this.dirty = true
		if (++this.checked % 25 === 0) this.compare()
	}
	private compare() {
		const n = 220, normal = (bands: Float32Array[]) => {	// louder or softer than usual for that pitch and that moment
			const part = bands.slice(), mean = new Float32Array(BANDS);
			for (const c of part) for (let b = 0; b < BANDS; b++) mean[b] += c[b] / part.length;
			return part.map(c => { const d = c.map((v, b) => v - mean[b]), m = d.reduce((a, v) => a + v, 0) / BANDS; return d.map(v => v - m); });
		};
		if (this.heard.bands.length < n + LAGS) return void (this.verdict = '聞いている…')
		const a = normal(this.sent.bands.slice(-n - LAGS)), b = normal(this.heard.bands.slice(-n - LAGS));
		const fitAt = (x: Float32Array[], y: Float32Array[], lag: number) => {
			let xy = 0, xx = 0, yy = 0;
			for (let i = Math.max(0, -lag); i < x.length && i + lag < y.length; i++) {
				const p = x[i], q = y[i + lag];
				for (let k = 0; k < BANDS; k++) { xy += p[k] * q[k]; xx += p[k] * p[k]; yy += q[k] * q[k]; }
			}
			return xx > 1 && yy > 1 ? xy / Math.sqrt(xx * yy) : 0;
		};
		const fits = Array.from({ length: 2 * LAGS + 1 }, (_, i) => fitAt(a, b, i - LAGS));
		let best = LAGS;	// the motor cannot be heard before it was told
		for (let i = LAGS - 5; i < fits.length; i++) if (fits[i] > fits[best]) best = i;
		// a tune that repeats itself also fits a beat later: only what goes beyond that speaks against the match
		const fit = fits[best], usual = Math.max(0, ...fits.map((v, i) => Math.abs(i - best) > 8 ? v - fit * Math.max(0, fitAt(a, a, i - best)) : 0));
		const sure = fit > 0.15 && fit > 1.5 * usual;
		if (sure) this.late = Math.max(0, best - LAGS);
		this.verdict = sure ? `合っている。一致 ${Math.round(fit * 100)}%` : 'まだ一致が見つからない。音が鳴っていないか、部屋の音に負けている'
	}
}
