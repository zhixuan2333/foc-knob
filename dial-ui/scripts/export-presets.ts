// foc-knob: the feels of the page as the board gets them, for test/dial_board.cpp.
//   npx tsx scripts/export-presets.ts > presets.bin      name, 0, SET_PROFILE frame (ends with 0), ...
import {build, fromPreset, presets} from '../src/demo/composer'
import {toWire} from '../src/lib/profile'
import {frameSetProfile} from '../src/lib/protocol'

const out: Uint8Array[] = []
for (const p of presets) {
	const wire = toWire(build(fromPreset(p), true, true).binding.profile)
	out.push(new TextEncoder().encode(p.name + '\0'), frameSetProfile(wire, 1, 11))
}
process.stdout.write(Buffer.concat(out))
