// foc-knob: what the motor plays. One thing at a time: a tune or a file, the keyboard, or the Mac's own sound.
import {computed, ref, watch} from 'vue'

import {dial, info, isReal} from '../demo/store'
import {FOC_KNOB_HARDWARE, SOUND_HZ} from '../lib/protocol'
import {Feeder, type Source} from './feeder'
import {ask, load, save} from './helper'
import MotorAudio from '../../../web/motor-audio.js?worker'

export const hasSpeaker = computed(() => isReal.value && info.value?.hardware === FOC_KNOB_HARDWARE)
export type Playing = 'song' | 'keys' | 'mac' | 'test' | null
export const playing = ref<Playing>(null)
export const volume = ref(load('volume', 100))
export const gaps = ref(0)
export const message = ref('曲を選ぶ')

/** What went to the motor, for the picture. */
export const listeners = new Set<(samples: Int16Array) => void>()

let finished: (() => void) | null = null
const feeder = new Feeder(
	samples => {
		for (const l of listeners) l(samples)
		dial.sound(samples).catch(() => {})
	},
	() => performance.now(),
	why => {
		if (why === 'silent') message.value = 'モーターが切れているので鳴らない。左のダイヤルで感触を選び直すか、12V を確かめて'
		halt()
	}
)
watch(volume, v => {
	feeder.volume = v / 100
	save('volume', v)
}, {immediate: true})

dial.on('sound', s => {
	feeder.heard(s)
	gaps.value = feeder.gaps
	if (playing.value === 'song') place.value = Math.max(0, at - feeder.waiting) / SOUND_HZ
})
dial.on('state', () => feeder.pump()) // after a moment in which the page was busy
dial.on('disconnect', () => halt())
setInterval(() => feeder.pump(), 50) // only for the start: after that the board's reports drive it

function begin(what: Playing, source: Source, goal?: number, done?: () => void) {
	stop()
	if (!hasSpeaker.value) return
	playing.value = what
	gaps.value = 0
	finished = done ?? null
	feeder.start(source, goal)
}
function halt() {
	const was = playing.value
	const done = finished
	feeder.stop()
	finished = null
	playing.value = null
	if (was === 'mac') listening?.abort()
	done?.()
}
export function stop() {
	if (!playing.value) return
	const last = at - feeder.waiting
	const song = playing.value === 'song'
	halt()
	if (song) at = Math.max(0, Math.round(last))
	dial.sound(new Int16Array(0)).catch(() => {})
}

/** The board has switched the motor off. A tune can go on later from here. */
export function sensorLost() {
	if (!playing.value) return
	const last = at - feeder.waiting
	const song = playing.value === 'song'
	halt()
	if (song) at = Math.max(0, Math.round(last))
	message.value = 'センサー反応なしで止まった'
}

// ---------------------------------------------------------------- tunes and files

export const song = ref<{name: string; length: number} | null>(null)
export const place = ref(0) // s
export const busy = ref(false)
export const presence = ref(load('presence', false))
/** Loud and soft stay different, instead of everything as loud as it goes. */
export const clean = ref(load('clean', true))
let samples = new Int16Array(0)
let at = 0
let job = 0
let file: File | null = null
let tune: [string, number, string[]] | null = null

