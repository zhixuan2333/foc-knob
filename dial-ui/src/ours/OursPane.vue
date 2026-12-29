<!-- foc-knob: everything of ours that Detent Dial does not have, in one tab. -->
<script setup lang="ts">
import {InputAngle, InputButton, InputDropdown, InputGroup, InputNumber, InputRadio, InputString, InputSwitch, Parameter, ParameterGrid, ParameterGroup} from 'tweeq'
import {computed, onBeforeUnmount, onMounted, ref, shallowRef, useTemplateRef, watch} from 'vue'

import {presets} from '../demo/composer'
import {activePreset, playGuest, selectPreset, toyAudio} from '../demo/store'
import {deck, deckError, deckLength, deckAt, deckName, deckSeconds, deckSpinning, deckText, deckVolume, openDeck, openDeckFile, seekDeck} from './deck'
import {motionFeel, recordFeel, safeFeel, scratchFeel, scrollFeel, scrolling, spinFeel, timerFeel, volumeFeel, type Motion, type MotionMode, type Safe, type Timer, type Track} from './feels'
import {ask, clock, load, save} from './helper'
import {calibrateSound} from './measure'
import * as p from './player'
import Spectrum from './Spectrum.vue'
import {tunes} from './tunes'

const props = defineProps<{shown: boolean}>()
const {busy, clean, gaps, hasSpeaker, macClean, macMessage, macMute, macStarting, message, note, place, playing, presence, song, volume} = p

// ---- files
const songFile = useTemplateRef<HTMLInputElement>('songFile')
const deckFile = useTemplateRef<HTMLInputElement>('deckFile')
function chosen(e: Event, use: (f: File) => unknown) {
	const input = e.target as HTMLInputElement
	if (input.files?.[0]) void use(input.files[0])
	input.value = ''
}
const songText = computed(() => (song.value ? `${clock(place.value)} / ${clock(song.value.length)}${gaps.value ? `  途切れ ${gaps.value} 回` : ''}` : '–'))

// ---- keyboard
const KEYS = 'awsedftgyhujkolp' // computer keys, from C upwards
const octave = ref(5)
const keys = computed(() =>
	Array.from({length: 17}, (_, i) => ({
		midi: 12 * (octave.value + 1) + i,
		black: [1, 3, 6, 8, 10].includes(i % 12),
		at: [0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6][i % 12] + 7 * Math.floor(i / 12),
		letter: KEYS[i]?.toUpperCase() ?? '',
		name: ['ド', 'ド#', 'レ', 'レ#', 'ミ', 'ファ', 'ファ#', 'ソ', 'ソ#', 'ラ', 'ラ#', 'シ'][i % 12],
	}))
)
const typing = ref(false)
function computerKey(e: KeyboardEvent) {
	if (!props.shown || !typing.value || e.metaKey || e.ctrlKey || e.altKey || e.key.length > 1) return null
	if ((e.target as Element).closest?.('input, textarea')) return null
	const i = KEYS.indexOf(e.key.toLowerCase())
	return i < 0 ? null : 12 * (octave.value + 1) + i
}
function down(e: KeyboardEvent) {
	const midi = computerKey(e)
	if (midi === null) return
	e.preventDefault()
	e.stopPropagation() // the page has keys of its own
	if (!e.repeat) p.press(midi)
}
function up(e: KeyboardEvent) {
	const midi = computerKey(e)
	if (midi !== null) p.release(midi)
}
const letGo = () => p.release()
onMounted(() => {
	window.addEventListener('keydown', down, true)
	window.addEventListener('keyup', up, true)
	window.addEventListener('blur', letGo)
})
onBeforeUnmount(() => {
	window.removeEventListener('keydown', down, true)
	window.removeEventListener('keyup', up, true)
	window.removeEventListener('blur', letGo)
})

// ---- feels
const on = (name: string) => activePreset.value === name
const motorLevel = {get: async () => volume.value, set: (v: number) => void (volume.value = v)}
const macLevel = {get: () => ask<number | null>('volume'), set: (v: number) => void ask('volume', v).catch(() => {})}

