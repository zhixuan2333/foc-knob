// foc-knob: our feels (src/ours) on a simulated rotor with the values measured on our motor, with 10 ms on the way
// between the knob and the page, and the sound feeder against a model of the board's buffer.
import {describe, expect, it} from 'vitest'

import type {Toy, ToyIO} from '../src/demo/toys'
import {DetentDial} from '../src/lib/dial'
import {Global, SF, type State} from '../src/lib/protocol'
import {SimulatorTransport} from '../src/lib/simulator'
import {Feeder} from '../src/ours/feeder'
import {SensorWatch} from '../src/ours/sensorWatch'
import {motionFeel, recordFeel, SAFE_NUMBERS, safeFeel, scratchFeel, scrollFeel, scrolling, spinFeel, timerFeel, volumeFeel, type Track} from '../src/ours/feels'

const DEG = Math.PI / 180
const FULL = 0.035

async function rig<T extends Toy>(make: (io: ToyIO) => T, delay = 5, heavy = 1, rub = 1) {
	const rotor = {inertia: (heavy * FULL) / 3828, friction: rub * 0.0776 * FULL, viscous: 0.0093 * FULL, torqueDelay: 0.0005, handMaxTorque: 0.03}
	const sim = new SimulatorTransport({autoRun: false, rotor})
	const dial = new DetentDial({streamHz: 200})
	await dial.connect(sim)
	await dial.setGlobal(Global.TORQUE_LIMIT, 5 / 5.8)
	let t = 0
	let seed = 7
	let chain: Promise<unknown> = Promise.resolve()
	let later: [number, () => void][] = []
	const after = (f: () => void) => void later.push([t + delay, f])
	const io: ToyIO = {
		setProfile: p => after(() => void (chain = chain.then(() => dial.setProfile(p)))),
		setTriggers: l => after(() => void (chain = chain.then(() => dial.setTriggers(l)))),
		pulse: (a, ms) => after(() => void dial.pulse(a, ms)),
		setForce: (f, hold) => after(() => void dial.setForce(f, hold)),
		color: () => '#fff',
		setColor: () => {},
		sound: () => {},
		now: () => t,
		random: () => (seed = (seed * 16807) % 2147483647) / 2147483647,
	}
	const toy = make(io)
	let guard = false
	dial.on('state', s => {
		if (s.flags & SF.RUNAWAY) guard = true
		after(() => toy.state(s))
	})
	const run = async (ms: number, each?: (i: number) => void) => {
		for (let i = 0; i < ms; i += 5) {
			each?.(i)
			sim.step(5)
			t += 5
			const due = later.filter(([at]) => at <= t)
			later = later.filter(([at]) => at > t)
			for (const [, f] of due) f()
			for (let k = 0; k < 8; k++) await Promise.resolve()
		}
	}
	const turn = async (delta: number, speed = 3) => {
		if (!sim.isGrabbed) sim.grab()
		const from = sim.rotorAngle
		const ms = Math.max(5, (Math.abs(delta) / speed) * 1000)
		await run(ms, i => sim.drag(from + (delta * Math.min(ms, i + 5)) / ms))
		await run(100)
	}
	const wobble = async (ms = 1000) => {
		let lo = Infinity
		let hi = -Infinity
		await run(ms, () => {
			lo = Math.min(lo, sim.rotorAngle)
			hi = Math.max(hi, sim.rotorAngle)
		})
		return (hi - lo) / DEG
	}
	toy.start()
	await run(300)
	return {sim, dial, toy, run, turn, wobble, state: () => dial.state as State, ok: () => !guard, now: () => t}
}

