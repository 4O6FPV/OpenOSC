// A plugin's picture as a PNG file, enlarged to whole pixels.
import {crc32, deflateSync} from "node:zlib";
import {Height, Width} from "./host.mjs";

const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type), data]), size = Buffer.alloc(4), check = Buffer.alloc(4);
    size.writeUInt32BE(data.length);
    check.writeUInt32BE(crc32(body));
    return Buffer.concat([size, body, check]);
};

export function png(pixels, scale = 3, alpha = false) {
    const rows = [];
    for (let y = 0; y < Height; ++y) {
        const row = Buffer.alloc(1 + Width * scale * 3);
        for (let x = 0; x < Width * scale; ++x) {
            const c = pixels[y * Width + Math.floor(x / scale)];
            if (alpha) {
                row.fill(c, 1 + x * 3, 4 + x * 3);
                continue;
            }
            row[1 + x * 3] = (c >> 5) * 255 / 7;
            row[2 + x * 3] = (c >> 2 & 7) * 255 / 7;
            row[3 + x * 3] = (c & 3) * 85;
        }
        for (let i = 0; i < scale; ++i) rows.push(row);
    }
    const header = Buffer.alloc(13);
    header.writeUInt32BE(Width * scale, 0);
    header.writeUInt32BE(Height * scale, 4);
    header.set([8, 2], 8); // Eight bits, RGB.
    return Buffer.concat([Buffer.from("\x89PNG\r\n\x1a\n", "latin1"), chunk("IHDR", header), chunk("IDAT", deflateSync(Buffer.concat(rows))), chunk("IEND", Buffer.alloc(0))]);
}