const rpm = ref(load('rpm', 33))
const spinBack = ref(load('spinBack', false))
const FAST = 1000 // rpm. From 12 V the motor ends at some 1200
const fast = ref(false)
const spin = {rpm: 33}
watch([rpm, spinBack, fast], () => {
	const speed = fast.value ? FAST : rpm.value
	spin.rpm = spinBack.value ? -speed : speed
	save('rpm', rpm.value)
	save('spinBack', spinBack.value)
}, {immediate: true})
function toggleSpin(quick: boolean) {
	if (on('回転') && fast.value === quick) return selectPreset(presets.find(q => q.name === 'Normal')!)
	fast.value = quick
	if (!on('回転')) playGuest('回転', io => spinFeel(io, spin))
}

const scrollAllowed = ref(true)
const perTurn = ref(load('scrollPerTurn', 1200))
const back = ref(load('scrollBack', false))
watch([perTurn, back], () => {
	Object.assign(scrolling, {perTurn: perTurn.value, back: back.value})
	save('scrollPerTurn', perTurn.value)
	save('scrollBack', back.value)
}, {immediate: true})
const scroll = (pixels: number) => void ask<boolean>('scroll', pixels).then(ok => (scrollAllowed.value = ok), () => (scrollAllowed.value = false))
function playScroll() {
	scroll(0)
	playGuest('スクロール', io => scrollFeel(io, scroll))
}

const recordSeconds = ref(load('recordSeconds', 10))
watch(recordSeconds, v => save('recordSeconds', v))
const track = shallowRef<Track | null>(null)
const trackHeld = ref(false)
const trackText = computed(() => {
	const t = track.value
	if (!on('レコード') || !t) return 'ミュージックで曲を流してから選ぶ'
	if (t.state === 'closed') return 'ミュージックが開いていない'
	if (t.state === 'error') return 'ミュージックを操作できない。start.command から開き直して、許可を聞かれたら許す'
	return t.name ? `${t.name}${t.artist ? ` / ${t.artist}` : ''}${trackHeld.value ? ' (押さえている)' : ''}` : '曲が選ばれていない'
})
const playRecord = () =>
	playGuest('レコード', io => recordFeel(io, () => recordSeconds.value, line => ask<Track>('music', line), (t, held) => {
		track.value = t
		trackHeld.value = held
	}))

async function playScratch() {
	deckSpinning.value = true
	void openDeck()
	playGuest('スクラッチ', io => scratchFeel(io, deck))
}

let timer: Timer | null = null
function setTimer(minutes: number) {
	if (!on('タイマー') || !timer) {
		toyAudio.start()
		let made: Timer | null = null
		playGuest('タイマー', io => (made ??= timer = timerFeel(io, () => [0, 300, 600].forEach(ms => setTimeout(() => toyAudio.play({type: 'beep'}), ms)))))
		// made in a moment, when the profile is there
		const wait = setInterval(() => {
			if (!made && on('タイマー')) return
			clearInterval(wait)
			if (minutes) made?.set(minutes)
		}, 50)
	} else if (minutes) timer.set(minutes)
}

const motion = shallowRef<Motion | null>(null)
const motionMode = ref<MotionMode>('second')
const aim = ref(0)
const points = ref<number[]>([])
const loop = ref(load('motionLoop', true))
const saved = ref(load<{name: string; points: number[]}[]>('motions', []))
const motionName = ref('')
function playMotion(mode: MotionMode, use?: number[]) {
	const m = on('動き') ? motion.value : null
	if (m) {
		if (use) m.points = use
		return m.setMode(mode)
	}
	motion.value = null
	playGuest('動き', io => {
		if (motion.value) return motion.value
		const made: Motion = motionFeel(io, mode, () => new Date(), () => {
			motionMode.value = made.mode
			points.value = made.points
			aim.value = 0
		})
		made.points = use ?? points.value
		made.loop = loop.value
		return (motion.value = made)
	})
}
watch(loop, v => {
	save('motionLoop', v)
	if (motion.value) motion.value.loop = v
})
let aimed = 0
function setAim(degrees: number) {
	if (!on('動き') || motionMode.value !== 'page') playMotion('page')
	if (motion.value) motion.value.aim += ((degrees - aimed) * Math.PI) / 180
	aimed = aim.value = degrees
}
watch(aim, v => (aimed = v))
function keep() {
	if (!points.value.length) return
	saved.value = [...saved.value, {name: motionName.value.trim() || `動き ${saved.value.length + 1}`, points: points.value.map(v => +v.toFixed(4))}].slice(-8)
	save('motions', saved.value)
	motionName.value = ''
}
function forget(i: number) {
	saved.value = saved.value.filter((_, k) => k !== i)
	save('motions', saved.value)
}
const path = computed(() => {
	const q = points.value
	if (q.length < 2 || motionMode.value === 'record') return ''
	const low = Math.min(...q)
	const size = Math.max(Math.max(...q) - low, 0.1)
	return 'M' + q.map((v, i) => `${((i / (q.length - 1)) * 300).toFixed(1)} ${(44 - ((v - low) / size) * 40).toFixed(1)}`).join('L')
})

