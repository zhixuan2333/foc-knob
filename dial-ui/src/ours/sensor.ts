// foc-knob: notices that the angle sensor does not answer, and says so on top of the page.
//
// The board needs no new firmware for this: it tells how often its control loop ran in the last second. That is
// 2000 with a sensor and about 2 without, because every round then searches for the sensor for half a second.
import {ref, watch} from 'vue'

import {dial, info, isReal, peekInfo} from '../demo/store'
import {FOC_KNOB_HARDWARE} from '../lib/protocol'
import {sensorLost} from './player'
import {SensorWatch, type SensorState} from './sensorWatch'

export const sensor = ref<SensorState>('ok')
/** How often it was lost since the page was opened. */
export const losses = ref(0)

const state = new SensorWatch(s => {
	if (s === 'lost') {
		losses.value++
		sensorLost()
	}
	sensor.value = s
})
const ours = () => isReal.value && info.value?.hardware === FOC_KNOB_HARDWARE

dial.on('log', text => ours() && state.log(text))
watch(isReal, () => state.reset())
dial.on('disconnect', () => state.reset())

let asking = false
setInterval(async () => {
	if (asking || !ours()) return
	asking = true
	const i = await peekInfo()
	asking = false
	if (i && ours()) state.loop(i.loopHz)
}, 1000)

/** After a fault the board waits for somebody to use the page. An empty pulse is enough. */
export const motorOn = () => dial.pulse(0, 1).catch(() => {})
