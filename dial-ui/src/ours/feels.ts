// foc-knob: feels of ours that Detent Dial does not have. Like toys.ts: small state machines that watch the knob
// and answer with profiles, triggers and a force. Time and the Mac come in from outside, so they run in a test.
import type {Toy, ToyIO} from '../demo/toys'
import {makeProfile, shapes, type State} from '../lib'

const DEG = Math.PI / 180
const TURN = 2 * Math.PI
const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v))
const mod = (a: number, n: number) => ((a % n) + n) % n
const ends = {bounded: true, softEnds: false, endStiffness: 20, endDamping: 0.1, endImpact: 0.35}

const SERVO_VISCOUS = 0.04
/**
 * Turns the knob to where the page wants it, with the host force. The damping is the knob's own (the profile
 * needs SERVO_VISCOUS), so the few ms on the way do no harm. A hand is stronger.
 */
export class Servo {
	aim = 0
	private last = 0
	private sent = 0
	private lean = 0 // builds up while friction keeps it from arriving
	constructor(private io: ToyIO, private most = 0.3) {}
	reset(at: number) {
		this.aim = at
		this.lean = 0
		this.last = this.io.now()
	}
	/** Towards `target`, no faster than `speed` rad/s. */
	to(target: number, s: State, speed = 6) {
		const t = this.io.now()
		const dt = clamp((t - this.last) / 1000, 0, 0.05)
		this.last = t
		const step = clamp(target - this.aim, -speed * dt, speed * dt)
		this.aim += step
		const error = this.aim - s.rawAngle
		if (Math.abs(error) > 20 * DEG || error * this.lean < 0) this.lean = 0
		else if (Math.abs(error) > DEG && Math.abs(s.velocity) < 1) this.lean = clamp(this.lean + 2 * error * dt, -0.06, 0.06)
		if (t - this.sent < 5) return
		this.sent = t
		const pace = dt > 0 ? step / dt : 0
		const force = 1.1 * error + (SERVO_VISCOUS + 0.009) * pace + 0.05 * Math.tanh(error / (2 * DEG)) + 0.05 * Math.tanh(pace) + this.lean
		this.io.setForce(clamp(force, -this.most, this.most), 150)
	}
}
const guided = {viscous: SERVO_VISCOUS}

// ---------------------------------------------------------------- a volume, 0..100 in steps of 2

export interface Level {
	get(): Promise<number | null>
	set(percent: number): void
}
const VOLUME_STEP = 5.4 * DEG
/** The knob is first set to the present volume, and only movements after that count, so it never jumps. */
export function volumeFeel(io: ToyIO, level: Level, full = 100): Toy {
	const step = full / 50
	let index: number | null = null
	let moved = 0
	let asked = 0
	let round = 0
	const set = (percent: number) => {
		index = Math.round(percent / step)
		moved = io.now()
		toy.text = `${index * step}%`
		toy.level = index / 50
		io.setProfile(
			makeProfile({...ends, minAngle: 0, maxAngle: 50 * VOLUME_STEP, period: VOLUME_STEP, strength: 0.35, energy: shapes.sine, clickAmp: 0.12, clickMs: 3, viscous: 0.006, initialAngle: index * VOLUME_STEP})
		)
	}
	const look = async () => {
		const mine = ++round
		asked = io.now()
		const now = await level.get().catch(() => null)
		if (mine !== round) return
		if (now === null) toy.detail = index === null ? '音量を変えられない' : ''
		else if (index === null || Math.abs(now - index * step) > step / 2) set(now)
	}
	const toy: Toy = {
		text: '–',
		detail: '',
		picture: 'bar',
		level: 0,
		start() {
			index = null
			io.setTriggers([])
			io.setForce(0)
			void look()
		},
		state(s) {
			const t = io.now()
			// just after a new position the states are still those of the old one
			if (index !== null && t - moved > 300 && s.index !== index) {
				index = clamp(s.index, 0, 50)
				moved = t - 299
				round++ // an answer on its way is out of date
				level.set(index * step)
				toy.text = `${index * step}%`
				toy.level = index / 50
				asked = t
			} else if (t - asked > (index === null ? 2000 : 700)) void look() // changed on the keyboard?
		},
	}
	return toy
}

// ---------------------------------------------------------------- scrolling

