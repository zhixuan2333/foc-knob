// foc-knob: decides from what the board says whether its angle sensor answers. No DOM, no timers.

/** ok; lost: the sensor is silent; back: it answers again, but the board keeps the motor off. */
export type SensorState = 'ok' | 'lost' | 'back'

const ALIVE_HZ = 200

export class SensorWatch {
	private state: SensorState = 'ok'
	private bad = 0
	private good = 0
	private motorOff = false

	constructor(private changed: (s: SensorState) => void) {}

	/** Rounds of the control loop in the last second; to be told once a second. */
	loop(hz: number) {
		if (hz < ALIVE_HZ) {
			this.good = 0
			// Once is not enough: right after the start or a calibration the count is low too.
			if (++this.bad >= 2) this.go('lost')
		} else {
			this.bad = 0
			// The count is up to 1.5 s old, so it still looks good just after the loss.
			if (++this.good >= 3 && this.state === 'lost') this.go(this.motorOff ? 'back' : 'ok')
		}
	}
	log(text: string) {
		if (text.includes('angle sensor lost')) {
			this.motorOff = true
			this.good = 0
			this.go('lost')
		} else if (text.startsWith('Motor on')) {
			this.motorOff = false
			this.bad = 0
			this.go('ok')
		}
	}
	reset() {
		this.bad = this.good = 0
		this.motorOff = false
		this.go('ok')
	}
	private go(s: SensorState) {
		if (s === this.state) return
		this.state = s
		this.changed(s)
	}
}
