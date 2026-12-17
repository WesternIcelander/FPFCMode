// Client for the FPFC plugin's command socket (src/cmd.h). Node, no dependencies.
//
//   node tools/fpfccmd.js <ps4-ip> "<command>" [--pretty]
//
// Commands: ui | click <id> | click <text> | ping. Prints the one-line JSON reply, or with
// --pretty (for "ui") one element per line: id, S = on screen, I = interactable, alpha,
// [x,y] screen pixels (1920x1080, origin top-left), type, toggle state, label, path.
const net = require('net');
const [host, cmd, pretty] = process.argv.slice(2);
if (!host || !cmd) {
    console.error('usage: node fpfccmd.js <ps4-ip> "<command>" [--pretty]');
    process.exit(2);
}
const s = net.connect(9888, host, () => s.write(cmd + '\n'));
let buf = '';
s.setTimeout(15000, () => { console.error('timeout'); s.destroy(); process.exitCode = 1; });
s.on('data', d => {
    buf += d;
    const i = buf.indexOf('\n');
    if (i < 0) return;
    const line = buf.slice(0, i);
    s.end();
    let j;
    try { j = JSON.parse(line); }
    catch (e) { console.log(line); console.error('fpfccmd: reply is not valid JSON:', e.message); process.exitCode = 2; return; }
    if (!j.ok) process.exitCode = 1;
    if (!pretty || !j.items) { console.log(line); return; }
    console.log(`camera ${j.camera}, ${j.count} element(s)`);
    for (const it of j.items)
        console.log(String(it.id).padStart(3), it.on_screen ? 'S' : ' ', it.interactable ? 'I' : '-',
            it.alpha.toFixed(2), JSON.stringify(it.screen).padEnd(11), it.type.padEnd(28),
            it.on === undefined ? '   ' : it.on ? 'ON ' : 'off', JSON.stringify(it.label).slice(0, 60).padEnd(60), it.path);
});
s.on('error', e => { console.error('error', e.message); process.exitCode = 1; });