export const scrolling = {perTurn: 1200, back: false}
export function scrollFeel(io: ToyIO, scroll: (pixels: number) => void): Toy {
	let angle: number | null = null
	let waiting = 0
	let sent = 0
	const toy: Toy = {
		text: '0 px',
		detail: '',
		start() {
			angle = null
			waiting = 0
			io.setTriggers([])
			io.setForce(0)
			io.setProfile(makeProfile({initialAngle: 0, period: 10 * DEG, strength: 0.18, energy: shapes.sine, viscous: 0.006, fadeSpeed: 12}))
		},
		state(s) {
			const step = angle === null ? 0 : s.rawAngle - angle
			angle = s.rawAngle
			if (Math.abs(step) < 1.5) waiting += (step / TURN) * scrolling.perTurn * (scrolling.back ? -1 : 1)
			const t = io.now()
			if (t - sent < 16) return
			const pixels = Math.trunc(waiting * 0.5) || Math.trunc(waiting) // spread over some 30 ms
			if (!pixels) return
			sent = t
			waiting -= pixels
			toy.text = `${Math.abs(pixels)} px`
			scroll(pixels)
		},
	}
	return toy
}

// ---------------------------------------------------------------- the record of scratch

export interface Deck {
	/** Seconds of music in one turn. */
	seconds(): number
	spinning(): boolean
	/** Every 10 ms: how far it has turned (degrees), and the knob's clock (ms). */
	turn(degrees: number, ms: number): void
	text(): string
	stop(): void
}
// 0.12 was not enough to start this motor out of standstill, 0.16 is.
const platter = (speed: number, first: boolean, pull = 0.2) =>
	makeProfile({initialAngle: first ? 0 : NaN, driveSpeed: speed, driveTorque: speed ? pull : 0, flyCoupling: 0.1, viscous: Math.abs(speed) > 20 ? 0 : 0.005}) // fast, it would only brake
export function scratchFeel(io: ToyIO, deck: Deck): Toy {
	let speed = NaN
	let last = -Infinity
	const drive = (first: boolean) => {
		const wanted = deck.spinning() ? TURN / deck.seconds() : 0
		if (wanted === speed) return
		speed = wanted
		io.setProfile(platter(speed, first))
	}
	return {
		get text() {
			return deck.text()
		},
		detail: '',
		start() {
			speed = NaN
			last = -Infinity
			io.setTriggers([])
			io.setForce(0)
			drive(true)
		},
		state(s) {
			drive(false)
			if (s.millis - last < 9.5 && s.millis >= last) return
			last = s.millis
			deck.turn(s.rawAngle / DEG, s.millis)
		},
		stop: () => deck.stop(),
	}
}

// ---------------------------------------------------------------- turning by itself, while the motor plays

export interface Spin {
	/** Turns a minute, negative = anticlockwise. */
	rpm: number
}
export function spinFeel(io: ToyIO, spin: Spin): Toy {
	let set = NaN
	const drive = (first: boolean) => {
		if (spin.rpm === set) return
		set = spin.rpm
		io.setProfile(platter((set * TURN) / 60, first, 0.3))
	}
	const toy: Toy = {
		text: '',
		detail: '',
		start() {
			set = NaN
			io.setTriggers([])
			io.setForce(0)
			drive(true)
		},
		state(s) {
			drive(false)
			toy.text = `${Math.abs((s.velocity * 60) / TURN).toFixed(0)} rpm`
		},
	}
	return toy
}

// ---------------------------------------------------------------- a record of the Music app

