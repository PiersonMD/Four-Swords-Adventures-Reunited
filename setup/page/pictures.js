// The icon and the pictures shown while the app starts, made from the disc's own title movie

const LINKS = 60, LOGO = 230; // Numbers of pictures in the movie: Links side by side, and the finished title on one color

function canvas(width, height) {
    const c = document.createElement('canvas');
    c.width = width; c.height = height;
    const draw = c.getContext('2d');
    draw.imageSmoothingQuality = 'high';
    return draw;
}

function background(draw) {
    const { width, height } = draw.canvas, glow = draw.createRadialGradient(width / 2, height * 0.42, 0, width / 2, height * 0.42, width * 0.7);
    glow.addColorStop(0, '#2c4680'); glow.addColorStop(1, '#070c1c');
    draw.fillStyle = glow;
    draw.fillRect(0, 0, width, height);
}

// The title is on black in the movie, or on dark blue in the Japanese one, which turns see-through here
function cutOut(picture) {
    const draw = canvas(picture.width, picture.height);
    draw.drawImage(picture, 0, 0);
    const image = draw.getImageData(0, 0, picture.width, picture.height), d = image.data;
    const [r, g, b] = d.slice(0, 3).map(v => v > 10 ? v : 0); // What it's on, from a corner
    for (let i = 0; i < d.length; i += 4) {
        const light = Math.max(Math.abs(d[i] - r), Math.abs(d[i + 1] - g), Math.abs(d[i + 2] - b));
        d[i + 3] = Math.min(255, Math.max(0, (light - 10) * 9));
    }
    draw.putImageData(image, 0, 0);
    return draw.canvas;
}

const TITLE = { width: 384, height: 256 }; // How large the title is in its picture. Where it is differs

function startPicture(title, width, height) {
    const draw = canvas(width, height), high = height * 0.72, wide = high * TITLE.width / TITLE.height;
    background(draw);
    draw.drawImage(title, ...PACKAGE.game.title, TITLE.width, TITLE.height, (width - wide) / 2, (height - high) / 2, wide, high);
    return draw.canvas;
}

function iconPicture(title, links) {
    // The Links below, on the plain color of their picture, and the title above them on a dark sky
    const draw = canvas(512, 512), wide = 460, high = wide * TITLE.height / TITLE.width;
    draw.drawImage(links, 0, 0, 1, 1, 0, 0, 512, 512);
    draw.drawImage(links, 30, 0, 578, 448, 0, 512 - 390, 512, 397);
    const sky = draw.createLinearGradient(0, 0, 0, 330);
    sky.addColorStop(0, '#0a1230'); sky.addColorStop(0.62, '#0a1230f0'); sky.addColorStop(1, '#0a123000');
    draw.fillStyle = sky;
    draw.fillRect(0, 0, 512, 330);
    draw.drawImage(title, ...PACKAGE.game.title, TITLE.width, TITLE.height, 26, -4, wide, high);
    return shrink(draw.canvas, 128, 128);
}

function shrink(picture, width, height) {
    // In halves, which keeps small letters clear
    let from = picture;
    while (from.width >= width * 2 && from.height >= height * 2) {
        const half = canvas(from.width / 2, from.height / 2);
        half.drawImage(from, 0, 0, from.width / 2, from.height / 2);
        from = half.canvas;
    }
    const draw = canvas(width, height);
    draw.drawImage(from, 0, 0, width, height);
    return draw.canvas;
}

// A picture of the user's own, cut to a square
function ownIcon(picture) {
    const size = Math.min(picture.width, picture.height), draw = canvas(size, size);
    draw.drawImage(picture, (picture.width - size) / 2, (picture.height - size) / 2, size, size, 0, 0, size, size);
    return shrink(draw.canvas, 128, 128);
}

async function makePictures(disc, own) {
    const [links, logo] = await disc.moviePictures(PACKAGE.game.movie, [LINKS, LOGO]);
    const title = cutOut(logo);
    return {
        icon: own ? ownIcon(own) : iconPicture(title, links),
        tv: startPicture(title, 1280, 720),
        gamepad: startPicture(title, 854, 480),
    };
}

// The Wii U wants TGA files, with their rows from the bottom up
function tga(picture, bits) {
    const { width, height } = picture, d = picture.getContext('2d').getImageData(0, 0, width, height).data, step = bits / 8;
    const out = new Uint8Array(18 + width * height * step + 26);
    out.set([0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, width & 255, width >> 8, height & 255, height >> 8, bits, bits === 32 ? 8 : 0]);
    let at = 18;
    for (let y = height - 1; y >= 0; y--) for (let i = y * width * 4, end = i + width * 4; i < end; i += 4, at += step) {
        out[at] = d[i + 2]; out[at + 1] = d[i + 1]; out[at + 2] = d[i];
        if (bits === 32) out[at + 3] = 255;
    }
    out.set(new TextEncoder().encode('TRUEVISION-XFILE.'), at + 8);
    return out;
}
const pictureFiles = async p => ({
    'iconTex.tga.gz': await gzip(tga(p.icon, 32)),
    'bootTvTex.tga.gz': await gzip(tga(p.tv, 24)),
    'bootDrcTex.tga.gz': await gzip(tga(p.gamepad, 24)),
});
