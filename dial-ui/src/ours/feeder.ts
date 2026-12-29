// foc-knob: keeps the board supplied with sound. No DOM and no timers here: `pump` is called for every report of
// the board (50 a second), which also works in a page that is not in front, where timers hardly run.
import {SOUND_CHUNK, SOUND_HZ, type SoundState} from '../lib/protocol'

/** `count` samples (-1..1) or fewer, nothing for now (empty), or null: the end. */
export type Source = (count: number) => Float32Array | null

const LINE = 92160 // bytes a second
const MARGIN = 100 // samples of room that are left

export class Feeder {
	private report: SoundState | null = null
	private reportAt = 0
	/** Sound on its way: when it reaches the board, and how much. */
	private travelling: [number, number][] = []
	private lineFree = 0
	private began = 0
	private everWaited = false
	/** The board starts only with half of its room full. Until then nothing leaves it. */
	private playing = false
	private firstShortage = -1
	private source: Source | null = null
	private level = 0
	private goal = 1024
	private tail = 0
	/** Samples taken from the source. */
	taken = 0
	/** 1 = as it is; up to 2, which is some 10 dB louder. */
	volume = 1
	private held = 1 // turned down for peaks that would not fit

	constructor(
		private send: (samples: Int16Array) => void,
		private now: () => number, // ms
		private ended: (why: 'end' | 'silent') => void
	) {}

	get running() {
		return this.source !== null
	}
	/** How often the board ran out since the start. */
	get gaps() {
		return this.report && this.firstShortage >= 0 ? (this.report.shortages - this.firstShortage) & 0xffff : 0
	}
	/** Samples that are not heard yet. */
	get waiting() {
		const now = this.now()
		const played = this.playing && this.report && this.report.waiting > 0 ? ((now - this.reportAt) / 1000) * SOUND_HZ : 0
		return Math.max(0, (this.report?.waiting ?? 0) - played) + this.travelling.reduce((sum, [, n]) => sum + n, 0)
	}

	/** `goal`: how many samples to keep on the board; fewer = quicker, but at least the 512 it starts with. */
	start(source: Source, goal = 1024) {
		this.source = source
		this.goal = goal
		this.report = null
		this.travelling = []
		this.began = this.now()
		this.lineFree = 0
		this.everWaited = this.playing = false
		this.firstShortage = -1
		this.taken = 0
		this.tail = SOUND_HZ / 10 // silence behind the end, so that a short sound gets the board going
		this.level = this.volume
		this.held = 1
		this.pump()
	}
	stop() {
		this.source = null
	}

	heard(s: SoundState) {
		const now = this.now()
		if (s.waiting >= s.room / 2 || s.waiting < (this.report?.waiting ?? 0)) this.playing = s.waiting > 0
		this.report = s
		this.reportAt = now
		this.travelling = this.travelling.filter(([at]) => at > now)
		if (s.waiting > 0) this.everWaited = true
		if (this.firstShortage < 0) this.firstShortage = s.shortages
		this.pump()
	}

	pump() {
		const now = this.now()
		if (!this.source) return
		// A board whose motor is off throws the sound away.
		if (!this.everWaited && this.taken > 0 && now - this.began > 1500) {
			this.source = null
			return this.ended('silent')
		}
		const goal = Math.min(this.goal, this.report?.room ?? 1024) - MARGIN
		while (this.waiting + SOUND_CHUNK <= goal) {
			let part = this.source(SOUND_CHUNK)
			if (part === null) {
				if (this.tail <= 0) {
					this.source = null
					return this.ended('end')
				}
				part = new Float32Array(SOUND_CHUNK)
				this.tail -= SOUND_CHUNK
			} else this.taken += part.length
			if (!part.length) return
			this.lineFree = Math.max(this.lineFree, now) + ((part.length * 2 + 6) / LINE) * 1000
			this.travelling.push([this.lineFree + 2, part.length])
			const from = this.level
			// The volume moves evenly to a new value. Half way sounds like half.
			this.level += Math.max(-0.03, Math.min(0.03, this.volume - from))
			const step = (this.level - from) / part.length
			// Above 1 the peaks have to come down again: at once, and slowly back.
			let peak = 0
			for (const v of part) peak = Math.max(peak, Math.abs(v))
			const most = Math.max(from, this.level) ** 1.7
			const was = this.held
			this.held = most > 1 ? Math.min(1, was + 0.004, 0.95 / Math.max(peak * most, 1e-6)) : 1
			const samples = new Int16Array(part.length)
			for (let i = 0; i < part.length; i++) {
				const loud = Math.max(0, from + step * (i + 1)) ** 1.7 * (was + ((this.held - was) * (i + 1)) / part.length)
				let v = part[i] * loud
				if (most > 1 && Math.abs(v) > 0.9) v = Math.sign(v) * (0.9 + 0.1 * Math.tanh((Math.abs(v) - 0.9) / 0.1))
				samples[i] = Math.round(32767 * Math.max(-1, Math.min(1, v)))
			}
			this.send(samples)
		}
	}
}
