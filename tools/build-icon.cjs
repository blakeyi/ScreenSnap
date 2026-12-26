// Developer-only export. Windows 10+ reads PNG frames directly from an ICO.
const fs = require('node:fs');
const path = require('node:path');
const { Resvg } = require(require.resolve('@resvg/resvg-js', {
    paths: [path.resolve(__dirname, '../build/icon-tools'), __dirname],
}));

const res = path.resolve(__dirname, '../res');
const sizes = [16, 20, 24, 28, 32, 36, 40, 48, 64, 96, 128, 256];
const directory = Buffer.alloc(6 + sizes.length * 16);
directory.writeUInt16LE(1, 2); // ICONDIR, type 1
directory.writeUInt16LE(sizes.length, 4);
let offset = directory.length;

const frames = sizes.map((size, index) => {
    const name = size <= 24 ? 'ScreenSnap-small.svg' : 'ScreenSnap.svg';
    const svg = fs.readFileSync(path.join(res, name));
    const image = new Resvg(svg, { fitTo: { mode: 'width', value: size } }).render();
    if (image.width !== size || image.height !== size) throw Error('Expected square artwork');
    const png = image.asPng();
    const entry = 6 + index * 16;
    directory[entry] = directory[entry + 1] = size === 256 ? 0 : size;
    directory.writeUInt16LE(1, entry + 4);
    directory.writeUInt16LE(32, entry + 6);
    directory.writeUInt32LE(png.length, entry + 8);
    directory.writeUInt32LE(offset, entry + 12);
    offset += png.length;
    return png;
});

fs.writeFileSync(path.join(res, 'ScreenSnap.ico'), Buffer.concat([directory, ...frames]));
fs.writeFileSync(path.join(res, 'ScreenSnap.png'), frames.at(-1));
