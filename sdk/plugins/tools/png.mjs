// A plugin's picture as a PNG file, enlarged to whole pixels.
import {crc32, deflateSync} from "node:zlib";
import {pictureOf} from "./picture.mjs";

const chunk = (type, data) => {
    const body = Buffer.concat([Buffer.from(type), data]), size = Buffer.alloc(4), check = Buffer.alloc(4);
    size.writeUInt32BE(data.length);
    check.writeUInt32BE(crc32(body));
    return Buffer.concat([size, body, check]);
};

export function png(pixels, scale = 3, alpha = false) {
    const rows = [], picture = pictureOf(pixels), {width, height} = picture;
    for (let y = 0; y < height; ++y) {
        const row = Buffer.alloc(1 + width * scale * 3);
        for (let x = 0; x < width * scale; ++x) {
            const c = pixels[y * width + Math.floor(x / scale)];
            row.set(alpha ? [c, c, c] : picture.rgb(c), 1 + x * 3);
        }
        for (let i = 0; i < scale; ++i) rows.push(row);
    }
    const header = Buffer.alloc(13);
    header.writeUInt32BE(width * scale, 0);
    header.writeUInt32BE(height * scale, 4);
    header.set([8, 2], 8); // Eight bits, RGB.
    return Buffer.concat([Buffer.from("\x89PNG\r\n\x1a\n", "latin1"), chunk("IHDR", header), chunk("IDAT", deflateSync(Buffer.concat(rows))), chunk("IEND", Buffer.alloc(0))]);
}
