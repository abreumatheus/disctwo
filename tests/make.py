"""Plays the disc that tests/make.mjs made in the player, inside the emulator. See make.sh."""
import sys; sys.path.insert(0, '/w/tests')
from player import *
d = '/tmp/make'; os.mkdir(d); run('cp', '/w/build/make/made.cue', '/w/build/make/made.bin', d)
tim = np.frombuffer(open('/w/build/make/a.tim', 'rb').read()[20:], '<u2').reshape(96, 144) & 0x7fff
e = Console(d, 'make', 'made.cue'); e.swap(); names = e.names(); print(names[:4])
assert len(names) == 94 and names[0] == '01 - Wave' and names[1].endswith('- So Far Away') and names[2].endswith('- Can\u00e7\u00e3o'), names       # the numbers are those of the files until disctwo 1.3
for want, art in (((0, '01 - Wave', '', ''), False), ((1, 'So Far Away', 'Dire Straits', 'Brothers in Arms'), True), ((2, 'Can\u00e7\u00e3o', 'Jo\u00e3o', 'Disco'), True),
                  ((3, 'Money For Nothing', 'Dire Straits', 'Brothers in Arms'), False), ((4, 'A song with quite a long name, number 0', '', ''), False)):
    e.until(lambda: e.track()['index'] == want[0] and e.track()['at'] > 0, 20, .1); t = e.track(); assert (t['index'], t['title'], t['artist'], t['album']) == want, t
    if art: e.until(lambda: e.seen(tim), 3, .1)
    e.snap(str(want[0])); print(want)
e.press('circle', 'circle'); e.until(lambda: 'Many' in e.names(), 10); names = e.names(); e.snap('top'); print(names); assert names[-4:] == ['Brothers in Arms', 'Many', 'Rock', '01 - Wave']
e.stop(); assert e.under == 0; print('ok')