describe('foc-knob feels', () => {
	it('volume: starts where the Mac is, follows the knob, and follows the keyboard', async () => {
		let volume = 40
		const set: number[] = []
		const r = await rig(io => volumeFeel(io, {get: async () => volume, set: v => void set.push((volume = v))}))
		expect(r.toy.text).toBe('40%')
		await r.run(1500)
		expect(set).toEqual([])
		await r.turn(5.4 * 5 * DEG)
		r.sim.release()
		await r.run(1500)
		expect(volume).toBeGreaterThanOrEqual(48)
		expect(volume).toBeLessThanOrEqual(52)
		const steps = set.length
		volume = 10
		await r.run(1500)
		expect(r.toy.text).toBe('10%')
		expect(volume).toBe(10)
		expect(set.length).toBe(steps)
		expect(r.ok()).toBe(true)
	})

	it('scroll: one turn is so many pixels, and nothing at rest', async () => {
		let pixels = 0
		const r = await rig(io => scrollFeel(io, n => void (pixels += n)))
		await r.run(1000)
		expect(Math.abs(pixels)).toBeLessThan(5)
		await r.turn(2 * Math.PI, 5)
		expect(Math.abs(pixels - scrolling.perTurn)).toBeLessThan(80)
	})

	for (const delay of [5, 10, 20])
		it(`the clock hand reaches its place and stands still, ${2 * delay} ms there and back`, async () => {
			let seconds = 0
			const r = await rig(io => motionFeel(io, 'second', () => new Date(2026, 0, 1, 12, 0, seconds), () => {}), delay)
			const zero = r.sim.rotorAngle
			seconds = 15
			await r.run(2000)
			expect(Math.abs(r.sim.rotorAngle - zero - 90 * DEG) / DEG).toBeLessThan(3)
			expect(await r.wobble()).toBeLessThan(0.5)
			seconds = 16
			await r.run(400)
			expect(Math.abs(r.sim.rotorAngle - zero - 96 * DEG) / DEG).toBeLessThan(3)
			// a hand wins, and it comes back
			await r.turn(40 * DEG)
			expect((r.sim.rotorAngle - zero) / DEG).toBeGreaterThan(110)
			r.sim.release()
			await r.run(1500)
			expect(Math.abs(r.sim.rotorAngle - zero - 96 * DEG) / DEG).toBeLessThan(3)
			seconds = 1 // the short way
			await r.run(2500)
			expect(Math.abs(r.sim.rotorAngle - zero - 6 * DEG) / DEG).toBeLessThan(3)
			expect(r.ok()).toBe(true)
		})

	for (const heavy of [1, 2, 4])
		for (const rub of [0.5, 1, 1.4])
			it(`the hand stands still with ${heavy} x the inertia and ${rub} x the friction`, async () => {
				let seconds = 0
				const r = await rig(io => motionFeel(io, 'second', () => new Date(2026, 0, 1, 12, 0, seconds), () => {}), 10, heavy, rub)
				const zero = r.sim.rotorAngle
				seconds = 20
				await r.run(3500)
				expect(Math.abs(r.sim.rotorAngle - zero - 120 * DEG) / DEG).toBeLessThan(3)
				expect(await r.wobble()).toBeLessThan(0.5)
				expect(r.ok()).toBe(true)
			})

	it('a movement is recorded and repeated', async () => {
		const r = await rig(io => motionFeel(io, 'record', () => new Date(), () => {}))
		await r.turn(120 * DEG)
		await r.turn(-60 * DEG)
		r.sim.release()
		await r.run(300)
		r.toy.setMode('page')
		expect(r.toy.points.length).toBeGreaterThan(20)
		expect(Math.max(...r.toy.points) / DEG).toBeGreaterThan(110)
		await r.run(500)
		r.toy.loop = false
		const from = r.sim.rotorAngle
		let most = 0
		r.toy.setMode('play')
		await r.run(3000, () => (most = Math.max(most, r.sim.rotorAngle - from)))
		expect(most / DEG).toBeGreaterThan(105)
		expect(most / DEG).toBeLessThan(135)
		expect(Math.abs(r.sim.rotorAngle - from - r.toy.points[r.toy.points.length - 1]) / DEG).toBeLessThan(5)
		expect(r.toy.mode).toBe('page')
		expect(await r.wobble()).toBeLessThan(0.5)
	})

	it('timer: set by the page or wound by hand, goes back with the time, and rings', async () => {
		let rung = 0
		const r = await rig(io => timerFeel(io, () => rung++))
		const zero = r.sim.rotorAngle
		r.toy.set(1)
		await r.run(20000)
		expect(r.toy.left).toBeGreaterThan(39)
		expect(r.toy.left).toBeLessThan(41)
		expect(Math.abs(r.sim.rotorAngle - zero - 4 * DEG) / DEG).toBeLessThan(3)
		await r.turn(60 * DEG)
		r.sim.release()
		await r.run(2000)
		const left = r.toy.left
		expect(left).toBeGreaterThan(8 * 60)
		await r.run(5000)
		expect(left - r.toy.left).toBeGreaterThan(4.9)
		expect(left - r.toy.left).toBeLessThan(5.1)
		expect(rung).toBe(0)
		r.toy.set(0.05)
		await r.run(5000)
		expect(rung).toBe(1)
		await r.run(5000)
		expect(r.toy.left).toBe(0)
		expect(rung).toBe(1)
	}, 20000)

	for (const [heavy, rub] of [[1, 1], [4, 1], [1, 1.4], [4, 1.4]])
		it(`timer: set from afar it stays what was set, ${heavy} x the inertia, ${rub} x the friction`, async () => {
			const r = await rig(io => timerFeel(io, () => {}), 10, heavy, rub)
			for (const minutes of [45, 5, 25]) {
				r.toy.set(minutes)
				await r.run(3000)
				expect(Math.abs(r.toy.left - (minutes * 60 - 3))).toBeLessThan(0.1)
			}
		})

	it('safe: opens only after a second on each of the three numbers', async () => {
		const opened: number[] = []
		const r = await rig(io => safeFeel(io, n => void opened.push(n)))
		r.toy.begin()
		await r.run(50)
		// slowly round, a stop on every number: 100 clicks find each secret
		for (let i = 0; i < 3 * SAFE_NUMBERS + 5 && opened.length < 3; i++) {
			await r.turn((360 / SAFE_NUMBERS) * DEG, 4)
			await r.run(1000)
		}
		expect(opened).toEqual([1, 2, 3])
		expect(r.toy.took).toBeGreaterThan(3000)
	}, 60000)

	it('scratch: turns at the speed of the record, a hand stops it, states every 10 ms', async () => {
		const turns: [number, number][] = []
		let on = true
		const r = await rig(io => scratchFeel(io, {seconds: () => 1.8, spinning: () => on, turn: (d, ms) => void turns.push([d, ms]), text: () => '', stop: () => {}}))
		await r.run(2000)
		turns.length = 0
		await r.run(1800)
		expect(turns.length).toBeGreaterThan(170)
		expect(turns.length).toBeLessThan(190)
		expect(turns[turns.length - 1][0] - turns[0][0]).toBeGreaterThan(340)
		expect(turns[turns.length - 1][0] - turns[0][0]).toBeLessThan(380)
		r.sim.grab()
		await r.run(300)
		expect(await r.wobble(500)).toBeLessThan(2)
		r.sim.release()
		on = false
		await r.run(2000)
		expect(await r.wobble(500)).toBeLessThan(0.5)
	})

	it('record: turns with the music, holding pauses, turning seeks, letting go plays on', async () => {
		const music = {state: 'playing', at: 60, since: 0}
		const said: string[] = []
		let now = () => 0
		const place = () => (music.state === 'playing' ? music.at + (now() - music.since) / 1000 : music.at)
		const ask = async (line: string): Promise<Track> => {
			if (line !== '?') said.push(line)
			const at = place()
			if (line.startsWith('seek')) Object.assign(music, {at: +line.slice(5), since: now()})
			else if (line !== '?') Object.assign(music, {at, since: now(), state: line === 'pause' ? 'paused' : 'playing'})
			return {state: music.state, position: place(), length: 200, name: 'x', artist: 'y'}
		}
		const r = await rig(io => {
			now = io.now
			return recordFeel(io, () => 10, ask, () => {})
		})
		await r.run(8000)
		expect(said).toEqual([]) // left alone, the song is left alone
		r.sim.grab()
		await r.run(600)
		expect(said).toEqual(['pause'])
		const held = place()
		await r.turn(Math.PI, 3)
		expect(place() - held).toBeGreaterThan(4)
		expect(place() - held).toBeLessThan(6)
		r.sim.release()
		await r.run(3000)
		expect(music.state).toBe('playing')
	}, 20000)
})

