// Putting the Wii U app together from our part and the game's program

const COMPRESSED = 0x08000000, NO_CONTENT = 8, CHECKSUMS = 0x80000003;

// Fills in a game's program. The recipes say for each word whether it's the disc's (0), the app's (1), or half of each (2)
async function addGame(sections, program, recipes) {
    const file = new DataView(program.buffer, program.byteOffset, program.byteLength), pieces = [];
    for (let i = 0; i < 18; i++) {
        const size = file.getUint32((36 + i) * 4);
        if (size) pieces.push({ address: file.getUint32((18 + i) * 4), size, start: file.getUint32(i * 4) });
    }
    for (const recipe of recipes) {
        const section = sections[recipe.section], out = new DataView(section.buffer, section.byteOffset);
        const runs = new DataView((await unpack(fromBase64(recipe.runs))).buffer);
        let at = recipe.start, address = recipe.address, piece = pieces[0];
        for (let r = 0; r < runs.byteLength; r += 4) {
            const run = runs.getUint32(r), kind = run >>> 30;
            let count = run & 0x3FFFFFFF;
            if (kind === 1) { at += count * 4; address += count * 4; continue; }
            for (; count; count--, at += 4, address += 4) {
                if (address < piece.address || address >= piece.address + piece.size)
                    piece = pieces.find(p => address >= p.address && address < p.address + p.size);
                const disc = file.getUint32(piece.start + address - piece.address);
                out.setUint32(at, kind ? (disc & 0xFFFF0000 | out.getUint32(at)) >>> 0 : disc);
            }
        }
    }
}

// The programs: the game's, and the one of Navi Trackers. Without that, its places stay empty and the menu doesn't offer it
async function buildApp(programs) {
    programs.forEach((program, i) => {
        if (program && (program.length !== PACKAGE.programs[i].size || crc32(program) !== PACKAGE.programs[i].crc))
            throw new Error(`The program ${i ? 'of Navi Trackers' : 'of the game'} on this disc isn't the original one, so it can't be used. It may be a modified or damaged copy.`);
    });
    const contents = [];
    for (const s of PACKAGE.sections) contents.push(s.content ? await unpack(fromBase64(s.content)) : new Uint8Array(0));
    for (const [i, program] of programs.entries()) if (program) await addGame(contents, program, PACKAGE.programs[i].recipes);

    // The app has a checksum of each of its sections, which shows whether this gave exactly the app it should
    const checks = new DataView(contents[PACKAGE.sections.findIndex(s => s.header[1] === CHECKSUMS)].buffer);
    if (!programs[1]) for (const [i, crc] of Object.entries(PACKAGE.checksWithoutNavi)) checks.setUint32(i * 4, crc);
    PACKAGE.sections.forEach((s, i) => {
        if (s.content && s.header[1] !== CHECKSUMS && crc32(contents[i]) !== checks.getUint32(i * 4))
            throw new Error(`Something went wrong while making the app (part ${i}).`);
    });

    // Write it as a Wii U program: a header, the table of sections, and the sections in their usual order
    const table = new Uint8Array(PACKAGE.sections.length * 40), view = new DataView(table.buffer);
    const order = PACKAGE.sections.map((_, i) => i).filter(i => contents[i].length).sort((a, b) => PACKAGE.sections[a].header[4] - PACKAGE.sections[b].header[4]);
    const parts = [fromBase64(PACKAGE.header), table], headers = PACKAGE.sections.map(s => [...s.header]);
    const first = PACKAGE.sections[order[0]].header[4];
    parts.push(new Uint8Array(first - parts[0].length - table.length));
    let at = first;
    for (const i of order) {
        let data = contents[i];
        if (headers[i][2] & COMPRESSED) {
            const size = new Uint8Array(4);
            new DataView(size.buffer).setUint32(0, data.length);
            data = join([size, await pack(data)]);
        }
        headers[i][4] = at; headers[i][5] = data.length;
        parts.push(data);
        at += data.length;
    }
    headers.forEach((h, i) => h.forEach((value, k) => view.setUint32((i * 10 + k) * 4, value)));
    return join(parts);
}

// The package that the Wii U Menu shows: the app with its name and pictures. Its list of files is ours, with new places
async function buildPackage(app, pictures) {
    const template = PACKAGE.package, listing = fromBase64(template.files), view = new DataView(listing.buffer);
    const contents = { 'root.rpx': app, 'meta.ini': new TextEncoder().encode(template.names), ...pictures };
    const parts = [];
    let size = 0;
    for (let at = 0; at < listing.length;) {
        const length = view.getUint32(at + 28), name = String.fromCharCode(...listing.subarray(at + 32, at + 32 + length)), data = contents[name];
        view.setUint32(at + 8, 0); view.setUint32(at + 12, size);
        view.setUint32(at + 16, 0); view.setUint32(at + 20, data.length);
        const rest = new Uint8Array(-data.length & 15);
        parts.push(data, rest);
        size += data.length + rest.length;
        at += 32 + (length + 3 & ~3);
    }
    const header = new Uint8Array(512), h = new DataView(header.buffer);
    const tables = [fromBase64(template.folderHashes), fromBase64(template.folders), fromBase64(template.fileHashes), listing];
    header.set([0x57, 0x55, 0x48, 0x42]); // "WUHB"
    h.setUint32(4, 80);
    let place = 512 + size;
    tables.forEach((t, i) => { h.setUint32(12 + i * 16, place); h.setUint32(20 + i * 16, t.length); place += t.length; });
    h.setUint32(76, 512);
    return join([header, ...parts, ...tables]);
}
