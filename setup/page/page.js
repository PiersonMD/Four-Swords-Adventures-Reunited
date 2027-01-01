// What the page does as its buttons are used

const BIOS_SIZE = 16384, BIOS_CRC = 0x81977335;
const $ = id => document.getElementById(id);
const folderPath = () => ['wiiu', 'apps', PACKAGE.game.folder];
let disc = null, navi = null, bios = null, own = null, pictures = null, busy = false;

function mark(id, good, text) {
    $(id + '-says').textContent = text;
    $('step-' + id).classList.toggle('good', good);
    $('step-' + id).classList.toggle('bad', !good);
}
function say(text, bad = false) {
    $('says').textContent = text;
    $('says').classList.toggle('bad', bad);
}
function update() {
    $('to-card').disabled = $('to-zip').disabled = busy || !disc || !bios;
    $('game').disabled = $('navi').disabled = busy; // Another disc may need another app
}

// Anything unexpected is said on the page, or it would look as if nothing happens
const unexpected = error => say('Something went wrong on this page: ' + (error?.message || error), true);
window.addEventListener('error', e => unexpected(e.error || e.message));
window.addEventListener('unhandledrejection', e => unexpected(e.reason));

async function showPictures() {
    if (!disc) return;
    pictures = await makePictures(disc, own);
    $('icon').getContext('2d').drawImage(pictures.icon, 0, 0);
    const tv = $('tv').getContext('2d');
    tv.imageSmoothingQuality = 'high';
    tv.drawImage(pictures.tv, 0, 0, 256, 144);
}

$('game').onchange = async () => {
    const file = $('game').files[0];
    if (!file) return;
    disc = null; update();
    try {
        const chosen = new Disc(file), problem = await chosen.problem();
        if (problem) return mark('game', false, problem);
        disc = chosen;
        PACKAGE = disc.package;
        $('folder').textContent = folderPath().join('/');
        mark('game', true, `${file.name}: this is the right game, the ${PACKAGE.game.region} version`);
        showNavi();
        await showPictures();
    }
    catch (error) { disc = null; mark('game', false, 'This file can\'t be read. It may be incomplete. (' + error.message + ')'); }
    finally { update(); }
};

// The Japanese disc has Navi Trackers itself. The others need it only for that
function showNavi() {
    const own = PACKAGE.game.id === Disc.naviId;
    $('navi-pick').hidden = own;
    $('navi-own').hidden = !own;
}

$('navi').onchange = async () => {
    const file = $('navi').files[0];
    if (!file) return;
    navi = null; update();
    try {
        const chosen = new Disc(file), problem = await chosen.problem(true);
        if (problem) return mark('navi', false, problem + ' You can go on without it.');
        navi = chosen;
        mark('navi', true, `${file.name}: this is the right disc. Navi Trackers will be in the game's menu`);
    }
    catch (error) { mark('navi', false, 'This file can\'t be read. It may be incomplete. (' + error.message + ')'); }
    finally { update(); }
};

$('bios').onchange = async () => {
    const file = $('bios').files[0];
    if (!file) return;
    bios = null;
    const data = new Uint8Array(await file.slice(0, BIOS_SIZE + 1).arrayBuffer());
    if (data.length !== BIOS_SIZE) mark('bios', false, 'This isn\'t a GBA BIOS: that is exactly 16 KB. If it\'s a zip file, unpack it first.');
    else {
        bios = data;
        const known = crc32(data) === BIOS_CRC;
        mark('bios', known, known ? `${file.name}: this is the right file` : 'This has the right size but isn\'t the usual GBA BIOS. The GBA screens may not start.');
    }
    update();
};

$('own').onchange = async () => {
    const file = $('own').files[0];
    if (!file) return;
    try { own = await createImageBitmap(file); await showPictures(); }
    catch { say('That picture can\'t be read. Try a PNG or JPG file.', true); }
};

async function makeFiles() {
    say('Putting the app together…');
    const own = PACKAGE.game.id === Disc.naviId, from = own ? disc : navi;
    const app = await buildApp([await disc.program(), from && await from.program(true)]);
    if (!pictures) await showPictures();
    const files = { 'four-swords.wuhb': await buildPackage(app, await pictureFiles(pictures)), 'gba_bios.bin': bios };
    if (navi && !own) files['english.bin'] = await englishFiles({ own: disc, navi });
    return files;
}

async function work(job) {
    busy = true; update();
    try { await job(); }
    catch (error) { say(error.name === 'AbortError' ? '' : error.message, true); }
    finally { busy = false; update(); $('progress').hidden = true; }
}

$('to-zip').onclick = () => work(async () => {
    const files = await makeFiles();
    const link = document.createElement('a');
    link.href = URL.createObjectURL(zip(Object.entries(files).map(([name, data]) => [[...folderPath(), name].join('/'), data])));
    link.download = PACKAGE.game.folder + '.zip';
    link.click();
    const both = navi && PACKAGE.game.id !== Disc.naviId;
    say(`Done. The zip doesn't include the game: unpack it onto the SD card, then copy ${both ? 'both ISOs' : 'your ISO'} into ${folderPath().join('/')} too, unless ${both ? 'they\'re' : 'it\'s'} there already.`);
});

// Only some browsers let a page write to a folder, with permission
if (!window.showDirectoryPicker) {
    $('to-card').hidden = true;
    $('way-card').querySelector('p').textContent = 'To write straight to the SD card, open this page in Chrome or Edge. This browser can only make the zip.';
}
else $('to-card').onclick = () => work(async () => {
    let folder = await showDirectoryPicker({ mode: 'readwrite' });
    for (const name of folderPath()) folder = await folder.getDirectoryHandle(name, { create: true });
    const files = await makeFiles();
    const write = async (name, data) => {
        const out = await (await folder.getFileHandle(name, { create: true })).createWritable();
        await out.write(data);
        await out.close();
    };
    for (const [name, data] of Object.entries(files)) await write(name, data);

    // The games last, as they're large. One that is there already with the same size is kept
    const games = [['game.iso', disc.file, 'the game']];
    if (files['english.bin']) games.push(['navi-trackers.iso', navi.file, 'the disc with Navi Trackers']);
    for (const [name, file, what] of games) {
        const there = await folder.getFileHandle(name).then(h => h.getFile()).catch(() => null);
        if (there?.size === file.size) continue;
        const out = await (await folder.getFileHandle(name, { create: true })).createWritable(), piece = 8 << 20;
        $('progress').hidden = false;
        for (let at = 0; at < file.size; at += piece) {
            await out.write(file.slice(at, at + piece));
            $('progress').value = at / file.size;
            say(`Copying ${what}: ${Math.floor(at / file.size * 100)}%`);
        }
        say('Finishing the copy. This can take a minute…');
        await out.close();
    }
    say('Done. Eject the SD card safely before taking it out, then start the game from the Wii U Menu.');
});