const safe = shallowRef<Safe | null>(null)
const best = ref(load<number | null>('safeBest', null))
const safeText = ref('100 目盛りのうち 1 か所だけ手応えが違う。そこで 1 秒止めると開く。3 つで勝ち')
const safeOpen = ref(0)
function playSafe() {
	toyAudio.start()
	safeOpen.value = 0
	safeText.value = '1 つ目を探す'
	if (on('金庫破り') && safe.value) return safe.value.begin()
	playGuest('金庫破り', io => {
		const made = safeFeel(io, (n, ms) => {
			safeOpen.value = n
			toyAudio.play({type: n < 3 ? 'clunk' : 'beep'})
			if (n < 3) return void (safeText.value = `${n} つ開いた。${n + 1} つ目を探す`)
			const first = best.value === null || ms < best.value
			if (first) save('safeBest', (best.value = ms))
			safeText.value = `金庫が開いた！ ${(ms / 1000).toFixed(1)} 秒${first ? '。最高記録' : ''}`
		})
		made.begin()
		return (safe.value = made)
	})
}

// ---- calibration
const measuring = ref(false)
const measured = ref('モーターを使う場所に置いてから。約 20 秒、ザーと鳴る')
async function measure() {
	measuring.value = true
	try {
		measured.value = await calibrateSound(text => (measured.value = text))
	} catch (e) {
		measured.value = (e as Error).message
	} finally {
		measuring.value = false
	}
}
</script>