export interface Track {
	state: string
	position?: number
	length?: number
	name?: string
	artist?: string
}
/** While a song plays the knob turns. Holding it pauses the song, turning it moves the song, letting go plays on. */
export function recordFeel(io: ToyIO, seconds: () => number, ask: (line: string) => Promise<Track>, show: (t: Track, held: boolean) => void): Toy {
	let track: Track = {state: '?'}
	let speed = NaN
	let angle: number | null = null
	let last = 0
	let settle = 0
	let base = 0 // the song's place at time `asked`
	let asked = -Infinity
	let sought = 0
	let off = 0 // seconds the song should still be moved by
	let smooth = 0
	let still: number | null = null
	let playing = false
	let held = false
	let busy = false
	let over = false
	const talk = async (line: string) => {
		busy = true
		try {
			const reply = await ask(line)
			if (over) return
			track = {...(line === '?' ? {} : track), ...reply}
			asked = io.now()
			base = reply.position ?? 0
			const now = reply.state === 'playing' || (held && reply.state === 'paused')
			if (now !== playing) settle = asked + 1000
			playing = now
		} catch {
			track = {state: 'error'}
			asked = io.now()
			playing = false
		} finally {
			busy = false
			if (!over) show(track, held)
		}
	}
	const drive = (first: boolean) => {
		const wanted = playing ? TURN / seconds() : 0
		if (wanted === speed) return
		speed = wanted
		settle = Math.max(settle, io.now() + 1000) // the motor needs a moment to come up to speed
		io.setProfile(platter(speed, first))
	}
	const toy: Toy = {
		text: '–',
		detail: '',
		start() {
			speed = NaN
			angle = null
			off = 0
			io.setTriggers([])
			io.setForce(0)
			drive(true)
		},
		state(s) {
			const t = io.now()
			drive(false)
			const step = angle === null ? 0 : s.rawAngle - angle
			const dt = clamp((t - last) / 1000, 0, 0.1)
			angle = s.rawAngle
			last = t
			smooth += (s.velocity - smooth) * (dt / (0.05 + dt))
			const song = base + (playing && !held ? (t - asked) / 1000 : 0)
			toy.text = track.length ? `${Math.floor(song / 60)}:${String(Math.floor(song % 60)).padStart(2, '0')}` : '–'
			toy.detail = track.name ?? ''
			if (t >= settle && track.length && Math.abs(step) < 1.5) {
				off += (step / TURN) * seconds()
				if (playing) {
					if (Math.abs(smooth) > 0.3 * speed) still = null
					else still ??= t
					const hold = still !== null && t - still > 150
					if (hold !== held && !busy) {
						held = hold
						off = 0
						return void talk(held ? 'pause' : 'play')
					}
					if (!held) {
						off -= dt
						// at its own speed there are only small measuring errors
						if (Math.abs(smooth - speed) < 0.2 * speed && Math.abs(off) < 0.5) off *= 1 - 5 * dt
					}
				}
				if (Math.abs(off) > (playing && !held ? 0.3 : 0.1) && t - sought > 100 && !busy) {
					sought = t
					const to = clamp(song + off, 0, track.length - 0.5)
					off = 0
					return void talk(`seek ${to.toFixed(3)}`)
				}
			} else off = 0
			if (!busy && t - asked > 500) void talk('?')
		},
		stop() {
			over = true
			if (held) ask('play').catch(() => {})
		},
	}
	return toy
}

// ---------------------------------------------------------------- a timer that keeps real time

export interface Timer extends Toy {
	set(minutes: number): void
	readonly left: number // s
}
const MINUTE = 6 * DEG
/** Wound up to an hour, it goes back at the speed of time. Turn it again at any moment to change it. */
export function timerFeel(io: ToyIO, rung: () => void): Timer {
	let until: number | null = null
	let quiet: number | null = null
	let hand: number | null = null
	let arrived = false // before that, being far off does not mean a hand
	let alarm = 0
	let next = 0
	let first = true
	let wanted: number | null = null
	const servo = new Servo(io)
	const wind = () => {
		until = null
		quiet = hand = null
		io.setForce(0)
		io.setProfile(makeProfile({...ends, minAngle: 0, maxAngle: 60 * MINUTE, period: MINUTE, strength: 0.35, energy: shapes.sine, clickAmp: 0.15, clickMs: 3, viscous: 0.008, initialAngle: first ? 0 : NaN}))
		first = false
	}
	const run = (minutes: number, from: number) => {
		until = io.now() + minutes * 60000
		hand = null
		arrived = false
		alarm = 0
		servo.reset(from)
		io.setProfile(makeProfile({...ends, ...guided, minAngle: 0, maxAngle: 60 * MINUTE, initialAngle: NaN}))
	}
	const toy: Timer = {
		text: '0:00',
		detail: '',
		picture: 'bar',
		level: 0,
		left: 0,
		start() {
			io.setTriggers([])
			first = true
			const left = until === null ? 0 : (until - io.now()) / 60000
			wind()
			if (left > 0) wanted = left // the board came back: go on
		},
		set(minutes) {
			wanted = minutes
		},
		state(s) {
			const t = io.now()
			if (wanted !== null) {
				run(wanted, s.rawAngle)
				wanted = null
				return
			}
			let left = 0
			if (until === null) {
				left = Math.max(0, Math.round(s.angle / MINUTE))
				if (left > 0) alarm = 0
				if (left === 0 || Math.abs(s.velocity) > 0.3) quiet = null
				else if (t - (quiet ??= t) > 700) run(left, s.rawAngle)
				if (alarm && t >= next) {
					next = t + 160
					alarm--
					io.pulse(0.45, 12)
				}
			} else {
				left = Math.max(0, (until - t) / 60000)
				servo.to(left * MINUTE, s)
				const there = Math.abs(servo.aim - left * MINUTE) < 0.5 * DEG
				if (there && Math.abs(s.rawAngle - servo.aim) < 3 * DEG) arrived = true
				if (there && arrived && Math.abs(s.rawAngle - servo.aim) > 5 * DEG) {
					if (t - (hand ??= t) > 120) wind()
				} else hand = null
				if (left === 0) {
					wind()
					alarm = 18
					rung()
				}
			}
			;(toy as {left: number}).left = left * 60
			const total = Math.ceil(left * 60)
			toy.text = `${Math.floor(total / 60)}:${String(total % 60).padStart(2, '0')}`
			toy.detail = alarm ? '時間！' : ''
			toy.level = left / 60
		},
	}
	return toy
}

