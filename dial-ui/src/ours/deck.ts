// foc-knob: the record of the scratch feel. The page plays the sound itself (web/scratch-worklet.js); the real
// rotation of the knob decides what is heard.
import {computed, ref, watch} from 'vue'

import type {Deck} from './feels'
import {clock, load, save} from './helper'

export const deckSeconds = ref(load('deckSeconds', 1.8))
export const deckVolume = ref(load('deckVolume', 80))
export const deckSpinning = ref(true)
export const deckName = ref('用意した曲')
export const deckLength = ref(0)
export const deckAt = ref(0)
export const deckError = ref('')
let context: AudioContext | null = null
let node: AudioWorkletNode | null = null
let gain: GainNode | null = null
let starting: Promise<void> | null = null

// Eight bars of drums, bass and chords: 14.4 s, one turn of 1.8 s = one bar of 4 beats.
function builtIn(rate: number) {
	const beat = 0.45, bars = 8, n = Math.round(beat * 4 * bars * rate), sides = [new Float32Array(n), new Float32Array(n)];
	const add = (start: number, length: number, wave: (t: number) => number, left = 1, right = left) => {
		const from = Math.round(start * rate), count = Math.round(length * rate);
		for (let i = 0; i < count; i++) {
			const t = i / rate, v = wave(t) * Math.min(1, t / 0.002, (length - t) / 0.01), k = (from + i) % n;
			sides[0][k] += v * left; sides[1][k] += v * right;
		}
	};
	let seed = 1;
	const noise = () => (seed = seed * 16807 % 2147483647) / 1073741823.5 - 1;
	const tone = (hz: number, t: number) => Math.sin(2 * Math.PI * hz * t);
	const roots = [45, 45, 41, 43], chords = [[57, 60, 64], [57, 60, 64], [53, 57, 60], [55, 59, 62]];
	const hz = (midi: number) => 440 * 2 ** ((midi - 69) / 12);
	for (let bar = 0; bar < bars; bar++) {
		const t = bar * 4 * beat, chord = bar % 4;
		for (const b of [0, 1.5, 2]) add(t + b * beat, 0.3, u => 0.75 * Math.sin(2 * Math.PI * (48 * u - 6 * Math.exp(-u * 30) + 6)) * Math.exp(-u * 11));
		for (const b of [1, 3]) add(t + b * beat, 0.22, u => (0.32 * noise() + 0.25 * tone(190, u)) * Math.exp(-u * 20));
		for (let b = 0; b < 4; b += 0.5) add(t + b * beat, 0.05, u => 0.11 * noise() * Math.exp(-u * 70), 0.6, 1);
		for (const b of [0, 0.75, 1.5, 2.5, 3]) add(t + b * beat, 0.3, u => 0.3 * Math.tanh(2 * tone(hz(roots[chord]), u)) * Math.exp(-u * 5));
		for (const b of [0.5, 2.5]) for (const [i, note] of chords[chord].entries())
			add(t + b * beat, 0.6, u => 0.09 * (tone(hz(note), u) + 0.5 * tone(2 * hz(note), u) + 0.25 * tone(3 * hz(note), u)) * Math.exp(-u * 4), 1 - i * 0.3, 0.4 + i * 0.3);
		if (bar % 2) for (const [i, note] of [76, 74, 72, 69].entries()) add(t + (2 + i * 0.5) * beat, 0.35, u => 0.1 * tone(hz(note), u) * Math.exp(-u * 6), 0.5, 0.9);
	}
	return sides.map(side => side.map(v => Math.tanh(v)));
}

function use(tracks: Float32Array[], rate: number, name: string) {
	deckName.value = name
	deckLength.value = tracks[0].length / rate
	deckAt.value = 0
	node!.port.postMessage({tracks, rate, loop: true}, tracks.map(t => t.buffer))
}
/** From a click: browsers need a gesture for sound. */
export function openDeck() {
	if (context?.state === 'suspended') void context.resume()
	return (starting ??= (async () => {
		context = new AudioContext()
		await context.audioWorklet.addModule(new URL('../../../web/scratch-worklet.js', import.meta.url))
		node = new AudioWorkletNode(context, 'turntable', {numberOfInputs: 0, outputChannelCount: [2]})
		gain = new GainNode(context, {gain: deckVolume.value / 100})
		node.connect(gain).connect(context.destination)
		node.port.onmessage = ({data}) => (deckAt.value = data[0])
		node.port.postMessage({perTurn: deckSeconds.value})
		use(builtIn(context.sampleRate), context.sampleRate, '用意した曲')
	})().catch(e => {
		starting = null
		deckError.value = `音を用意できなかった: ${(e as Error).message}`
	}))
}
export async function openDeckFile(file: File | null) {
	deckError.value = ''
	await openDeck()
	if (!node || !context) return
	if (!file) return use(builtIn(context.sampleRate), context.sampleRate, '用意した曲')
	try {
		const sound = await context.decodeAudioData(await file.arrayBuffer())
		if (sound.duration > 20 * 60) return void (deckError.value = '長すぎる。20分までの曲にして')
		use(Array.from({length: Math.min(2, sound.numberOfChannels)}, (_, c) => sound.getChannelData(c).slice()), sound.sampleRate, file.name)
	} catch {
		deckError.value = 'このファイルは音として読めなかった'
	}
}
export function seekDeck(s: number) {
	node?.port.postMessage({seek: s})
}
watch(deckVolume, v => {
	save('deckVolume', v)
	if (gain && context) gain.gain.setTargetAtTime(v / 100, context.currentTime, 0.02)
})
watch(deckSeconds, v => {
	save('deckSeconds', v)
	node?.port.postMessage({perTurn: v})
})
export const deckText = computed(() => `${clock(deckAt.value)} / ${clock(deckLength.value)}`)
export const deck: Deck = {
	seconds: () => deckSeconds.value,
	spinning: () => deckSpinning.value,
	// The knob's clock is the server's clock of the old page: only its steps count.
	turn: (degrees, ms) => node?.port.postMessage({turn: [degrees, 0, ms]}),
	text: () => clock(deckAt.value),
	stop: () => {}, // without states the needle stands still by itself
}