<template>
	<ParameterGrid class="OursPane">
		<p v-if="!hasSpeaker" class="note">ダイヤルをつなぐと、モーターから音が出せる。感触はシミュレーターでも試せる。</p>

		<ParameterGroup name="ours-main" label="音量と回転" icon="mdi:volume-high">
			<Parameter label="音量" icon="mdi:volume-high" hint="モーターから出る音全部に効く (曲、鍵盤、Mac の音)。100% より上は、小さい音ほど大きくなる">
				<InputNumber id="ours-volume" v-model="volume" :min="0" :max="200" :step="4" :precision="0" suffix=" %" clamp-min clamp-max />
				<InputButton label="ダイヤルで変える" icon="mdi:knob" :subtle="!on('モーターの音量')" @click="playGuest('モーターの音量', io => volumeFeel(io, motorLevel, 200))" />
			</Parameter>
			<Parameter label="回しながら" hint="曲や Mac の音を鳴らしたまま回り続ける。手で押さえると止まり、離すとまた回る">
				<InputButton id="ours-spin" :label="on('回転') && !fast ? '回転を止める' : '回す'" :icon="on('回転') && !fast ? 'mdi:stop' : 'mdi:rotate-right'" :subtle="!on('回転') || fast" @click="toggleSpin(false)" />
			</Parameter>
			<Parameter label="爆速" :hint="`1 秒に約 ${Math.round(FAST / 60)} 回転。針や飾りは外してから。手や髪、線を近づけない`">
				<InputButton id="ours-fast" :label="on('回転') && fast ? '止める' : `爆速で回す (${FAST} rpm)`" :icon="on('回転') && fast ? 'mdi:stop' : 'mdi:fan'" :subtle="!on('回転') || !fast" @click="toggleSpin(true)" />
			</Parameter>
			<Parameter label="回る速さ">
				<InputNumber id="ours-rpm" v-model="rpm" :min="5" :max="120" :step="1" :precision="0" suffix=" rpm" clamp-min clamp-max />
			</Parameter>
			<Parameter label="反対に回す"><InputSwitch v-model="spinBack" /></Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-music" label="モーターで鳴らす" icon="mdi:music">
			<Parameter label="用意した曲">
				<div class="buttons">
					<InputButton v-for="t in tunes" :key="t[0]" :label="t[0]" :subtle="song?.name !== t[0]" :disabled="!hasSpeaker || busy" @click="p.openTune(t)" />
				</div>
			</Parameter>
			<Parameter label="自分の曲" hint="音楽か MIDI のファイル。曲はこの Mac の外へ出ない">
				<InputButton label="ファイルを選ぶ…" icon="mdi:folder-open-outline" subtle :disabled="busy" @click="songFile?.click()" />
				<input ref="songFile" class="file" data-file="song" type="file" accept="audio/*,.mid,.midi" @change="chosen($event, f => p.openFile(f, hasSpeaker))" />
			</Parameter>
			<Parameter label="再生">
				<InputButton id="ours-play" :label="playing === 'song' ? '止める' : '鳴らす'" :icon="playing === 'song' ? 'mdi:stop' : 'mdi:play'" :disabled="!hasSpeaker || !song || busy" @click="playing === 'song' ? p.stop() : p.play()" />
				<small class="text" aria-live="polite">{{ message }}</small>
			</Parameter>
			<Parameter label="位置">
				<InputNumber lazy :model-value="place" :min="0" :max="song?.length || 1" :precision="1" suffix=" s" clamp-min clamp-max :disabled="!song" @update:model-value="p.seek($event)" />
				<small id="ours-time" class="text">{{ songText }}</small>
			</Parameter>
			<Parameter label="鳴らし方" hint="きれいに: 強弱を残す。大きく: 小さい音まで持ち上げて、いつも大きく鳴らす">
				<InputRadio id="ours-clean" :model-value="clean" :options="[false, true]" :labels="['大きく', 'きれいに']" :disabled="busy" @update:model-value="p.setClean($event)" />
			</Parameter>
			<Parameter label="高い音" hint="高い音をはっきりさせる">
				<InputSwitch :model-value="presence" :disabled="busy" @update:model-value="p.setPresence($event)" />
			</Parameter>
			<Parameter label="鍵盤">
				<div class="piano" role="group" aria-label="鍵盤">
					<button
						v-for="k in keys"
						:key="k.midi"
						type="button"
						:class="{black: k.black, down: note === k.midi}"
						:style="{left: `${(k.at + (k.black ? -0.3 : 0)) * 10}%`}"
						:aria-label="k.name"
						:disabled="!hasSpeaker"
						@pointerdown="($event.target as Element).setPointerCapture($event.pointerId), p.press(k.midi)"
						@pointerup="p.release(k.midi)"
						@pointercancel="p.release(k.midi)"
					>
						{{ typing ? k.letter : '' }}
					</button>
				</div>
			</Parameter>
			<Parameter label="高さ">
				<InputRadio v-model="octave" :options="[4, 5, 6]" :labels="['低い', 'ふつう', '高い']" />
			</Parameter>
			<Parameter label="キーで弾く" hint="パソコンの A S D F… で弾く。1 度に 1 音">
				<InputSwitch v-model="typing" />
			</Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-mac" label="Mac の音を出す" icon="mdi:speaker">
			<Parameter label="再生">
				<InputButton id="ours-mac" :label="playing === 'mac' ? 'Mac のスピーカーに戻す' : macStarting ? '準備中…' : 'モーターから出す'" :icon="playing === 'mac' ? 'mdi:stop' : 'mdi:play'" :disabled="!hasSpeaker || macStarting" @click="playing === 'mac' ? p.stop() : p.playMac()" />
				<small class="text" aria-live="polite">{{ macMessage }}</small>
			</Parameter>
			<Parameter label="鳴らし方">
				<InputRadio :model-value="macClean" :options="[false, true]" :labels="['大きく', 'きれいに']" @update:model-value="p.setMacClean($event)" />
			</Parameter>
			<Parameter label="Mac を黙らせる" hint="その間は Mac のスピーカーから音を出さない">
				<InputSwitch :model-value="macMute" @update:model-value="p.setMacMute($event)" />
			</Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-scratch" label="スクラッチ" icon="mdi:album">
			<Parameter label="感触" hint="押さえると止まり、回すとこすれる。音は Mac から出る">
				<InputButton label="スクラッチ" icon="mdi:album" :subtle="!on('スクラッチ')" @click="playScratch" />
				<InputButton :label="deckSpinning ? '回転を止める' : '回す'" subtle :disabled="!on('スクラッチ')" @click="deckSpinning = !deckSpinning" />
			</Parameter>
			<Parameter label="曲">
				<InputGroup>
					<InputButton label="ファイルを選ぶ…" icon="mdi:folder-open-outline" subtle @click="deckFile?.click()" />
					<InputButton label="用意した曲" subtle @click="openDeckFile(null)" />
				</InputGroup>
				<input ref="deckFile" class="file" data-file="deck" type="file" accept="audio/*" @change="chosen($event, openDeckFile)" />
				<small class="text" aria-live="polite">{{ deckError || `${deckName}  ${deckText}` }}</small>
			</Parameter>
			<Parameter label="位置">
				<InputNumber lazy :model-value="deckAt" :min="0" :max="deckLength || 1" :precision="1" suffix=" s" clamp-min clamp-max :disabled="!deckLength" @update:model-value="seekDeck($event)" />
			</Parameter>
			<Parameter label="1 周の長さ">
				<InputRadio v-model="deckSeconds" :options="[1.8, 4, 10]" :labels="['1.8 秒', '4 秒', '10 秒']" />
			</Parameter>
			<Parameter label="音量">
				<InputNumber v-model="deckVolume" :min="0" :max="100" :step="5" :precision="0" suffix=" %" clamp-min clamp-max />
			</Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-control" label="Mac を動かす" icon="mdi:laptop">
			<Parameter label="音量">
				<InputButton label="Mac の音量" icon="mdi:volume-high" :subtle="!on('Mac の音量')" @click="playGuest('Mac の音量', io => volumeFeel(io, macLevel))" />
			</Parameter>
			<Parameter label="Apple Music" hint="曲がレコードになる。押さえると止まり、回すと前後に動く">
				<InputButton label="レコード" icon="mdi:record-player" :subtle="!on('レコード')" @click="playRecord" />
				<small class="text" aria-live="polite">{{ trackText }}</small>
			</Parameter>
			<Parameter label="1 周の長さ">
				<InputDropdown v-model="recordSeconds" :options="[1.8, 5, 10, 20, 30]" suffix=" 秒" />
			</Parameter>
			<Parameter label="画面" hint="動かしたいウィンドウの上にポインタを置いて回す">
				<InputButton label="スクロール" icon="mdi:mouse-move-vertical" :subtle="!on('スクロール')" @click="playScroll" />
				<small v-if="on('スクロール') && !scrollAllowed" class="text">
					macOS が許していない。start.command を動かしているアプリを
					<a href="x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility">アクセシビリティ</a>でオンにする
				</small>
			</Parameter>
			<Parameter label="1 周の量">
				<InputNumber v-model="perTurn" :min="200" :max="4000" :step="100" :precision="0" suffix=" px" clamp-min clamp-max />
			</Parameter>
			<Parameter label="逆向き"><InputSwitch v-model="back" /></Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-time" label="時計とタイマー" icon="mdi:clock-outline">
			<Parameter label="時計" hint="選んだときの向きが 12 時。ずれていたら、手で 12 時へ向けて「ここが 12 時」を押す">
				<div class="buttons">
				<InputButton label="秒針" :subtle="!on('動き') || motionMode !== 'second'" @click="playMotion('second')" />
				<InputButton label="分針" :subtle="!on('動き') || motionMode !== 'minute'" @click="playMotion('minute')" />
				<InputButton label="ここが 12 時" subtle :disabled="!on('動き') || (motionMode !== 'second' && motionMode !== 'minute')" @click="motion?.align()" />
				</div>
			</Parameter>
			<Parameter label="タイマー" hint="巻いて手を離すと、本当の時間で 0 まで戻る。最大 60 分">
				<div class="buttons">
				<InputButton label="手で巻く" icon="mdi:timer-outline" :subtle="!on('タイマー')" @click="setTimer(0)" />
				<InputButton v-for="n in [1, 3, 5, 10, 25, 45]" :key="n" :label="`${n} 分`" subtle @click="setTimer(n)" />
				</div>
			</Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-motion" label="画面から動かす・記録" icon="mdi:gesture">
			<Parameter label="角度" hint="画面で回すと、本物も回る">
				<InputAngle :model-value="aim" @update:model-value="setAim($event)" />
			</Parameter>
			<Parameter label="動き" hint="手で動かすと、同じ動きをくり返す。20 秒まで">
				<InputButton id="ours-record" :label="on('動き') && motionMode === 'record' ? '記録を終える' : '記録する'" icon="mdi:record" :subtle="!on('動き') || motionMode !== 'record'" @click="on('動き') && motionMode === 'record' ? motion?.setMode('page') : playMotion('record')" />
				<InputButton :label="on('動き') && motionMode === 'play' ? '止める' : '再生'" :icon="on('動き') && motionMode === 'play' ? 'mdi:stop' : 'mdi:play'" subtle :disabled="!points.length || motionMode === 'record'" @click="on('動き') && motionMode === 'play' ? motion?.setMode('page') : playMotion('play')" />
				<svg v-if="path" class="path" viewBox="0 0 300 48" preserveAspectRatio="none" aria-hidden="true"><path :d="path" /></svg>
			</Parameter>
			<Parameter label="くり返す"><InputSwitch v-model="loop" /></Parameter>
			<Parameter label="残す">
				<InputString v-model="motionName" placeholder="名前" />
				<InputButton label="残す" subtle :disabled="!points.length || motionMode === 'record'" @click="keep" />
			</Parameter>
			<Parameter v-for="(m, i) in saved" :key="i" :label="m.name">
				<InputButton label="再生" icon="mdi:play" subtle @click="playMotion('play', [...m.points])" />
				<InputButton icon="mdi:delete-outline" :tooltip="`${m.name} を消す`" subtle narrow @click="forget(i)" />
			</Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-safe" label="金庫破り" icon="mdi:safe">
			<Parameter label="ゲーム">
				<InputButton label="はじめる" icon="mdi:safe" :subtle="!on('金庫破り')" @click="playSafe" />
				<small class="text" aria-live="polite">{{ '●'.repeat(safeOpen) + '○'.repeat(3 - safeOpen) }} {{ safeText }}{{ best === null ? '' : ` (最高 ${(best / 1000).toFixed(1)} 秒)` }}</small>
			</Parameter>
		</ParameterGroup>

		<ParameterGroup name="ours-tone" label="音の校正と見え方" icon="mdi:waveform">
			<Parameter label="校正" hint="ザーという音をマイクで聞いて、音の大きさのでこぼこを直す。置き方を変えたらもう一度。「Normal」を選んでから">
				<InputButton label="音を校正する" icon="mdi:microphone" subtle :disabled="!hasSpeaker || measuring" @click="measure" />
				<InputButton v-if="measuring" label="やめる" subtle @click="p.stop()" />
				<small class="text" aria-live="polite">{{ measured }}</small>
			</Parameter>
			<Spectrum :shown="shown" />
		</ParameterGroup>
	</ParameterGrid>
