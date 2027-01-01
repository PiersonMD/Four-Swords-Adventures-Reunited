// The English files of Navi Trackers: made from the discs' own files and what is different in them (see setup/differences.py)

// Yaz0, as the game packs files: 8 bits say for each of the next 8 pieces if it's a new byte or a copy of earlier ones
function unpackYaz0(data) {
    if (String.fromCharCode(...data.subarray(0, 4)) !== 'Yaz0') return data;
    const size = new DataView(data.buffer, data.byteOffset).getUint32(4), out = new Uint8Array(size);
    for (let at = 16, done = 0; done < size;) {
        const kinds = data[at++];
        for (let bit = 7; bit >= 0 && done < size; bit--) {
            if (kinds >> bit & 1) { out[done++] = data[at++]; continue; }
            const back = ((data[at] & 15) << 8 | data[at + 1]) + 1;
            let length = data[at] >> 4;
            at += 2;
            length = length ? length + 2 : data[at++] + 18;
            for (; length && done < size; length--, done++) out[done] = out[done - back];
        }
    }
    return out;
}

// A file as the differences are from it: unpacked, and after it everything in it that is packed itself
function opened(data) {
    data = unpackYaz0(data);
    const parts = [data];
    for (let at = 32; at < data.length; at += 32)
        if (data[at] === 0x59 && data[at + 1] === 0x61 && data[at + 2] === 0x7A && data[at + 3] === 0x30) parts.push(unpackYaz0(data.subarray(at)));
    return parts.length > 1 ? join(parts) : data;
}

function putTogether(old, steps, added) {
    const numbers = new DataView(steps.buffer, steps.byteOffset, steps.byteLength), parts = [];
    let from = 0;
    for (let at = 0; at < numbers.byteLength; at += 4) {
        const step = numbers.getUint32(at), size = step & 0x7FFFFFFF;
        if (step >>> 31) {
            at += 4;
            const there = numbers.getUint32(at);
            parts.push(old.subarray(there, there + size));
        }
        else { parts.push(added.subarray(from, from + size)); from += size; }
    }
    return join(parts);
}

// What's in a piece that is packed as the GBA does it: like Yaz0, but a bit of 1 is the copy
function unpackGba(data, at) {
    const size = data[at + 1] | data[at + 2] << 8 | data[at + 3] << 16, out = new Uint8Array(size);
    at += 4;
    for (let done = 0; done < size;) {
        const kinds = data[at++];
        for (let bit = 7; bit >= 0 && done < size; bit--) {
            if (!(kinds >> bit & 1)) { out[done++] = data[at++]; continue; }
            const back = ((data[at] & 15) << 8 | data[at + 1]) + 1;
            for (let length = (data[at] >> 4) + 3; length && done < size; length--, done++) out[done] = out[done - back];
            at += 2;
        }
    }
    return out;
}

// Packs pieces as the translators did, and puts them where they belong. The data is the file without them, and then what's in each.
// How: for each piece the bits that say what's a copy, and then the copies
function packPieces(data, pieces, how) {
    const parts = [];
    let content = data.length - pieces.reduce((sum, [, size]) => sum + size, 0), from = 0, there = 0, told = 0;
    const rest = data.subarray(0, content);
    for (const [at, size, bits] of pieces) {
        parts.push(rest.subarray(from, from + at - there));
        from += at - there;
        const out = new Uint8Array(4 + size + bits);
        out.set([0x10, size & 255, size >> 8 & 255, size >> 16]);
        let end = 4, copy = told + bits;
        for (let done = 0, i = 0; done < size; i++) {
            const kinds = out[end++] = how[told + i];
            for (let bit = 7; bit >= 0 && done < size; bit--) {
                if (!(kinds >> bit & 1)) { out[end++] = data[content + done++]; continue; }
                done += (how[copy] >> 4) + 3;
                out[end++] = how[copy++];
                out[end++] = how[copy++];
            }
        }
        parts.push(out.subarray(0, end));
        there = at + end;
        content += size;
        told = copy;
    }
    parts.push(rest.subarray(from));
    return join(parts);
}

// All in one file, as the app reads it. The discs: the player's own release, and the Japanese one
async function englishFiles(discs) {
    const { files, crc } = PACKAGE.english, start = 12 + files.length * 12 + 31 & ~31;
    const head = new Uint8Array(start), view = new DataView(head.buffer), parts = [head];
    head.set([0x46, 0x53, 0x41, 0x45]); // "FSAE"
    view.setUint32(4, files.length); view.setUint32(8, start);
    let at = start;
    for (const [i, file] of files.entries()) {
        const old = [];
        for (const [disc, path] of file.from) old.push(opened(await discs[disc].contents(path)));
        if (file.inside) old.push(...file.inside.map(at => unpackGba(old[0], at)));
        let made = putTogether(join(old), await unpack(fromBase64(file.steps)), await unpack(fromBase64(file.new)));
        if (file.pieces) made = packPieces(made, file.pieces, await unpack(fromBase64(file.packed)));
        [file.number, at, made.length].forEach((value, k) => view.setUint32((3 + i * 3 + k) * 4, value));
        parts.push(made, new Uint8Array(-made.length & 31));
        at += made.length + (-made.length & 31);
    }
    const all = join(parts);
    if (crc32(all) !== crc) throw new Error('The English files of Navi Trackers didn\'t come out right. The Japanese disc image may be damaged.');
    return all;
}