/** Made fit for the motor in a worker, because it takes a second or two. */
async function render(name: string, what: object, transfer: Transferable[] = []) {
	const mine = ++job
	busy.value = true
	message.value = `${name} を準備中…`
	const taps = await ask<{taps: number[]}>('eq').then(eq => eq.taps, () => undefined)
	const worker = new MotorAudio()
	try {
		const made = await new Promise<Int16Array<ArrayBuffer>>((done, fail) => {
			worker.onerror = () => fail(new Error('計算に失敗した'))
			worker.onmessage = ({data}: MessageEvent) => (data.error ? fail(new Error(data.error)) : done(data.samples))
			worker.postMessage({...what, taps, clean: clean.value}, transfer)
		})
		if (mine !== job) return false
		samples = made
		at = 0
		place.value = 0
		song.value = {name, length: made.length / SOUND_HZ}
		message.value = name
		return true
	} catch (e) {
		if (mine === job) message.value = `使えなかった: ${(e as Error).message}`
		return false
	} finally {
		worker.terminate()
		if (mine === job) busy.value = false
	}
}
export async function openTune(chosen: [string, number, string[]], start = true) {
	stop()
	file = null
	tune = chosen
	const [name, beat, voices] = chosen
	if ((await render(name, {tune: {beat, voices}})) && start) play()
}
export async function openFile(chosen: File, start = true) {
	stop()
	file = chosen
	tune = null
	let what: object
	let transfer: Transferable[] = []
	try {
		const data = await chosen.arrayBuffer()
		if (new TextDecoder('latin1').decode(data.slice(0, 4)) === 'MThd') what = {midi: new Uint8Array(data)}
		else {
			message.value = '読み込み中…'
			const sound = await new OfflineAudioContext(1, 1, 48000).decodeAudioData(data)
			if (sound.duration > 20 * 60) return void (message.value = '長すぎる。20分までの曲にして')
			const tracks = Array.from({length: Math.min(2, sound.numberOfChannels)}, (_, c) => sound.getChannelData(c).slice())
			what = {tracks, rate: sound.sampleRate, presence: presence.value}
			transfer = tracks.map(t => t.buffer)
		}
	} catch {
		message.value = 'このファイルは音として読めなかった'
		return
	}
	if (file === chosen && (await render(chosen.name, what, transfer)) && start) play()
}
export function setClean(on: boolean) {
	clean.value = on
	save('clean', on)
	const go = playing.value === 'song'
	if (file) void openFile(file, go)
	else if (tune) void openTune(tune, go)
}
export function setPresence(on: boolean) {
	presence.value = on
	save('presence', on)
	if (file) void openFile(file, playing.value === 'song')
}
export function play() {
	if (!song.value) return
	const from = at >= samples.length ? 0 : at
	begin('song', count => {
		if (at >= samples.length) return null
		const part = Float32Array.from(samples.subarray(at, at + count), v => v / 32768)
		at += part.length
		return part
	}, undefined, () => {
		if (at >= samples.length) at = place.value = 0
	})
	at = from
}
export function seek(seconds: number) {
	const on = playing.value === 'song'
	if (on) stop()
	at = Math.max(0, Math.min(samples.length - 1, Math.round(seconds * SOUND_HZ)))
	place.value = at / SOUND_HZ
	if (on) play()
}

// ---------------------------------------------------------------- keyboard

export const note = ref<number | null>(null)
let hz = 0
let phase = 0
let loud = 0
let idle = 0
export function press(midi: number) {
	note.value = midi
	hz = 440 * 2 ** ((midi - 69) / 12)
	idle = 0
	if (playing.value === 'keys') return
	phase = loud = 0
	begin('keys', count => {
		const part = new Float32Array(count)
		if (note.value === null && loud === 0) {
			idle += count
			if (idle > SOUND_HZ) return null // a second of silence keeps it quick for the next key
		}
		const low = Math.min(1, hz / 280) ** 2 // low notes would shake the shaft
		for (let i = 0; i < count; i++) {
			loud = Math.max(0, Math.min(1, loud + (note.value === null ? -1 : 1) / 80))
			phase = (phase + hz / SOUND_HZ) % 1
			part[i] = (phase < 0.5 ? 0.9 : -0.9) * loud * low
		}
		return part
	}, 740, () => (note.value = null))
}
export function release(midi?: number) {
	if (midi === undefined || note.value === midi) note.value = null
}

// ---------------------------------------------------------------- the Mac's own sound

export const macMute = ref(load('macMute', true))
export const macClean = ref(load('macClean', true))
export const macMessage = ref('Mac で鳴っている音を、そのままモーターから出す')
export const macStarting = ref(false)
let listening: AbortController | null = null