</template>

<style scoped>
.OursPane {
	padding: var(--tq-pane-padding);
}
.file {
	display: none;
}
.note,
.text {
	color: var(--tq-color-text-mute);
}
.note {
	grid-column: 1 / -1;
	margin: 0;
}
.text {
	display: block;
	overflow-wrap: anywhere;
}
.buttons {
	display: flex;
	flex-wrap: wrap;
	gap: var(--tq-gap-related);
}
.piano {
	position: relative;
	width: 100%;
	height: 84px;
	touch-action: none;
	user-select: none;
}
.piano button {
	position: absolute;
	top: 0;
	display: flex;
	align-items: flex-end;
	justify-content: center;
	width: calc(10% - 2px);
	height: 100%;
	padding: 0 0 4px;
	border: 0;
	border-radius: 0 0 4px 4px;
	background: #e8e8e8;
	color: #555;
	font-size: 10px;
}
.piano button.black {
	z-index: 1;
	width: 6%;
	height: 58%;
	background: #333;
	color: #bbb;
	box-shadow: 0 0 0 1px #111;
}
.piano button.down {
	background: var(--tq-color-accent);
}
.piano button:disabled {
	opacity: 0.4;
}
.path {
	display: block;
	width: 100%;
	height: 48px;
}
.path path {
	fill: none;
	stroke: var(--tq-color-accent);
	stroke-width: 2;
	vector-effect: non-scaling-stroke;
}
</style>
