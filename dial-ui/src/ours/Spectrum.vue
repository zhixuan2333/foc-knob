<!-- foc-knob: what goes to the motor, and what a microphone hears of it. -->
<script setup lang="ts">
import {InputButton, Parameter} from 'tweeq'
import {onBeforeUnmount, onMounted, ref, useTemplateRef, watch} from 'vue'

import {microphone, openEar} from './measure'
import {listeners} from './player'
import {Comparison, HEIGHT, HOP, WIDTH} from './spectrum'

const props = defineProps<{shown: boolean}>()
const both = new Comparison()
const listening = ref(false)
const verdict = ref('')
const sent = useTemplateRef<HTMLCanvasElement>('sent')
const heard = useTemplateRef<HTMLCanvasElement>('heard')
let stream: MediaStream | null = null
let context: AudioContext | null = null

const give = (samples: Int16Array) => props.shown && both.give(samples)
let frame = 0
function draw() {
	frame = requestAnimationFrame(draw)
	if (!both.dirty || !props.shown || !sent.value?.offsetParent) return
	both.dirty = false
	both.sent.draw(sent.value, both.late)
	if (listening.value && heard.value) both.heard.draw(heard.value, 0)
	verdict.value = both.verdict
}
onMounted(() => {
	listeners.add(give)
	draw()
})
onBeforeUnmount(() => {
	listeners.delete(give)
	cancelAnimationFrame(frame)
	deaf()
})
watch(() => props.shown, on => !on && deaf())

async function listen() {
	if (stream) return deaf()
	try {
		stream = await microphone()
		both.start()
		context = await openEar(stream, HOP, x => both.hear(x))
		listening.value = true
	} catch (e) {
		deaf()
		verdict.value = (e as Error).message
	}
}
function deaf() {
	stream?.getTracks().forEach(t => t.stop())
	void context?.close()
	stream = context = null
	listening.value = false
	both.end()
	verdict.value = ''
}
</script>

<template>
	<Parameter label="送った音" hint="右端が今、横は6秒。下が低い音 (200 Hz)、上が高い音 (10 kHz)。明るいほど大きい">
		<canvas ref="sent" class="picture" :width="WIDTH" :height="HEIGHT" role="img" aria-label="送った音のスペクトログラム" />
	</Parameter>
	<Parameter v-show="listening" label="聞いた音">
		<canvas ref="heard" class="picture" :width="WIDTH" :height="HEIGHT" role="img" aria-label="マイクで聞いた音のスペクトログラム" />
	</Parameter>
	<Parameter label="聞き比べ" hint="マイクの音はこの画面の中だけで使う">
		<InputButton :label="listening ? 'マイクを止める' : 'マイクで聞き比べる'" :icon="listening ? 'mdi:stop' : 'mdi:microphone'" subtle @click="listen" />
		<small v-if="verdict" class="verdict" aria-live="off">{{ verdict }}</small>
	</Parameter>
</template>

<style scoped>
.picture {
	display: block;
	width: 100%;
	height: 90px;
	border-radius: var(--tq-radius-input);
	background: var(--tq-color-input);
	color: var(--tq-color-accent);
}
.verdict {
	display: block;
	color: var(--tq-color-text-mute);
}
</style>