// ---------------------------------------------------------------- moved by the page: clock, page, replay

export type MotionMode = 'second' | 'minute' | 'page' | 'record' | 'play'
export const STEP = 40 // ms between the points of a recording
export const LONGEST = 20000 // ms
export interface Motion extends Toy {
	mode: MotionMode
	setMode(m: MotionMode): void
	/** From here on, what the knob points to is twelve o'clock. */
	align(): void
	/** Where the page wants it, rad. */
	aim: number
	/** One angle (rad) every 40 ms, from 0. */
	points: number[]
	readonly recording: boolean
	loop: boolean
}
export function motionFeel(io: ToyIO, begin: MotionMode, time: () => Date, changed: () => void): Motion {
	const servo = new Servo(io)
	let noon = 0
	let toNoon = false
	let from: {angle: number; t: number} | null = null
	let fresh = true
	const free = () => makeProfile({initialAngle: fresh ? 0 : NaN})
	const held = () => makeProfile({initialAngle: fresh ? 0 : NaN, ...guided})
	const setMode = (m: MotionMode) => {
		toy.mode = m
		from = null
		if (m === 'record') toy.points = []
		io.setForce(0)
		io.setProfile(m === 'record' ? free() : held())
		fresh = false
		servoSet = false
		changed()
	}
	let servoSet = false
	const endRecording = () => {
		const p = toy.points
		let end = p.length
		while (end > 2 && Math.abs(p[end - 2] - p[p.length - 1]) < DEG) end-- // the still end
		toy.points = end < 8 ? [] : p.slice(0, end)
		setMode('page')
	}
	const toy: Motion = {
		mode: begin,
		aim: 0,
		points: [],
		loop: true,
		text: '',
		detail: '',
		get recording() {
			return toy.mode === 'record'
		},
		start() {
			fresh = true
			noon = 0
			io.setTriggers([])
			setMode(toy.mode)
		},
		setMode(m) {
			if (toy.mode === 'record' && m !== 'record') {
				const p = toy.points
				endRecording()
				if (m === 'page' || !p.length) return
			}
			setMode(m)
		},
		align() {
			toNoon = true
		},
		state(s) {
			const t = io.now()
			if (!servoSet) {
				servoSet = true
				servo.reset(s.rawAngle)
				toy.aim = s.rawAngle
			}
			if (toNoon) {
				toNoon = false
				noon = s.rawAngle
			}
			if (toy.mode === 'second' || toy.mode === 'minute') {
				const now = time()
				const part = toy.mode === 'second' ? now.getSeconds() / 60 : (now.getMinutes() + now.getSeconds() / 60) / 60
				const angle = noon + part * TURN
				toy.text = `${now.getHours()}:${String(now.getMinutes()).padStart(2, '0')}:${String(now.getSeconds()).padStart(2, '0')}`
				toy.detail = toy.mode === 'second' ? '秒針' : '分針'
				// the short way round, from where it is
				servo.to(angle + Math.round((servo.aim - angle) / TURN) * TURN, s)
			} else if (toy.mode === 'page') {
				servo.to(toy.aim, s, 10)
				toy.text = `${Math.round(mod(toy.aim / DEG, 360)) % 360}°`
				toy.detail = ''
			} else if (toy.mode === 'record') {
				from ??= {angle: s.rawAngle, t: -1}
				const moved = s.rawAngle - from.angle
				if (from.t < 0) {
					toy.text = '待っている'
					toy.detail = '動かすと始まる'
					if (Math.abs(moved) < DEG) return
					from.t = t
				}
				while (toy.points.length * STEP <= t - from.t) toy.points.push(moved)
				toy.text = `${((t - from.t) / 1000).toFixed(1)} s`
				toy.detail = '記録中'
				if (t - from.t >= LONGEST) endRecording()
			} else {
				const p = toy.points
				if (p.length < 2) return setMode('page')
				from ??= {angle: s.rawAngle, t}
				const length = (p.length - 1) * STEP
				const back = toy.loop ? Math.max(300, (Math.abs(p[p.length - 1]) / 5) * 1000) : 0
				let at = t - from.t
				if (at >= length + back) {
					if (!toy.loop) return setMode('page')
					from.t = t
					at = 0
				}
				let angle: number
				if (at <= length) {
					const i = Math.min(p.length - 2, Math.floor(at / STEP))
					angle = p[i] + (p[i + 1] - p[i]) * (at / STEP - i)
				} else angle = (p[p.length - 1] * (1 + Math.cos((Math.PI * (at - length)) / back))) / 2 // softly back
				servo.to(from.angle + angle, s, 30)
				toy.text = `${(Math.min(at, length) / 1000).toFixed(1)} s`
				toy.detail = '再生中'
			}
		},
	}
	return toy
}