describe('sound feeder', () => {
	/** The board: a buffer of 1024 that starts at half full, a report every 20 ms, and a line of 92160 bytes a second. */
	function board(length: number, {late = 0, off = false, goal = 1024, live = false} = {}) {
		let t = 0
		const wave: number[] = []
		const heard: number[] = []
		let playing = false
		let shortages = 0
		let overflow = 0
		let line = 0
		const way: [number, Int16Array][] = []
		let end = ''
		let made = 0
		let stock = 0
		const f = new Feeder(
			s => {
				line = Math.max(line, t) + ((s.length * 2 + 6) / 92160) * 1000
				way.push([line + 1, s])
			},
			() => t,
			why => (end = why)
		)
		f.start(n => {
			if (made >= length) return null
			const m = live ? Math.min(n, stock) : Math.min(n, length - made)
			stock -= m
			return Float32Array.from({length: m}, () => (++made % 1000) / 2000 + 0.1)
		}, goal)
		for (let ms = 0; ms < 20000 && !(end && !wave.length); ms++) {
			t = ms
			if (live && ms % 25 === 0) {
				stock += 500
				f.pump()
			}
			while (way.length && way[0][0] <= t) {
				for (const v of way.shift()![1]) {
					if (off) continue
					if (wave.length < 1024) wave.push(v)
					else overflow++
				}
			}
			if (!playing && wave.length >= 512) playing = true
			if (playing)
				for (let i = 0; i < 20; i++) {
					if (!wave.length) {
						playing = false
						shortages++
						break
					}
					heard.push(wave.shift()!)
				}
			const busy = late > 0 && ms % 400 < late // the page does nothing
			if (ms % 5 === 0 && !busy) f.pump()
			if (ms % 20 === 0 && !busy) f.heard({waiting: wave.length, shortages, room: 1024})
		}
		return {heard, shortages, overflow, end, gaps: f.gaps, taken: f.taken}
	}
	it('brings every sample in order, without a gap or an overflow', () => {
		const r = board(60000)
		expect(r.end).toBe('end')
		expect(r.overflow).toBe(0)
		expect(r.shortages).toBeLessThanOrEqual(1) // the end itself
		const want = Array.from({length: 60000}, (_, i) => Math.round(32767 * (((i + 1) % 1000) / 2000 + 0.1)))
		expect(r.heard.slice(0, 60000)).toEqual(want)
	})
	it('gets over 30 ms in which the page does nothing', () => {
		const r = board(60000, {late: 30})
		expect(r.overflow).toBe(0)
		expect(r.shortages).toBeLessThanOrEqual(1)
	})
	it('plays short sounds, and keeps less on the board for the keyboard', () => {
		expect(board(300).heard.length).toBeGreaterThan(300)
		const r = board(30000, {goal: 740})
		expect(r.shortages).toBeLessThanOrEqual(1)
	})
	it('plays what comes in lumps from the Mac', () => {
		const r = board(60000, {live: true})
		expect(r.overflow).toBe(0)
	})
	it('notices a motor that is off', () => {
		expect(board(200000, {off: true}).end).toBe('silent')
	})
})