export async function playMac() {
	if (!hasSpeaker.value || macStarting.value) return
	stop()
	macStarting.value = true
	macMessage.value = '準備中…'
	const mine = (listening = new AbortController())
	try {
		const r = await fetch('/api/mac-sound', {
			method: 'POST',
			headers: {'X-Knob': '1'},
			body: JSON.stringify({mute: macMute.value, clean: macClean.value}),
			signal: mine.signal,
		})
		if (!r.ok || !r.body) throw new Error(r.status === 503 ? await r.json() : 'start.command から開き直して')
		let queue = new Int16Array(0)
		let odd = new Uint8Array(0)
		let since = 0
		const reader = r.body.getReader()
		let heard = false
		for (;;) {
			const {done, value} = await reader.read()
			if (done) break
			const bytes = new Uint8Array(odd.length + value.length)
			bytes.set(odd)
			bytes.set(value, odd.length)
			odd = bytes.slice(bytes.length & ~1)
			let fresh = new Int16Array(bytes.buffer, 0, bytes.length >> 1)
			// The two clocks differ a little: leave out or repeat a sample now and then, where it shows least.
			since += fresh.length
			const waiting = queue.length + feeder.waiting
			if (heard && since >= 400 && fresh.length > 2 && (waiting > 2400 || waiting < 1200)) {
				since = 0
				let least = 0
				for (let i = 1; i < fresh.length - 1; i++)
					if (Math.abs(fresh[i + 1] - fresh[i]) < Math.abs(fresh[least + 1] - fresh[least])) least = i
				const list = Array.from(fresh)
				if (waiting > 2400) list.splice(least, 1)
				else list.splice(least, 0, list[least])
				fresh = Int16Array.from(list)
			}
			if (waiting < 6000) {
				const more = new Int16Array(queue.length + fresh.length)
				more.set(queue)
				more.set(fresh, queue.length)
				queue = more
			}
			if (!heard && queue.length >= 1800) {
				heard = true
				macStarting.value = false
				macMessage.value = 'Mac の音がモーターから出ている。この画面を閉じると止まる'
				begin('mac', count => {
					const part = Float32Array.from(queue.subarray(0, count), v => v / 32768)
					queue = queue.slice(count)
					return part
				})
				listening = mine
			}
			if (heard && playing.value !== 'mac') break
			feeder.pump()
		}
		if (!mine.signal.aborted && playing.value === 'mac') stop()
		if (!heard) throw new Error('Mac の音を受け取れなかった。「システム設定 → プライバシーとセキュリティ → 画面収録とシステムオーディオ録音」で、start.command を動かしているアプリ (ふつうはターミナル) を許可して')
		macMessage.value = 'Mac のスピーカーに戻した'
	} catch (e) {
		macMessage.value = mine.signal.aborted ? 'Mac のスピーカーに戻した' : (e as Error).message
	} finally {
		mine.abort()
		macStarting.value = false
	}
}
export function setMacClean(on: boolean) {
	macClean.value = on
	save('macClean', on)
	if (playing.value === 'mac') ask('mac-sound/clean', on).catch(() => {})
}
export function setMacMute(on: boolean) {
	macMute.value = on
	save('macMute', on)
	if (playing.value === 'mac') void playMac()
}

/** For the measurement: plays these samples at full volume and resolves when they are through. */
export function playTest(test: Int16Array) {
	return new Promise<void>((done, fail) => {
		let i = 0
		const kept = volume.value
		const over = () => {
			feeder.volume = kept / 100
			i >= test.length ? done() : fail(new Error('途中で止まった'))
		}
		feeder.volume = 1
		begin('test', count => {
			if (i >= test.length) return null
			const part = Float32Array.from(test.subarray(i, i + count), v => v / 32768)
			i += part.length
			return part
		}, undefined, over)
		if (playing.value !== 'test') over()
	})
}