// ---------------------------------------------------------------- safe

export interface Safe extends Toy {
	begin(): void
	readonly opened: number
	readonly began: number | null
	/** ms it took, once open. */
	readonly took: number | null
}
export const SAFE_NUMBERS = 100
export const SAFE_LOCKS = 3
/** Three numbers to find by touch: one of the hundred clicks is stronger. Stay on it for a second. */
export function safeFeel(io: ToyIO, opened: (n: number, ms: number) => void): Safe {
	const PITCH = TURN / SAFE_NUMBERS
	let found: number[] = []
	let secret: number | null = null
	let began: number | null = null
	let took: number | null = null
	let at = 0
	let still = 0
	let start = false
	const gap = (a: number, b: number) => Math.min(mod(a - b, SAFE_NUMBERS), mod(b - a, SAFE_NUMBERS))
	const hide = () => {
		do secret = Math.floor(io.random() * SAFE_NUMBERS)
		while ([at, ...found].some(n => gap(n, secret!) < 12))
		io.setTriggers([{angle: secret * PITCH, period: TURN, amplitude: 0.3, durationMs: 5}])
	}
	return {
		get text() {
			return String(at)
		},
		get detail() {
			return secret === null ? '' : `${found.length + 1}つ目を探す`
		},
		get opened() {
			return found.length
		},
		get began() {
			return began
		},
		get took() {
			return took
		},
		start() {
			found = []
			secret = began = took = null
			io.setForce(0)
			io.setTriggers([])
			io.setProfile(makeProfile({initialAngle: 0, period: PITCH, strength: 0.25, energy: shapes.sine, clickAmp: 0.1, clickMs: 3, viscous: 0.012}))
		},
		begin() {
			start = true
		},
		state(s) {
			const t = io.now()
			const n = mod(s.index, SAFE_NUMBERS)
			if (n !== at) {
				at = n
				still = t
			}
			if (start) {
				start = false
				found = []
				took = null
				began = still = t
				hide()
			}
			if (secret === null || at !== secret || t - still < 1000) return
			found.push(secret)
			io.pulse(0.5, 14)
			if (found.length < SAFE_LOCKS) hide()
			else {
				secret = null
				took = t - began!
				io.setTriggers([])
			}
			opened(found.length, t - began!)
		},
	}
}
