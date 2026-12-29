import sys, time
from knob import Knob
k = Knob(sys.argv[1]); time.sleep(.5); print('info', k.info); s = lambda: {a: round(k.state[a], 2) for a in ('raw', 'velocity', 'torque')}
print('rest', s())
k.feel(drive=1); time.sleep(1.5); print('drive 1rps (6.28)', s())
k.feel(drive=-3); time.sleep(1.5); print('drive -3rps (-18.85)', s())
k.feel(clicks=24, strength=.8); time.sleep(.6); a = s(); k.force(.3, 1000); time.sleep(.6); print('click', a, '+force', s())
k.pulse(.8); time.sleep(.2); k.tone(440, .3, 1); print('sound', k.room); k.close(); print('log', k.logs)
