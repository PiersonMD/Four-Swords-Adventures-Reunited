// Reading the game's disc image. Only the parts that are needed are read, as the whole is 1.4 GB

const REGIONS = PACKAGES.map(p => p.game.region).join(', ').replace(/, (?!.*, )/, ' or '); // A, B or C

class Disc {
    constructor(file) { this.file = file; }
    static naviId = 'G4SJ01'; // The release with Navi Trackers

    async read(start, size) {
        return new Uint8Array(await this.file.slice(start, start + size).arrayBuffer());
    }
    async numbers(start, count) {
        const view = new DataView((await this.read(start, count * 4)).buffer);
        return Array.from({ length: view.byteLength / 4 | 0 }, (_, i) => view.getUint32(i * 4));
    }

    // Says what's wrong with this file in plain words, or nothing if it's the right game. For Navi Trackers only one release is
    async problem(forNavi = false) {
        const start = await this.read(0, 32);
        const text = String.fromCharCode(...start.slice(0, 6));
        const magic = new DataView(start.buffer).getUint32(28);
        if (text.startsWith('CISO') || text.startsWith('RVZ') || text.startsWith('WIA') || text.startsWith('\x01\xC0\x0B\xB1'))
            return 'This is a compressed disc image. In Dolphin, right-click the game, choose "Convert File", and pick ISO.';
        if (magic !== 0xC2339F3D) return 'This isn\'t a GameCube disc image.';
        if (forNavi && text !== Disc.naviId) return `This isn't the Japanese release: its game ID is ${text}, but only ${Disc.naviId} has Navi Trackers.`;
        this.package = PACKAGES.find(p => p.game.id === text);
        if (!this.package && !forNavi && text.startsWith('G4S')) return `This is Four Swords Adventures from another region. It has to be the ${REGIONS} version.`;
        if (!this.package && !forNavi) return `This is another game (${text}). It has to be The Legend of Zelda: Four Swords Adventures (${REGIONS}).`;
        if (start[7]) return 'This is another revision of the game, which hasn\'t been tried.';
        return null;
    }

    // A game's program: main.dol, or the one of Navi Trackers. Its size follows from its table of pieces
    async program(navi = false) {
        const at = navi ? (await this.place('/DOL/framework.dol'))[0] : (await this.numbers(0x420, 1))[0];
        const header = await this.numbers(at, 54);
        let size = 0;
        for (let i = 0; i < 18; i++) if (header[36 + i]) size = Math.max(size, header[i] + header[36 + i]);
        return this.read(at, size);
    }

    // Where a file is on the disc and its size, by its whole path
    async place(path) {
        if (!this.places) {
            const [at, size] = await this.numbers(0x424, 2), table = await this.read(at, size), view = new DataView(table.buffer);
            const count = view.getUint32(8), folders = [[count, '']];
            this.places = new Map();
            for (let i = 1; i < count; i++) {
                while (i >= folders.at(-1)[0]) folders.pop();
                const kindAndName = view.getUint32(i * 12), start = count * 12 + (kindAndName & 0xFFFFFF);
                const name = folders.at(-1)[1] + '/' + String.fromCharCode(...table.subarray(start, table.indexOf(0, start)));
                if (kindAndName >>> 24) folders.push([view.getUint32(i * 12 + 8), name]);
                else this.places.set(name, [view.getUint32(i * 12 + 4), view.getUint32(i * 12 + 8)]);
            }
        }
        if (!this.places.has(path)) throw new Error(`${path} isn't on the disc`);
        return this.places.get(path);
    }
    async contents(path) { return this.read(...await this.place(path)); }

    // Where a file is on the disc, by its name
    async find(wanted) {
        const [at, size] = await this.numbers(0x424, 2);
        const table = await this.read(at, size), view = new DataView(table.buffer);
        const count = view.getUint32(8), names = count * 12;
        for (let i = 1; i < count; i++) {
            const kindAndName = view.getUint32(i * 12);
            if (kindAndName >>> 24) continue; // A folder
            const start = names + (kindAndName & 0xFFFFFF), end = table.indexOf(0, start);
            if (String.fromCharCode(...table.subarray(start, end)) === wanted) return view.getUint32(i * 12 + 4);
        }
        throw new Error(`${wanted} isn't on the disc`);
    }

    // Pictures from one of the game's movies, by number. They're JPEGs without the usual escaping, which is added here
    async moviePictures(name, wanted) {
        const movie = await this.find(name), header = await this.numbers(movie, 12);
        const [parts] = await this.numbers(movie + header[8], 1);
        let at = header[10], size = header[6];
        const found = new Map();
        for (let i = 0; i <= Math.max(...wanted) && i < header[5]; i++) {
            const [next, , length] = await this.numbers(movie + at, 3);
            if (wanted.includes(i)) found.set(i, await this.picture(movie + at + 8 + parts * 4, length));
            at += size; size = next;
        }
        return wanted.map(i => found.get(i));
    }
    async picture(start, length) {
        const data = await this.read(start, length), out = [];
        let at = 2;
        while (true) {
            const marker = data[at + 1];
            at += 2 + (data[at + 2] << 8 | data[at + 3]);
            if (marker === 0xDA) break;
        }
        for (let i = 0; i < data.length; i++) {
            out.push(data[i]);
            if (i >= at && data[i] === 0xFF) out.push(0);
        }
        out.push(0xFF, 0xD9);
        return createImageBitmap(new Blob([new Uint8Array(out)], { type: 'image/jpeg' }));
    }
}
