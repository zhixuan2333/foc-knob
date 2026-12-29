// Stays running and controls the Music app: one command per line in, one JSON line out.
// "?" = state, "seek 93.5", "pause", "play". Started by music.py.
ObjC.import('Foundation');
function run() {
  const music = Application('Music');
  const input = $.NSFileHandle.fileHandleWithStandardInput;
  const output = $.NSFileHandle.fileHandleWithStandardOutput;
  let waiting = '';
  for (;;) {
    const data = input.availableData;
    if (data.length === 0 || Number(data.length) === 0) return;  // the server has gone
    waiting += $.NSString.alloc.initWithDataEncoding(data, $.NSUTF8StringEncoding).js;
    const lines = waiting.split('\n');
    waiting = lines.pop();
    for (const line of lines) {
      const [command, value] = line.split(' ');
      let reply = { state: 'closed' };
      try {
        if (music.running()) {  // asking anything else would start the app
          if (command === 'seek') music.playerPosition = Number(value);
          if (command === 'pause') music.pause();
          if (command === 'play') music.play();
          reply = { state: music.playerState(), position: music.playerPosition() };
          if (command === '?' && reply.state !== 'stopped') {
            const track = music.currentTrack;
            reply.length = track.duration();
            reply.name = track.name();
            reply.artist = track.artist();
          }
        }
      } catch (error) { reply = { state: 'error', text: String(error) }; }
      output.writeData($(JSON.stringify(reply) + '\n').dataUsingEncoding($.NSUTF8StringEncoding));
    }
  }
}
