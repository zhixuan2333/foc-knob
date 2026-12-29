<!-- foc-knob: stays on top of the page while the angle sensor does not answer. -->
<script setup lang="ts">
import {Icon, InputButton} from 'tweeq'

import {losses, motorOn, sensor} from './sensor'
</script>

<template>
	<div v-if="sensor !== 'ok'" id="sensor" class="banner" :class="sensor" role="alert">
		<Icon class="icon" :icon="sensor === 'lost' ? 'mdi:alert-circle-outline' : 'mdi:alert-outline'" />
		<p v-if="sensor === 'lost'">
			<strong>センサー反応なし</strong>
			モーターは止まっていて、音も出ない。センサー基板 (J1) の線、特に SDA が抜けていないか見て。
			<template v-if="losses > 1">この画面を開いてから {{ losses }} 回目。</template>
		</p>
		<p v-else>
			<strong>センサーは戻った</strong>
			モーターはまだ切れている。線の接触が悪いままなら、また止まる。
		</p>
		<InputButton v-if="sensor === 'back'" id="motor-on" label="モーターを入れる" icon="mdi:power" @click="motorOn" />
	</div>
</template>

<style scoped>
.banner {
	flex: none;
	display: flex;
	align-items: center;
	gap: 12px;
	padding: 10px 16px;
	line-height: 1.5;
	color: #fff;
	background: #a3262a;
}
.banner.back {
	color: #1c1400;
	background: #f2b84b;
}
.banner p {
	flex: 1;
	margin: 0;
}
.banner strong {
	margin-right: 0.6em;
	font-size: 1.15em;
}
.banner .icon {
	flex: none;
	width: 22px;
	height: 22px;
}
.banner :deep(#motor-on) {
	flex: none;
	width: auto;
}
</style>