describe('the angle sensor', () => {
	const watched = () => {
		const seen: string[] = []
		return {seen, w: new SensorWatch(s => seen.push(s))}
	}
	it('says so at once when the board stops, and then waits for the motor', () => {
		const {seen, w} = watched()
		for (let i = 0; i < 5; i++) w.loop(2000)
		w.log('angle sensor lost')
		expect(seen).toEqual(['lost'])
		w.loop(2000) // an old count
		w.loop(2)
		w.loop(2000)
		w.loop(2000)
		expect(seen).toEqual(['lost'])
		w.loop(2000)
		expect(seen).toEqual(['lost', 'back'])
		w.log('Motor on')
		expect(seen).toEqual(['lost', 'back', 'ok'])
	})
	it('notices a sensor that never answered, from the loop alone', () => {
		const {seen, w} = watched()
		w.loop(0)
		w.loop(2)
		expect(seen).toEqual(['lost'])
		for (let i = 0; i < 3; i++) w.loop(1999)
		expect(seen).toEqual(['lost', 'ok'])
	})
	it('is not fooled by one low count, as after a calibration', () => {
		const {seen, w} = watched()
		for (const hz of [2000, 0, 2000, 1, 2000, 2000]) w.loop(hz)
		expect(seen).toEqual([])
	})
	it('forgets everything with the connection', () => {
		const {seen, w} = watched()
		w.log('angle sensor lost')
		w.reset()
		w.loop(2)
		expect(seen).toEqual(['lost', 'ok'])
	})
})

describe('turning while it plays', () => {
	it('keeps its speed, changes it, and turns the other way', async () => {
		const spin = {rpm: 33}
		const r = await rig(io => spinFeel(io, spin))
		for (const rpm of [33, 60, -20]) {
			spin.rpm = rpm
			await r.run(3000)
			const from = r.sim.rotorAngle
			await r.run(2000)
			expect(((r.sim.rotorAngle - from) / (2 * Math.PI)) * 30).toBeCloseTo(rpm, -0.5)
		}
	})
})
describe('louder than it is', () => {
	const play = (volume: number, size: number) => {
		const out: number[] = []
		let t = 0
		let n = 0
		const f = new Feeder(s => out.push(...s), () => t, () => {})
		f.volume = volume
		f.start(c => (n > 20000 ? null : Float32Array.from({length: c}, () => size * Math.sin((n++ * 2 * Math.PI) / 20))))
		for (; t < 1500; t += 20) f.heard({waiting: 0, shortages: 0, room: 1024})
		return Math.max(...out.slice(4000, 16000).map(Math.abs)) / 32767
	}
	it('lifts quiet sound by some 10 dB and keeps loud sound whole', () => {
		expect(play(1, 0.1)).toBeCloseTo(0.1, 2)
		expect(play(2, 0.1)).toBeCloseTo(0.1 * 2 ** 1.7, 2)
		expect(play(2, 0.9)).toBeGreaterThan(0.85)
		expect(play(2, 0.9)).toBeLessThan(0.97)
		expect(play(1, 0.9)).toBeCloseTo(0.9, 2)
	})
})
